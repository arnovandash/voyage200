// v200emu: TI Voyage 200 emulator (command-line runner).
//
//   v200emu <image.rom | os.9xu | os.v2u> [options]
//
// The image is a raw 4 MB flash dump, or a TI OS upgrade file (.9xu/.v2u/.89u),
// which is turned into a bootable flash image the way TiEmu does it.
//
// --serve SOCKET    headless control server on a Unix socket (see server.h)
// --link SOCKET     VIRTUAL_LINK: connect the link port to a peer (see link.h)
// --gui             open an interactive SDL2 window
// --scale N         window scale factor for --gui (default 4)
// --gray            start --gui with frame-averaged grayscale
//
// --seconds S      run S emulated seconds (default 30)
// --trace N        disassemble the first N instructions (default 0)
// --on-at S        press the ON key at emulated second S (held 0.1 s)
// --save-flash F   write the (possibly modified) flash image to F at exit
// --save-ram F     write the 256 KB RAM to F at exit
// --log-from S     start the I/O / exception log at emulated second S
// --script FILE   run an input script first (see script.h), then --seconds more
// --do "CMDS"      same, commands separated by ';'
// --shot F.png     save the LCD as PNG at exit
// --dasm HEX N     disassemble N instructions at address HEX and exit
// --quiet          no I/O / exception log

#include "v200.h"
#include "script.h"
#include "server.h"
#include "osfile.h"
#ifdef V200_HAVE_SDL2
#include "gui.h"
#endif

#include <string>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

