; RDBENCH.COM: how fast can the Z80 read a file from the Repository API (B0h/B1h) when the program is not in the way
; (2026-10-25, DPI GET of DPI.COM manages ~1 KB/s)? OPEN /R25.BIN for reading, 160 x INIR of 256 bytes = 40960 bytes
; into one buffer (thrown away), CLOSE, then the sum of all bytes (as a check) and back to CP/M. The PC times it.
; Build: E:\SAPI_GIT\Tools\pasmo-0.5.3\pasmo.exe tests\z80\rdbench.asm tests\z80\rdbench.com

BDOS    equ 0005h
CMDP    equ 0B0h
DATP    equ 0B1h

        org 0100h
        ld a,50h                ; OPEN
        out (CMDP),a
        ld a,01h                ; for reading
        out (DATP),a
        ld hl,name
nm:     ld a,(hl)
        out (DATP),a
        inc hl
        or a
        jr nz,nm
        ld de,0                 ; the sum
        ld a,160                ; 160 x 256 bytes
blk:    push af
        ld hl,buf
        ld bc,0000h + DATP      ; B = 0: 256 bytes
        inir
        ld hl,buf               ; add the block to DE
        ld b,0
sum:    ld a,e
        add a,(hl)
        ld e,a
        jr nc,nc1
        inc d
nc1:    inc hl
        djnz sum
        pop af
        dec a
        jr nz,blk
        ld a,54h                ; CLOSE
        out (CMDP),a
        ld (total),de
        ld hl,(total)           ; the sum as 4 hex digits
        ld de,hex
        ld a,h
        call hex2
        ld a,l
        call hex2
        ld de,msg
        ld c,9
        call BDOS
        jp 0

hex2:   push af
        rrca
        rrca
        rrca
        rrca
        call hex1
        pop af
hex1:   and 0Fh
        add a,'0'
        cp '9'+1
        jr c,h1
        add a,7
h1:     ld (de),a
        inc de
        ret

name:   db '/R25.BIN',0
msg:    db 'RDBENCH: 40960 bytes, sum '
hex:    db '0000',13,10,'$'
total:  dw 0
buf:    ds 256
