| Boot code and vector table for the TI Voyage 200 (HW2).
|
| The OS image is linked at $212088: the vector table comes first (the TI
| boot code, or the emulator's image builder, takes the reset SSP/PC from
| here), then this boot code. The Protection unlock below only works from
| $212000-$217FFF, so this file must stay at the start of the image.

        .section .vectors,"a"
        .globl  _vectors
_vectors:
        .long   _stack_top              | 0  reset SSP
        .long   _start                  | 1  reset PC
        .irp    n,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24
        .long   exc_\n
        .endr
        .long   irq1_handler            | 25 auto-int 1: 256 Hz tick
        .long   irq2_handler            | 26 auto-int 2: keyboard
        .long   irq3_handler            | 27 auto-int 3: 1 Hz
        .long   irq4_handler            | 28 auto-int 4: link
        .long   irq5_handler            | 29 auto-int 5: programmable timer
        .long   irq6_entry              | 30 auto-int 6: ON key
        .long   irq7_handler            | 31 auto-int 7: vector table write
        .irp    n,32,33,34,35,36,37,38,39,40,41,42,43,44,45,46,47,48,49,50,51,52,53,54,55,56,57,58,59,60,61,62,63
        .long   exc_\n
        .endr

        .section .text.boot,"ax"
        .globl  _start
_start:
        bclr    #1,0x70001D             | screen off first (as TI and PedroM do)
        move.w  #0x2700,%sr
        lea     _stack_top,%sp
        moveq   #0,%d0
        lea     0x600000,%a5
        lea     0x700000,%a6
        move.b  %d0,0x15(%a5)           | timers and OSC2 off while we set up
        move.b  %d0,1(%a5)              | $600001: vector table write protect off

        | Unlock the Protection (stealth I/O write at $1C0000-$1FFFFF, preceded
        | by this exact pattern, from the OS's first 24 KB of flash).
        lea     0x1C5EA4,%a0
        nop
        nop
        nop
        move.w  #0x2700,%sr
        move.w  %d0,(%a0)

        move.w  #0x003F,0x700012        | code may run from all of flash
        move.l  %d0,0x700000            | and from every RAM page
        move.l  %d0,0x700004
        ori.b   #7,0x1F(%a6)            | OSC2 and RTC domain on

        | Lock it again: flash writes and these ports stay protected.
        nop
        nop
        nop
        move.w  #0x2700,%sr
        move.w  (%a0),%d0
        moveq   #0,%d0

        move.b  #0xFF,3(%a5)            | no bus wait states
        move.b  %d0,0x0C(%a5)           | link port: no interrupts
        move.w  #0x3180,0x12(%a5)       | LCD: 30 bytes per row, 128 rows
        move.b  %d0,0x17(%a6)           | LCD window at $4C00
        move.b  #0x21,0x1C(%a5)         | LCD row sync
        move.w  #0x03FF,0x18(%a5)       | keyboard: no row selected (we poll)

        | Clear all 256 KB of RAM (this also blanks the LCD window).
        suba.l  %a0,%a0
        move.w  #0xFFFF,%d0
1:      clr.l   (%a0)+
        dbf     %d0,1b

        | Vector table to RAM ($000000-$0000FF).
        lea     _vectors,%a0
        suba.l  %a1,%a1
        moveq   #63,%d0
2:      move.l  (%a0)+,(%a1)+
        dbf     %d0,2b

        | Initialised data from flash to RAM (.bss is already zero).
        lea     _data_load,%a0
        lea     _data_start,%a1
        lea     _data_end,%a2
3:      cmpa.l  %a2,%a1
        bcc.s   4f
        move.w  (%a0)+,(%a1)+
        bra.s   3b
4:
        move.w  #0xFFFF,0x1A(%a5)       | acknowledge AI6 and AI2
        move.b  #0x1F,0x15(%a5)         | OSC2 on, LCD on, $600017 timer on, AI3 (1 Hz) on
        jsr     kmain
5:      stop    #0x2700
        bra.s   5b

| Every unexpected exception: push the vector number, show the crash screen.
        .irp    n,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,32,33,34,35,36,37,38,39,40,41,42,43,44,45,46,47,48,49,50,51,52,53,54,55,56,57,58,59,60,61,62,63
exc_\n:
        move.w  #\n,-(%sp)
        bra     exc_common
        .endr

exc_common:
        move.w  #0x2700,%sr
        move.l  %sp,-(%sp)              | argument: pointer to vector number + frame
        jsr     fatal_exception
6:      stop    #0x2700
        bra.s   6b

| ON key (auto-int 6): if a V2X program is running, rewrite the exception
| frame so RTE unwinds through exec_abort back to the shell.
        .globl  irq6_entry
irq6_entry:
        move.b  #1,on_pressed
        clr.b   0x60001A                | ack AI6 (byte write)
        tst.b   exec_running
        beq.s   1f
        clr.b   exec_running
        move.w  #0x2000,(%sp)           | supervisor, interrupts on
        move.l  #exec_abort,2(%sp)
1:      rte

| Minimal setjmp/longjmp for exec_run unwind. Buffer: 13 longs (pc + d2-d7/a2-a7).
        .globl  v2_setjmp
v2_setjmp:
        move.l  4(%sp),%a0
        move.l  (%sp),(%a0)
        movem.l %d2-%d7/%a2-%a7,4(%a0)
        moveq   #0,%d0
        rts

        .globl  v2_longjmp
v2_longjmp:
        move.l  4(%sp),%a0
        move.l  8(%sp),%d0
        bne.s   1f
        moveq   #1,%d0
1:      movem.l 4(%a0),%d2-%d7/%a2-%a7
        move.l  (%a0),(%sp)
        rts

| HW2 flash Protection unlock/lock (must stay in .text.boot, $212000-$217FFF).
        .globl  flash_prot_unlock
flash_prot_unlock:
        lea     0x1C5EA4,%a0
        nop
        nop
        nop
        move.w  #0x2700,%sr
        move.w  %d0,(%a0)
        rts

        .globl  flash_prot_lock
flash_prot_lock:
        lea     0x1C5EA4,%a0
        nop
        nop
        nop
        move.w  #0x2700,%sr
        move.w  (%a0),%d0
        rts
