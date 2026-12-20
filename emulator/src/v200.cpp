#include "v200.h"

#include <fstream>

namespace v200 {

// ---------------------------------------------------------------------------
// Bus
// ---------------------------------------------------------------------------

u8 Bus::read8(u32 addr)
{
    addr &= 0xFFFFFF;
    if (addr < 0x200000) return ram[addr % RAM_SIZE];
    if (addr < 0x600000) return flash[addr - FLASH_BASE];
    if ((addr & ~0xFFFFu) == IO1_BASE) return ioRead(1, addr & (IO_SIZE - 1));
    if ((addr & ~0xFFFFu) == IO2_BASE) return ioRead(2, addr & (IO_SIZE - 1));
    unmappedAccesses++;
    log("unmapped read ", addr, 0);
    return 0xFF;
}

void Bus::write8(u32 addr, u8 val)
{
    addr &= 0xFFFFFF;
    if (addr < 0x200000) { ram[addr % RAM_SIZE] = val; return; }
    if (addr < 0x600000) {
        // TODO(M1): flash command state machine (LH28F320, TiEmu flash.c).
        flashWrites++;
        log("flash write   ", addr, val);
        return;
    }
    if ((addr & ~0xFFFFu) == IO1_BASE) { ioWrite(1, addr & (IO_SIZE - 1), val); return; }
    if ((addr & ~0xFFFFu) == IO2_BASE) { ioWrite(2, addr & (IO_SIZE - 1), val); return; }
    unmappedAccesses++;
    log("unmapped write", addr, val);
}

// Ports are plain latches for now. Each port gets real behaviour as the OS
// needs it; the trace shows which ones it touches and in what order.
u8 Bus::ioRead(int block, u32 reg)
{
    auto &mem = block == 1 ? io1 : io2;
    auto &count = block == 1 ? io1Reads : io2Reads;
    u8 val = mem[reg];
    if (count[reg]++ < 4) log("io read       ", (block == 1 ? IO1_BASE : IO2_BASE) + reg, val);
    return val;
}

void Bus::ioWrite(int block, u32 reg, u8 val)
{
    auto &mem = block == 1 ? io1 : io2;
    auto &count = block == 1 ? io1Writes : io2Writes;
    mem[reg] = val;
    if (count[reg]++ < 4) log("io write      ", (block == 1 ? IO1_BASE : IO2_BASE) + reg, val);
}

void Bus::log(const char *what, u32 addr, u32 val)
{
    if (!traceIo) return;
    std::printf("  [%s] $%06X = $%02X  (PC $%06X, clock %lld)\n", what, addr, val,
                cpu ? cpu->getPC0() : 0, cpu ? (long long)cpu->getClock() : 0LL);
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
    std::printf("  [exception] vector %u (type %d) at PC $%06X, clock %lld\n",
                vector, int(exc), getPC0(), (long long)getClock());
}

void CPU::willInterrupt(u8 level)
{
    std::printf("  [interrupt] level %u at PC $%06X\n", level, getPC0());
}

Machine::Machine() : cpu(bus)
{
    bus.cpu = &cpu;
}

bool Machine::loadFlashImage(const std::string &path)
{
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    f.read(reinterpret_cast<char *>(bus.flash.data()), FLASH_SIZE);
    return f.gcount() == FLASH_SIZE;
}

void Machine::reset()
{
    cpu.reset();
}

} // namespace v200
