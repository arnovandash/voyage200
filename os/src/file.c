#include "file.h"
#include "lib.h"
#include "link.h"

static uint8_t req[V2L_MAX];

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v;
}

int file_read(const char *name, uint32_t off, void *buf, uint32_t len, uint32_t *got)
{
    size_t nl = strlen(name);
    uint8_t *dst = buf;
    *got = 0;
    if (!nl || nl > FILE_NAME_MAX) return V2L_ELONG;
    while (*got < len) {
        uint32_t want = len - *got;
        if (want > V2L_MAX) want = V2L_MAX;
        put32(req, off + *got);
        req[4] = (uint8_t)(want >> 8);
        req[5] = (uint8_t)want;
        memcpy(req + 6, name, nl);
        uint16_t n;
        /* the response goes straight to the caller's buffer */
        int r = v2l_call(V2L_READ, req, (uint16_t)(6 + nl), dst + *got, (uint16_t)want, &n);
        if (r) return r;
        *got += n;
        if (n < want) break;                    /* end of the file */
    }
    return 0;
}

int file_write(const char *name, uint32_t off, const void *buf, uint32_t len)
{
    size_t nl = strlen(name);
    const uint8_t *src = buf;
    if (!nl || nl > FILE_NAME_MAX) return V2L_ELONG;
    uint32_t chunk = V2L_MAX - 5 - nl;
    uint32_t done = 0;
    do {                                        /* at least one request, so len 0 creates the file */
        uint32_t n = len - done;
        if (n > chunk) n = chunk;
        put32(req, off + done);
        req[4] = (uint8_t)nl;
        memcpy(req + 5, name, nl);
        memcpy(req + 5 + nl, src + done, n);
        uint8_t resp[64];
        uint16_t got;
        int r = v2l_call(V2L_WRITE, req, (uint16_t)(5 + nl + n), resp, sizeof resp, &got);
        if (r) return r;
        done += n;
    } while (done < len);
    return 0;
}

int file_delete(const char *name)
{
    size_t nl = strlen(name);
    if (!nl || nl > FILE_NAME_MAX) return V2L_ELONG;
    uint8_t resp[64];
    uint16_t got;
    return v2l_call(V2L_DELETE, (const uint8_t *)name, (uint16_t)nl, resp, sizeof resp, &got);
}
