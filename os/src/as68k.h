/* On-device 2-pass 68000 assembler emitting relocatable V2X binaries.
 * All working tables live in the exec arena (0 B resident kernel .bss). */
#pragma once
#include <stddef.h>
#include <stdint.h>

/* Assemble source buffer into a V2X binary. Returns 0 on success, -1 on error. */
int as68k_assemble_buf(const char *src, uint32_t src_len,
                       uint8_t *out_v2x, uint32_t out_max, uint32_t *out_len,
                       char *err, size_t err_max);

/* Shell applet: as SRC [-o OUT.V2X] */
int cmd_as(int argc, char **argv);
