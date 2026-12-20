// Link port (2.5 mm jack): byte engine $60000C/D/F and direct wire access
// $60000E (J89hw), plus VIRTUAL_LINK, a lockstep connection to a peer process
// that plays the device on the other end of the cable (e.g. an ESP32 mock).
//
// Wires: D0 = tip/red, D1 = ring/white, open drain. A wire is low ("pulled")
// if either side pulls it. $60000E:1-0 are the calculator's pulls, :3-2 read
// the live wire state (1 = low).
//
// Byte engine: the calculator writes a byte to $60000F; it is handed to the
// peer as a whole byte after BYTE_CYCLES (no wire-level D-Bus simulation).
// Bytes from the peer are queued and presented one at a time in $60000F.
// Without a peer a transmitted byte times out with an error, as a real
// unconnected calculator does (unless the timeout is disabled, $60000C:5).
//
// Interrupt level 4 is level-sensitive: asserted while any enabled condition
// in $60000C:3-0 matches the status in $60000D (error, activity, TX empty,
// RX full), unless the engine is disabled ($60000C:6).
//
// Peer protocol (text lines over a Unix socket; the emulator connects to the
// peer, sends one message and waits for exactly one reply):
//   emulator -> peer   H <t> <pulls>     hello, calculator pulls at time t
//                      W <t> <pulls>     calculator changed its wire pulls
//                      B <t> <hex byte>  byte engine sent a byte
//                      T <t>             wake-up the peer asked for
//   peer -> emulator   <pulls> <next> [<hex bytes>]
//     pulls  the peer's wire pulls (bit 0 D0, bit 1 D1)
//     next   absolute time of the next wake-up, or -1 (the emulator still
//            wakes the peer every POLL_CYCLES so it can start talking any time)
//     bytes  optional, delivered to the calculator's byte engine
// t is in CPU cycles (12 MHz nominal) since the last reset.
#pragma once

#include <cstdint>
#include <deque>
#include <string>

namespace v200 {

class Link {
public:
    static constexpr int64_t BYTE_CYCLES = 1200;          // ~10 KB/s, unverified
    static constexpr int64_t TIMEOUT_CYCLES = 6'000'000;  // ~0.5 s, unverified
    static constexpr int64_t POLL_CYCLES = 12'000;        // peer woken at least every 1 ms

    ~Link();
    bool connect(const std::string &socketPath, int64_t now, std::string &error);
    bool connected() const { return fd >= 0; }
    void reset();

    uint8_t read(uint32_t reg, int64_t now);
    void write(uint32_t reg, uint8_t val, int64_t now);
    void advance(int64_t now);                 // timers and peer wake-ups
    int64_t nextEvent(int64_t now) const;      // cycles until the next link event, or -1
    bool irq() const;                          // level 4 asserted

    // Host-side access without a peer (tests, server commands)
    void injectByte(uint8_t b);
    void setPeerPulls(uint8_t pulls) { peerPulls = pulls & 3; activity = true; }
    uint8_t calcPulls() const { return calcPull; }
    uint8_t wires() const { return uint8_t((calcPull | peerPulls) & 3); }

    // Statistics
    uint64_t bytesSent = 0, bytesReceived = 0, wireChanges = 0, peerMessages = 0;

private:
    int fd = -1;
    std::string inbuf;
    uint8_t ctrl = 0x8D;        // $60000C
    uint8_t calcPull = 0;       // $60000E:1-0
    uint8_t peerPulls = 0;
    bool txEmpty = true, rxFull = false, error = false, activity = false;
    uint8_t rxByte = 0, txByte = 0;
    std::deque<uint8_t> rxQueue;
    int64_t txDoneAt = -1;      // byte leaves at this time
    int64_t txTimeoutAt = -1;   // no peer: error at this time
    int64_t peerWake = -1;
    int64_t lastNow = -1;

    bool engineEnabled() const { return !(ctrl & 0x40); }
    void exchange(const std::string &msg);
    void deliverNext();
};

} // namespace v200
