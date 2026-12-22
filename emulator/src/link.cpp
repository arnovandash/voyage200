#include "link.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <sstream>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace v200 {

Link::~Link()
{
    if (fd >= 0) close(fd);
}

void Link::reset()
{
    ctrl = 0x8D;
    calcPull = 0;
    txEmpty = true; rxFull = false; error = false; activity = false;
    rxQueue.clear();
    txDoneAt = txTimeoutAt = -1;
    if (fd >= 0) exchange("H 0 0");
}

bool Link::connect(const std::string &path, int64_t now, std::string &err)
{
    if (fd >= 0) { close(fd); fd = -1; }     // replace an earlier peer
    inbuf.clear();
    peerPulls = 0;
    peerWake = -1;
    fd = socket(AF_UNIX, SOCK_STREAM, 0);
    sockaddr_un addr {};
    addr.sun_family = AF_UNIX;
    if (path.size() >= sizeof addr.sun_path) { err = "socket path too long"; return false; }
    std::strcpy(addr.sun_path, path.c_str());
    if (fd < 0 || ::connect(fd, reinterpret_cast<sockaddr *>(&addr), sizeof addr) < 0) {
        err = "cannot connect to link peer at " + path;
        if (fd >= 0) close(fd);
        fd = -1;
        return false;
    }
    exchange("H " + std::to_string(now) + " " + std::to_string(calcPull));
    return true;
}

// Send one message, block for one reply: "<pulls> <next> [hex]".
void Link::exchange(const std::string &msg)
{
    if (fd < 0) return;
    std::string out = msg + "\n";
    if (::write(fd, out.data(), out.size()) < 0) { close(fd); fd = -1; return; }
    peerMessages++;
    size_t nl;
    while ((nl = inbuf.find('\n')) == std::string::npos) {
        char tmp[4096];
        ssize_t n = ::read(fd, tmp, sizeof tmp);
        if (n <= 0) { std::fprintf(stderr, "link: peer closed\n"); close(fd); fd = -1; return; }
        inbuf.append(tmp, size_t(n));
    }
    std::string line = inbuf.substr(0, nl);
    inbuf.erase(0, nl + 1);

    std::istringstream in(line);
    int pulls = 0;
    long long next = -1;
    std::string hex;
    in >> pulls >> next >> hex;
    uint8_t newPulls = uint8_t(pulls & 3);
    if (newPulls != peerPulls) activity = true;
    peerPulls = newPulls;
    peerWake = next;
    if (fd >= 0 && (lastNow < 0 || peerWake < 0 || peerWake > lastNow + POLL_CYCLES))
        peerWake = std::max<int64_t>(lastNow, 0) + POLL_CYCLES;
    for (size_t i = 0; i + 1 < hex.size(); i += 2)
        injectByte(uint8_t(std::stoul(hex.substr(i, 2), nullptr, 16)));
}

void Link::injectByte(uint8_t b)
{
    rxQueue.push_back(b);
    activity = true;
    deliverNext();
}

void Link::deliverNext()
{
    if (!rxFull && !rxQueue.empty() && engineEnabled()) {
        rxByte = rxQueue.front();
        rxQueue.pop_front();
        rxFull = true;
        bytesReceived++;
    }
}

void Link::advance(int64_t now)
{
    lastNow = now;
    if (txDoneAt >= 0 && now >= txDoneAt) {
        txDoneAt = -1;
        txEmpty = true;
        activity = true;
        bytesSent++;
        char m[48];
        std::snprintf(m, sizeof m, "B %lld %02X", (long long)now, txByte);
        exchange(m);
    }
    if (txTimeoutAt >= 0 && now >= txTimeoutAt) {
        txTimeoutAt = -1;
        error = true;
        txEmpty = true;
    }
    if (peerWake >= 0 && now >= peerWake) {
        peerWake = -1;
        exchange("T " + std::to_string(now));
    }
}

int64_t Link::nextEvent(int64_t now) const
{
    int64_t best = -1;
    for (int64_t t : { txDoneAt, txTimeoutAt, peerWake })
        if (t >= 0 && (best < 0 || t - now < best)) best = std::max<int64_t>(t - now, 1);
    return best;
}

bool Link::irq() const
{
    if (!engineEnabled()) return false;
    return ((ctrl & 0x08) && error) || ((ctrl & 0x04) && activity) ||
           ((ctrl & 0x02) && txEmpty) || ((ctrl & 0x01) && rxFull);
}

uint8_t Link::read(uint32_t reg, int64_t now)
{
    switch (reg) {
        case 0x0C:
            return ctrl;
        case 0x0D: {
            // :7 error, :6 TX empty, :5 RX full, :4 interrupt pending,
            // :3 link activity, :2 external activity, :1 "almost always set"
            uint8_t s = 0x02;
            if (error) s |= 0x80;
            if (txEmpty) s |= 0x40;
            if (rxFull) s |= 0x20;
            if (irq()) s |= 0x10;
            if (activity) s |= 0x0C;
            activity = false;               // reading acknowledges activity
            return s;
        }
        case 0x0E:
            return uint8_t(calcPull | (wires() << 2));
        case 0x0F: {
            uint8_t b = rxByte;
            rxFull = false;
            deliverNext();
            (void)now;
            return b;
        }
    }
    return 0;
}

void Link::write(uint32_t reg, uint8_t val, int64_t now)
{
    switch (reg) {
        case 0x0C:
            // $E0 then $8D resets the engine (AMS): LD+LTO clear errors and buffers
            if ((val & 0x60) == 0x60) {
                error = false;
                rxFull = false;
                rxQueue.clear();
                txEmpty = true;
                txDoneAt = txTimeoutAt = -1;
            }
            ctrl = val;
            deliverNext();
            break;
        case 0x0E: {
            uint8_t p = val & 3;
            if (p != calcPull) {
                calcPull = p;
                wireChanges++;
                exchange("W " + std::to_string(now) + " " + std::to_string(p));
            }
            break;
        }
        case 0x0F:
            if (!engineEnabled()) break;
            txByte = val;
            txEmpty = false;
            if (connected()) txDoneAt = now + BYTE_CYCLES;
            else if (!(ctrl & 0x20)) txTimeoutAt = now + TIMEOUT_CYCLES;
            break;
    }
}

} // namespace v200
