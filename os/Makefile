# v200os: build with `make` (needs m68k-elf-gcc, brew install m68k-elf-gcc).
# Output in ../build/os/: v200os.elf, v200os.bin, v200os.v2u, v200os.map

CROSS   ?= m68k-elf-
CC      := $(CROSS)gcc
OBJCOPY := $(CROSS)objcopy
SIZE    := $(CROSS)size

BUILD   := ../build/os
CFLAGS  := -mcpu=68000 -Os -std=c11 -ffreestanding -fno-common -fomit-frame-pointer \
           -ffunction-sections -fdata-sections -Wall -Wextra -Werror
LDFLAGS := -mcpu=68000 -nostdlib -T link.ld -Wl,--gc-sections -Wl,-Map=$(BUILD)/v200os.map

SRCS    := src/crt0.S src/gray_copy.S src/link_wire.S src/kernel.c src/console.c src/font.c src/kbd.c src/irq.c \
           src/lib.c src/gray.c src/link.c
OBJS    := $(patsubst src/%,$(BUILD)/%.o,$(SRCS))

all: $(BUILD)/v200os.v2u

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

$(BUILD):
	mkdir -p $@

clean:
	rm -rf $(BUILD)

.PHONY: all clean
