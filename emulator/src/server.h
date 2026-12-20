// Headless control server: a Unix domain socket, one text command per line,
// one JSON object per reply line. Emulation only advances when a command asks
// for it, so a client (test, agent) is fully in control of time.
//
// Commands (addresses and data in hex, sizes in decimal):
//   status                      clock, seconds, PC, SR, sleeping, pending IRQs, Protection
//   regs                        D0-D7, A0-A7, PC, SR, USP, SSP, clock
//   run S                       run S emulated seconds
//   cycles N                    run N CPU cycles
//   until PC [S]                run until the next instruction is at PC (max S seconds, default 10)
//   step [N]                    execute N instructions (default 1), returns the next one disassembled
//   press K [K...] | hold K | release K | type TEXT | on | wait S | set hold|gap S
//                               input, as in scripts (script.h)
//   screen [gray]               LCD as base64: 1bpp 3840 bytes, or gray 0..12 per pixel
//   shot FILE [gray]            LCD to PNG
//   read ADDR LEN               memory as hex (no side effects)
//   write ADDR HEX              write bytes to RAM
//   load ADDR FILE              copy a raw file into RAM at ADDR
//   exec ADDR                   jump to ADDR (supervisor mode, interrupts masked)
//   dasm ADDR [N]               disassemble N instructions (default 8)
//   load_os FILE                build a flash image from a .9xu/.v2u OS file and reset
//   load_flash FILE             load a raw 4 MB flash image and reset
//   save_flash FILE             write the flash image
//   link SOCKET                 connect the link port to a VIRTUAL_LINK peer (link.h)
//   linkbyte HEX                queue bytes for the calculator's byte engine
//   linkstatus                  wires, pulls, byte counters, level 4 state
//   reset                       cold reset (flash and RAM kept)
//   log on|off                  I/O and exception log to the server's stdout
//   quit                        stop the server
//
// Reply: {"ok":true, ...} or {"ok":false,"error":"..."}
#pragma once

#include "v200.h"
#include "script.h"

#include <string>

namespace v200 {

class Server {
public:
    Server(Machine &m) : m(m), script(m) {}
    int serve(const std::string &socketPath);   // returns process exit code
    std::string handle(const std::string &line, bool &quit);

private:
    Machine &m;
    Script script;
};

} // namespace v200
