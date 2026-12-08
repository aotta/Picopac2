; ---------------------------------------------------------------------------
; PicoPAC 2 - selectgame menu, main bank (file bank 1, P10=1)
; (c) 2026 A. Ottaviani - rewritten from text-engine V31
;
; Screen: 8 rows x 16 chars drawn with the 4 quads, re-programmed for every row
; ("racing the beam"). Each row is now synchronised to the real beam position
; (VDC scanline register A4) instead of counted HBLANK delays, the object
; registers are only written while the row above has finished and the row
; below has not started yet, and the characters use the normal 7-row pointer.
;
; File names are not stored in this ROM any more: the PicoPAC serves them in a
; 256-byte window page (0B00h-0BFFh) that it rewrites on request.
;
; Protocol (extram writes with P14 low, captured by the PicoPAC):
;   FDh = page number, then FCh = token (1..255)  -> PicoPAC fills the window and
;                                                   copies the token to w_ready
;   FEh = entry number (1-based), FFh = AAh       -> entry selected (file or folder)
;   FFh = 00h right after, so later writes do not re-trigger
; ---------------------------------------------------------------------------

	cpu	8048
	mbsafe
	include	"g7000.h"

; internal RAM
buf		equ	020h	; 16 bytes: row characters (char*4 - Y/4)
v_exptr		equ	030h	; extram pointer saved across a row
v_line		equ	031h	; selected line 0..7
v_page		equ	032h	; current page 0..31
v_prev		equ	033h	; last joystick state
v_rep		equ	034h	; auto-repeat counter
v_nfiles	equ	035h	; number of entries (0..255)
v_dirmask	equ	036h	; bit n = row n is a folder
v_listver	equ	037h	; listing version seen
v_token		equ	038h	; request token
v_maxpage	equ	039h
v_lastline	equ	03ah	; last valid line on the last page
v_joy		equ	03bh	; temp
v_tmp		equ	03ch	; temp
; 03Fh is used by the BIOS vsync code

x0		equ	010h	; X of the first column (centred in the frame)
y0		equ	01ch	; Y of the first row (multiple of 4)
pitch		equ	018h	; row pitch, lines (multiple of 4)
gridfill	equ	000h		; 080h = wide green side columns (old look)
backcol		equ	002h	; grid green, background black
ctrl_on		equ	02ah | gridfill	; chars+grid+strobe
ctrl_off	equ	00ah | gridfill	; grid+strobe

col_file	equ	7	; white
col_dir		equ	2	; green
col_sel		equ	3	; yellow

; window page offsets
w_ready		equ	018h
w_nfiles	equ	019h
w_dirmask	equ	01ah
w_listver	equ	01bh
w_page		equ	01ch
w_boot		equ	01dh	; B0h = game loading, the CPU must wait in bootloop

	org	400h
	jmp	reset
	jmp	irq
	retr
	nop
	jmp	vsync
	jmp	start
	jmp	soundirq

vsync	clr	f1
	cpl	f1
	mov	r1,#0a2h
	movx	a,@r1
	mov	r0,#03fh
	jmp	0030h

reset	call	init
	jmp	start

bittab	db	001h,002h,004h,008h,010h,020h,040h,080h	; same page as its movp

start	call	splash			; PICOPAC 2 title (other bank)
	mov	r0,#020h		; then clear the menu variables
	mov	r2,#01fh
clrv	mov	@r0,#0
	inc	r0
	djnz	r2,clrv
	call	screen_init
	call	request_page

mainloop
	call	waitvsync
	call	startdisplay
	call	logic
	jmp	mainloop

; ---------------------------------------------------------------------------
; display engine
; r1 extram pointer, r3 rows left, r4 Y, r6 colour, r7 temp
; ---------------------------------------------------------------------------
startdisplay
	dis	i
	call	vdcenable		; P13,P16 low: VDC read+write
	mov	r1,#0a5h		; the 8244 latches Y (A4) when X (A5) is read
	mov	r0,#0a4h
	mov	r2,#0
	mov	r3,#4			; time-out ~4 frames: never hang
