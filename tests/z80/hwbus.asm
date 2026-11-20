; HWBUS.COM <R|W|I|D>: test of the bus paths of a newly built DPI-1 / DPI-1S (tools/hwtest/board_test.py).
;   python tools/sapimem.py --port COM25 run tests/z80/hwbus.com R      then at once: bus trace 0200 256 10
; R, W, I: after 1.5-3 s (time to arm the trace) a block runs about 3 s in a loop. The trace of the DPI (sniffer:
; U1, U2, U3, U4, U5) must show every address and byte of a pass (up to 224 cycles after the trigger).
;   R at 0200h: memory reads from 0001h, 0002h ... 8000h and FFFEh, FFFDh ... 7FFFh (walking one and zero on A0-A15)
;   W at 0280h: 00h to 2155h, walking data (01h ... 80h, FEh ... 7Fh) to 2155h xor 0001h ... 2155h xor 8000h;
;     'bus peek' (bus master: U7, U8, U3, U4) reads them back
;   I at 0300h: IN A,(n) with n = 01h ... 80h, FEh ... 7Fh and A = not n (A8-A15), then OUT (C),A to port BFh
;     with B walking (A8-A15) and walking data
; D: OUT (BFh),A with A = 00h ... FFh ('bus log' must show them all: D0-D7 from the Z80 to the DPI), then the
;    latches A and B of the IDE-1 8255 (control word 80h: outputs, port C 0, no IDE strobe), 16 x 256 rounds:
;    OUT 58h,x  OUT 59h,not x  IN 58h = x?  IN 59h = not x?  (D0-D7 from the DPI to the Z80, the IN cycle);
;    prints the counts of the differences and the first bad byte, control word 92h back (as the BIOS leaves it).
; Interrupts off in the tests, back as they were. Back to CP/M by the warm boot.
; Build: E:\SAPI_GIT\Tools\pasmo-0.5.3\pasmo.exe tests\z80\hwbus.asm tests\z80\hwbus.com

BDOS    equ 0005h
FCB1    equ 005Ch
LOOPS   equ 9000                ; passes of a block (about 3 s)
BASE    equ 2155h               ; the writes of block W: BASE and BASE xor (1 << k)

        org 0100h
        jp main

        defs 0200h - $
; ---- block R at 0200h: memory reads (keep in step with board_test.py)
blkr:   ld a,(0001h)
        ld a,(0002h)
        ld a,(0004h)
        ld a,(0008h)
        ld a,(0010h)
        ld a,(0020h)
        ld a,(0040h)
        ld a,(0080h)
        ld a,(0100h)
        ld a,(0200h)
        ld a,(0400h)
        ld a,(0800h)
        ld a,(1000h)
        ld a,(2000h)
        ld a,(4000h)
        ld a,(8000h)
        ld a,(0FFFEh)
        ld a,(0FFFDh)
        ld a,(0FFFBh)
        ld a,(0FFF7h)
        ld a,(0FFEFh)
        ld a,(0FFDFh)
        ld a,(0FFBFh)
        ld a,(0FF7Fh)
        ld a,(0FEFFh)
        ld a,(0FDFFh)
        ld a,(0FBFFh)
        ld a,(0F7FFh)
        ld a,(0EFFFh)
        ld a,(0DFFFh)
        ld a,(0BFFFh)
        ld a,(7FFFh)
        dec hl
        ld a,h
        or l
        jp nz,blkr
        jp blkend

        defs 0280h - $
; ---- block W at 0280h: memory writes (keep in step with board_test.py)
blkw:   ld a,00h
        ld (2155h),a
        ld a,01h
        ld (2154h),a            ; 2155h xor 0001h
        ld a,02h
        ld (2157h),a            ; xor 0002h
        ld a,04h
        ld (2151h),a            ; xor 0004h
        ld a,08h
        ld (215Dh),a            ; xor 0008h
        ld a,10h
        ld (2145h),a            ; xor 0010h
        ld a,20h
        ld (2175h),a            ; xor 0020h
        ld a,40h
        ld (2115h),a            ; xor 0040h
        ld a,80h
        ld (21D5h),a            ; xor 0080h
        ld a,0FEh
        ld (2055h),a            ; xor 0100h
        ld a,0FDh
        ld (2355h),a            ; xor 0200h
        ld a,0FBh
        ld (2555h),a            ; xor 0400h
        ld a,0F7h
        ld (2955h),a            ; xor 0800h
        ld a,0EFh
        ld (3155h),a            ; xor 1000h
        ld a,0DFh
        ld (0155h),a            ; xor 2000h
        ld a,0BFh
        ld (6155h),a            ; xor 4000h
        ld a,7Fh
        ld (0A155h),a           ; xor 8000h
        dec hl
        ld a,h
        or l
        jp nz,blkw
        jp blkend

        defs 0300h - $
