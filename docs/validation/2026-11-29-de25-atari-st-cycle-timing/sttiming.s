| sttiming.s: Atari ST cycle-timing boot sector (FES DE25 tier 1, ST piece 2).
| TOS runs an executable boot sector in supervisor mode. Each test counts
| loop iterations over 200 ticks of the 200 Hz system timer (_hz_200, MFP
| Timer C), so a count is a CPU-speed-per-second figure that includes the
| ST's bus wait states and the interrupt load. FRAME counts the REG loop
| over 50 VBLs instead (CPU against the video clock), and VBL5S counts VBLs
| over 1000 timer ticks (video against the MFP clock). The same disk runs on the
| DE10 core, the DE25 core and Hatari; equal counts mean equal timing.
	.text
	.globl	_start
_start:
	move.w	#0x2300,%sr
	bsr	sync			| settle 2 s after boot before pass 1
	add.l	#400,%d5
1:	cmp.l	0x4ba.w,%d5
	bhi.s	1b
	moveq	#3,%d4			| three passes
pass:
	lea	msg_p(%pc),%a3
	bsr	puts
	| R: 8 word reads from RAM per iteration
	lea	msg_r(%pc),%a3
	lea	0x20000,%a0
	bsr	t_read
	| O: 8 word reads from the TOS ROM per iteration
	lea	msg_o(%pc),%a3
	lea	0xfc0000,%a0
	bsr	t_read
	| N: register-only work (instruction fetch only)
	lea	msg_n(%pc),%a3
	bsr	t_reg
	| X: XBIOS Random() calls, which run TOS code from ROM
	lea	msg_x(%pc),%a3
	bsr	t_xbios
	| F: register loop iterations over 50 VBLs (CPU against the video clock)
	lea	msg_f(%pc),%a3
	bsr	t_frame
	| V: VBLs (_frclock) over 1000 ticks (5 s)
	lea	msg_v(%pc),%a3
	bsr	sync
	move.l	0x466.w,%d2
	add.l	#1000,%d5
1:	cmp.l	0x4ba.w,%d5
	bhi.s	1b
	move.l	0x466.w,%d7
	sub.l	%d2,%d7
	bsr	report
	subq.w	#1,%d4
	bne	pass
	lea	msg_end(%pc),%a3
	bsr	puts
halt:	bra.s	halt

| sync: wait for a fresh _hz_200 tick; d5 = that tick
sync:	move.l	0x4ba.w,%d6
1:	move.l	0x4ba.w,%d5
	cmp.l	%d5,%d6
	beq.s	1b
	rts

t_read:	bsr	sync
	add.l	#200,%d5
	moveq	#0,%d7
1:	move.w	(%a0),%d0
	move.w	(%a0),%d0
	move.w	(%a0),%d0
	move.w	(%a0),%d0
	move.w	(%a0),%d0
	move.w	(%a0),%d0
	move.w	(%a0),%d0
	move.w	(%a0),%d0
	addq.l	#1,%d7
	cmp.l	0x4ba.w,%d5
	bhi.s	1b
	bra	report

t_reg:	bsr	sync
	add.l	#200,%d5
	moveq	#0,%d7
1:	mulu	%d0,%d0
	ror.l	#8,%d1
	ror.l	#8,%d1
	addq.l	#1,%d7
	cmp.l	0x4ba.w,%d5
	bhi.s	1b
	bra	report

t_frame: move.l	0x466.w,%d6
1:	move.l	0x466.w,%d5
	cmp.l	%d5,%d6
	beq.s	1b
	add.l	#50,%d5
	moveq	#0,%d7
1:	mulu	%d0,%d0
	ror.l	#8,%d1
	ror.l	#8,%d1
	addq.l	#1,%d7
	cmp.l	0x466.w,%d5
	bhi.s	1b
	bra	report

t_xbios: bsr	sync
	add.l	#200,%d5
	moveq	#0,%d7
1:	move.w	#17,-(%sp)
	trap	#14
	addq.l	#2,%sp
	addq.l	#1,%d7
	cmp.l	0x4ba.w,%d5
	bhi.s	1b
	| fall through

| report: print label (a3), then d7 in decimal, then CR LF
report:	bsr	puts
	lea	pow10(%pc),%a2
	moveq	#6,%d3			| 7 digits
2:	move.l	(%a2)+,%d1
	moveq	#'0',%d0
3:	cmp.l	%d1,%d7
	bcs.s	4f
	sub.l	%d1,%d7
	addq.b	#1,%d0
	bra.s	3b
4:	bsr	putc
	dbra	%d3,2b
	lea	msg_nl(%pc),%a3
	bra	puts

| puts: zero-terminated string at a3
puts:	moveq	#0,%d0
	move.b	(%a3)+,%d0
	beq.s	1f
	bsr	putc
	bra.s	puts
1:	rts

| putc: BIOS Bconout(2, d0)
putc:	movem.l	%d0-%d2/%a0-%a2,-(%sp)
	move.w	%d0,-(%sp)
	move.w	#2,-(%sp)
	move.w	#3,-(%sp)
	trap	#13
	addq.l	#6,%sp
	movem.l	(%sp)+,%d0-%d2/%a0-%a2
	rts

	.even
pow10:	.long	1000000,100000,10000,1000,100,10,1
msg_p:	.asciz	"\r\nFES ST TIMING\r\n"
msg_r:	.asciz	"RAM  "
msg_o:	.asciz	"ROM  "
msg_n:	.asciz	"REG  "
msg_x:	.asciz	"XBIOS "
msg_f:	.asciz	"FRAME "
msg_v:	.asciz	"VBL5S "
msg_nl:	.asciz	"\r\n"
msg_end: .asciz	"DONE\r\n"