sync0	movx	a,@r1			; wait for the new frame (beam back at the top)
	movx	a,@r0
	jb7	sync0b
	jmp	sync0ok
sync0b	djnz	r2,sync0
	djnz	r3,sync0
sync0ok
	mov	r4,#y0
	mov	r3,#8
	mov	r1,#0
row
	orl	p1,#07ch		; P14 low: extram read
	anl	p1,#0efh
	mov	a,r4			; r7 = -(Y/4)
	rr	a
	rr	a
	anl	a,#03fh
	cpl	a
	inc	a
	mov	r7,a
	mov	r0,#buf
	mov	r2,#16
copy	movx	a,@r1
	add	a,r7
	mov	@r0,a
	inc	r0
	inc	r1
	djnz	r2,copy
	mov	a,r1
	mov	r0,#v_exptr
	mov	@r0,a

	mov	a,r3			; row index = 8 - r3
	cpl	a
	add	a,#9
	mov	r2,a
	mov	r0,#v_line
	xrl	a,@r0
	jnz	rnotsel
	mov	r6,#col_sel
	jmp	rcolok
rnotsel	mov	a,r2
	add	a,#bittab & 0ffh
	movp	a,@a
	mov	r0,#v_dirmask
	anl	a,@r0
	mov	r6,#col_file
	jz	rcolok
	mov	r6,#col_dir
rcolok
	mov	a,r4			; r7 = 256-(Y-11): poll until line >= Y-11 (last
	cpl	a			; line of the row above), then wait for its HBLANK
	add	a,#12
	mov	r7,a
	orl	p1,#07ch		; P13,P16 low: VDC read/write only
	anl	p1,#0b7h
	mov	r1,#0a5h
	mov	r0,#0a4h
	mov	r2,#0			; time-out ~90 lines
poll	movx	a,@r1			; read X first: it latches Y
	movx	a,@r0
	add	a,r7
	jc	polled
	djnz	r2,poll
