/* SPDX-License-Identifier: MIT */
/* An 8086 DOS COM executable: sustained memory load and check.
 *
 * Tests every paragraph from 64 KiB above its own segment to the top of
 * conventional memory (PSP word 2). Each pass writes and reads back the
 * constants 0000h, FFFFh, 5555h and AAAAh with REP STOSW and REPE SCASW, then
 * an address-dependent word (offset XOR segment XOR a per-pass key) one word
 * at a time. After each pass it prints the pass count and the error count. A
 * key ends the run after the current pass, with FESMEM OK or FESMEM FAIL.
 */
.code16
.section .text
.global _start
_start:
    cld
    mov %cs, %ax
    add $0x1000, %ax
    mov %ax, base
    mov 0x0002, %ax
    mov %ax, top
    cmp base, %ax
    ja 1f
    mov $nomem, %dx
    mov $0x09, %ah
    int $0x21
    mov $0x4c02, %ax
    int $0x21
1:
    mov $banner, %dx
    mov $0x09, %ah
    int $0x21
    mov top, %ax
    sub base, %ax
    mov $6, %cl
    shr %cl, %ax                /* paragraphs / 64 = KiB */
    call print_dec
    mov $kib, %dx
    mov $0x09, %ah
    int $0x21

pass_loop:
    mov $patterns, %si
const_loop:
    lodsw
    mov %ax, pattern
    mov %si, patptr
    mov base, %bx
fill_c:
    call chunk                  /* ES = BX, CX = words */
    mov pattern, %ax
    xor %di, %di
    rep stosw
    add $0x1000, %bx
    cmp top, %bx
    jb fill_c
    mov base, %bx
check_c:
    call chunk
    mov pattern, %ax
    xor %di, %di
2:  repe scasw
    je 3f
    call error
    jcxz 3f
    jmp 2b
3:  add $0x1000, %bx
    cmp top, %bx
    jb check_c
    mov patptr, %si
    cmp $patterns_end, %si
    jb const_loop

    addw $0x1357, key
    mov base, %bx
fill_a:
    call chunk
    mov %bx, %dx
    xor key, %dx
    xor %di, %di
4:  mov %di, %ax
    xor %dx, %ax
    stosw
    loop 4b
    add $0x1000, %bx
    cmp top, %bx
    jb fill_a
    mov base, %bx
check_a:
    call chunk
    mov %bx, %dx
    xor key, %dx
    xor %di, %di
5:  mov %di, %ax
    xor %dx, %ax
    scasw
    je 6f
    call error
6:  loop 5b
    add $0x1000, %bx
    cmp top, %bx
    jb check_a

    incw passes
    mov $passmsg, %dx
    mov $0x09, %ah
    int $0x21
    mov passes, %ax
    call print_dec
    mov $errmsg, %dx
    mov $0x09, %ah
    int $0x21
    call print_errors
    mov $crlf, %dx
    mov $0x09, %ah
    int $0x21
    mov $0x01, %ah
    int $0x16
    jnz done
    jmp pass_loop

done:
    xor %ah, %ah
    int $0x16
    mov $donemsg, %dx
    mov $0x09, %ah
    int $0x21
    mov passes, %ax
    call print_dec
    mov $errmsg, %dx
    mov $0x09, %ah
    int $0x21
    call print_errors
    mov errlo, %ax
    or errhi, %ax
    jnz 7f
    mov $okmsg, %dx
    mov $0x09, %ah
    int $0x21
    mov $0x4c00, %ax
    int $0x21
7:  mov $failmsg, %dx
    mov $0x09, %ah
    int $0x21
    mov $0x4c01, %ax
    int $0x21

/* ES = BX; CX = words in this chunk (32 KiW, or what is left below top). */
chunk:
    mov %bx, %es
    mov top, %cx
    sub %bx, %cx
    cmp $0x1000, %cx
    jb 8f
    mov $0x8000, %cx
    ret
8:  shl %cx
    shl %cx
    shl %cx
    ret

error:
    addw $1, errlo
    adcw $0, errhi
    ret

print_errors:
    cmpw $0, errhi
    je 9f
    mov $many, %dx
    mov $0x09, %ah
    int $0x21
    ret
9:  mov errlo, %ax
    /* fall through */

/* Print AX as five decimal digits. */
print_dec:
    mov $digits_end, %di
    mov $5, %cx
    mov $10, %bx
10: xor %dx, %dx
    div %bx
    add $'0', %dl
    dec %di
    mov %dl, (%di)
    loop 10b
    mov $digits, %dx
    mov $0x09, %ah
    int $0x21
    ret

banner:  .ascii "\r\nFESMEM SDRAM LOAD TEST, KEY STOPS\r\nTESTING $"
kib:     .ascii " KB\r\n$"
passmsg: .ascii "FESMEM PASS $"
donemsg: .ascii "\r\nFESMEM DONE PASSES $"
errmsg:  .ascii " ERRORS $"
many:    .ascii "MANY$"
crlf:    .ascii "\r\n$"
okmsg:   .ascii "\r\nFESMEM OK\r\n$"
failmsg: .ascii "\r\nFESMEM FAIL\r\n$"
nomem:   .ascii "\r\nFESMEM NO MEMORY\r\n$"
digits:  .ascii "00000"
digits_end: .ascii "$"
patterns: .word 0x0000, 0xffff, 0x5555, 0xaaaa
patterns_end:
.balign 2
base:    .word 0
top:     .word 0
pattern: .word 0
patptr:  .word 0
key:     .word 0
passes:  .word 0
errlo:   .word 0
errhi:   .word 0
