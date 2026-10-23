; DBGCOND: a CP/M program to try stage 3 of the light debugger on (2026-10-23, docs/funkce/debug.md): breakpoints
; with a condition and 'every n', 'over' on a DJNZ loop, 'to'. Runs for ever; back to CP/M by 'debug set PC 0000',
; 'debug go' (a warm boot). With any argument (DBGCOND E) the interrupts are on (IM 1, EI; EI, RET at 0038h), without
; one off (DI: so CP/M has them off again after an E run).
;   pasmo tests/z80/dbgcond.asm DBGCOND.COM   then on the SD card and   bus run <path>/DBGCOND.COM
; Then e.g.: debug break 010D if A=05 (A = the low 4 bits of the counter), debug break 010A if (0135)=07 every 3,
; debug step up to the DJNZ, debug over (the whole inner loop, on at AFTER), debug to 011F.

        org 0100h
start:  jp init
outer:  ld hl,(count)           ; 0103h
        inc hl
        ld (count),hl
        ld a,l                  ; 010Ah
        and 0Fh
        ld (last),a             ; 010Dh: A = 0-F
        ld b,10
inner:  inc a                   ; 0112h
        call subr
        djnz inner              ; 0116h
after:  ld (sum),a              ; 0118h
        nop
        nop
        jr outer
        nop                     ; 011Fh: never reached ('debug to 011F' runs until a 'debug stop')
subr:   ld c,a                  ; 0120h
        ret
        defs 16
stack:
count:  dw 0                    ; 0132h
sum:    db 0                    ; 0134h
last:   db 0                    ; 0135h
init:   ld sp,stack
        ld a,(0080h)            ; the length of the arguments
        or a
        jr nz,inton
        di
        jr outer
inton:  ld hl,0C9FBh            ; EI, RET for RST 38h
        ld (0038h),hl
        im 1
        ei
        jr outer
