/* TI Voyage 200 (HW2) hardware definitions. Port meanings: J89hw.txt (TiEmu docs). */
#pragma once

#include <stdint.h>
#include <stdbool.h>

#define IO8(a)  (*(volatile uint8_t  *)(uintptr_t)(a))
#define IO16(a) (*(volatile uint16_t *)(uintptr_t)(a))
#define IO32(a) (*(volatile uint32_t *)(uintptr_t)(a))

/* $600000 block */
#define P_WAITSTATES   IO8(0x600003)   /* :6-4 non-RAM, :2-0 RAM, 7-n wait states */
#define P_SLEEP        IO8(0x600005)   /* write: stop OSC1 until an enabled level */
#define P_LINK_CTRL    IO8(0x60000C)
#define P_LINK_STATUS  IO8(0x60000D)
#define P_LINK_WIRES   IO8(0x60000E)   /* :3-2 live (1 = low), :1-0 our pulls */
#define P_LINK_BYTE    IO8(0x60000F)
#define P_LCD_SIZE     IO16(0x600012)
#define P_TIMERCTRL    IO8(0x600015)
#define P_TIMER        IO8(0x600017)
#define P_KEYMASK      IO16(0x600018)  /* 10 bits, row selected when its bit is 0 */
#define P_ONKEY        IO8(0x60001A)   /* :1 = 0 while ON is down; write acks AI6 */
#define P_KEYCOLS      IO8(0x60001B)   /* columns of selected rows, 0 = down; write acks AI2 */
#define P_LCD_RS       IO8(0x60001C)

/* $700000 block */
#define P_RTC_HI       IO8(0x700014)   /* RTC high byte (increments every 2^13 s) */
#define P_RTC_LO       IO8(0x700015)   /* RTC low byte */
#define P_LCD_WINDOW   IO8(0x700017)   /* LCD snoops writes to $4C00 + $1000 * (n & 3) */
#define P_LCD_POWER    IO8(0x70001D)   /* :1 screen enable */
#define P_POWER2       IO8(0x70001F)

#define LCD_MEM        ((volatile uint8_t *)0x4C00)
#define LCD_W          240
#define LCD_H          128
#define LCD_STRIDE     30

#define TICK_HZ        256              /* AI1 = OSC2 (2^19 Hz) / 2^11 */

static inline void irq_enable(void)  { __asm__ volatile("move.w #0x2000,%%sr" ::: "memory"); }
static inline void irq_disable(void) { __asm__ volatile("move.w #0x2700,%%sr" ::: "memory"); }
static inline void cpu_idle(void)    { __asm__ volatile("stop #0x2000" ::: "memory"); }
