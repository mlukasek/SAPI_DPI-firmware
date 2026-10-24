; CHIPT7.COM: CHIPT5 at one place for ever, for the Saleae (2026-10-24): the loop of ZRDT (sumpage) at hh94h in socket
; A of the RAM-1V sums the buffer at A000h (socket B). The stack and the variables are in socket B, so while it runs
; the only write to socket A is the marker: a bad sum writes the low byte of the count to 7F00h (a trigger: /WE while
; /CS A is low; the copy of the loop at the start writes there too, so arm the Saleae a moment later). '*' per bad sum,
; '.' per 4096 runs. CHIPT7 [hh]: the place hh94h (hex, default 11: 1194h, where the chip read badly on 2026-10-23).
; Back to CP/M: debug set PC 0000, debug go.
; Build: E:\SAPI_GIT\Tools\pasmo-0.5.3\pasmo.exe tests\z80\chipt7.asm tests\z80\chipt7.com

BDOS    equ 0005h
BUF     equ 0A000h
REF     equ 0B000h              ; the variables in socket B
BAD     equ 0B002h
STK     equ 0B100h
MARK    equ 7F00h               ; in socket A

        org 0100h
        ld sp,STK
        ld hl,BUF               ; a buffer with all kinds of bytes: n * 37 + 11
        ld b,0
        ld a,11
fill:   ld (hl),a
        add a,37
        inc hl
        djnz fill
        ld a,84h                ; the reference from socket B
        call place
        call sumbuf
        ld (REF),de
        ld hl,0
        ld (BAD),hl
        ld a,(0080h)            ; " hh": the place
        cp 3
        ld a,11h
        jr c,noarg
        ld a,(0082h)
        call hexnib
        rlca
        rlca
        rlca
        rlca
        ld b,a
        ld a,(0083h)
        call hexnib
        or b
noarg:  call place
        ld bc,0
run:    push bc
        call sumbuf
        ld hl,(REF)
        or a
        sbc hl,de
        jr z,same
        ld hl,(BAD)
        inc hl
        ld (BAD),hl
        ld a,l
        ld (MARK),a             ; the trigger
        ld e,'*'
        call putc
same:   pop bc
        inc bc
        ld a,b
        and 0Fh
        or c
        jr nz,run
        push bc
        ld e,'.'
        call putc
        pop bc
        jr run

hexnib: sub '0'
        cp 10
        jr c,hn1
        sub 7
hn1:    and 0Fh
        ret

; the loop at A*256 + 94h, the call patched
place:  ld (dest+1),a
        ld (call1+2),a
        ld de,(dest)
        ld hl,loop
        ld bc,loop_end-loop
        ldir
        ret
; DE = the sum of BUF by the placed loop
sumbuf: ld hl,BUF
        ld de,0
        ld b,0
call1:  call 8494h
        ret

putc:   ld c,2
        jp BDOS

dest:   dw 8494h
loop:   ld a,(hl)
        add a,e
        ld e,a
        jr nc,sk
        inc d
sk:     inc hl
        djnz loop
        ret
loop_end:
