; CHIPT6.COM: CHIPT5 for the chip moved to socket B of the RAM-1V (2026-10-23): the same places inside the chip,
; 8000h higher (CHIPT5 found bad sums at 1194h and 6594h, ZRDT at 049Ch in socket A). The buffer and the reference
; are in socket A (3000h, the loop at 2094h). Places: 8494h, 9194h (= 0494h, 1194h of the chip), then 8594h ... CD94h
; step 400h; E594h (= 6594h) is not possible, the BDOS is there. Prints "hh:nnnn" per place (bad sums of 4096, hex).
; Build: E:\SAPI_GIT\Tools\pasmo-0.5.3\pasmo.exe tests\z80\chipt6.asm tests\z80\chipt6.com

BDOS    equ 0005h
BUF     equ 3000h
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
        ld a,20h                ; the reference from socket A
        call place
        call sumbuf
        ld (ref),de
        ld de,msg1
        ld c,9
        call BDOS
        ld hl,places
next:   ld a,(hl)
        or a
        jp z,done
        inc hl
        ld (pp),hl
        ld (hi),a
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
        ld hl,(pp)
        jp next
done:   ld de,crlf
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

places: db 84h, 91h, 85h, 89h, 8Dh, 95h, 99h, 9Dh, 0A1h, 0A5h, 0A9h, 0ADh, 0B1h, 0B5h, 0B9h, 0BDh, 0C1h, 0C5h
        db 0C9h, 0CDh, 0
pp:     dw 0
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

msg1:   db 'CHIPT6: bad sums per place hh94h (of 4096), socket B',13,10,'$'
crlf:   db 13,10,'$'
        ds 64
stack:
