#include "lcd.h"

#include <algorithm>
#include <cstdio>
#include <vector>
#include <zlib.h>

namespace v200 {

static void put32(std::vector<uint8_t> &v, uint32_t x)
{
    for (int s = 24; s >= 0; s -= 8) v.push_back(uint8_t(x >> s));
}

static void chunk(std::vector<uint8_t> &png, const char *tag, const std::vector<uint8_t> &data)
{
    put32(png, uint32_t(data.size()));
    std::vector<uint8_t> body(tag, tag + 4);
    body.insert(body.end(), data.begin(), data.end());
    png.insert(png.end(), body.begin(), body.end());
    put32(png, uint32_t(crc32(0, body.data(), uInt(body.size()))));
}

void Lcd::frame(int strideBytes, bool blank)
{
    auto &h = history[size_t(historyPos)];
    for (int y = 0; y < HEIGHT; y++)
        for (int xb = 0; xb < WIDTH / 8; xb++) {
            uint32_t i = uint32_t(y * strideBytes + xb);
            h[size_t(y * 30 + xb)] = blank || i >= mem.size() ? 0 : mem[i];
        }
    historyPos = (historyPos + 1) % FRAMES;
    frames++;
}

int Lcd::shade(int x, int y) const
{
    int n = 0;
    for (const auto &h : history) n += (h[size_t(y * 30 + x / 8)] >> (7 - x % 8)) & 1;
    return n;
}

bool Lcd::savePng(const std::string &path, int strideBytes, bool blank, int scale, bool gray) const
{
    const uint8_t on[3] = { 0x22, 0x2A, 0x22 }, off[3] = { 0xB8, 0xC4, 0xA8 };
    const int w = WIDTH * scale, h = HEIGHT * scale;

    std::vector<uint8_t> raw;
    raw.reserve(size_t(h) * (1 + size_t(w) * 3));
    for (int y = 0; y < HEIGHT; y++) {
        std::vector<uint8_t> row;
        for (int x = 0; x < WIDTH; x++) {
            uint8_t c[3];
            if (gray) {
                int n = shade(x, y);
                for (int k = 0; k < 3; k++) c[k] = uint8_t(off[k] + (on[k] - off[k]) * n / FRAMES);
            } else {
                const uint8_t *src = (!blank && pixel(x, y, strideBytes)) ? on : off;
                std::copy(src, src + 3, c);
            }
            for (int s = 0; s < scale; s++) row.insert(row.end(), c, c + 3);
        }
        for (int s = 0; s < scale; s++) {
            raw.push_back(0);
            raw.insert(raw.end(), row.begin(), row.end());
        }
    }

    uLongf zlen = compressBound(uLong(raw.size()));
    std::vector<uint8_t> z(zlen);
    if (compress2(z.data(), &zlen, raw.data(), uLong(raw.size()), 9) != Z_OK) return false;
    z.resize(zlen);

    std::vector<uint8_t> png = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n' };
    std::vector<uint8_t> ihdr;
    put32(ihdr, uint32_t(w)); put32(ihdr, uint32_t(h));
    ihdr.insert(ihdr.end(), { 8, 2, 0, 0, 0 });
    chunk(png, "IHDR", ihdr);
    chunk(png, "IDAT", z);
    chunk(png, "IEND", {});

    FILE *f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    bool ok = std::fwrite(png.data(), 1, png.size(), f) == png.size();
    std::fclose(f);
    return ok;
}

} // namespace v200
