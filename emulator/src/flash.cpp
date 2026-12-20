#include "flash.h"

#include <algorithm>

namespace v200 {

uint16_t Flash::peek16(uint32_t offset) const
{
    offset &= SIZE - 2;
    return uint16_t(data[offset] << 8 | data[offset + 1]);
}

void Flash::finishPending(int64_t now)
{
    if (!busy(now)) status |= 0x80;
}

uint16_t Flash::read16(uint32_t offset, int64_t now)
{
    offset &= SIZE - 2;
    finishPending(now);

    switch (mode) {
        case Mode::ReadArray:
            return peek16(offset);
        case Mode::ReadId:
            switch (offset & 0xFFFF) {
                case 0: return MANUFACTURER_ID;
                case 2: return DEVICE_ID;
                default: return 0xFFFF;
            }
        default:
            // Read status, and every mode after a program or erase command.
            return status;
    }
}

void Flash::write16(uint32_t offset, uint16_t value, int64_t now)
{
    offset &= SIZE - 2;
    finishPending(now);
    const uint8_t cmd = uint8_t(value);
    commands++;

    if (mode == Mode::ProgramSetup) {
        // Second cycle of a word program: the data. Programming can only clear bits.
        if (!busy(now)) {
            uint16_t old = peek16(offset);
            uint16_t result = old & value;
            data[offset] = uint8_t(result >> 8);
            data[offset + 1] = uint8_t(result);
            if (result != old) dirty = true;
            programs++;
            status &= ~0x80;
            busyUntil = now + PROGRAM_CYCLES;
        }
        mode = Mode::ReadStatus;
        return;
    }

    if (mode == Mode::EraseSetup) {
        if (cmd == 0xD0 && !busy(now)) {
            eraseBlock = offset & ~(BLOCK_SIZE - 1);
            // The data is erased up front; software can only see it after the
            // ready bit is set, because reads return status until then.
            std::fill(data.begin() + eraseBlock, data.begin() + eraseBlock + BLOCK_SIZE, 0xFF);
            dirty = true;
            erases++;
            status &= ~0x80;
            busyUntil = now + ERASE_CYCLES;
        } else {
            status |= 0x30;   // bad command sequence: erase and program error bits
        }
        mode = Mode::ReadStatus;
        return;
    }

    switch (cmd) {
        case 0xFF: if (!busy(now)) mode = Mode::ReadArray; break;
        case 0x90: if (!busy(now)) mode = Mode::ReadId; break;
        case 0x70: mode = Mode::ReadStatus; break;
        case 0x50: if (!busy(now)) status &= 0x80; break;
        case 0x10:
        case 0x40: if (!busy(now)) mode = Mode::ProgramSetup; break;
        case 0x20: if (!busy(now)) mode = Mode::EraseSetup; break;
        case 0xB0:   // erase suspend
            if (busy(now) && !eraseSuspended) {
                eraseRemaining = busyUntil - now;
                busyUntil = now;
                eraseSuspended = true;
                status |= 0xC0;
            }
            mode = Mode::ReadStatus;
            break;
        case 0xD0:   // erase resume
            if (eraseSuspended) {
                eraseSuspended = false;
                status &= ~0xC0;
                busyUntil = now + eraseRemaining;
            }
            mode = Mode::ReadStatus;
            break;
        default:
            // Lock/unlock and other commands are not modelled yet.
            break;
    }
}

} // namespace v200
