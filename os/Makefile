# v200os: build with `make` (needs m68k-elf-gcc, brew install m68k-elf-gcc).
# Output in ../build/os/: v200os.elf, v200os.bin, v200os.v2u, v200os.map
# Programs (apps/*.c) in ../build/apps/*.v2x, see src/api.h and tools/mkv2x.py.

CROSS   ?= m68k-elf-
CC      := $(CROSS)gcc
OBJCOPY := $(CROSS)objcopy
SIZE    := $(CROSS)size

BUILD   := ../build/os
CFLAGS  := -mcpu=68000 -Os -std=c11 -ffreestanding -fno-common -fomit-frame-pointer \
           -ffunction-sections -fdata-sections -Wall -Wextra -Werror
LDFLAGS := -mcpu=68000 -nostdlib -T link.ld -Wl,--gc-sections -Wl,-Map=$(BUILD)/v200os.map

SRCS    := src/crt0.S src/gray_copy.S src/link_wire.S src/kernel.c src/console.c src/font.c src/font4x6.c src/kbd.c src/irq.c \
           src/lib.c src/gray.c src/link.c src/file.c src/exec.c src/rtc.c src/flash.c src/flashfs.c src/ramfs.c src/vfs.c \
           src/applets.c src/shell.c src/vi.c src/as68k.c src/cc.c
OBJS    := $(patsubst src/%,$(BUILD)/%.o,$(SRCS))

APPBUILD := ../build/apps
APPS    := $(patsubst apps/%.c,$(APPBUILD)/%.v2x,$(wildcard apps/*.c))
APPLD   := -mcpu=68000 -nostdlib -T apps/app.ld -Wl,--gc-sections -Wl,--no-warn-rwx-segments

all: $(BUILD)/v200os.v2u $(APPS)

src/font.c: tools/font5x7.txt tools/genfont.py
	python3 tools/genfont.py

$(BUILD)/%.c.o: src/%.c src/*.h | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/%.S.o: src/%.S | $(BUILD)
	$(CC) -mcpu=68000 -c $< -o $@

$(BUILD)/v200os.elf: $(OBJS) link.ld
	$(CC) $(LDFLAGS) $(OBJS) -lgcc -o $@
	$(SIZE) $@

$(BUILD)/v200os.bin: $(BUILD)/v200os.elf
	$(OBJCOPY) -O binary $< $@

$(BUILD)/v200os.v2u: $(BUILD)/v200os.bin tools/mkv2u.py
	python3 tools/mkv2u.py $< $@

# Each program is linked at three addresses; mkv2x.py finds the fixups.
$(APPBUILD)/%.o: apps/%.c src/api.h | $(APPBUILD)
	$(CC) $(CFLAGS) -Isrc -c $< -o $@

$(APPBUILD)/lib.o: src/lib.c src/lib.h | $(APPBUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(APPBUILD)/%.v2x: $(APPBUILD)/%.o $(APPBUILD)/lib.o apps/app.ld ../tools/mkv2x.py
	$(CC) $(APPLD) -Wl,-Ttext=0x0 $< $(APPBUILD)/lib.o -lgcc -o $(APPBUILD)/$*.0.elf
	$(CC) $(APPLD) -Wl,-Ttext=0x10000 $< $(APPBUILD)/lib.o -lgcc -o $(APPBUILD)/$*.1.elf
	$(CC) $(APPLD) -Wl,-Ttext=0x20000 $< $(APPBUILD)/lib.o -lgcc -o $(APPBUILD)/$*.2.elf
	python3 ../tools/mkv2x.py $@ $(APPBUILD)/$*.0.elf $(APPBUILD)/$*.1.elf $(APPBUILD)/$*.2.elf

$(BUILD) $(APPBUILD):
	mkdir -p $@

clean:
	rm -rf $(BUILD) $(APPBUILD)

.SECONDARY:
.PHONY: all clean
