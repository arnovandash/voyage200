/* v200os program (V2X). Linked several times at different addresses
 * (-Ttext=0, 0x10000, 0x20000); tools/mkv2x.py compares the results to find
 * the absolute addresses the loader must fix up. Code, read-only data and data
 * form one image; bss follows it and is cleared by the loader. */
OUTPUT_ARCH(m68k)
ENTRY(v2x_main)

SECTIONS
{
    .text : {
        KEEP(*(.text.entry))
        *(.text .text.*)
        *(.rodata .rodata.*)
        *(.data .data.*)
        . = ALIGN(4);
    }
    .bss (NOLOAD) : {
        _bss_start = .;
        *(.bss .bss.* COMMON)
        . = ALIGN(4);
        _bss_end = .;
    }
    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
