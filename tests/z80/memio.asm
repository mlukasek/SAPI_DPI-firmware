; MEMIO.COM: memory writes and reads mixed with I/O cycles, for the RAM-1V emulated by the DPI-1 (mem1: memory by the
; PIO, every IN and OUT by core 1). 4 KB at 4000h, each byte written right after an I/O instruction, then read back.
;   pass 0: OUT (0BFh),A before each write (a foreign port, the DPI only logs it)
;   pass 1: IN A,(11h) (DSM-1V status, foreign)
;   pass 2: IN A,(0B0h) (the Repository API status: ours, the DPI drives it)
; Build: E:\SAPI_GIT\Tools\pasmo-0.5.3\pasmo.exe tests\z80\memio.asm tests\z80\memio.com

BDOS    equ 0005h
BUF     equ 4000h

        org 0100h
        ld (oldsp),sp
        ld sp,stack
        xor a
        ld (pass),a
pass_l: ld hl,BUF
        ld de,4096
wr:     ld a,(pass)
        or a
        jr nz,w1
        ld a,l
        out (0BFh),a
        jr w9
w1:     cp 1
        jr nz,w2
        in a,(11h)
        jr w9
w2:     in a,(0B0h)
w9:     ld a,l                  ; the pattern: L xor H xor pass
        xor h
        ld b,a
        ld a,(pass)
        xor b
        ld (hl),a
        inc hl
        dec de
        ld a,d
        or e
        jr nz,wr
        ld hl,BUF               ; read back
        ld de,4096
        ld bc,0
rd:     push bc
        ld a,l
        xor h
        ld b,a
        ld a,(pass)
        xor b
        pop bc
        cp (hl)
        jr z,same
        inc bc
same:   inc hl
        dec de
        ld a,d
        or e
        jr nz,rd
        push bc
        ld de,msg
        ld c,9
        call BDOS
        ld a,(pass)
        call hexdig
        ld de,mdiff
        ld c,9
        call BDOS
        pop bc
        push bc
        ld a,b
        call hex2
        pop bc
        ld a,c
        call hex2
        ld de,crlf
        ld c,9
        call BDOS
        ld a,(pass)
        inc a
        ld (pass),a
        cp 3
        jp c,pass_l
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

msg:    db 'MEMIO: pass $'
mdiff:  db ', differences $'
crlf:   db 'h',13,10,'$'
oldsp:  dw 0
pass:   db 0
        ds 64
stack:
