#include "v200.h"

#include <fstream>

namespace v200 {

// ---------------------------------------------------------------------------
// Bus
// ---------------------------------------------------------------------------

long long Bus::now() const { return cpu ? (long long)cpu->getClock() : 0; }
u32 Bus::pc() const { return cpu ? cpu->getPC0() : 0; }

static bool inIo(u32 addr, u32 base) { return (addr & ~0xFFFFu) == base; }

u16 Bus::peek16(u32 addr) const
{
    addr &= 0xFFFFFE;
    if (addr < FLASH_BASE) {
        u32 a = addr % RAM_SIZE;
        return u16(ram[a] << 8 | ram[a + 1]);
    }
    if (addr < FLASH_END) return flash.peek16(addr - FLASH_BASE);
    return 0xFFFF;
}

u16 Bus::read16(u32 addr)
{
    addr &= 0xFFFFFE;
    if (addr < FLASH_BASE) {
        if (addr >= 0x1C0000) protectionAccess(addr, false);
        u32 a = addr % RAM_SIZE;
        return u16(ram[a] << 8 | ram[a + 1]);
    }
    if (addr < FLASH_END) return flash.read16(addr - FLASH_BASE, now());
    return u16(read8(addr) << 8 | read8(addr + 1));
}

u8 Bus::read8(u32 addr)
{
    addr &= 0xFFFFFF;
    if (addr < FLASH_END) {
        u16 w = read16(addr & ~1u);
        return (addr & 1) ? u8(w) : u8(w >> 8);
    }
    if (inIo(addr, IO1_BASE)) return ioRead(1, addr & (IO_SIZE - 1));
    if (inIo(addr, IO2_BASE)) return ioRead(2, addr & (IO_SIZE - 1));
    unmappedAccesses++;
    log("unmapped read ", addr, 0);
    return 0xFF;
}

// $600001:2 write-protects $000000-$00011F (and $E00000+): the write is
// dropped and level 7 is raised. AMS uses it to catch stack overflows.
bool Bus::vectorProtected(u32 addr)
{
    if (!(asic.io1[0x01] & 0x04)) return false;
    if (addr < 0x120 || addr >= 0xE00000) {
        vectorWritesBlocked++;
        asic.raise(7);
        if (cpu) cpu->updateIrq();
        return true;
    }
    return false;
}

void Bus::write16(u32 addr, u16 val)
{
    addr &= 0xFFFFFE;
    if (vectorProtected(addr)) return;
    if (addr < FLASH_BASE) {
        if (addr >= 0x1C0000) protectionAccess(addr, true);
        u32 a = addr % RAM_SIZE;
        ram[a] = u8(val >> 8);
        ram[a + 1] = u8(val);
        lcd.snoop(a, u8(val >> 8), asic.io2[0x17]);
        lcd.snoop(a + 1, u8(val), asic.io2[0x17]);
        return;
    }
    if (addr < FLASH_END) { flashWrite(addr, val); return; }
    write8(addr, u8(val >> 8));
    write8(addr + 1, u8(val));
}

void Bus::write8(u32 addr, u8 val)
{
    addr &= 0xFFFFFF;
    if (vectorProtected(addr)) return;
    if (addr < FLASH_BASE) {
        if (addr >= 0x1C0000) protectionAccess(addr, true);
        ram[addr % RAM_SIZE] = val;
        lcd.snoop(addr % RAM_SIZE, val, asic.io2[0x17]);
        return;
    }
    // The 68000 drives a byte on both halves of the data bus; the x16 flash
    // has no byte enables, so it sees the byte replicated.
    if (addr < FLASH_END) { flashWrite(addr & ~1u, u16(val << 8 | val)); return; }
    if (inIo(addr, IO1_BASE)) { ioWrite(1, addr & (IO_SIZE - 1), val); return; }
    if (inIo(addr, IO2_BASE)) { ioWrite(2, addr & (IO_SIZE - 1), val); return; }
    unmappedAccesses++;
    log("unmapped write", addr, val);
}

void Bus::flashWrite(u32 addr, u16 val)
{
    // The ASIC filters writes to the boot sector permanently, and to the rest
    // of the flash while the Protection is enabled (J89hw).
    if (addr < 0x210000 || protection) {
        if (filteredFlashWrites++ < 4) log("flash write filtered", addr, val);
        return;
    }
    flash.write16(addr - FLASH_BASE, val, now());
}

// Stealth I/O at $1C0000-$1FFFFF: a write disables the Protection, a read
// enables it, but only when "authorized". On HW2 that means the CPU, in
// supervisor mode and running from $200000-$20FFFF, $212000-$217FFF or
// $21A000-$21FFFF, has just executed:
//   nop ... nop, nop, move #$2700,sr, move.w d0,(a0)   (disable, write)
//   nop ... nop, nop, move #$2700,sr, move.w (a0),d0   (enable, read)
// J89hw notes this rule is probably stricter than the real hardware; we check
// the instruction words leading up to the access.
void Bus::protectionAccess(u32 addr, bool write)
{
    if (!cpu) return;
    u32 p = cpu->getPC0();
    bool authorizedRange = (p >= 0x200000 && p < 0x210000) ||
                           (p >= 0x212000 && p < 0x218000) ||
                           (p >= 0x21A000 && p < 0x220000);
    if (!authorizedRange || !(cpu->getSR() & 0x2000)) return;

    u16 expect = write ? 0x3080 : 0x3010;
    if (peek16(p) != expect) return;
    if (peek16(p - 4) != 0x46FC || peek16(p - 2) != 0x2700) return;
    if (peek16(p - 6) != 0x4E71 || peek16(p - 8) != 0x4E71) return;

    bool newState = !write;
    if (newState != protection) {
        protection = newState;
        protectionChanges++;
        log(write ? "Protection OFF" : "Protection ON ", addr, 0);
    }
}


u8 Bus::ioRead(int block, u32 reg)
{
    u8 val = asic.read(block, reg);
    auto &count = block == 1 ? io1Reads : io2Reads;
    if (count[reg]++ < 4) log("io read       ", (block == 1 ? IO1_BASE : IO2_BASE) + reg, val);
    return val;
}

// HW2: while the Protection is on, the RAM execution masks ($700000-7), the
// flash execution limit ($700012) and $70001F are locked (J89hw).
static bool lockedPort(u32 reg)
{
    return reg <= 0x0F || reg == 0x12 || reg == 0x13 || reg == 0x1F;
}

void Bus::checkFetch(u32 addr)
{
    if (crashed) return;
    addr &= 0xFFFFFF;
    const char *why = nullptr;
    if (addr < FLASH_BASE) {
        // Page 0-63 of the 256 KB RAM; the shadow range counts as page 63.
        u32 page = addr < RAM_SIZE ? addr >> 12 : 63;
        u32 word = page / 16, bit = page % 16;
        u8 b = asic.io2[word * 2 + (bit >= 8 ? 0 : 1)];
        if (b & (1 << (bit % 8))) why = "fetch from execution-protected RAM page";
    } else if (addr < FLASH_END && addr >= 0x210000) {
        if (addr >= 0x210000 + u32(asic.io2[0x13] & 0x3F) * 0x10000) why = "fetch above the flash execution limit ($700012)";
    }
    if (why) {
        crashed = true;
        crashReason = why;
        crashAddr = addr;
        crashPc = pc();
        std::printf("  [CRASH] %s: $%06X (PC $%06X, clock %lld)\n", why, addr, crashPc, now());
    }
}

int Bus::waitStates(u32 addr) const
{
    u8 w = asic.io1[0x03];
    addr &= 0xFFFFFF;
    int n = addr < FLASH_BASE ? (w & 7) : ((w >> 4) & 7);
    return 7 - n;
}

void Bus::ioWrite(int block, u32 reg, u8 val)
{
    auto &count = block == 1 ? io1Writes : io2Writes;
    if (count[reg]++ < 4) log("io write      ", (block == 1 ? IO1_BASE : IO2_BASE) + reg, val);
    if (block == 2 && protection && lockedPort(reg)) {
        lockedPortWrites++;
        return;
    }
    if (block == 2 && reg <= 0x0F) {
        // RAM execution protection and its ghosts $700008-F: both change
        asic.io2[reg & 7] = asic.io2[(reg & 7) + 8] = val;
        return;
    }
    asic.write(block, reg, val);
    if (cpu) cpu->updateIrq();
}

void Bus::log(const char *what, u32 addr, u32 val)
{
    if (!traceIo) return;
    std::printf("  [%s] $%06X = $%02X  (PC $%06X, clock %lld)\n", what, addr, val, pc(), now());
}

// ---------------------------------------------------------------------------
// CPU / Machine
// ---------------------------------------------------------------------------

CPU::CPU(Bus &b) : bus(b)
{
    setModel(moira::CPUModel::M68000);
}

void CPU::willExecute(moira::M68kException exc, u16 vector)
{
    if (!bus.traceIo || excCount[vector & 0xFF]++ >= 2) return;
    std::printf("  [exception] vector %u (type %d) at PC $%06X, clock %lld\n",
                vector, int(exc), getPC0(), (long long)getClock());
}

void CPU::willInterrupt(u8 level)
{
    irqTaken[level]++;
    bus.asic.taken(level);
    updateIrq();
    if (bus.traceIo && irqTaken[level] <= 2)
        std::printf("  [interrupt] level %u at PC $%06X, clock %lld\n", level, getPC0(), (long long)getClock());
}

Machine::Machine() : cpu(bus)
{
    bus.cpu = &cpu;
}

bool Machine::loadFlashImage(const std::string &path)
{
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    f.read(reinterpret_cast<char *>(bus.flash.data.data()), Flash::SIZE);
    return f.gcount() == Flash::SIZE;
}

bool Machine::saveFlashImage(const std::string &path) const
{
    std::ofstream f(path, std::ios::binary);
    if (!f) return false;
    f.write(reinterpret_cast<const char *>(bus.flash.data.data()), Flash::SIZE);
    return bool(f);
}

void Machine::reset()
{
    bus.protection = true;
    bus.crashed = false;
    bus.crashReason.clear();
    bus.asic.reset();
    cpu.reset();
}

bool Bus::lcdBlank() const
{
    return !(asic.io1[0x15] & 0x01) || !(asic.io2[0x1D] & 0x02);
}

int Bus::lcdStride() const
{
    // Logical width $600012: (64-n)*2 bytes per row
    int stride = (64 - (asic.io1[0x12] & 0x3F)) * 2;
    return (stride <= 0 || stride > 64) ? 30 : stride;
}

bool Machine::savePng(const std::string &path, int scale, bool gray) const
{
    return bus.lcd.savePng(path, bus.lcdStride(), bus.lcdBlank(), scale, gray);
}

void Machine::step()
{
    if (bus.crashed) {                 // frozen calculator: only time passes
        auto d = bus.asic.cyclesToNextEvent();
        idleCycles += d;
        cpu.advanceIdle(d);
        return;
    }
    if (bus.asic.sleeping || cpu.isStopped()) {
        auto d = bus.asic.cyclesToNextEvent();
        idleCycles += d;
        cpu.advanceIdle(d);
        if (!bus.asic.sleeping && cpu.isStopped()) cpu.execute();   // let STOP see the IRQ
        return;
    }
    cpu.execute();
}

} // namespace v200
