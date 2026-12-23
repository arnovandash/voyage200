/* V2L link to the ESP32-C3 (docs/link-protocol.md): TI's 4-step bit handshake
 * on tip/ring, driven by the CPU (wire mode) or the link hardware (engine mode),
 * with request/response packets on top. */
#pragma once
#include <stdint.h>

enum { LINK_WIRE, LINK_ENGINE };

enum {
    V2L_PING = 0x01, V2L_INFO = 0x02, V2L_LIST = 0x10, V2L_READ = 0x11,
    V2L_WRITE = 0x12, V2L_DELETE = 0x13,
};

#define V2L_MAX 1024

/* Errors (negative); responses carry their own status (>= 0). */
enum { V2L_ETIMEOUT = -1, V2L_EMAGIC = -2, V2L_ECRC = -3, V2L_ELONG = -4, V2L_EABORT = -5 };

void link_set_mode(int mode);
int link_mode(void);

/* Send a request, wait for the response. Returns the response status (>= 0)
 * or an error; *resp_len gets the payload length. */
int v2l_call(uint8_t cmd, const uint8_t *req, uint16_t req_len,
             uint8_t *resp, uint16_t resp_max, uint16_t *resp_len);
const char *v2l_error(int e);
