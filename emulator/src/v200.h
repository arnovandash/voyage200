// TI Voyage 200 (HW2) machine model.
//
// Memory map (J89hw.txt, TiEmu misc/memmap_v200_hw2.txt):
//   $000000-$1FFFFF  RAM, 256 KB repeated 8 times
//   $200000-$5FFFFF  flash, 4 MB ($200000-$20FFFF boot sector)
//   $600000-$60001F  I/O block 1
//   $700000-$70001F  I/O block 2 (HW2+)
// At reset the CPU fetches SSP/PC from addresses 0-7, which the ASIC serves
// from flash $200000-$200007 (the cold reset vector).
#pragma once

#include "Moira.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace v200 {

using moira::u8;
using moira::u16;
using moira::u32;

constexpr u32 RAM_SIZE   = 256 * 1024;
constexpr u32 FLASH_BASE = 0x200000;
constexpr u32 FLASH_SIZE = 4 * 1024 * 1024;
constexpr u32 IO1_BASE   = 0x600000;
constexpr u32 IO2_BASE   = 0x700000;
constexpr u32 IO_SIZE    = 0x20;

// Everything the bus can reach. Kept outside the CPU class because Moira's
// memory callbacks are const.
struct Bus {
    std::vector<u8> ram = std::vector<u8>(RAM_SIZE, 0);
    std::vector<u8> flash = std::vector<u8>(FLASH_SIZE, 0xFF);
    std::array<u8, IO_SIZE> io1 {};
    std::array<u8, IO_SIZE> io2 {};

    // Diagnostics
    bool traceIo = true;
    std::array<u32, IO_SIZE> io1Reads {}, io1Writes {}, io2Reads {}, io2Writes {};
    u32 unmappedAccesses = 0;
    u32 flashWrites = 0;
    const moira::Moira *cpu = nullptr;   // for PC in log lines

    u8 read8(u32 addr);
    void write8(u32 addr, u8 val);

private:
    u8 ioRead(int block, u32 reg);
    void ioWrite(int block, u32 reg, u8 val);
    void log(const char *what, u32 addr, u32 val);
};

class CPU : public moira::Moira {
public:
    explicit CPU(Bus &bus);

protected:
    u8 read8(u32 addr) const override { return bus.read8(addr); }
    u16 read16(u32 addr) const override {
        return u16(bus.read8(addr) << 8 | bus.read8(addr + 1));
    }
    u32 read32(u32 addr) const override {
        return u32(read16(addr)) << 16 | read16(addr + 2);
    }
    void write8(u32 addr, u8 val) const override { bus.write8(addr, val); }
    void write16(u32 addr, u16 val) const override {
        bus.write8(addr, u8(val >> 8));
        bus.write8(addr + 1, u8(val));
    }
    void write32(u32 addr, u32 val) const override {
        write16(addr, u16(val >> 16));
        write16(addr + 2, u16(val));
    }
    // Cold reset vector (addresses 0-7) comes from flash $200000, not RAM.
    // Moira also uses this hook for the first prefetch at the new PC, so only
    // the vector range is redirected.
    u16 read16OnReset(u32 addr) const override {
        return read16(addr < 8 ? FLASH_BASE + addr : addr);
    }

    void willExecute(moira::M68kException exc, u16 vector) override;
    void willInterrupt(u8 level) override;

private:
    Bus &bus;
};

class Machine {
public:
    Machine();
    bool loadFlashImage(const std::string &path);   // raw 4 MB .rom
    void reset();

    Bus bus;
    CPU cpu;
};

} // namespace v200
