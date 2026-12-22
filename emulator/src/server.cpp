#include "server.h"
#include "osfile.h"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <sstream>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace v200 {

static std::string hex8(uint32_t v, int digits = 6)
{
    char b[16];
    std::snprintf(b, sizeof b, "%0*X", digits, v);
    return b;
}

static std::string jsonEscape(const std::string &s)
{
    std::string o;
    for (char c : s) {
        if (c == '"' || c == '\\') { o += '\\'; o += c; }
        else if (c == '\n') o += "\\n";
        else if (static_cast<unsigned char>(c) < 0x20) o += ' ';
        else o += c;
    }
    return o;
}

static std::string base64(const std::vector<uint8_t> &d)
{
    static const char *t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string o;
    size_t i = 0;
    for (; i + 2 < d.size(); i += 3) {
        uint32_t v = uint32_t(d[i]) << 16 | uint32_t(d[i + 1]) << 8 | d[i + 2];
        o += t[v >> 18]; o += t[(v >> 12) & 63]; o += t[(v >> 6) & 63]; o += t[v & 63];
    }
    if (i + 1 == d.size()) {
        uint32_t v = uint32_t(d[i]) << 16;
        o += t[v >> 18]; o += t[(v >> 12) & 63]; o += "==";
    } else if (i + 2 == d.size()) {
        uint32_t v = uint32_t(d[i]) << 16 | uint32_t(d[i + 1]) << 8;
        o += t[v >> 18]; o += t[(v >> 12) & 63]; o += t[(v >> 6) & 63]; o += '=';
    }
    return o;
}

static std::string err(const std::string &e) { return "{\"ok\":false,\"error\":\"" + jsonEscape(e) + "\"}"; }

