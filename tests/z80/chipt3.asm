; CHIPT3.COM hi [N]: ZRDT S rebuilt step by step (2026-10-23, RAM-1V): for 16384 pages of the RAM disk on 60h the
; CHIPT3: the same as CHIPT2 with the buffer at A000h (the chip in socket B of the RAM-1V), the code where hi says.
; page is read as ZRDT reads it (OUT 62h A8-A15, OUT 63h A16-A21, OUT 61h A0-A7, INIR 256 B from 60h into BUF),
; then the loop of ZRDT (sumpage) at hi*256 + 94h sums it. N: no OUT 63h (63h is also the map register of the
; RAM-1V: is the write there what makes the card answer FF?). Reads the RAM disk only.
; Prints "CHIPT2: 16384 pages, sum xxxx" (a bad read makes the program run away).
; Build: E:\SAPI_GIT\Tools\pasmo-0.5.3\pasmo.exe tests\z80\chipt2.asm tests\z80\chipt2.com

BDOS    equ 0005h
BUF     equ 0A000h

        org 0100h
        ld sp,stack
        ld hl,0082h             ; "hi [N]"
        call gethex
        ld (dest+1),a
        ld (call1+2),a
        ld a,(0085h)            ; N after the hex byte and a space
        cp 'N'
        jr nz,with63
        ld a,0C9h               ; out63 becomes RET
        ld (out63),a
with63: ld de,(dest)
        ld hl,loop
        ld bc,loop_end-loop
        ldir
        ld de,msg1
        ld c,9
        call BDOS
        ld hl,0
        ld (page),hl
        ld (sum),hl
again:  call rdpage
        ld hl,BUF
        ld de,(sum)
        ld b,0
call1:  call 8494h              ; patched: hi*256 + 94h
        ld (sum),de
        ld hl,(page)
        inc hl
        ld (page),hl
        ld a,h
        cp 40h                  ; 16384 pages = 4 MB
        jr nz,again
        ld de,msg2
        ld c,9
        call BDOS
        ld hl,(sum)
        ld a,h
        call hexout
        ld a,l
        call hexout
        ld de,crlf
        ld c,9
        call BDOS
        rst 0

rdpage: ld hl,(page)
        ld a,l
        out (062h),a            ; A8-A15
        ld a,h
        call out63              ; A16-A21 (or nothing with N)
        xor a
        out (061h),a            ; A0-A7
        ld hl,BUF
        ld bc,0060h             ; B = 0: 256 bytes from the data port 60h
        inir
        ret
out63:  out (063h),a
        ret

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
hd1:    push hl
        ld e,a
        ld c,2
        call BDOS
        pop hl
        ret

page:   dw 0
sum:    dw 0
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

msg1:   db 'CHIPT2: reading the RAM disk on 60h as ZRDT does',13,10,'$'
msg2:   db 'CHIPT2: 16384 pages, sum $'
crlf:   db 13,10,'$'
        ds 64
stack:
