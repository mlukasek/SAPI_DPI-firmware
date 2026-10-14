; DPI-1L interrupt test ROM for SAPI-1 (JPR-1V ROM socket through PicoROM)
;
; JP1/JP2 on DPI-1L in INT: the Pico pulls /INT0 (Z80 /INT) and watches /INTA (Z80 /IORQ + /M1).
; IM 1: every accepted interrupt runs RST 38h. The handler counts the interrupts and writes the count
; to port B1h, where the Pico's sniffer reads it (08_int, command 'inttest').
; The main program only loops; the Pico releases /INT0 as soon as it sees /INTA.
;
; Bench rules (docs/pracoviste.md): I/O with B = 0 (A10 = 0 for PicoROM), code below 0400h, never OUT (00h).
; RAM is needed for the stack (the interrupt pushes PC): SP = 0BF00h like the SAPIemu bench ROMs.
; Using RAM, it also writes 3 to 003Bh (ECMON boot choice), see docs/pracoviste.md.
;
; Build: E:\SAPI_GIT\Tools\pasmo-0.5.3\pasmo.exe z80\inttest.asm z80\inttest.bin

        org 0000h

start:  di
        ld a,3                  ; ECMON keeps its boot choice in RAM at 003Bh and uses it after RESET;
        ld (003Bh),a            ; a ROM that uses RAM leaves 3 (CP/M from ZRD-1V) there, 0-2 hang without FDC
        ld sp,0BF00h
        ld b,0                  ; A8-A15 = 0 for OUT (C),A
        ld c,0B1h               ; report port
        ld e,0                  ; interrupt counter
        im 1
        ei
loop:   jr loop                 ; wait for interrupts

        ds 0038h-$,0FFh

; RST 38h, IM 1 handler (the byte read during INTA is ignored in IM 1)
isr:    push af
        inc e
        ld a,e
        out (c),a               ; report the count to the Pico
        pop af
        ei                      ; interrupts are accepted again after the next instruction (RET)
        ret

        ds 2048-$,0FFh          ; 2 KB image like the other bench ROMs
