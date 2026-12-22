/* Voyage 200 OS image.
 *
 * Flash: the OS data starts at $212000 with a $88-byte TI header (added by
 * tools/mkv2u.py); the linked image starts with the vector table at $212088.
 * RAM: $000000-$0000FF vectors (copied at boot), $4C00-$5BFF LCD window,
 * $5C00 up data and bss, stack at the top ($40000, growing down).
 */
OUTPUT_ARCH(m68k)
ENTRY(_start)

MEMORY
{
    FLASH (rx)  : ORIGIN = 0x212088, LENGTH = 0x400000 - 0x212088
    RAM   (rwx) : ORIGIN = 0x005C00, LENGTH = 0x040000 - 0x005C00
}

SECTIONS
{
    .text : {
        KEEP(*(.vectors))
        *(.text.boot)
        *(.text .text.*)
        *(.rodata .rodata.*)
        . = ALIGN(2);
    } > FLASH

    .data : {
        _data_start = .;
        *(.data .data.*)
        . = ALIGN(2);
        _data_end = .;
    } > RAM AT > FLASH
    _data_load = LOADADDR(.data);

    .bss (NOLOAD) : {
        _bss_start = .;
        *(.bss .bss.* COMMON)
        . = ALIGN(2);
        _bss_end = .;
    } > RAM

    _stack_top = 0x40000;
    _image_end = LOADADDR(.data) + SIZEOF(.data);

    /DISCARD/ : { *(.comment) *(.note*) }
}
