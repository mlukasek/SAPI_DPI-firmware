; DPI-1L input test ROM for SAPI-1 (JPR-1V ROM socket through PicoROM)
;
; Writes every data pattern to every test port, then pauses ~0.4 s and repeats forever.
; The Pico (03_sniffer, command 'iotest') captures the writes and checks every A and D bit.
;
; Test ports: walking one (80h + one bit) and walking zero (FFh - one bit), so every address line
; is seen alone in 0 and in 1. None of them belongs to a card in the author's V rack.
; Data patterns: 00, FF, 55, AA, walking one, walking zero.
;
; Rules of the bench (CLAUDE.md):
;  - OUT (C),A with B = 0: B goes to A8-A15 and PicoROM watches A10 (comms window otherwise)
;  - never OUT (00h): it switches the JPR-1V boot ROM off and this program would disappear
;  - code and tables must stay below 0400h (PicoROM comms window is 0400h-07FFh)
;  - no RAM, no stack, interrupts off
;
; Build: E:\SAPI_GIT\Tools\pasmo-0.5.3\pasmo.exe z80\iotest.asm z80\iotest.bin

        org 0000h

start:  di
round:  ld hl,ports
nextp:  ld a,(hl)               ; next port
        inc hl
        or a                    ; 00h ends the list (port 00h is never written)
        jr z,pause
        ld c,a
        ld b,0                  ; A8-A15 = 0 during OUT (C),A
        ld ix,datas
        ld e,ndata
nextd:  ld a,(ix+0)
        inc ix
        out (c),a
        dec e
        jr nz,nextd
        jr nextp

pause:  ld de,0                 ; 65536 x 24 T = 0.39 s at 4 MHz, 0.79 s at 2 MHz
delay:  dec de
        ld a,d
        or e
        jr nz,delay
        jr round

ports:  db 080h,081h,082h,084h,088h,090h,0A0h,0C0h
        db 0FEh,0FDh,0FBh,0F7h,0EFh,0DFh,0BFh,07Fh
        db 00h                  ; end of list

datas:  db 000h,0FFh,055h,0AAh
        db 001h,002h,004h,008h,010h,020h,040h,080h
        db 0FEh,0FDh,0FBh,0F7h,0EFh,0DFh,0BFh,07Fh
ndata   equ $-datas

        ds 2048-$,0FFh          ; 2 KB image like the other bench ROMs
