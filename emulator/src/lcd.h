// HW2 LCD controller.
//
// The HW2 display controller does not fetch pixels from RAM. It has its own
// 4 KB memory, and every CPU write into the selected RAM window ($700017:1-0,
// $4C00 + n*$1000) also lands there (J89hw). Changing the window does not
// change the picture; only later writes do. $600010 has no function on HW2.
//
// The visible picture is 240x128, 1 bit per pixel, MSB leftmost. The logical
// width/height ($600012/$600013) default to 30 bytes x 128 rows. The screen
// shows nothing (white) when LCD DMA ($600015:0) or the screen ($70001D:1)
// is off.
#pragma once

#include <array>
#include <cstdint>
#include <string>

namespace v200 {

struct Lcd {
    static constexpr int WIDTH = 240, HEIGHT = 128;
    std::array<uint8_t, 4096> mem {};

    // Called for every CPU write to RAM (physical RAM offset).
    void snoop(uint32_t ramOffset, uint8_t val, uint8_t windowReg) {
        uint32_t base = 0x4C00 + 0x1000 * (windowReg & 3);
        if (ramOffset - base < 0x1000) mem[ramOffset - base] = val;
    }

    // Visible pixels as 0/1, row-major, honouring the logical row stride.
    bool pixel(int x, int y, int strideBytes) const {
        uint32_t i = uint32_t(y * strideBytes + x / 8);
        return i < mem.size() && ((mem[i] >> (7 - x % 8)) & 1);
    }

    // Grayscale: software flips planes into display memory between frames,
    // and the eye averages them. We keep the picture of the last FRAMES LCD
    // frames and average per pixel. 12 frames covers both common cycles
    // (3-frame 4-shade and 4-frame 2-plane) evenly.
    static constexpr int FRAMES = 12;
    std::array<std::array<uint8_t, 3840>, FRAMES> history {};
    int historyPos = 0;
    uint64_t frames = 0;
    void frame(int strideBytes, bool blank);         // called at each LCD frame start
    int shade(int x, int y) const;                   // 0 (white) .. FRAMES (black)

    // Write a PNG (scale >= 1). blank = screen off. gray = averaged history.
    bool savePng(const std::string &path, int strideBytes, bool blank, int scale = 3, bool gray = false) const;
};

} // namespace v200
