; CHIPT.COM [hi]: the loop of ZRDT S (sumpage) at hi*256 + 94h, run 16384 times x 256 bytes (2026-10-23, RAM-1V).
; ZRDT S crashed on the RAM-1V card: the read of the displacement of DJNZ at 049Ch now and then gave FF instead
; of F7 (bus trace, Saleae). After swapping the 62256 chips A and B it ran; this puts the same loop on the other
; chip: CHIPT 84 = 8494h (the cell 049Ch of the chip now in socket B), CHIPT 04 = 0494h (where it failed before).
; Without the argument 84h. Prints "CHIPT: 16384 x 256 reads, OK" (a bad read makes the program run away).
; Build: E:\SAPI_GIT\Tools\pasmo-0.5.3\pasmo.exe tests\z80\chipt.asm tests\z80\chipt.com

BDOS    equ 0005h
COUNT   equ 16384
BUF     equ 2000h               ; 256 bytes summed (whatever is there)

        org 0100h
        ld sp,stack
        ld a,(0080h)            ; the command tail: a hex byte, else 84h
        or a
        ld a,84h
        jr z,hi_ok
        ld hl,0082h
        call gethex
hi_ok:  ld (dest+1),a           ; the high byte of the copy and of the call
        ld (call1+2),a
        ld de,(dest)
        ld hl,loop
        ld bc,loop_end-loop
        ldir
        ld de,msg1
        ld c,9
        call BDOS
        ld bc,COUNT
again:  push bc
        ld hl,BUF
        ld de,0
        ld b,0
call1:  call 8494h              ; patched: hi*256 + 94h
        pop bc
        dec bc
        ld a,b
        or c
        jr nz,again
        ld de,msg2
        ld c,9
        call BDOS
        rst 0

; two hex digits at (HL) -> A
gethex: call nib
        add a,a
        add a,a
        add a,a
        add a,a
        ld b,a
        inc hl
        call nib
        or b
        ret
nib:    ld a,(hl)
        sub '0'
        cp 10
        ret c
        sub 7
        and 0Fh
        ret

dest:   dw 8494h
; the loop of ZRDT (sumpage), the same bytes: 7E 83 5F 30 01 14 23 10 F7 C9
loop:   ld a,(hl)
        add a,e
        ld e,a
        jr nc,sk
        inc d
sk:     inc hl
        djnz loop
        ret
loop_end:

msg1:   db 'CHIPT: the loop of ZRDT running',13,10,'$'
msg2:   db 'CHIPT: 16384 x 256 reads, OK',13,10,'$'
        ds 64
stack:
