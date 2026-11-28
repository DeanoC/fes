    .section .text
    .little
    .macro write address,value
    mov.l 1f,r1
    mov.l 2f,r0
    mov.l r0,@r1
    bra 3f
    nop
    .balign 4
1:  .long \address
2:  .long \value
3:
    .endm

    .macro check address,value
    mov.l 1f,r1
    mov.l @r1,r0
    mov.l 2f,r2
    cmp/eq r0,r2
    bt 3f
    .word 0xfffd
    .balign 4
1:  .long \address
2:  .long \value
3:
    .endm

_start:
    ! Two adjacent 64-bit-aperture words live in separate linear banks.
    write 0xa4000100,0x01234567
    write 0xa4000104,0x89abcdef
    check 0xa5000080,0x01234567
    check 0xa5400080,0x89abcdef

    ! A byte write through the second bank preserves neighbouring byte lanes.
    mov.l byte_address,r1
    mov #0x5a,r0
    mov.b r0,@r1
    check 0xa4000104,0x89ab5aef
    check 0xa4000100,0x01234567
    bra limit_checks
    nop
    .balign 4
byte_address: .long 0xa5400081

limit_checks:
    write 0xa57ffffc,0xc001d00d
    check 0xa47ffffc,0xc001d00d
    write 0xa4800000,0x0badfeed
    check 0xa5800000,0xffffffff
    check 0xa47ffffc,0xc001d00d
    .global pass
pass:
    bra pass
    nop
