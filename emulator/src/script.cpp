#include "script.h"
#include "keymap.h"

#include <cstdio>
#include <fstream>
#include <sstream>

namespace v200 {

void Script::runUntil(moira::i64 clock)
{
    while (m.cpu.getClock() < clock) m.step();
}

void Script::runFor(double seconds)
{
    runUntil(m.cpu.getClock() + moira::i64(seconds * double(Asic::OSC1_HZ)));
}

bool Script::pressKeys(const std::vector<std::string> &keys)
{
    std::vector<KeyPos> pos;
    for (const auto &k : keys) {
        KeyPos p;
        if (!findKey(k, p)) { std::fprintf(stderr, "script: unknown key '%s'\n", k.c_str()); return false; }
        pos.push_back(p);
    }
    for (auto p : pos) m.bus.asic.setKey(p.row, p.bit, true);
    runFor(holdS);
    for (auto p : pos) m.bus.asic.setKey(p.row, p.bit, false);
    runFor(gapS);
    return true;
}

bool Script::command(const std::string &raw)
{
    std::string line = raw.substr(0, raw.find('#'));
    std::istringstream in(line);
    std::string cmd;
    if (!(in >> cmd)) return true;
    std::string rest;
    std::getline(in, rest);
    if (!rest.empty() && rest[0] == ' ') rest.erase(0, 1);

    std::istringstream args(rest);
    if (cmd == "wait") {
        double s = 0; args >> s; runFor(s);
    } else if (cmd == "press") {
        std::vector<std::string> keys; std::string k;
        while (args >> k) keys.push_back(k);
        return pressKeys(keys);
    } else if (cmd == "hold" || cmd == "release") {
        std::string k; args >> k; KeyPos p;
        if (!findKey(k, p)) { std::fprintf(stderr, "script: unknown key '%s'\n", k.c_str()); return false; }
        m.bus.asic.setKey(p.row, p.bit, cmd == "hold");
    } else if (cmd == "type") {
        for (char c : rest) {
            auto keys = keysForChar(c);
            if (keys.empty()) { std::fprintf(stderr, "script: cannot type '%c'\n", c); return false; }
            if (!pressKeys(keys)) return false;
        }
    } else if (cmd == "on") {
        m.bus.asic.setOnKey(true);
        runFor(holdS);
        m.bus.asic.setOnKey(false);
        runFor(gapS);
    } else if (cmd == "shot" || cmd == "grayshot") {
        if (!m.savePng(rest, 3, cmd == "grayshot")) { std::fprintf(stderr, "script: cannot write %s\n", rest.c_str()); return false; }
        std::printf("[%.2f s] screenshot %s\n", m.seconds(), rest.c_str());
    } else if (cmd == "ram") {
        std::ofstream f(rest, std::ios::binary);
        f.write(reinterpret_cast<const char *>(m.bus.ram.data()), std::streamsize(m.bus.ram.size()));
    } else if (cmd == "set") {
        std::string what; double v = 0; args >> what >> v;
        if (what == "hold") holdS = v;
        else if (what == "gap") gapS = v;
        else { std::fprintf(stderr, "script: unknown setting '%s'\n", what.c_str()); return false; }
    } else if (cmd == "log") {
        m.bus.traceIo = rest == "on";
    } else if (cmd == "echo") {
        std::printf("[%.2f s] %s\n", m.seconds(), rest.c_str());
    } else {
        std::fprintf(stderr, "script: unknown command '%s'\n", cmd.c_str());
        return false;
    }
    return true;
}

bool Script::runText(const std::string &text)
{
    std::string line;
    for (char c : text) {
        if (c == '\n' || c == ';') {
            if (!command(line)) return false;
            line.clear();
        } else {
            line += c;
        }
    }
    return command(line);
}

bool Script::runFile(const std::string &path)
{
    std::ifstream f(path);
    if (!f) { std::fprintf(stderr, "script: cannot open %s\n", path.c_str()); return false; }
    std::stringstream ss;
    ss << f.rdbuf();
    // In files, ';' is just text (for 'type'); only newlines separate commands.
    std::string line;
    while (std::getline(ss, line)) if (!command(line)) return false;
    return true;
}

} // namespace v200