polled
phbl	jnt1	phbl			; T1 high = HBLANK: the row above is complete
; --- write window: the row above is finished, this one has not started
	mov	r0,#0a0h
	mov	a,#ctrl_off
	movx	@r0,a
	mov	a,r4
	mov	r0,#040h
	movx	@r0,a
	mov	r0,#050h
	movx	@r0,a
	mov	r0,#060h
	movx	@r0,a
	mov	r0,#070h
	movx	@r0,a
	mov	r1,#buf
	clr	c

	mov	a,@r1			; col 0  -> quad0 char0
	mov	r0,#042h
	rlc	a
	movx	@r0,a
	mov	a,r6
	rlc	a
	inc	r0
	movx	@r0,a
	inc	r1
	mov	a,@r1			; col 1  -> quad1 char0
	mov	r0,#052h
	rlc	a
	movx	@r0,a
	mov	a,r6
	rlc	a
	inc	r0
	movx	@r0,a
	inc	r1
	mov	a,@r1			; col 2
	mov	r0,#046h
	rlc	a
	movx	@r0,a
	mov	a,r6
	rlc	a
	inc	r0
	movx	@r0,a
	inc	r1
	mov	a,@r1			; col 3
	mov	r0,#056h
	rlc	a
	movx	@r0,a
	mov	a,r6
	rlc	a
	inc	r0
	movx	@r0,a
	inc	r1
	mov	a,@r1			; col 4
	mov	r0,#04ah
	rlc	a
	movx	@r0,a
	mov	a,r6
	rlc	a
	inc	r0
	movx	@r0,a
	inc	r1
	mov	a,@r1			; col 5
	mov	r0,#05ah
	rlc	a
	movx	@r0,a
	mov	a,r6
	rlc	a
	inc	r0
	movx	@r0,a
	inc	r1
	mov	a,@r1			; col 6
	mov	r0,#04eh
	rlc	a
	movx	@r0,a
	mov	a,r6
	rlc	a
	inc	r0
	movx	@r0,a
	inc	r1
	mov	a,@r1			; col 7
	mov	r0,#05eh
	rlc	a
	movx	@r0,a
	mov	a,r6
	rlc	a
	inc	r0
	movx	@r0,a
	inc	r1
	mov	a,@r1			; col 8
	mov	r0,#062h
	rlc	a
	movx	@r0,a
	mov	a,r6
	rlc	a
	inc	r0
	movx	@r0,a
	inc	r1
	mov	a,@r1			; col 9
	mov	r0,#072h
	rlc	a
	movx	@r0,a
	mov	a,r6
	rlc	a
	inc	r0
	movx	@r0,a
	inc	r1
	mov	a,@r1			; col 10
	mov	r0,#066h
	rlc	a
	movx	@r0,a
	mov	a,r6
	rlc	a
	inc	r0
	movx	@r0,a
	inc	r1
	mov	a,@r1			; col 11
	mov	r0,#076h
	rlc	a
	movx	@r0,a
	mov	a,r6
	rlc	a
	inc	r0
	movx	@r0,a
	inc	r1
	mov	a,@r1			; col 12
	mov	r0,#06ah
	rlc	a
	movx	@r0,a
	mov	a,r6
	rlc	a
	inc	r0
	movx	@r0,a
	inc	r1
	mov	a,@r1			; col 13
	mov	r0,#07ah
	rlc	a
	movx	@r0,a
	mov	a,r6
	rlc	a
	inc	r0
	movx	@r0,a
	inc	r1
	mov	a,@r1			; col 14
	mov	r0,#06eh
	rlc	a
	movx	@r0,a
	mov	a,r6
	rlc	a
	inc	r0
	movx	@r0,a
	inc	r1
	mov	a,@r1			; col 15
	mov	r0,#07eh
	rlc	a
	movx	@r0,a
	mov	a,r6
	rlc	a
	inc	r0
	movx	@r0,a

	mov	r0,#0a0h
	mov	a,#ctrl_on
	movx	@r0,a			; row visible
	mov	a,r4
	add	a,#pitch
	mov	r4,a
	mov	r0,#v_exptr
	mov	a,@r0
	mov	r1,a
	djnz	r3,rowj
	en	i
	ret
rowj	jmp	row


; ---------------------------------------------------------------------------
; screen init: hide every object, quad X, grid frame
; ---------------------------------------------------------------------------
screen_init
	call	vdcenable
	mov	r0,#0a0h		; all off (registers are write-protected while shown)
	mov	a,#002h
	movx	@r0,a
	mov	r0,#0
hide	mov	a,#0f8h			; sprites + 12 chars: Y/X off screen
	movx	@r0,a
	inc	r0
	mov	a,r0
	xrl	a,#040h
	jnz	hide
	mov	r0,#080h		; sprite shapes empty
hide2	clr	a
	movx	@r0,a
	inc	r0
	mov	a,r0
	xrl	a,#0a0h
	jnz	hide2
	mov	r0,#040h		; quads parked off screen until the first row
	mov	r2,#040h
hide3	mov	a,#0f8h
	movx	@r0,a
	inc	r0
	djnz	r2,hide3
	mov	a,#x0			; quad X positions
	mov	r0,#041h
	movx	@r0,a
	mov	a,#x0 + 008h
	mov	r0,#051h
	movx	@r0,a
	mov	a,#x0 + 040h
	mov	r0,#061h
	movx	@r0,a
	mov	a,#x0 + 048h
	mov	r0,#071h
	movx	@r0,a
	call	init_background
	ret

griddata
	db	001h,001h,001h,001h,001h,001h,001h,001h,001h
	db	001h,001h,001h,001h,001h,001h,001h,001h,001h
	db	0ffh,000h,000h,000h,000h,000h,000h,000h,000h,0ffh

