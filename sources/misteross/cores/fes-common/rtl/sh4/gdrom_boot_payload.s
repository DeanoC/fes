    ! Original diagnostic program loaded from the disc filesystem by the BIOS.
    .section .text
    .little
_start:
    mov.l signature_addr,r1
    mov.l signature,r0
    mov.l r0,@r1
halt:
    bra halt
    nop
    .balign 4
signature_addr: .long 0xac040000
signature:      .long 0x46455344
    .org 3072
    .long 0x25dc0011
