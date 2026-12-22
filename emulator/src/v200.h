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
#include "flash.h"
#include "asic.h"
#include "lcd.h"

#include <array>
#include <string>
#include <vector>

namespace v200 {

using moira::u8;
using moira::u16;
using moira::u32;

constexpr u32 RAM_SIZE   = 256 * 1024;
constexpr u32 FLASH_BASE = 0x200000;
constexpr u32 FLASH_END  = 0x600000;
constexpr u32 IO1_BASE   = 0x600000;
constexpr u32 IO2_BASE   = 0x700000;
constexpr u32 IO_SIZE    = 0x20;

class CPU;

// Everything the bus can reach. Kept outside the CPU class because Moira's
// memory callbacks are const.
struct Bus {
    std::vector<u8> ram = std::vector<u8>(RAM_SIZE, 0);
    Flash flash;
    Asic asic;
    Lcd lcd;

    // "The Protection" (J89hw, stealth I/O). While enabled, flash writes to
    // $210000+ are filtered. Assumed enabled at reset; AMS disables it early.
    bool protection = true;

    // Diagnostics
    bool traceIo = true;
    std::array<u32, IO_SIZE> io1Reads {}, io1Writes {}, io2Reads {}, io2Writes {};
    u32 unmappedAccesses = 0;
    u32 filteredFlashWrites = 0;
    u32 protectionChanges = 0;
    u32 vectorWritesBlocked = 0;
    u32 lockedPortWrites = 0;
    uint64_t waitCycles = 0;           // clocks added by $600003 wait states
    CPU *cpu = nullptr;

    // HW2 execution protection (J89hw): an instruction fetch from a RAM 4K
    // page whose bit is set in $700000-$700007 (bit 15 of $700006 also covers
    // the shadow RAM $040000-$1FFFFF), or from flash at or above
    // $210000 + ($700012 & $3F) * $10000, crashes the calculator. We freeze
    // the CPU (time and peripherals keep running) and record why.
    bool crashed = false;
    std::string crashReason;
    u32 crashAddr = 0, crashPc = 0;
    void checkFetch(u32 addr);
    int waitStates(u32 addr) const;   // $600003: 7-n per bus cycle, RAM / other

    u8 read8(u32 addr);
    u16 read16(u32 addr);
    void write8(u32 addr, u8 val);
    void write16(u32 addr, u16 val);
    u16 peek16(u32 addr) const;   // no side effects (disassembler, tools)
    int lcdStride() const;
    bool lcdBlank() const;
    void sampleLcd() {            // catch up on LCD frame starts
        while (lcd.frames < asic.lcdFrames) lcd.frame(lcdStride(), lcdBlank());
    }

private:
    u8 ioRead(int block, u32 reg);
    void ioWrite(int block, u32 reg, u8 val);
    void flashWrite(u32 addr, u16 val);
    bool vectorProtected(u32 addr);
    void protectionAccess(u32 addr, bool write);
    void log(const char *what, u32 addr, u32 val);
    long long now() const;
    u32 pc() const;
};

class CPU : public moira::Moira {
public:
    explicit CPU(Bus &bus);
    u16 peek16(u32 addr) const { return bus.peek16(addr); }
    // Jump for tools (server exec): also leaves STOP, or the next interrupt
    // would resume after the STOP instead of at addr.
    void execAt(u32 addr) { flags &= ~moira::State::STOPPED; jump(addr); }
    void updateIrq() { setIPL(u8(bus.asic.highestPending())); }
    void advanceIdle(moira::i64 cycles) {
        clock += cycles; bus.asic.advance(cycles); updateIrq();
        if (bus.asic.lcdFrames != bus.lcd.frames) bus.sampleLcd();
    }

protected:
    // Every bus cycle: wait states, and for program fetches (function code
    // pins say program space; Moira sets them before the access) the
    // execution protection check.
    void busCycle(u32 addr, bool mayBeFetch) const {
        if (mayBeFetch && (getFC() & 3) == 2) bus.checkFetch(addr);
        if (int w = bus.waitStates(addr)) {
            bus.waitCycles += uint64_t(w);
            const_cast<CPU *>(this)->sync(w);
        }
    }
    u8 read8(u32 addr) const override { busCycle(addr, false); return bus.read8(addr); }
    u16 read16(u32 addr) const override { busCycle(addr, true); return bus.read16(addr); }
    u32 read32(u32 addr) const override {
        busCycle(addr, true); u32 hi = bus.read16(addr);
        busCycle(addr + 2, true); return hi << 16 | bus.read16(addr + 2);
    }
    void write8(u32 addr, u8 val) const override { busCycle(addr, false); bus.write8(addr, val); }
    void write16(u32 addr, u16 val) const override { busCycle(addr, false); bus.write16(addr, val); }
    void write32(u32 addr, u32 val) const override {
        busCycle(addr, false); bus.write16(addr, u16(val >> 16));
        busCycle(addr + 2, false); bus.write16(addr + 2, u16(val));
    }
    // Cold reset vector (addresses 0-7) comes from flash $200000, not RAM.
    // Moira also uses this hook for the first prefetch at the new PC, so only
    // the vector range is redirected.
    u16 read16OnReset(u32 addr) const override {
        return bus.read16(addr < 8 ? FLASH_BASE + addr : addr);
    }
    u16 read16Dasm(u32 addr) const override { return bus.peek16(addr); }

    // Time passes: run the ASIC alongside (before every bus access in
    // precise timing mode) and present its interrupt level to the CPU.
    void sync(int cycles) override {
        Moira::sync(cycles);
        bus.asic.advance(cycles);
        updateIrq();
        if (bus.asic.lcdFrames != bus.lcd.frames) bus.sampleLcd();
    }

    void willExecute(moira::M68kException exc, u16 vector) override;
    void willInterrupt(u8 level) override;

public:
    const std::array<moira::u64, 8> &interruptsTaken() const { return irqTaken; }

private:
    Bus &bus;
    std::array<moira::u64, 8> irqTaken {};
    std::array<moira::u32, 256> excCount {};
};

class Machine {
public:
    Machine();
    bool loadFlashImage(const std::string &path);   // raw 4 MB .rom
    bool saveFlashImage(const std::string &path) const;
    void reset();
    // One step: an instruction, or a fast-forward to the next ASIC event while
    // the CPU is asleep ($600005) or stopped (STOP).
    void step();
    moira::i64 idleCycles = 0;
    double seconds() const { return double(cpu.getClock()) / double(Asic::OSC1_HZ); }
    bool savePng(const std::string &path, int scale = 3, bool gray = false) const;

    Bus bus;
    CPU cpu;
};

} // namespace v200
