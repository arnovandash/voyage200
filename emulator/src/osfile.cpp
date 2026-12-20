#include "osfile.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <iterator>

namespace v200 {

bool readTiFlashFile(const std::string &path, TiFlashFile &out, std::string &error)
{
    std::ifstream f(path, std::ios::binary);
    if (!f) { error = "cannot open " + path; return false; }
    std::vector<uint8_t> d((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());

    size_t off = 0;
    bool any = false;
    while (off + 0x4E <= d.size()) {
        if (std::memcmp(&d[off], "**TIFL**", 8) != 0) break;
        uint32_t len = uint32_t(d[off + 0x4A]) | uint32_t(d[off + 0x4B]) << 8 |
                       uint32_t(d[off + 0x4C]) << 16 | uint32_t(d[off + 0x4D]) << 24;
        if (off + 0x4E + len > d.size()) { error = "truncated TI flash file"; return false; }
        out.name.assign(reinterpret_cast<const char *>(&d[off + 0x11]), 8);
        out.name = out.name.c_str();
        out.device = d[off + 0x30];
        out.type = d[off + 0x31];
        out.data.assign(d.begin() + long(off + 0x4E), d.begin() + long(off + 0x4E + len));
        any = true;
        off += 0x4E + len;
    }
    if (!any) { error = "not a TI flash file (no **TIFL** header)"; return false; }
    return true;
}

std::vector<uint8_t> buildFlashImage(const std::vector<uint8_t> &osData)
{
    constexpr size_t SIZE = 4 * 1024 * 1024, SPP = 0x12000, BO = 0x88;
    std::vector<uint8_t> img(SIZE, 0xFF);
    size_t n = std::min(osData.size(), SIZE - SPP);
    std::copy(osData.begin(), osData.begin() + long(n), img.begin() + SPP);

    // Vector table copy -> cold reset vector at $200000
    std::copy(img.begin() + SPP + BO, img.begin() + SPP + BO + 256, img.begin());

    // Hardware parameter block at $100 (as in the MAME/TiEmu images)
    const uint8_t hwpb[] = {
        0xFE, 0xED, 0xBA, 0xBE,             // marker
        0x00, 0x20, 0x01, 0x08,             // pointer to the block ($200108)
        0x00, 0x18,                         // length 24
        0x00, 0x00, 0x00, 0x08,             // hardwareID 8 = V200
        0x00, 0x00, 0x00, 0x02,             // hardwareRevision 2
        0x00, 0x00, 0x00, 0x01,             // bootMajor
        0x00, 0x00, 0x00, 0x02,             // bootRevision (TiEmu writes the HW revision here)
        0x00, 0x00, 0x00, 0x01,             // bootBuild
        0x00, 0x00, 0x00, 0x02,             // gateArray = HW2
    };
    std::copy(std::begin(hwpb), std::end(hwpb), img.begin() + 0x100);
    return img;
}

} // namespace v200