copygrid
	mov	a,r1
	movp	a,@a
	movx	@r0,a
	inc	r0
	inc	r1
	djnz	r2,copygrid
	ret

init_background
	call	vdcenable
	mov	r0,#vdc_color
	mov	a,#backcol
	movx	@r0,a
	mov	r0,#0c0h
	mov	r1,#griddata & 0ffh
	mov	r2,#9
	call	copygrid
	mov	r0,#0d0h
	mov	r2,#9
	call	copygrid
	mov	r0,#0e0h
	mov	r2,#00ah
	call	copygrid
	mov	r0,#0a0h
	mov	a,#ctrl_on
	movx	@r0,a
	ret

; ---------------------------------------------------------------------------
; joystick: both ports; a = bit0 up, bit1 down, bit2 prev page, bit3 next page,
; bit4 fire
; ---------------------------------------------------------------------------
readjoy	call	extramenable
	mov	r1,#0
	call	getjoystick
	call	joybits
	mov	r0,#v_joy
	mov	@r0,a
	mov	r1,#1
	call	getjoystick
	call	joybits
	mov	r0,#v_joy
	orl	a,@r0
	ret

	align	32			; keep the short jumps in one page
joybits	clr	a
	jf0	jbfire
	jmp	jbx
jbfire	mov	a,#010h
jbx	mov	r0,#v_tmp
	mov	@r0,a
	mov	a,r2
	jz	jby
	xrl	a,#1
	jz	jbnext
	mov	a,#004h
	jmp	jbxs
jbnext	mov	a,#008h
jbxs	orl	a,@r0
	mov	@r0,a
jby	mov	a,r3
	jz	jbend
	xrl	a,#1
	jz	jbdown
	mov	a,#001h
	jmp	jbys
jbdown	mov	a,#002h
jbys	orl	a,@r0
	mov	@r0,a
jbend	mov	a,@r0
	ret

; ---------------------------------------------------------------------------
; frame logic (runs after the display, before the next vsync)
; ---------------------------------------------------------------------------
logic	mov	a,#w_listver
	call	readwin
	mov	r0,#v_listver
	xrl	a,@r0
	jz	lgjoy
	xrl	a,@r0			; folder changed by the PicoPAC
	mov	@r0,a
	mov	r0,#v_page
	mov	@r0,#0
	mov	r0,#v_line
	mov	@r0,#0
	jmp	request_page

lgjoy	call	readjoy
	jnz	lghave
	mov	r0,#v_prev
	mov	@r0,a
	ret
lghave	mov	r0,#v_joy
	mov	@r0,a
	mov	r0,#v_prev
	xrl	a,@r0
	jz	lgsame
	mov	r0,#v_joy		; new direction / button
	mov	a,@r0
	mov	r0,#v_prev
	mov	@r0,a
	mov	r0,#v_rep
	mov	@r0,#18
	jmp	lgact
lgsame	mov	r0,#v_rep		; held: auto repeat, never for fire
	mov	a,@r0
	dec	a
	mov	@r0,a
	jz	lgrep
	ret
lgrep	mov	@r0,#5
	mov	r0,#v_joy
	mov	a,@r0
	anl	a,#00fh
	mov	@r0,a
lgact	mov	r0,#v_joy
	mov	a,@r0
	jb4	act_fire
	jb1	act_down
	jb0	act_up
	jb3	act_next
	jb2	act_prev
	ret

act_fire
	jmp	dofire

act_down
	call	limit			; a = last valid line on this page
	mov	r0,#v_line
	xrl	a,@r0
	jz	adnext
	inc	@r0
	jmp	moved
adnext	mov	@r0,#0
	jmp	page_next

act_up	mov	r0,#v_line
	mov	a,@r0
	jz	aupprev
	dec	a
	mov	@r0,a
	jmp	moved
