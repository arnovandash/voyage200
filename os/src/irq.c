/* Interrupt and exception handlers. */
#include "irq.h"
#include "console.h"
#include "kbd.h"
#include "gray.h"
#include "hw.h"

volatile uint32_t ticks;
volatile uint8_t on_pressed;

#define HANDLER __attribute__((interrupt_handler, used))

HANDLER void irq1_handler(void)        /* 256 Hz */
{
    ticks++;
    gray_tick();
    if (!(ticks & 1)) kbd_scan();
}

HANDLER void irq2_handler(void) { P_KEYCOLS = 0; }        /* keyboard: ack (we poll) */
HANDLER void irq3_handler(void) { }
HANDLER void irq4_handler(void) { }                        /* link: not used yet */
HANDLER void irq5_handler(void) { }
HANDLER void irq6_handler(void) { on_pressed = 1; P_ONKEY = 0; }
HANDLER void irq7_handler(void) { }

static const char *exc_name(int v)
{
    switch (v) {
        case 2: return "bus error";            case 3: return "address error";
        case 4: return "illegal instruction";  case 5: return "divide by zero";
        case 6: return "CHK";                  case 7: return "TRAPV";
        case 8: return "privilege violation";  case 9: return "trace";
        case 10: return "line 1010";           case 11: return "line 1111";
        case 24: return "spurious interrupt";
        default: return v >= 32 && v <= 47 ? "TRAP" : "unexpected exception";
    }
}

/* Called from crt0 with a pointer to: vector number (word), then the frame. */
void __attribute__((used, noreturn)) fatal_exception(uint16_t *sp)
{
    int v = sp[0];
    uint16_t *f = sp + 1;
    uint16_t sr;
    uint32_t pc, access = 0;
    if (v == 2 || v == 3) {           /* 68000 group 0 frame: fc, address, ir, sr, pc */
        access = (uint32_t)f[1] << 16 | f[2];
        sr = f[4];
        pc = (uint32_t)f[5] << 16 | f[6];
    } else {
        sr = f[0];
        pc = (uint32_t)f[1] << 16 | f[2];
    }
    con_init();
    P_LCD_POWER |= 0x02;
    con_puts("*** CRASH: "); con_puts(exc_name(v));
    con_puts("\nvector "); con_dec((uint32_t)v);
    con_puts("  PC $"); con_hex(pc, 6);
    con_puts("  SR $"); con_hex(sr, 4);
    if (v == 2 || v == 3) { con_puts("\naccess $"); con_hex(access, 6); }
    con_puts("\n\nPress reset (remove a battery).");
    for (;;) __asm__ volatile("stop #0x2700");
}
