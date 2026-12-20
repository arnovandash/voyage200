// v200emu: TI Voyage 200 emulator, milestone M0.
// Loads a raw 4 MB flash image, resets the 68000 and traces execution.
//
//   v200emu <image.rom> [instructions] [--trace N]
//
// --trace N  disassemble the first N instructions (default 40)

#include "v200.h"

#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <cstring>

int main(int argc, char **argv)
{
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s <image.rom> [instructions] [--trace N]\n", argv[0]);
        return 2;
    }
    const char *image = argv[1];
    long steps = 200000;
    long traceN = 40;
    for (int i = 2; i < argc; i++) {
        if (!std::strcmp(argv[i], "--trace") && i + 1 < argc) traceN = std::atol(argv[++i]);
        else steps = std::atol(argv[i]);
    }

    v200::Machine m;
    if (!m.loadFlashImage(image)) {
        std::fprintf(stderr, "cannot load 4 MB flash image: %s\n", image);
        return 1;
    }
    m.reset();
    std::printf("reset: SSP=$%08X PC=$%06X SR=$%04X\n\n", m.cpu.getSP(), m.cpu.getPC0(), m.cpu.getSR());

    for (long i = 0; i < steps; i++) {
        if (i < traceN) {
            auto line = m.cpu.disassemble("%p  %i", m.cpu.getPC0());
            std::printf("%6ld  %s\n", i, line.c_str());
        }
        m.cpu.execute();
    }

    std::printf("\nafter %ld instructions: PC=$%06X SR=$%04X SP=$%08X clock=%lld cycles (%.3f s at 12 MHz)\n",
                steps, m.cpu.getPC0(), m.cpu.getSR(), m.cpu.getSP(),
                (long long)m.cpu.getClock(), m.cpu.getClock() / 12e6);
    std::printf("unmapped accesses: %u, flash writes: %u\n", m.bus.unmappedAccesses, m.bus.flashWrites);
    std::printf("\nnext 8 instructions at the stop point:\n");
    std::uint32_t pc = m.cpu.getPC0();
    for (int i = 0; i < 8; i++) {
        int len = 0;
        auto line = m.cpu.disassemble("%p  %i", pc, &len);
        std::printf("  %s\n", line.c_str());
        pc += len;
    }
    return 0;
}