aupprev	call	page_prev_nr
	call	limit
	mov	r0,#v_line
	mov	@r0,a
	jmp	request_click

act_next
	call	page_next_nr
	jmp	clamp_req
act_prev
	call	page_prev_nr
clamp_req
	call	limit
	mov	r0,#v_line
	mov	r2,a
	mov	a,@r0
	cpl	a
	add	a,r2			; limit - line (carry = line <= limit)
	jc	request_click
	mov	a,r2
	mov	@r0,a
	jmp	request_click

page_next
	call	page_next_nr
	jmp	request_click

page_next_nr
	mov	r0,#v_page
	mov	a,@r0
	mov	r1,#v_maxpage
	xrl	a,@r1
	jz	pnwrap
	inc	@r0
	ret
pnwrap	mov	@r0,#0
	ret

page_prev_nr
	mov	r0,#v_page
	mov	a,@r0
	jz	ppwrap
	dec	a
	mov	@r0,a
	ret
ppwrap	mov	r1,#v_maxpage
	mov	a,@r1
	mov	@r0,a
	ret

limit	mov	r0,#v_page		; a = last valid line of the current page
	mov	a,@r0
	mov	r1,#v_maxpage
	xrl	a,@r1
	jz	limlast			; (jz/jnz test A: compare before loading A)
	mov	a,#7
	ret
limlast	mov	r1,#v_lastline
	mov	a,@r1
	ret

moved	call	click
	jmp	update_arrow

request_click
	call	click
	jmp	request_page

click	mov	a,#tune_keyclick
	call	playsound
	ret

	align	32
dofire	mov	r0,#v_nfiles
	mov	a,@r0
	jz	dfend
	mov	a,#tune_select
	call	playsound
	call	extramenable
	mov	r0,#v_page
	mov	a,@r0
	rl	a
	rl	a
	rl	a
	anl	a,#0f8h
	mov	r0,#v_line
	orl	a,@r0
	inc	a
	mov	r1,#0feh
	movx	@r1,a
	mov	r1,#0ffh
	mov	a,#0aah
	movx	@r1,a
	clr	a
	movx	@r1,a
	mov	r6,#0			; a game? the PicoPAC answers at once (w_boot)
	mov	r5,#8
dfwait	mov	a,#w_boot
	call	readwin
	xrl	a,#0b0h
	jz	dfboot
	djnz	r6,dfwait
	djnz	r5,dfwait
dfend	ret				; folder (or no answer): carry on
dfboot	dis	i			; park the CPU in bootloop: the PicoPAC turns its
	call	vdcenable		; "jmp bootloop" into "jmp 0000h" = BIOS reset
	mov	r0,#vdc_soundctrl	; sound off
	clr	a
	movx	@r0,a
	mov	r0,#0a0h		; screen off
	mov	a,#002h
	movx	@r0,a
	; leave the CPU as a RESET does: some games (the + ones on the G7400) rely on it
	dis	tcnti
	stop	tcnt
	clr	a
	mov	t,a
	mov	a,#0ffh
	outl	p1,a			; P1 = FFh (still the menu bank: P10=P11=1)
	outl	p2,a
	clr	f0
	clr	f1
	clr	a
	mov	psw,a			; SP = 0, register bank 0, flags clear
	jmp	bootloop

; ---------------------------------------------------------------------------
; ask the PicoPAC for page v_page and copy it to extram
; ---------------------------------------------------------------------------
request_page
	call	extramenable
	mov	r0,#v_token
	inc	@r0
	mov	a,@r0
	jnz	rqtok
	inc	@r0
rqtok	mov	r0,#v_page
	mov	a,@r0
	mov	r1,#0fdh
	movx	@r1,a
	mov	r0,#v_token
	mov	a,@r0
	mov	r1,#0fch
	movx	@r1,a
	mov	r6,#0
	mov	r5,#20
