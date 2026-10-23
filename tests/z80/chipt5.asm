; CHIPT5.COM: where in the chip of socket A of the RAM-1V do the bad reads come from (2026-10-23)? The loop of ZRDT
; (sumpage) sums a fixed buffer of 256 bytes at A000h (socket B); first a copy at 8494h (socket B) gives the reference
; sum, then a copy is put at hh94h for hh = 05h, 09h, ..., 7Dh (socket A, 31 places; the program is in 01h-02h) and
; run 4096 times there; every sum other than the reference counts. Prints "hh:nnnn" per place (nnnn = bad sums, hex).
; Build: E:\SAPI_GIT\Tools\pasmo-0.5.3\pasmo.exe tests\z80\chipt5.asm tests\z80\chipt5.com

BDOS    equ 0005h
BUF     equ 0A000h
RUNS    equ 4096

        org 0100h
        ld sp,stack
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
        ld (ref),de
        ld de,msg1
        ld c,9
        call BDOS
        ld a,05h                ; above the program (0100h-02FFh)
next:   ld (hi),a
        call place
        ld hl,0
        ld (bad),hl
        ld bc,RUNS
run:    push bc
        call sumbuf
        ld hl,(ref)
        or a
        sbc hl,de
        jr z,same
        ld hl,(bad)
        inc hl
        ld (bad),hl
same:   pop bc
        dec bc
        ld a,b
        or c
        jr nz,run
        ld a,(hi)               ; "hh:nnnn "
        call hexout
        ld e,':'
        call putc
        ld hl,(bad)
        ld a,h
        call hexout
        ld a,l
        call hexout
        ld e,' '
        call putc
        ld a,(hi)
        add a,4
        cp 80h
        jr c,next
        ld de,crlf
        ld c,9
        call BDOS
        rst 0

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

hexout: push af
        rrca
        rrca
        rrca
        rrca
        call hexdig
        pop af
hexdig: and 0Fh
        add a,'0'
        cp '9'+1
        jr c,hd1
        add a,7
hd1:    ld e,a
putc:   push hl
        ld c,2
        call BDOS
        pop hl
        ret

hi:     db 0
ref:    dw 0
bad:    dw 0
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

msg1:   db 'CHIPT5: bad sums per place hh94h (of 4096)',13,10,'$'
crlf:   db 13,10,'$'
        ds 64
stack:
