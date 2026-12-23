# ESP32-C3 companion

The link-port companion for the Voyage 200: an ESP32-C3 (single-core RISC-V, 160 MHz, 400 KB SRAM, Wi-Fi 4, BLE 5, native USB serial/JTAG) on the calculator's 2.5 mm link jack. Protocol: `../docs/link-protocol.md` (V2L over TI's own wire handshake).

## Mock (`mock/c3mock.py`)

Until the firmware exists, a Python mock plays the C3 on the emulator's VIRTUAL_LINK:

```sh
python3 esp32/mock/c3mock.py build/c3.sock -v            # SD card = esp32/mock/sd/
./build/emu/v200emu build/os/v200os.v2u --link build/c3.sock --serve build/v200.sock
```

It answers PING, INFO, LIST, READ, WRITE and DELETE (file names checked: no paths, no hidden files), at the wire level or the byte level (whichever the calculator uses). `--latency MIN_US MAX_US` delays each of its wire steps by a seeded random time, to model a C3 busy with Wi-Fi.

## Firmware

Not started. Plan: V2L files in the C3's own flash first (4 MB in the chip, about 1 to 2 MB left for files after the firmware), then the SPI microSD module, then a web page for uploading programs from a phone over Wi-Fi (Web Bluetooth as a later option). First needs: the calculator's link line voltage measured (the C3 is 3.3 V only), then the wire handshake on two GPIOs with the same packet code as the mock.
