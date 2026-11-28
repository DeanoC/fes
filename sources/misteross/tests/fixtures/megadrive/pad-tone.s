| SPDX-License-Identifier: CC0-1.0
| DE10 compatibility trial. Idle is blue and silent. Hold Right for red and a tone.
        .org 0
        .long 0x00ffff00,reset
        .rept 62
        .long halt
        .endr
        .ascii "SEGA MEGA DRIVE "
        .ascii "(C)FES 2026.NOV "
        .org 0x120
        .ascii "PAD AND PSG TEST"
        .org 0x150
        .ascii "PAD AND PSG TEST"
        .org 0x180
        .ascii "GM 00000000-00"
        .word 0
        .ascii "J"
        .org 0x1a0
        .long 0,0x3fff,0xff0000,0xffffff
        .org 0x1f0
        .ascii "JUE"
        .org 0x200
reset:  move.w #0x2700,%sr
        | Take the shared bus before the sound CPU can execute power-on RAM.
        move.w #0x0100,0xa11100
        move.w #0x0100,0xa11200
wait_z: btst #0,0xa11100
        bne.s wait_z
        move.b 0xa10001,%d0
        andi.b #15,%d0
        beq.s setup
        move.l #0x53454741,0xa14000
setup:  lea 0xc00004,%a0
        lea 0xc00000,%a1
        move.w (%a0),%d0
        lea vdp_regs(%pc),%a2
        moveq #23,%d0
regs:   move.w (%a2)+,(%a0)
        dbra %d0,regs
        | Set all palette entries when the button changes. Every tile and
        | sprite then uses the same color, regardless of power-on VRAM.
        move.w #0x8144,(%a0)
        move.b #0x40,0xa10009
        move.b #0x40,0xa10003
        lea 0xc00011,%a2
        moveq #-1,%d2
poll:   moveq #0,%d0
        move.b 0xa10003,%d0
        andi.b #8,%d0
        cmp.b %d2,%d0
        beq.s poll
        move.b %d0,%d2
        move.w #0xe00,%d1
        moveq #0x1f,%d3
        tst.b %d0
        bne.s paint
        move.w #0x00e,%d1
        moveq #0x14,%d3
paint:  move.l #0xc0000000,(%a0)
        moveq #63,%d0
color:  move.w %d1,(%a1)
        dbra %d0,color
        move.b #0x8e,(%a2)
        move.b #0x0f,(%a2)
        ori.b #0x80,%d3
        move.b %d3,(%a2)
        bra.s poll
halt:   bra.s halt
vdp_regs:
        .word 0x8004,0x8104,0x8230,0x833c,0x8407,0x8578,0x8600,0x8700
        .word 0x8800,0x8900,0x8aff,0x8b00,0x8c81,0x8d3f,0x8e00,0x8f02
        .word 0x9001,0x9100,0x9200,0x9300,0x9400,0x9500,0x9600,0x9700
        .org 0x4000
