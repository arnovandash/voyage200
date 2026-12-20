#include "lcd.h"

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

bool Lcd::savePng(const std::string &path, int strideBytes, bool blank, int scale) const
{
    const uint8_t on[3] = { 0x22, 0x2A, 0x22 }, off[3] = { 0xB8, 0xC4, 0xA8 };
    const int w = WIDTH * scale, h = HEIGHT * scale;

    std::vector<uint8_t> raw;
    raw.reserve(size_t(h) * (1 + size_t(w) * 3));
    for (int y = 0; y < HEIGHT; y++) {
        std::vector<uint8_t> row;
        for (int x = 0; x < WIDTH; x++) {
            const uint8_t *c = (!blank && pixel(x, y, strideBytes)) ? on : off;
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
