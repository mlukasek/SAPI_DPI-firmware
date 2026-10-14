; DPI-1L output test ROM for SAPI-1 (JPR-1V ROM socket through PicoROM)
;
; Reads port B0h (answered by the Pico, step 04_port_in) and writes every byte it got back to port B1h.
; The Pico serves 00, 01, 02, ... and its sniffer checks that the echoes on B1h count the same way.
; Endless loop, about 10 us per read and echo at 4 MHz.
;
; Bench rules (docs/pracoviste.md): I/O with B = 0 (A10 = 0 for PicoROM), code below 0400h,
; never OUT (00h), no RAM, no stack, interrupts off.
;
; Build: E:\SAPI_GIT\Tools\pasmo-0.5.3\pasmo.exe z80\porttest.asm z80\porttest.bin

        org 0000h

start:  di
        ld b,0                  ; A8-A15 = 0 for IN r,(C) and OUT (C),r
loop:   ld c,0B0h
        in a,(c)                ; read the Pico's port
        ld c,0B1h
        out (c),a               ; echo it
        jr loop

        ds 2048-$,0FFh          ; 2 KB image like the other bench ROMs