; ---- block I at 0300h: I/O cycles (keep in step with board_test.py)
blki:   ld a,0FEh
        in a,(01h)              ; FE01h
        ld a,0FDh
        in a,(02h)
        ld a,0FBh
        in a,(04h)
        ld a,0F7h
        in a,(08h)
        ld a,0EFh
        in a,(10h)
        ld a,0DFh
        in a,(20h)
        ld a,0BFh
        in a,(40h)
        ld a,7Fh
        in a,(80h)              ; 7F80h
        ld a,01h
        in a,(0FEh)             ; 01FEh
        ld a,02h
        in a,(0FDh)
        ld a,04h
        in a,(0FBh)
        ld a,08h
        in a,(0F7h)
        ld a,10h
        in a,(0EFh)
        ld a,20h
        in a,(0DFh)
        ld a,40h
        in a,(0BFh)
        ld a,80h
        in a,(7Fh)              ; 807Fh
        ld bc,01BFh
        ld a,01h
        out (c),a
        ld bc,02BFh
        ld a,02h
        out (c),a
        ld bc,04BFh
        ld a,04h
        out (c),a
        ld bc,08BFh
        ld a,08h
        out (c),a
        ld bc,10BFh
        ld a,10h
        out (c),a
        ld bc,20BFh
        ld a,20h
        out (c),a
        ld bc,40BFh
        ld a,40h
        out (c),a
        ld bc,80BFh
        ld a,80h
        out (c),a
        ld bc,0FEBFh
        ld a,0FEh
        out (c),a
        ld bc,0FDBFh
        ld a,0FDh
        out (c),a
        ld bc,0FBBFh
        ld a,0FBh
        out (c),a
        ld bc,0F7BFh
        ld a,0F7h
        out (c),a
        ld bc,0EFBFh
        ld a,0EFh
        out (c),a
        ld bc,0DFBFh
        ld a,0DFh
        out (c),a
        ld bc,0BFBFh
        ld a,0BFh
        out (c),a
        ld bc,7FBFh
        ld a,7Fh
        out (c),a
        dec hl
        ld a,h
        or l
        jp nz,blki
        jp blkend

        defs 0400h - $
; ---- the rest
main:   ld (oldsp),sp
        ld sp,stack
        ld a,i                  ; P/V = IFF2: were interrupts on?
        push af
        di
        ld a,(FCB1+1)
        ld hl,blkr
        cp 'R'
        jr z,doblk
        ld hl,blkw
        cp 'W'
        jr z,doblk
        ld hl,blki
        cp 'I'
        jr z,doblk
        cp 'D'
        jp z,dodata
        ld de,usage
        jp finish

doblk:  ld (blkjp+1),hl
        call delay
        ld hl,LOOPS
blkjp:  jp blkr
blkend: ld de,blkdone
        jp finish

; about 1.5-3 s of a loop on the stack only (the PC arms the trace meanwhile)
delay:  ld bc,0
dl1:    ex (sp),hl
        ex (sp),hl
        ex (sp),hl
        ex (sp),hl
        dec bc
        ld a,b
        or c
        jr nz,dl1
        ret

dodata: xor a
dout:   out (0BFh),a            ; 00h ... FFh
        inc a
        jr nz,dout
        ld hl,erra
        ld b,errend - erra
clr:    ld (hl),0
        inc hl
        djnz clr
        ld a,80h
        out (5Bh),a             ; 8255: all outputs, port C 0
        ld d,16                 ; rounds of 256
        ld e,0
rnd:    ld a,e
        out (58h),a
        cpl
        out (59h),a
        in a,(58h)
        cp e
        jr z,a_ok
        ld (tmp),a
        ld hl,erra
        call count
        jr nz,a_ok              ; not the first one
        ld a,(tmp)
        ld (fa_got),a
        ld a,e
        ld (fa_want),a
a_ok:   in a,(59h)
        cpl
        cp e
        jr z,b_ok
        cpl
        ld (tmp),a
        ld hl,errb
        call count
        jr nz,b_ok
        ld a,(tmp)
        ld (fb_got),a
        ld a,e
        cpl
        ld (fb_want),a
b_ok:   inc e
        jr nz,rnd
        dec d
        jr nz,rnd
        ld a,92h
        out (5Bh),a             ; as the BIOS leaves it
        ld de,res1
        call print
        ld hl,(erra)
        call hex16
        ld de,res2
        call print
        ld a,(fa_got)
        call hex8
        ld de,res3
        call print
        ld a,(fa_want)
        call hex8
        ld de,res4
        call print
        ld hl,(errb)
        call hex16
        ld de,res2
        call print
        ld a,(fb_got)
        call hex8
        ld de,res3
        call print
        ld a,(fb_want)
        call hex8
        ld de,res5
        jp finish

; the word at (hl) += 1; Z when it was 0 before (the first difference)
count:  ld c,(hl)
        inc hl
        ld b,(hl)
        inc bc
        ld (hl),b
        dec hl
        ld (hl),c
        dec bc
        ld a,b
        or c
        ret

finish: call print
        pop af
        jp po,noei
        ei
noei:   ld sp,(oldsp)
        jp 0                    ; warm boot

print:  ld c,9
        jp BDOS

hex16:  ld a,h
        call hex8
        ld a,l
hex8:   push af
        rrca
        rrca
        rrca
        rrca
        call nib
        pop af
nib:    and 0Fh
        add a,90h
        daa
        adc a,40h
        daa
        push hl
        ld e,a
        ld c,2
        call BDOS
        pop hl
        ret

usage:  db 'HWBUS: R, W, I or D (tools/hwtest/board_test.py)',13,10,'$'
blkdone: db 'HWBUS: block done',13,10,'$'
res1:   db 'HWBUS D: 8255 A differences $'
res2:   db 'h (first got $'
res3:   db 'h want $'
res4:   db 'h), B differences $'
res5:   db 'h)',13,10,'$'

erra:   dw 0
errb:   dw 0
fa_got: db 0
fa_want: db 0
fb_got: db 0
fb_want: db 0
errend:
tmp:    db 0
oldsp:  dw 0
        defs 64
stack:
