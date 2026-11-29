    ! The stock license stage transfers here after loading DIAG.BIN.
    .section .text
    .little
    mov.l entry,r0
    jmp @r0
    nop
    .balign 4
entry: .long 0x8c010000
