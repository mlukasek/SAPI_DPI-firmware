; IOOUT: OUT and IN of the ports of the DPI-1 with the RAM-1V emulated (mem1: every I/O cycle by core 1): the port
; number and the data of each OUT and the byte of each IN. Without CP/M, like IORDT: sapimem.py load
; tests\z80\ioout.bin --addr 9000, then go 9000; the results at 9000h (dump --addr 9000 --len 10).
; The latches of ports A and B of the IDE-1 8255 (control word 80h: outputs, port C 0, no IDE strobe):
;   OUT (58h),x  OUT (59h),x xor 0FFh  IN 58h = x?  IN 59h = x xor 0FFh?    65536 rounds, x = L
; Build: E:\SAPI_GIT\Tools\pasmo-0.5.3\pasmo.exe tests\z80\ioout.asm tests\z80\ioout.bin

        org 9000h
        jr start
done:   db 0                    ; 9002h: 0AAh when finished
rounds: dw 0                    ; 9003h: rounds / 256
erra:   dw 0                    ; 9005h: IN 58h differed
errb:   dw 0                    ; 9007h: IN 59h differed
fa_got: db 0                    ; 9009h: the first bad IN 58h
fa_want: db 0                   ; 900Ah
fb_got: db 0                    ; 900Bh: the first bad IN 59h
fb_want: db 0                   ; 900Ch

start:  di
        ld sp,9800h
        ld hl,done
        ld b,fb_want - done + 1
clr:    ld (hl),0
        inc hl
        djnz clr
        ld a,80h
        out (5Bh),a
        ld hl,0
round:  ld a,l
        out (58h),a
        cpl
        out (59h),a
        in a,(58h)
        cp l
        jr z,a_ok
        ld e,a
        ld bc,(erra)
        ld a,b
        or c
        inc bc
        ld (erra),bc
        jr nz,a_ok
        ld a,e
        ld (fa_got),a
        ld a,l
        ld (fa_want),a
a_ok:   in a,(59h)
        cpl
        cp l
        jr z,b_ok
        cpl
        ld e,a
        ld bc,(errb)
        ld a,b
        or c
        inc bc
        ld (errb),bc
        jr nz,b_ok
        ld a,e
        ld (fb_got),a
        ld a,l
        cpl
        ld (fb_want),a
b_ok:   inc l
        jr nz,round
        ld de,(rounds)
        inc de
        ld (rounds),de
        inc h
        jr nz,round
        ld a,0AAh
        ld (done),a
        jr $
