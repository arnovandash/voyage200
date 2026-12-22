| V2L wire mode inner loops: TI's 4-step bit handshake on $60000E, polled.
| Each wait gives up after 65536 polls (about 0.12 s at 12 MHz).
|
| $60000E write :1 pull ring, :0 pull tip;  read :3 ring low, :2 tip low.

        .text

| int wire_send_asm(uint8_t b): 0, or -1 on timeout
        .globl  wire_send_asm
wire_send_asm:
        movem.l %d2-%d4,-(%sp)
        move.l  16(%sp),%d2             | the byte (int argument)
        lea     0x60000E,%a0
        moveq   #7,%d3
.Lsbit: moveq   #1,%d0                  | bit 0: pull tip
        lsr.b   #1,%d2
        bcc.s   1f
        moveq   #2,%d0                  | bit 1: pull ring
1:      move.b  %d0,(%a0)
        move.w  #0xFFFF,%d4
2:      move.b  (%a0),%d1               | wait for the acknowledge (both low)
        and.b   #0x0C,%d1
        cmp.b   #0x0C,%d1
        dbeq    %d4,2b
        bne.s   .Lsfail
        move.b  #0,(%a0)                | release
        move.w  #0xFFFF,%d4
3:      move.b  (%a0),%d1               | wait until both are high
        and.b   #0x0C,%d1
        dbeq    %d4,3b
        bne.s   .Lsfail
        dbf     %d3,.Lsbit
        moveq   #0,%d0
        bra.s   .Lsout
.Lsfail:
        move.b  #0,(%a0)
        moveq   #-1,%d0
.Lsout: movem.l (%sp)+,%d2-%d4
        rts

| int wire_recv_asm(void): the byte, -1 if nothing arrived (safe to retry),
| -2 timeout inside a byte, -3 abort (both lines low)
        .globl  wire_recv_asm
wire_recv_asm:
        movem.l %d2-%d5,-(%sp)
        lea     0x60000E,%a0
        moveq   #0,%d2                  | the byte, filled from the top (LSB first)
        moveq   #7,%d3
        moveq   #-1,%d0                 | error code until the first bit starts
.Lrbit: move.w  #0xFFFF,%d4
1:      move.b  (%a0),%d1               | wait for the sender
        and.b   #0x0C,%d1
        dbne    %d4,1b
        beq.s   .Lrfail
        cmp.b   #0x0C,%d1
        beq.s   .Lrabort
        moveq   #-2,%d0
        lsr.b   #1,%d2
        btst    #3,%d1
        beq.s   2f
        or.b    #0x80,%d2               | ring low: a 1
        move.b  #1,(%a0)                | acknowledge on tip
        moveq   #0x08,%d5               | then wait for ring to go high
        bra.s   3f
2:      move.b  #2,(%a0)                | tip low: a 0, acknowledge on ring
        moveq   #0x04,%d5               | then wait for tip to go high
3:      move.w  #0xFFFF,%d4
4:      move.b  (%a0),%d1
        and.b   %d5,%d1
        dbeq    %d4,4b
        bne.s   .Lrfail
        move.b  #0,(%a0)                | release the acknowledge
        dbf     %d3,.Lrbit
        moveq   #0,%d0
        move.b  %d2,%d0
        bra.s   .Lrout
.Lrabort:
        moveq   #-3,%d0
.Lrfail:
        move.b  #0,(%a0)
.Lrout: movem.l (%sp)+,%d2-%d5
        rts
