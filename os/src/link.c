#include "link.h"
#include "hw.h"
#include "irq.h"

static int mode = LINK_WIRE;

/* CRC-16/CCITT-FALSE with a 512-byte table built at first use: about 30
 * cycles per byte instead of about 500 bit by bit. */
static uint16_t crc_table[256];

static void crc_init(void)
{
    for (int i = 0; i < 256; i++) {
        uint16_t c = (uint16_t)(i << 8);
        for (int k = 0; k < 8; k++)
            c = (c & 0x8000) ? (uint16_t)((c << 1) ^ 0x1021) : (uint16_t)(c << 1);
        crc_table[i] = c;
    }
}

static inline uint16_t crc16(uint16_t crc, uint8_t b)
{
    return (uint16_t)((crc << 8) ^ crc_table[(crc >> 8) ^ b]);
}


#define LIVE    0x0C        /* $60000E :3 ring low, :2 tip low */
#define TIP_LOW 0x04
#define RING_LOW 0x08

void link_set_mode(int m)
{
    if (!crc_table[1]) crc_init();
    mode = m;
    P_LINK_WIRES = 0;
    P_LINK_CTRL = 0xE0;              /* reset the byte engine (disable, clear) */
    P_LINK_CTRL = (m == LINK_ENGINE) ? 0x00 : 0x60;   /* engine on, no IRQs / engine off */
}

int link_mode(void) { return mode; }

static inline int expired(uint32_t deadline) { return (int32_t)(ticks - deadline) > 0; }

/* --- wire mode (inner loops in link_wire.S) ------------------------------ */

int wire_send_asm(uint8_t b);
int wire_recv_asm(void);

static int wire_send(uint8_t b, uint32_t dl)
{
    (void)dl;                                   /* each wait times out by itself */
    return wire_send_asm(b) ? V2L_ETIMEOUT : 0;
}

static int wire_recv(uint32_t dl)
{
    for (;;) {
        int r = wire_recv_asm();
        if (r >= 0) return r;
        if (r == -1 && !expired(dl)) continue;  /* nothing started yet: keep waiting */
        return r == -3 ? V2L_EABORT : V2L_ETIMEOUT;
    }
}

/* --- engine mode --------------------------------------------------------- */

static int engine_send(uint8_t b, uint32_t dl)
{
    uint8_t s;
    while (!((s = P_LINK_STATUS) & 0x40)) {               /* TX buffer empty */
        if (s & 0x80) return V2L_EABORT;
        if (expired(dl)) return V2L_ETIMEOUT;
    }
    P_LINK_BYTE = b;
    return 0;
}

static int engine_recv(uint32_t dl)
{
    uint8_t s;
    while (!((s = P_LINK_STATUS) & 0x20)) {               /* RX buffer full */
        if (s & 0x80) return V2L_EABORT;
        if (expired(dl)) return V2L_ETIMEOUT;
    }
    return P_LINK_BYTE;
}

static int send_byte(uint8_t b, uint32_t dl) { return mode == LINK_WIRE ? wire_send(b, dl) : engine_send(b, dl); }
static int recv_byte(uint32_t dl) { return mode == LINK_WIRE ? wire_recv(dl) : engine_recv(dl); }

/* --- packets ---------------------------------------------------------------- */

#define BYTE_TIMEOUT  (TICK_HZ / 2)      /* 0.5 s between bytes */
#define REPLY_TIMEOUT (TICK_HZ * 2)      /* 2 s for the device to start answering */

static int put(uint8_t b, uint16_t *crc)
{
    if (crc) *crc = crc16(*crc, b);
    return send_byte(b, ticks + BYTE_TIMEOUT);
}

static int get(uint16_t *crc, uint32_t timeout)
{
    int b = recv_byte(ticks + timeout);
    if (b >= 0 && crc) *crc = crc16(*crc, (uint8_t)b);
    return b;
}

int v2l_call(uint8_t cmd, const uint8_t *req, uint16_t req_len,
             uint8_t *resp, uint16_t resp_max, uint16_t *resp_len)
{
    int e;
    uint16_t crc = 0xFFFF;
    *resp_len = 0;
    if (req_len > V2L_MAX) return V2L_ELONG;
    if ((e = put(0x56, 0)) || (e = put(cmd, &crc)) ||
        (e = put((uint8_t)(req_len >> 8), &crc)) || (e = put((uint8_t)req_len, &crc)))
        return e;
    for (uint16_t i = 0; i < req_len; i++)
        if ((e = put(req[i], &crc))) return e;
    uint16_t c = crc;
    if ((e = put((uint8_t)(c >> 8), 0))) return e;
    /* Last byte with interrupts masked: after it the device takes the next
     * step (the response), so we must see its final release without delay. */
    irq_disable();
    e = put((uint8_t)c, 0);
    irq_enable();
    if (e) return e;

    int b, status, hi, lo;
    crc = 0xFFFF;
    if ((b = get(0, REPLY_TIMEOUT)) < 0) return b;
    if (b != 0x76) return V2L_EMAGIC;
    if ((status = get(&crc, BYTE_TIMEOUT)) < 0) return status;
    if ((hi = get(&crc, BYTE_TIMEOUT)) < 0) return hi;
    if ((lo = get(&crc, BYTE_TIMEOUT)) < 0) return lo;
    uint16_t n = (uint16_t)(hi << 8 | lo);
    for (uint16_t i = 0; i < n; i++) {
        if ((b = get(&crc, BYTE_TIMEOUT)) < 0) return b;
        if (i < resp_max) resp[i] = (uint8_t)b;
    }
    if ((hi = get(0, BYTE_TIMEOUT)) < 0) return hi;
    if ((lo = get(0, BYTE_TIMEOUT)) < 0) return lo;
    if ((uint16_t)(hi << 8 | lo) != crc) return V2L_ECRC;
    if (n > resp_max) return V2L_ELONG;
    *resp_len = n;
    return status;
}

const char *v2l_error(int e)
{
    switch (e) {
        case V2L_ETIMEOUT: return "timeout (is the device connected?)";
        case V2L_EMAGIC:   return "bad reply";
        case V2L_ECRC:     return "CRC error";
        case V2L_ELONG:    return "too long";
        case V2L_EABORT:   return "aborted by the other side";
        default:           return "error";
    }
}
