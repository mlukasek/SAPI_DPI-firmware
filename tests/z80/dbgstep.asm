; DBGSTEP: a program to try the breakpoints and steps of the light debugger on (2026-10-20, docs/funkce/debug.md).
; At 9000h, runs for ever: CALL / RET NZ / RET, DJNZ, JP (HL), JR Z, a counter at COUNT.
;   pasmo tests/z80/dbgstep.asm dbgstep.bin   then   bus poke / sapimem load --addr 9000 --go
; Then e.g.: debug break 901F (subr), debug step, debug over at the CALL, debug go, debug clear all.

        org 9000h
start:  ld sp,9F00h
        ld b,3
loop:   call subr               ; 9005h
        djnz loop
        ld hl,there
        jp (hl)
        nop
there:  xor a                   ; 900Fh
        jr z,skip
        halt                    ; never: Z is set
skip:   ld hl,(count)
        inc hl
        ld (count),hl
        jp start
        nop
        nop
subr:   ld a,b                  ; 901Fh
        cp 2
        ret nz
        ld c,a
        ret
count:  dw 0                    ; 9025h
