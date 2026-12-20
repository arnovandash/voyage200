// Tiny input script for driving the emulator headless.
//
// One command per line (or separated by ';'). '#' starts a comment.
//   wait S             run S emulated seconds
//   press K [K...]     press the keys together, hold, release, then pause
//   hold K / release K keep a key down / let it go
//   type TEXT          type characters (lowercase letters, digits, , ( ) / ^ * = + . - space)
//   on                 press the ON key
//   shot FILE.png      save the LCD as PNG
//   grayshot FILE.png  save the LCD averaged over the last 12 frames (grayscale)
//   ram FILE           save RAM
//   set hold S         key hold time (default 0.08 s)
//   set gap S          pause after a key (default 0.25 s)
//   log on|off         I/O and exception log
//   echo TEXT          print a line
//
// Key names: see keymap.h (ENTER, ESC, F1..F8, 2ND, DIAMOND, SHIFT, APPS,
// MODE, CLEAR, UP/DOWN/LEFT/RIGHT, letters, digits, ...).
#pragma once

#include "v200.h"

#include <string>

namespace v200 {

class Script {
public:
    explicit Script(Machine &m) : m(m) {}
    bool runText(const std::string &text);   // false on error
    bool runFile(const std::string &path);
    void runFor(double seconds);
    bool command(const std::string &line);   // one command

private:
    Machine &m;
    double holdS = 0.08;
    double gapS = 0.25;
    bool pressKeys(const std::vector<std::string> &keys);
    void runUntil(moira::i64 clock);
};

} // namespace v200