int main(int argc, char **argv)
{
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s <image.rom> [--seconds S] [--trace N] [--on-at S] "
                             "[--save-flash F] [--save-ram F] [--quiet]\n", argv[0]);
        return 2;
    }
    const char *image = argv[1];
    double seconds = 30, onAt = -1, logFrom = -1;
    long traceN = 0;
    const char *saveFlash = nullptr, *saveRam = nullptr, *scriptFile = nullptr, *doText = nullptr, *shot = nullptr;
    bool quiet = false, seconds_given = false, gui = false, gray = false;
    int scale = 4;
    for (int i = 2; i < argc; i++) {
        auto arg = [&](const char *name) { return !std::strcmp(argv[i], name) && i + 1 < argc; };
        if (arg("--seconds")) { seconds = std::atof(argv[++i]); seconds_given = true; }
        else if (arg("--trace")) traceN = std::atol(argv[++i]);
        else if (arg("--on-at")) onAt = std::atof(argv[++i]);
        else if (arg("--log-from")) logFrom = std::atof(argv[++i]);
        else if (arg("--save-flash")) saveFlash = argv[++i];
        else if (arg("--save-ram")) saveRam = argv[++i];
        else if (arg("--script")) scriptFile = argv[++i];
        else if (arg("--do")) doText = argv[++i];
        else if (arg("--shot")) shot = argv[++i];
        else if (arg("--scale")) scale = std::atoi(argv[++i]);
        else if (!std::strcmp(argv[i], "--gui")) gui = true;
        else if (!std::strcmp(argv[i], "--gray")) gray = true;
        else if (!std::strcmp(argv[i], "--quiet")) quiet = true;
        else if (!std::strcmp(argv[i], "--dasm")) i += 2;
        else if (!std::strcmp(argv[i], "--serve")) i += 1;
        else if (!std::strcmp(argv[i], "--link")) i += 1;
        else { std::fprintf(stderr, "unknown option: %s\n", argv[i]); return 2; }
    }

    v200::Machine m;
    m.bus.traceIo = !quiet && logFrom < 0;
    std::string img = image;
    auto ends = [&](const char *ext) { return img.size() > 4 && img.compare(img.size() - 4, 4, ext) == 0; };
    if (ends(".9xu") || ends(".v2u") || ends(".89u") || ends(".tib")) {
        v200::TiFlashFile os; std::string e;
        if (!v200::readTiFlashFile(img, os, e)) { std::fprintf(stderr, "%s\n", e.c_str()); return 1; }
        m.bus.flash.data = v200::buildFlashImage(os.data);
        std::printf("OS file: %s (device $%02X, type $%02X, %zu bytes)\n", os.name.c_str(), os.device, os.type, os.data.size());
    } else if (!m.loadFlashImage(img)) {
        std::fprintf(stderr, "cannot load 4 MB flash image: %s\n", image);
        return 1;
    }
    m.reset();
    for (int i = 2; i < argc; i++) {
        if (!std::strcmp(argv[i], "--link") && i + 1 < argc) {
            std::string e;
            if (!m.bus.asic.link.connect(argv[i + 1], m.bus.asic.elapsed, e)) { std::fprintf(stderr, "%s\n", e.c_str()); return 1; }
            std::printf("link: connected to %s\n", argv[i + 1]);
        }
    }
    for (int i = 2; i < argc; i++) {
        if (!std::strcmp(argv[i], "--serve") && i + 1 < argc) {
            m.bus.traceIo = false;
            v200::Server server(m);
            return server.serve(argv[i + 1]);
        }
        if (!std::strcmp(argv[i], "--dasm") && i + 2 < argc) {
            std::uint32_t a = std::uint32_t(std::strtoul(argv[i + 1], nullptr, 16));
            int n = std::atoi(argv[i + 2]);
            for (int k = 0; k < n; k++) { int len = 0; auto line = m.cpu.disassemble("%p  %i", a, &len); std::printf("%s\n", line.c_str()); a += std::uint32_t(len); }
            return 0;
        }
    }
    std::printf("reset: SSP=$%08X PC=$%06X SR=$%04X\n\n", m.cpu.getSP(), m.cpu.getPC0(), m.cpu.getSR());

    const double hz = double(v200::Asic::OSC1_HZ);
    auto end = moira::i64(seconds * hz);
    const auto onDown = onAt >= 0 ? moira::i64(onAt * hz) : -1;
    const auto onUp = onAt >= 0 ? moira::i64((onAt + 0.1) * hz) : -1;
    long executed = 0;
    if (scriptFile || doText) {
        v200::Script script(m);
        bool ok = scriptFile ? script.runFile(scriptFile) : script.runText(doText);
        if (!ok) return 1;
        end = m.cpu.getClock() + (seconds_given ? moira::i64(seconds * hz) : 0);
    }
    if (gui) {
#ifdef V200_HAVE_SDL2
        m.bus.traceIo = false;
        int rc = v200::runGui(m, scale, gray);
        if (shot && m.savePng(shot, scale, gray)) std::printf("screenshot saved to %s\n", shot);
        if (saveRam) {
            if (FILE *f = std::fopen(saveRam, "wb")) {
                std::fwrite(m.bus.ram.data(), 1, m.bus.ram.size(), f);
                std::fclose(f);
                std::printf("RAM saved to %s\n", saveRam);
            }
        }
        if (saveFlash && m.saveFlashImage(saveFlash)) std::printf("flash image saved to %s\n", saveFlash);
        return rc;
#else
        std::fprintf(stderr, "error: this v200emu build was compiled without SDL2 support (--gui unavailable)\n");
        return 2;
#endif
    }
    while (m.cpu.getClock() < end) {
        auto c = m.cpu.getClock();
        if (logFrom >= 0 && !m.bus.traceIo && c >= moira::i64(logFrom * hz)) {
            m.bus.traceIo = true;
            m.bus.io1Reads.fill(0); m.bus.io1Writes.fill(0); m.bus.io2Reads.fill(0); m.bus.io2Writes.fill(0);
        }
        if (onDown >= 0 && c >= onDown && c < onUp) m.bus.asic.setOnKey(true);
        if (onUp >= 0 && c >= onUp) m.bus.asic.setOnKey(false);
        if (executed < traceN) {
            auto line = m.cpu.disassemble("%p  %i", m.cpu.getPC0());
            std::printf("%6ld  %s\n", executed, line.c_str());
        }
        m.step();
        executed++;
    }

    auto clock = m.cpu.getClock();
    std::printf("\nafter %.2f emulated s: PC=$%06X SR=$%04X SP=$%08X, %lld cycles, %.1f%% idle (asleep or STOP)\n",
                clock / hz, m.cpu.getPC0(), m.cpu.getSR(), m.cpu.getSP(), (long long)clock,
                100.0 * double(m.idleCycles) / double(clock));
    std::printf("interrupts taken per level (raised):");
    for (int l = 1; l <= 7; l++)
        std::printf("  %d:%llu(%llu)", l, (unsigned long long)m.cpu.interruptsTaken()[l],
                    (unsigned long long)m.bus.asic.raised[l]);
    std::printf("\nsleeps ($600005): %llu, vector writes blocked: %u, locked port writes: %u\n",
                (unsigned long long)m.bus.asic.sleeps, m.bus.vectorWritesBlocked, m.bus.lockedPortWrites);
    std::printf("unmapped accesses: %u, filtered flash writes: %u, Protection changes: %u (now %s)\n",
                m.bus.unmappedAccesses, m.bus.filteredFlashWrites, m.bus.protectionChanges,
                m.bus.protection ? "on" : "off");
    std::printf("power: $600015=$%02X (OSC2 %s, LCD DMA %s), $60001C=$%02X (row sync %s), $70001D=$%02X (screen %s)\n",
                m.bus.asic.io1[0x15], m.bus.asic.io1[0x15] & 2 ? "on" : "off", m.bus.asic.io1[0x15] & 1 ? "on" : "off",
                m.bus.asic.io1[0x1C], (m.bus.asic.io1[0x1C] & 0x3C) == 0x3C ? "off" : "on",
                m.bus.asic.io2[0x1D], m.bus.asic.io2[0x1D] & 2 ? "on" : "off");
    if (m.bus.crashed) std::printf("CRASHED: %s at $%06X (PC $%06X)\n", m.bus.crashReason.c_str(), m.bus.crashAddr, m.bus.crashPc);
    std::printf("wait states: %llu cycles added ($600003=$%02X)\n", (unsigned long long)m.bus.waitCycles, m.bus.asic.io1[0x03]);
    std::printf("link: %llu bytes sent, %llu received, %llu wire changes, %llu peer messages\n",
                (unsigned long long)m.bus.asic.link.bytesSent, (unsigned long long)m.bus.asic.link.bytesReceived,
                (unsigned long long)m.bus.asic.link.wireChanges, (unsigned long long)m.bus.asic.link.peerMessages);
    std::printf("flash: %u commands, %u word programs, %u block erases\n",
                m.bus.flash.commands, m.bus.flash.programs, m.bus.flash.erases);

    if (shot && m.savePng(shot)) std::printf("screenshot saved to %s\n", shot);
    if (saveRam) {
        if (FILE *f = std::fopen(saveRam, "wb")) {
            std::fwrite(m.bus.ram.data(), 1, m.bus.ram.size(), f);
            std::fclose(f);
            std::printf("RAM saved to %s\n", saveRam);
        }
    }
    if (saveFlash && m.saveFlashImage(saveFlash)) std::printf("flash image saved to %s\n", saveFlash);
    return 0;
}
