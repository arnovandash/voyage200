// HW2 ASIC: I/O ports, timers, auto-interrupts, RTC, keyboard matrix, ON key,
// low-power sleep. Sources: J89hw.txt (ports, interrupt levels), TiEmu
// src/core/ti_hw/hw.c and ports.c (behaviour where J89hw is silent).
//
// Clocks:
//   OSC1  CPU clock, ~12 MHz. Our time base: the CPU cycle counter.
//   OSC2  timer base, ~2^19 Hz (J89hw: "???-(~520 kHz)-???"). Stops when
//         $600015:1 is clear.
//   AI3 / RTC base: keeps running when OSC2 is off (TiEmu), which is how the
//         clock keeps time while the calculator is off. Same nominal rate.
//
// Interrupt levels (autovectored):
//   1  OSC2/2^11 (256 Hz)
//   2  keyboard, first unmasked press  (also acked by writing $60001B)
//   3  OSC2/2^19 (1 Hz), $600015:2
//   4  link port (level-sensitive, see link.h)
//   5  programmable timer $600017
//   6  ON key press                     (also acked by writing $60001A)
//   7  vector table write protection
// Every level clears when the CPU takes it, as TiEmu does. AMS's ON wake
// handler never writes $60001A, so J89hw's "write to acknowledge" cannot be
// the only way level 6 clears. The real deassert rule is an open question.
#pragma once

#include "link.h"

#include <array>
#include <cstdint>

namespace v200 {

class Asic {
public:
    static constexpr int64_t OSC1_HZ = 12'000'000;   // nominal, unit-specific (RC)
    static constexpr int64_t OSC2_HZ = 524'288;      // nominal 2^19, unit-specific
    static constexpr int64_t LCD_FRAME_HZ = 90;      // TiEmu's estimate, unverified

    Asic() { reset(); }
    void reset();

    // Ports: block 1 = $600000-$60001F, block 2 = $700000-$70001F
    uint8_t read(int block, uint32_t reg);
    void write(int block, uint32_t reg, uint8_t val);

    // Time
    void advance(int64_t cycles);         // called from CPU sync
    int64_t cyclesToNextEvent() const;    // for fast-forward while asleep/stopped

    // Interrupts
    uint8_t pending = 0;                  // bit n = level n pending
    int highestPending() const;
    void taken(int level);                // CPU started servicing this level
    void raise(int level);

    // Low-power sleep ($600005): OSC1 off until a wake interrupt is pending
    bool sleeping = false;
    uint8_t wakeLevels = 0;

    // Input
    void setKey(int row, int col, bool down);   // matrix: 10 rows x 8 cols
    void setOnKey(bool down);

    // Statistics
    std::array<uint64_t, 8> raised {};
    uint64_t sleeps = 0;
    uint64_t lcdFrames = 0;   // frame starts so far

    std::array<uint8_t, 32> io1 {}, io2 {};

    Link link;
    int64_t elapsed = 0;          // cycles since reset (link time base)
    void refreshLinkIrq();

private:
    // OSC2 domain (stops when $600015:1 clear)
    int64_t osc2Cycles = 0;       // CPU cycles elapsed while OSC2 ran
    int64_t osc2Ticks = 0;
    // Always-on domain (AI3, RTC)
    int64_t rtcCycles = 0;
    int64_t rtcTicks = 0;
    // LCD frame toggle ($70001D:7)
    int64_t lcdCycles = 0;

    uint8_t timerValue = 0;       // $600017 current
    uint8_t timerInit = 0;        // $600017 reload
    uint16_t rtcValue = 0;        // $700014

    std::array<uint8_t, 10> keyRows {};   // bit c set = key (row, col) down
    bool onDown = false;
    bool keyIrqArmed = true;      // AI2 fires on the first press only

    static int64_t ticksAt(int64_t cycles) { return cycles * OSC2_HZ / OSC1_HZ; }
    static int64_t cyclesFor(int64_t ticks) { return (ticks * OSC1_HZ + OSC2_HZ - 1) / OSC2_HZ; }
    bool osc2Enabled() const { return io1[0x15] & 0x02; }
    bool timerIntsMasked() const { return io1[0x15] & 0x80; }
    bool autoIntsInhibited() const { return (io2[0x1F] & 0x06) == 0x04; }
    bool rtcRunning() const { return (io2[0x1F] & 0x06) == 0x06; }
    int timerShift() const;
    uint16_t rowMask() const { return uint16_t((io1[0x18] << 8 | io1[0x19]) & 0x3FF); }
    uint8_t keyboardColumns() const;
    void osc2Tick(int64_t from, int64_t to);
    void rtcTick(int64_t from, int64_t to);
};

} // namespace v200
