// v200emu: TI Voyage 200 emulator, milestone M0.
// Loads a raw 4 MB flash image, resets the 68000 and traces execution.
//
//   v200emu <image.rom> [instructions] [--trace N] [--save-flash out.rom] [--quiet]
//
// --trace N        disassemble the first N instructions (default 40)
// --save-flash F   write the (possibly modified) flash image to F at exit
// --save-ram F     write the 256 KB RAM to F at exit
// --quiet          no I/O / exception log

#include "v200.h"

#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <cstring>

static bool m_quiet = false;

int main(int argc, char **argv)
{
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s <image.rom> [instructions] [--trace N] [--save-flash out.rom] [--save-ram out.bin] [--quiet]\n", argv[0]);
        return 2;
    }
    const char *image = argv[1];
    long steps = 200000;
    long traceN = 40;
    const char *saveFlash = nullptr;
    const char *saveRam = nullptr;
    for (int i = 2; i < argc; i++) {
        if (!std::strcmp(argv[i], "--trace") && i + 1 < argc) traceN = std::atol(argv[++i]);
        else if (!std::strcmp(argv[i], "--save-flash") && i + 1 < argc) saveFlash = argv[++i];
        else if (!std::strcmp(argv[i], "--save-ram") && i + 1 < argc) saveRam = argv[++i];
        else if (!std::strcmp(argv[i], "--quiet")) m_quiet = true;
        else steps = std::atol(argv[i]);
    }

    v200::Machine m;
    m.bus.traceIo = !m_quiet;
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
    std::printf("unmapped accesses: %u, filtered flash writes: %u, Protection changes: %u (now %s)\n",
                m.bus.unmappedAccesses, m.bus.filteredFlashWrites, m.bus.protectionChanges, m.bus.protection ? "on" : "off");
    std::printf("flash: %u commands, %u word programs, %u block erases\n",
                m.bus.flash.commands, m.bus.flash.programs, m.bus.flash.erases);
    if (saveRam) {
        if (FILE *f = std::fopen(saveRam, "wb")) { std::fwrite(m.bus.ram.data(), 1, m.bus.ram.size(), f); std::fclose(f); std::printf("RAM saved to %s\n", saveRam); }
    }
    if (saveFlash && m.saveFlashImage(saveFlash)) std::printf("flash image saved to %s\n", saveFlash);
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