rqwait	mov	a,#w_ready
	call	readwin
	mov	r0,#v_token
	xrl	a,@r0
	jz	rqok
	djnz	r6,rqwait
	djnz	r5,rqwait
rqok	call	extramenable
	call	copywin
	mov	a,#w_nfiles
	call	readwin
	mov	r0,#v_nfiles
	mov	@r0,a
	jz	rqzero
	dec	a
rqzero	mov	r2,a
	anl	a,#7
	mov	r0,#v_lastline
	mov	@r0,a
	mov	a,r2
	rr	a
	rr	a
	rr	a
	anl	a,#01fh
	mov	r0,#v_maxpage
	mov	@r0,a
	mov	a,#w_dirmask
	call	readwin
	mov	r0,#v_dirmask
	mov	@r0,a
	mov	a,#w_listver
	call	readwin
	mov	r0,#v_listver
	mov	@r0,a
	jmp	update_arrow

; column 0 of every row: arrow on the selected line, space elsewhere
update_arrow
	call	extramenable
	mov	r0,#v_line
	mov	a,@r0
	mov	r2,a
	mov	r1,#0
	mov	r3,#0
ua	mov	a,r3
	xrl	a,r2
	jz	uaarr
	mov	a,#030h			; space * 4
	jmp	uaw
uaarr	mov	a,#0d8h			; arrow * 4
uaw	movx	@r1,a
	mov	a,r1
	add	a,#010h
	mov	r1,a
	inc	r3
	mov	a,r3
	xrl	a,#8
	jnz	ua
	ret

; ---------------------------------------------------------------------------
; trampoline to the splash bank (same bytes at the same address in both banks)
; ---------------------------------------------------------------------------
	org	07ebh			; fixed address, known to the firmware (07ECh/07EDh)
	sel	mb0
bootloop
	jmp	bootloop

	org	07f0h
splash	anl	p1,#0feh		; -> splash bank, continues at 07F2h there
	nop
	nop
	nop
	nop				; 07F6h: back here after "orl p1,#1"
	nop
	nop
	sel	mb0
	ret

; ---------------------------------------------------------------------------
; window page, rewritten by the PicoPAC (0B00h-0B17h are code and stay fixed)
; ---------------------------------------------------------------------------
	org	0b00h
readwin	movp	a,@a
	sel	mb0
	ret
copywin	mov	r1,#0			; window names -> extram 00-7F
	mov	r7,#080h
cwloop	mov	a,r7
	movp	a,@a
	movx	@r1,a
	inc	r1
	inc	r7
	mov	a,r7
	jnz	cwloop
	sel	mb0
	ret

	org	0b18h
	db	0			; w_ready
	db	0			; w_nfiles
	db	0			; w_dirmask
	db	0			; w_listver
	db	0			; w_page
	db	0			; w_boot

	org	0b80h			; default text (no PicoPAC answer)
	db	030h,030h,030h,030h,030h,030h,030h,030h,030h,030h,030h,030h,030h,030h,030h,030h
	db	030h,030h,030h,030h,030h,030h,030h,030h,030h,030h,030h,030h,030h,030h,030h,030h
	db	030h,030h,030h,030h,030h,030h,030h,030h,030h,030h,030h,030h,030h,030h,030h,030h
	db	030h,030h,030h,030h, 02dh*4,017h*4,030h,01bh*4,016h*4,00eh*4,012h*4,019h*4, 030h,030h,030h,030h
	db	030h,030h,030h,030h,030h,030h,030h,030h,030h,030h,030h,030h,030h,030h,030h,030h
	db	030h,030h,030h,030h,030h,030h,030h,030h,030h,030h,030h,030h,030h,030h,030h,030h
	db	030h,030h,030h,030h,030h,030h,030h,030h,030h,030h,030h,030h,030h,030h,030h,030h
	db	030h,030h,030h,030h,030h,030h,030h,030h,030h,030h,030h,030h,030h,030h,030h,030h
