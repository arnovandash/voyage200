// Sharp LH28F320BF flash (4 MB, x16) command user interface.
//
// The chip is a 16-bit device on a 16-bit bus. It has no byte enables, so a
// 68000 byte write (which drives the byte on both halves of the data bus)
// reaches it as the byte replicated into a word. Commands use the low byte.
//
// Commands (Intel/Sharp SCS-compatible):
//   $FF read array          $90 read identifier     $70 read status
//   $50 clear status        $10/$40 word program    $20 + $D0 block erase
//   $B0 erase suspend       $D0 erase resume
//
// Status register: bit 7 ready (WSMS), 6 erase suspended, 5 erase error,
// 4 program error, 3 Vpp low, 1 block locked.
//
// Busy times are typical values, not measured on a real unit (see
// PROGRAM_CYCLES / ERASE_CYCLES). The emulated CPU can watch bit 7 go from 0
// to 1 after the right number of cycles.
//
// Reference behaviour: TiEmu src/core/ti_hw/flash.c (which treats every write
// as instantly done and has no read-status mode).
#pragma once

#include <cstdint>
#include <vector>

namespace v200 {

class Flash {
public:
    static constexpr uint32_t SIZE = 4 * 1024 * 1024;
    static constexpr uint32_t BLOCK_SIZE = 64 * 1024;    // uniform blocks, as TiEmu (TODO: check BF parameter blocks)
    static constexpr int64_t PROGRAM_CYCLES = 144;       // ~12 us at 12 MHz, unverified
    static constexpr int64_t ERASE_CYCLES = 6'000'000;   // ~0.5 s at 12 MHz, unverified
    static constexpr uint16_t MANUFACTURER_ID = 0x00B0;  // Sharp (TiEmu)
    static constexpr uint16_t DEVICE_ID = 0x00B5;        // (TiEmu)

    std::vector<uint8_t> data = std::vector<uint8_t>(SIZE, 0xFF);

    // offset is relative to the start of the chip, always even
    uint16_t read16(uint32_t offset, int64_t now);
    void write16(uint32_t offset, uint16_t value, int64_t now);
    uint16_t peek16(uint32_t offset) const;   // no side effects, array data

    // Statistics
    uint32_t programs = 0, erases = 0, commands = 0;
    bool dirty = false;

private:
    enum class Mode { ReadArray, ReadId, ReadStatus, ProgramSetup, EraseSetup };
    Mode mode = Mode::ReadArray;
    uint8_t status = 0x80;
    int64_t busyUntil = 0;          // clock at which the current operation ends
    bool eraseSuspended = false;
    int64_t eraseRemaining = 0;     // cycles left when an erase was suspended
    uint32_t eraseBlock = 0;        // block being erased (for resume)

    bool busy(int64_t now) const { return now < busyUntil; }
    void finishPending(int64_t now);
};

} // namespace v200
