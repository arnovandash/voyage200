/* Minimal test program that idles forever, used to test ON-key unwind. */
#include "api.h"

V2X_ENTRY int v2x_main(const struct v2os_api *os, const char *arg)
{
    (void)arg;
    os->puts("hanging... press ON to abort\n");
    for (;;) os->idle();
}
