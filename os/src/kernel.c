/* v200os: bare-metal Linux-like OS for the TI Voyage 200. */
#include "applets.h"
#include "console.h"
#include "hw.h"
#include "link.h"
#include "shell.h"
#include "vfs.h"

void kmain(void)
{
    con_init();
    vfs_init();
    link_set_mode(LINK_WIRE);
    P_LCD_POWER |= 0x02;             /* screen on */
    irq_enable();
    con_puts(OS_NAME " for the TI Voyage 200\n");
    con_puts("type help\n");
    shell_loop();
}
