| void gray_copy(const void *plane): copy 3840 bytes into the LCD window at
| $4C00 (the HW2 LCD controller snoops those writes). 80 x 48 bytes with movem:
| about 18,000 cycles (1.5 ms at 12 MHz).
        .text
        .globl  gray_copy
gray_copy:
        movem.l %d2-%d7/%a2-%a6,-(%sp)          | 11 callee-saved registers
        move.l  48(%sp),%a0                     | argument (after 44 + 4 bytes)
        lea     0x4C00,%a1
        moveq   #79,%d0
1:      movem.l (%a0)+,%d1-%d7/%a2-%a6         | 12 registers = 48 bytes
        movem.l %d1-%d7/%a2-%a6,(%a1)
        lea     48(%a1),%a1
        dbf     %d0,1b
        movem.l (%sp)+,%d2-%d7/%a2-%a6
        rts
