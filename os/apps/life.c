/* life: Conway's Game of Life on a 120x64 grid of 2x2-pixel cells, filling
 * the screen. `run life.v2x N` runs N generations; without N it runs until a
 * key is pressed. Prints the generations, the final population and the speed.
 * The start pattern comes from a fixed pseudo-random sequence, so a run can
 * be checked against a model (os/tests/test_os.py does). */
#include "api.h"

#define W 120
#define H 64

static uint8_t grid[2][H + 2][W + 2];   /* bss, 15.6 KB; border cells stay dead */

static void draw(const struct v2os_api *os, uint8_t (*g)[W + 2])
{
    for (int y = 0; y < H; y++) {
        volatile uint8_t *row = os->lcd + 2 * y * 30;
        const uint8_t *c = &g[y + 1][1];
        for (int xb = 0; xb < 30; xb++, c += 4) {
            uint8_t v = (uint8_t)((c[0] ? 0xC0 : 0) | (c[1] ? 0x30 : 0) | (c[2] ? 0x0C : 0) | (c[3] ? 0x03 : 0));
            row[xb] = v;
            row[xb + 30] = v;
        }
    }
}

static uint32_t step(uint8_t (*src)[W + 2], uint8_t (*dst)[W + 2])
{
    uint32_t pop = 0;
    for (int y = 1; y <= H; y++) {
        const uint8_t *up = src[y - 1], *mid = src[y], *dn = src[y + 1];
        uint8_t *out = dst[y];
        for (int x = 1; x <= W; x++) {
            int n = up[x - 1] + up[x] + up[x + 1] + mid[x - 1] + mid[x + 1] + dn[x - 1] + dn[x] + dn[x + 1];
            uint8_t alive = (uint8_t)(n == 3 || (n == 2 && mid[x]));
            out[x] = alive;
            pop += alive;
        }
    }
    return pop;
}

V2X_ENTRY int v2x_main(const struct v2os_api *os, const char *arg)
{
    uint32_t limit = 0;
    for (const char *p = arg; *p >= '0' && *p <= '9'; p++) limit = limit * 10 + (uint32_t)(*p - '0');

    uint32_t s = 1, pop = 0;
    for (int y = 1; y <= H; y++)
        for (int x = 1; x <= W; x++) {
            s = s * 1103515245u + 12345u;
            grid[0][y][x] = ((s >> 16) & 3) == 0;
            pop += grid[0][y][x];
        }

    uint32_t gen = 0, t0 = *os->ticks;
    int cur = 0;
    draw(os, grid[cur]);
    while (limit ? gen < limit : os->getkey() < 0) {
        pop = step(grid[cur], grid[cur ^ 1]);
        cur ^= 1;
        gen++;
        draw(os, grid[cur]);
    }
    uint32_t ms = (*os->ticks - t0) * 1000 / 256;
    os->puts("life: ");
    os->dec(gen);
    os->puts(" gens, population ");
    os->dec(pop);
    os->puts(", ");
    os->dec(ms);
    os->puts(" ms\n");
    return 0;
}
