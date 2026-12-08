; Minimal stand-in BIOS for headless rendering of selectgame (NOT the Philips BIOS).
; Implements only the entry points used by the menu, at their real addresses.
	cpu 8048

	org 0
	jmp boot
	nop
	jmp 0402h		; 003 external IRQ -> cart vector
	nop
	nop
	jmp 0404h		; 007 timer IRQ -> cart vector

	org 009h		; irq
irq	sel rb1
	mov r7,a
	in a,p1
	mov r6,a
	orl p1,#07ch
	anl p1,#0b7h		; VDC read/write
	mov r0,#0a1h
	movx a,@r0		; status (acks IRQ)
	jb3 isvbl
	jmp irqout
isvbl	jmp 0406h		; cart vsync handler, returns via 0030h

	org 030h
	mov @r0,a		; collision byte
	inc r5			; frame counter (rb1 r5)
irqout	mov a,r6
	outl p1,a
	mov a,r7
	retr

boot	dis i
	jmp 0400h
initb	call 0E7h
	mov r0,#0a0h
	clr a
	movx @r0,a
	mov r0,#0
clrv	clr a
	movx @r0,a
	inc r0
	mov a,r0
	xrl a,#0a0h
	jnz clrv
	en i
	ret

	org 0E7h		; vdcenable
	orl p1,#07ch
	anl p1,#0b7h
	ret
	org 0ECh		; extramenable
	orl p1,#07ch
	anl p1,#0afh
	ret
	org 0F1h		; init
	jmp initb
	org 11Ch		; gfxoff
	call 0E7h
	mov r0,#0a0h
	movx a,@r0
	anl a,#0d7h
	movx @r0,a
	ret
	org 127h		; gfxon
	call 0E7h
	mov r0,#0a0h
	movx a,@r0
	orl a,#028h
	movx @r0,a
	ret

	org 176h		; waitvsync
	clr f1
wv	jf1 wvout
	jmp wv
wvout	ret

	org 1A2h		; playsound
	ret

	org 38Fh		; getjoystick r1=0/1 -> r2 x, r3 y, F0 fire
	in a,p2
	anl a,#0f8h
	orl a,r1
	outl p2,a
	anl p1,#0fbh
	ins a,bus
	orl p1,#004h
	cpl a
	clr f0
	jb4 gjf
	jmp gjn
gjf	cpl f0
gjn	mov r2,#0
	mov r3,#0
	jb1 gjr
	jb3 gjl
	jmp gjy
gjr	mov r2,#1
	jmp gjy
gjl	mov r2,#0ffh
gjy	jb0 gju
	jb2 gjd
	ret
gju	mov r3,#0ffh
	ret
gjd	mov r3,#1
	ret

	org 200h		; printchar body
pc0	mov a,r4
	movx @r0,a		; Y
	inc r0
	mov a,r3
	movx @r0,a		; X
	inc r0
	mov a,r4
	clr c
	rrc a			; y/2
	cpl a
	inc a			; -(y/2)
	mov r7,a
	mov a,r5
	rl a
	rl a
	rl a			; char*8 low (char<64)
	anl a,#0f8h
	add a,r7
	movx @r0,a		; ptr low
	inc r0
	; bit8 = (char>=32) + carry - 1(borrow) ... compute high bit
	mov a,r5
	anl a,#020h
	jz pch0
	mov a,#1
pch0	addc a,#0ffh		; + carry - 1
	anl a,#1
	orl a,r6
	movx @r0,a		; colour | ptr8
	inc r0
	mov a,r3
	add a,#8
	mov r3,a
	ret
	org 3EAh
	jmp pc0