std::string Server::handle(const std::string &line, bool &quit)
{
    std::istringstream in(line);
    std::string cmd;
    if (!(in >> cmd)) return err("empty command");
    auto &cpu = m.cpu;
    auto status = [&]() {
        std::ostringstream o;
        o << "\"clock\":" << cpu.getClock() << ",\"seconds\":" << m.seconds()
          << ",\"pc\":\"" << hex8(cpu.getPC0()) << "\",\"sr\":\"" << hex8(cpu.getSR(), 4)
          << "\",\"sleeping\":" << (m.bus.asic.sleeping ? "true" : "false")
          << ",\"stopped\":" << (cpu.isStopped() ? "true" : "false")
          << ",\"pending\":" << int(m.bus.asic.pending)
          << ",\"protection\":" << (m.bus.protection ? "true" : "false")
          << ",\"lcd_on\":" << (m.bus.lcdBlank() ? "false" : "true")
          << ",\"crashed\":" << (m.bus.crashed ? "true" : "false");
        if (m.bus.crashed)
            o << ",\"crash\":{\"reason\":\"" << jsonEscape(m.bus.crashReason) << "\",\"addr\":\""
              << hex8(m.bus.crashAddr) << "\",\"pc\":\"" << hex8(m.bus.crashPc) << "\"}";
        return o.str();
    };
    auto runCycles = [&](moira::i64 n) {
        auto end = cpu.getClock() + n;
        while (cpu.getClock() < end) m.step();
    };

    if (cmd == "status") return "{\"ok\":true," + status() + "}";

    if (cmd == "regs") {
        std::ostringstream o;
        o << "{\"ok\":true";
        for (int i = 0; i < 8; i++) o << ",\"d" << i << "\":\"" << hex8(cpu.getD(i), 8) << "\"";
        for (int i = 0; i < 8; i++) o << ",\"a" << i << "\":\"" << hex8(cpu.getA(i), 8) << "\"";
        o << ",\"pc\":\"" << hex8(cpu.getPC0()) << "\",\"sr\":\"" << hex8(cpu.getSR(), 4)
          << "\",\"usp\":\"" << hex8(cpu.getUSP(), 8) << "\",\"ssp\":\"" << hex8(cpu.getISP(), 8)
          << "\",\"clock\":" << cpu.getClock() << "}";
        return o.str();
    }

    if (cmd == "run") {
        double s = 0; in >> s;
        runCycles(moira::i64(s * double(Asic::OSC1_HZ)));
        return "{\"ok\":true," + status() + "}";
    }
    if (cmd == "cycles") {
        long long n = 0; in >> n;
        runCycles(n);
        return "{\"ok\":true," + status() + "}";
    }
    if (cmd == "until") {
        std::string a; double maxS = 10; in >> a >> maxS;
        uint32_t target = uint32_t(std::stoul(a, nullptr, 16));
        auto end = cpu.getClock() + moira::i64(maxS * double(Asic::OSC1_HZ));
        while (cpu.getClock() < end && cpu.getPC0() != target) m.step();
        bool hit = cpu.getPC0() == target;
        return std::string("{\"ok\":true,\"hit\":") + (hit ? "true," : "false,") + status() + "}";
    }
    if (cmd == "step") {
        long n = 1; in >> n;
        for (long i = 0; i < n; i++) m.step();
        return "{\"ok\":true," + status() + ",\"next\":\"" +
               jsonEscape(cpu.disassemble("%i", cpu.getPC0())) + "\"}";
    }

    if (cmd == "screen") {
        std::string mode; in >> mode;
        std::vector<uint8_t> d;
        if (mode == "gray") {
            for (int y = 0; y < Lcd::HEIGHT; y++)
                for (int x = 0; x < Lcd::WIDTH; x++) d.push_back(uint8_t(m.bus.lcd.shade(x, y)));
            return "{\"ok\":true,\"w\":240,\"h\":128,\"format\":\"gray\",\"max\":" +
                   std::to_string(Lcd::FRAMES) + ",\"data\":\"" + base64(d) + "\"}";
        }
        int stride = m.bus.lcdStride();
        bool blank = m.bus.lcdBlank();
        for (int y = 0; y < Lcd::HEIGHT; y++)
            for (int xb = 0; xb < 30; xb++) {
                uint32_t i = uint32_t(y * stride + xb);
                d.push_back(blank || i >= m.bus.lcd.mem.size() ? 0 : m.bus.lcd.mem[i]);
            }
        return std::string("{\"ok\":true,\"w\":240,\"h\":128,\"format\":\"1bpp\",\"blank\":") +
               (blank ? "true" : "false") + ",\"data\":\"" + base64(d) + "\"}";
    }
    if (cmd == "shot") {
        std::string file, mode; in >> file >> mode;
        if (!m.savePng(file, 3, mode == "gray")) return err("cannot write " + file);
        return "{\"ok\":true,\"file\":\"" + jsonEscape(file) + "\"}";
    }

    if (cmd == "read") {
        std::string a; size_t len = 0; in >> a >> len;
        if (len > 65536) return err("max 65536 bytes per read");
        uint32_t addr = uint32_t(std::stoul(a, nullptr, 16));
        std::string hex;
        for (size_t i = 0; i < len; i++) {
            uint32_t p = addr + uint32_t(i);
            uint16_t w = m.bus.peek16(p & ~1u);
            hex += hex8((p & 1) ? (w & 0xFF) : (w >> 8), 2);
        }
        return "{\"ok\":true,\"addr\":\"" + hex8(addr) + "\",\"data\":\"" + hex + "\"}";
    }
    if (cmd == "write") {
        std::string a, hex; in >> a >> hex;
        uint32_t addr = uint32_t(std::stoul(a, nullptr, 16));
        if (hex.size() % 2) return err("odd hex length");
        for (size_t i = 0; i < hex.size(); i += 2) {
            uint32_t p = addr + uint32_t(i / 2);
            if (p >= FLASH_BASE) return err("write only supports RAM");
            uint8_t v = uint8_t(std::stoul(hex.substr(i, 2), nullptr, 16));
            m.bus.ram[p % RAM_SIZE] = v;
            m.bus.lcd.snoop(p % RAM_SIZE, v, m.bus.asic.io2[0x17]);
        }
        return "{\"ok\":true,\"bytes\":" + std::to_string(hex.size() / 2) + "}";
    }
    if (cmd == "load") {
        std::string a, file; in >> a >> file;
        uint32_t addr = uint32_t(std::stoul(a, nullptr, 16));
        std::ifstream f(file, std::ios::binary);
        if (!f) return err("cannot open " + file);
        std::vector<uint8_t> d((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        if (addr + d.size() > RAM_SIZE) return err("does not fit in RAM");
        for (size_t i = 0; i < d.size(); i++) {
            m.bus.ram[addr + i] = d[i];
            m.bus.lcd.snoop(uint32_t(addr + i), d[i], m.bus.asic.io2[0x17]);
        }
        return "{\"ok\":true,\"bytes\":" + std::to_string(d.size()) + "}";
    }
    if (cmd == "exec") {
        std::string a; in >> a;
        uint32_t addr = uint32_t(std::stoul(a, nullptr, 16));
        cpu.setSR(0x2700);
        cpu.execAt(addr);
        m.bus.asic.sleeping = false;
        return "{\"ok\":true," + status() + "}";
    }
    if (cmd == "dasm") {
        std::string a; int n = 8; in >> a >> n;
        uint32_t addr = uint32_t(std::stoul(a, nullptr, 16));
        std::string o = "{\"ok\":true,\"lines\":[";
        for (int i = 0; i < n; i++) {
            int len = 0;
            auto s = cpu.disassemble("%p  %i", addr, &len);
            o += (i ? ",\"" : "\"") + jsonEscape(s) + "\"";
            addr += uint32_t(len);
        }
        return o + "]}";
    }

    if (cmd == "load_os") {
        std::string file; in >> file;
        TiFlashFile os; std::string e;
        if (!readTiFlashFile(file, os, e)) return err(e);
        m.bus.flash.data = buildFlashImage(os.data);
        m.reset();
        return "{\"ok\":true,\"name\":\"" + jsonEscape(os.name) + "\",\"device\":" + std::to_string(os.device) +
               ",\"type\":" + std::to_string(os.type) + ",\"bytes\":" + std::to_string(os.data.size()) + "," + status() + "}";
    }
    if (cmd == "load_flash") {
        std::string file; in >> file;
        if (!m.loadFlashImage(file)) return err("cannot load 4 MB image " + file);
        m.reset();
        return "{\"ok\":true," + status() + "}";
    }
    if (cmd == "save_flash") {
        std::string file; in >> file;
        if (!m.saveFlashImage(file)) return err("cannot write " + file);
        return "{\"ok\":true}";
    }
    if (cmd == "link") {
        std::string path; in >> path;
        std::string e;
        if (!m.bus.asic.link.connect(path, m.bus.asic.elapsed, e)) return err(e);
        return "{\"ok\":true}";
    }
    if (cmd == "linkbyte") {          // put bytes into the calculator's receive queue (no peer needed)
        std::string hex; in >> hex;
        for (size_t i = 0; i + 1 < hex.size(); i += 2)
            m.bus.asic.link.injectByte(uint8_t(std::stoul(hex.substr(i, 2), nullptr, 16)));
        m.bus.asic.refreshLinkIrq();
        cpu.updateIrq();
        return "{\"ok\":true}";
    }
    if (cmd == "linkstatus") {
        auto &l = m.bus.asic.link;
        std::ostringstream o;
        o << "{\"ok\":true,\"connected\":" << (l.connected() ? "true" : "false")
          << ",\"calc_pulls\":" << int(l.calcPulls()) << ",\"wires\":" << int(l.wires())
          << ",\"bytes_sent\":" << l.bytesSent << ",\"bytes_received\":" << l.bytesReceived
          << ",\"wire_changes\":" << l.wireChanges << ",\"irq\":" << (l.irq() ? "true" : "false") << "}";
        return o.str();
    }
    if (cmd == "reset") { m.reset(); return "{\"ok\":true," + status() + "}"; }
    if (cmd == "quit") { quit = true; return "{\"ok\":true}"; }

    // Everything else goes to the script interpreter (input, wait, set, log, echo).
    if (script.command(line)) return "{\"ok\":true," + status() + "}";
    return err("command failed or unknown: " + cmd);
}

int Server::serve(const std::string &socketPath)
{
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) { std::perror("socket"); return 1; }
    sockaddr_un addr {};
    addr.sun_family = AF_UNIX;
    if (socketPath.size() >= sizeof addr.sun_path) { std::fprintf(stderr, "socket path too long\n"); return 1; }
    std::strcpy(addr.sun_path, socketPath.c_str());
    unlink(socketPath.c_str());
    if (bind(fd, reinterpret_cast<sockaddr *>(&addr), sizeof addr) < 0) { std::perror("bind"); return 1; }
    if (listen(fd, 1) < 0) { std::perror("listen"); return 1; }
    std::printf("v200emu: listening on %s\n", socketPath.c_str());
    std::fflush(stdout);

    bool quit = false;
    while (!quit) {
        int c = accept(fd, nullptr, nullptr);
        if (c < 0) continue;
        std::string buf;
        char tmp[4096];
        ssize_t n;
        while (!quit && (n = read(c, tmp, sizeof tmp)) > 0) {
            buf.append(tmp, size_t(n));
            size_t nl;
            while ((nl = buf.find('\n')) != std::string::npos) {
                std::string line = buf.substr(0, nl);
                buf.erase(0, nl + 1);
                if (!line.empty() && line.back() == '\r') line.pop_back();
                std::string reply;
                try {
                    reply = handle(line, quit);
                } catch (const std::exception &e) {
                    reply = err(std::string("bad arguments: ") + e.what());
                }
                reply += '\n';
                if (write(c, reply.data(), reply.size()) < 0) break;
                if (quit) break;
            }
        }
        close(c);
    }
    close(fd);
    unlink(socketPath.c_str());
    return 0;
}

} // namespace v200
