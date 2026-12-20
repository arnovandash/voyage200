// TI flash files (.9xu/.v2u/.89u OS upgrades, "**TIFL**" format) and flash
// image building.
//
// File layout (per header, little-endian length):
//   +$00 "**TIFL**"   +$11 name (8)   +$30 device type ($88 = 92+/V200)
//   +$31 data type ($23 = OS)   +$4A data length (4, LE)   +$4E data
// An OS file can hold several headers (certificate, then OS); the last one is
// the OS data. The OS data is copied to flash offset $12000 ($212000).
//
// A bootable image without real boot code is built the way TiEmu does it
// (src/core/images.c): the 256 bytes at OS+$88 (the OS vector table, found
// after field 807F and four $CC bytes) are copied to offset 0, so the cold
// reset vector at $200000 points into the OS, and a hardware parameter block
// is written at $100 (V200: ID 8, revision 2).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace v200 {

struct TiFlashFile {
    std::string name;
    uint8_t device = 0, type = 0;
    std::vector<uint8_t> data;     // last header's data
};

bool readTiFlashFile(const std::string &path, TiFlashFile &out, std::string &error);

// Build a 4 MB flash image from OS data (erased elsewhere).
std::vector<uint8_t> buildFlashImage(const std::vector<uint8_t> &osData);

} // namespace v200
