; WINX.COM: code in the memory window of the DPI-1 (M1 fetches from the DPI, docs/funkce/okno.md). The window holds
; (tests/z80/winx_c000.bin, 'bus win load'): C000h: LD HL,(0180h) / INC HL / LD (0180h),HL / RET. WINX maps the
; window (63h = 40h; the bank bits of ZRMD-1 0, as CP/M leaves them here), calls C000h 10 000 times, unmaps and
; prints the counter (2710h = all of them).
; Build: E:\SAPI_GIT\Tools\pasmo-0.5.3\pasmo.exe tests\z80\winx.asm tests\z80\winx.com

BDOS    equ 0005h
CNT     equ 0180h

        org 0100h
        ld (oldsp),sp
        ld sp,stack
        ld hl,0
        ld (CNT),hl
        di
        ld a,40h
        out (63h),a
        ld de,10000
loop:   call 0C000h             ; in the window
        dec de
        ld a,d
        or e
        jr nz,loop
        xor a
        out (63h),a
        ld de,msg
        ld c,9
        call BDOS
        ld a,(CNT+1)
        call hex2
        ld a,(CNT)
        call hex2
        ld de,crlf
        ld c,9
        call BDOS
        ld sp,(oldsp)
        ret

hex2:   push af
        rrca
        rrca
        rrca
        rrca
        call hexdig
        pop af
hexdig: and 0Fh
        add a,90h
        daa
        adc a,40h
        daa
        ld e,a
        ld c,2
        jp BDOS

msg:    db 'WINX: calls into the window $'
crlf:   db 'h',13,10,'$'
oldsp:  dw 0
        ds 32
stack:
