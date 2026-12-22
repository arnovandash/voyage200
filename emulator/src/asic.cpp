#include "asic.h"

#include <algorithm>

namespace v200 {

void Asic::reset()
{
    io1.fill(0);
    io2.fill(0);
    // Reset values from J89hw where given
    io1[0x03] = 0xFF;   // no wait states
    io1[0x15] = 0x1B;
    io1[0x17] = 0xCC;
    io1[0x18] = 0x03; io1[0x19] = 0x80;
    io2[0x12] = 0x00; io2[0x13] = 0x18;
    io2[0x1D] = 0x06;
    io2[0x1F] = 0x07;
    timerInit = timerValue = 0xCC;
    pending = 0;
    sleeping = false;
    keyIrqArmed = true;
    elapsed = 0;
    link.reset();
}

void Asic::refreshLinkIrq()
{
    bool on = link.irq();
    bool was = pending & (1 << 4);
    if (on && !was) raise(4);
    if (!on) pending &= uint8_t(~(1 << 4));
}

int Asic::highestPending() const
{
    for (int l = 7; l >= 1; l--)
        if (pending & (1 << l)) return l;
    return 0;
}

void Asic::raise(int level)
{
    pending |= uint8_t(1 << level);
    raised[level]++;
}

void Asic::taken(int level)
{
    // Every level clears when the CPU takes it (as TiEmu does). J89hw says
    // levels 2 and 6 are acknowledged by writing $60001B / $60001A, but AMS's
    // ON wake handler never writes $60001A, so those writes are also honoured
    // but not required. Real deassert rule: open question.
    // Level 4 (link) is level-sensitive: it stays until its cause is handled.
    if (level != 4) pending &= uint8_t(~(1 << level));
}

int Asic::timerShift() const
{
    static const int shifts[4] = { 5, 9, 12, 18 };
    return shifts[(io1[0x15] >> 4) & 3];
}

// ---------------------------------------------------------------------------
// Time
// ---------------------------------------------------------------------------

void Asic::osc2Tick(int64_t from, int64_t to)
{
    // AI1: every 2^11 ticks
    int64_t ai1 = (to >> 11) - (from >> 11);
    if (ai1 > 0 && !timerIntsMasked() && !autoIntsInhibited()) raise(1);

    // Programmable timer: increments every 2^shift ticks
    if (io1[0x15] & 0x08) {
        int s = timerShift();
        int64_t incs = (to >> s) - (from >> s);
        for (int64_t i = 0; i < incs; i++) {
            if (timerValue == 0x00) {
                timerValue = timerInit;
            } else {
                timerValue++;
                if (timerValue == 0x00 && !timerIntsMasked() && !autoIntsInhibited()) raise(5);
            }
        }
    }
}

void Asic::rtcTick(int64_t from, int64_t to)
{
    // AI3: 1 Hz, every 2^19 ticks
    if ((to >> 19) != (from >> 19) && (io1[0x15] & 0x04) && !timerIntsMasked() && !autoIntsInhibited())
        raise(3);
    // RTC: every 2^13 s = 2^32 ticks
    if (rtcRunning()) rtcValue = uint16_t(rtcValue + ((to >> 32) - (from >> 32)));
}

void Asic::advance(int64_t cycles)
{
    elapsed += cycles;
    link.advance(elapsed);
    refreshLinkIrq();

    if (osc2Enabled()) {
        osc2Cycles += cycles;
        int64_t t = ticksAt(osc2Cycles);
        if (t != osc2Ticks) { osc2Tick(osc2Ticks, t); osc2Ticks = t; }
    }

    rtcCycles += cycles;
    int64_t r = ticksAt(rtcCycles);
    if (r != rtcTicks) { rtcTick(rtcTicks, r); rtcTicks = r; }

    lcdCycles += cycles;
    const int64_t frame = OSC1_HZ / LCD_FRAME_HZ;
    while (lcdCycles >= frame) {
        io2[0x1D] ^= 0x80;   // toggles at every frame start
        lcdFrames++;
        lcdCycles -= frame;
    }

    if (sleeping && (pending & wakeLevels)) sleeping = false;
}

int64_t Asic::cyclesToNextEvent() const
{
    int64_t best = OSC1_HZ / LCD_FRAME_HZ - lcdCycles;

    if (osc2Enabled()) {
        int64_t nextAi1 = ((osc2Ticks >> 11) + 1) << 11;
        best = std::min(best, cyclesFor(nextAi1) - osc2Cycles);
        if (io1[0x15] & 0x08) {
            int s = timerShift();
            int64_t nextInc = ((osc2Ticks >> s) + 1) << s;
            best = std::min(best, cyclesFor(nextInc) - osc2Cycles);
        }
    }
    int64_t nextAi3 = ((rtcTicks >> 19) + 1) << 19;
    best = std::min(best, cyclesFor(nextAi3) - rtcCycles);

    int64_t l = link.nextEvent(elapsed);
    if (l >= 0) best = std::min(best, l);
    return std::max<int64_t>(best, 1);
}

// ---------------------------------------------------------------------------
// Keyboard
// ---------------------------------------------------------------------------

// $60001B: bit c = 1 means every key in column c of the selected rows is up.
// A row is selected when its bit in the row mask ($600018:1-0, $600019) is 0.
uint8_t Asic::keyboardColumns() const
{
    uint16_t mask = rowMask();
    uint8_t down = 0;
    for (int r = 0; r < 10; r++)
        if (!(mask & (1 << r))) down |= keyRows[r];
    return uint8_t(~down);
}

// AI2 fires when the first key is pressed while its row is unmasked; it
// re-arms only when every key is up again (J89hw: holding a key or pressing
// a second one gives no new interrupt). Mask writes during scanning do not
// trigger it.
void Asic::setKey(int row, int col, bool down)
{
    if (row < 0 || row >= 10 || col < 0 || col >= 8) return;
    if (down) {
        keyRows[row] |= uint8_t(1 << col);
        if (keyIrqArmed && !(rowMask() & (1 << row))) {
            keyIrqArmed = false;
            if (!autoIntsInhibited()) raise(2);
        }
    } else {
        keyRows[row] &= uint8_t(~(1 << col));
        bool anyDown = false;
        for (auto r : keyRows) anyDown |= r != 0;
        if (!anyDown) keyIrqArmed = true;
    }
}

void Asic::setOnKey(bool down)
{
    if (down && !onDown) raise(6);
    onDown = down;
    if (sleeping && (pending & wakeLevels)) sleeping = false;
}

// ---------------------------------------------------------------------------
// Ports
// ---------------------------------------------------------------------------

uint8_t Asic::read(int block, uint32_t reg)
{
    if (block == 1) {
        if (reg >= 0x0C && reg <= 0x0F) {
            uint8_t v = link.read(reg, elapsed);
            refreshLinkIrq();
            return v;
        }
        switch (reg) {
            case 0x00: return uint8_t(io1[0x00] | 0x04);      // battery above trigger level
            case 0x17: return timerValue;
            case 0x1A: return uint8_t(onDown ? 0x00 : 0x02);  // bit 1 = 0 while ON is down
            case 0x1B: return keyboardColumns();
            default:   return io1[reg];
        }
    }
    switch (reg) {
        case 0x14: return uint8_t(rtcValue >> 8);
        case 0x15: return uint8_t(rtcValue);
        default:   return io2[reg];
    }
}

void Asic::write(int block, uint32_t reg, uint8_t val)
{
    if (block == 1) {
        io1[reg] = val;
        if (reg >= 0x0C && reg <= 0x0F) {
            link.write(reg, val, elapsed);
            refreshLinkIrq();
            return;
        }
        switch (reg) {
            case 0x05:   // OSC1 off until a wake interrupt
                wakeLevels = uint8_t(((val & 0x1F) << 1) | 0x40);
                sleeping = !(pending & wakeLevels);
                if (sleeping) sleeps++;
                break;
            case 0x17: timerInit = timerValue = val; break;
            case 0x1A: pending &= uint8_t(~(1 << 6)); break;   // ack ON
            case 0x1B: pending &= uint8_t(~(1 << 2)); break;   // ack keyboard
        }
        return;
    }
    io2[reg] = val;
}

} // namespace v200
