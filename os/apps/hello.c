/* hello: the first v200os program. Shows its argument, uses data with
 * pointers in it (fixed up by the loader) and bss (cleared by the loader),
 * writes a file back to the C3 and returns 42 so the shell prints "exit 42". */
#include "api.h"

static const char *const words[] = { "zero", "one", "two", "three" };
static int counter;                     /* bss: must start at 0 */
static char note[] = "hello was here\n";

V2X_ENTRY int v2x_main(const struct v2os_api *os, const char *arg)
{
    os->puts("hello from a program!\n");
    os->puts("arg: ");
    os->puts(*arg ? arg : "(none)");
    os->putc('\n');
    for (int i = 0; i < 4; i++) {
        counter += i;
        os->puts(words[i]);
        os->putc(i < 3 ? ' ' : '\n');
    }
    os->puts("counter ");
    os->dec((uint32_t)counter);
    os->puts(", api v");
    os->dec(os->version);
    os->putc('\n');
    int r = os->file_write("hello.out", 0, note, sizeof note - 1);
    if (r) { os->puts("write failed\n"); return 1; }
    return 42;
}
