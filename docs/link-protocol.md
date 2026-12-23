# V2L: Voyage 200 to ESP32-C3 link protocol

Status: draft, implemented in v200os (`os/src/link.c`) and the emulator mock (`esp32/mock/c3mock.py`). Nothing here has been checked on real hardware yet.

## Physical layer: TI's own wire protocol

Two open-drain lines on the 2.5 mm jack, tip (D0, red) and ring (D1, white), plus ground. Either side can pull a line low; a line is high only if neither side pulls it. One bit is sent with a four-step handshake (J89hw, "$60000E"):

1. The sender pulls **tip for a 0**, **ring for a 1**.
2. The receiver sees it and acknowledges by pulling **the other line**.
3. The sender sees both lines low and releases its line.
4. The receiver sees the sender's line high and releases its acknowledge.

Bytes go least significant bit first.

Both lines low for a long time (about 250 µs) means abort. Every step waits for the other side, so either side can be slow: a single-core ESP32-C3 busy with Wi-Fi only slows the transfer down, it cannot corrupt it.

**Turnaround.** Inside a packet the side that just released always waits for the other side, so delays are harmless. At the end of a request the device makes the next move (the first response bit) right after its own release, so: the device waits at least **50 µs** after releasing the last acknowledge before it starts the response, and the calculator sends the last request byte with interrupts masked so it sees that release in time. Without this, a calculator delayed by an interrupt at that moment misses the short high period and both sides wait forever.

This is exactly what the calculator's own link hardware speaks, so v200os can use either:

- **wire mode:** the 68000 drives the lines itself through `$60000E` (byte engine disabled with `$60000C` = `$60`);
- **engine mode:** the link hardware does the handshake, the 68000 moves whole bytes through `$60000F` and polls `$60000D`.

The C3 always works at the wire level, so it does not need to know which mode the calculator uses. (The emulator's byte engine passes whole bytes to the peer instead of simulating the wires, so the mock answers in the mode it is addressed in.)

The C3 is 3.3 V only. Measure the calculator's line voltage before connecting anything.

## Packets

The calculator always starts: it sends one request, then receives one response. The C3 never talks first.

```
request   56 'V' | cmd    | len (16-bit, big-endian) | payload | crc (16-bit, big-endian)
response  76 'v' | status | len (16-bit, big-endian) | payload | crc (16-bit, big-endian)
```

`crc` is CRC-16/CCITT-FALSE (polynomial `$1021`, initial value `$FFFF`) over everything after the magic byte and before the CRC. Payloads are at most 1024 bytes. `status` 0 means OK; otherwise the payload is an error message in ASCII.

| Status | Meaning |
|---|---|
| 0 | OK |
| 1 | unknown command |
| 2 | bad CRC |
| 3 | bad request (arguments) |
| 4 | not found |

## Commands

| Cmd | Name | Request payload | Response payload |
|---|---|---|---|
| `$01` | PING | any bytes | the same bytes |
| `$02` | INFO | none | ASCII description of the device |
| `$10` | LIST | none | one line per file: `name size\n` |
| `$11` | READ | offset (32-bit BE), length (16-bit BE, at most 1024), file name | the bytes read (shorter at the end of the file) |
| `$12` | WRITE | offset (32-bit BE), name length (8-bit), file name, data | the file's new size (32-bit BE) |
| `$13` | DELETE | file name | none |

**File names** are 1 to 32 characters from `A-Z a-z 0-9 _ - .`, not starting with `.`: no folders, so a name can never point outside the card. Anything else gets status 3.

**WRITE** at offset 0 creates or replaces the file; at offset equal to the file's size it appends; any other offset gets status 3. Longer files are written as a first WRITE at 0 and appends, at most 1024 bytes of payload per request (so 1019 bytes of data minus the name length).

**Programs** need no command of their own: the calculator READs a V2X file (`tools/mkv2x.py`) and loads it itself.

Planned: network commands and a memory monitor for remote debugging.
