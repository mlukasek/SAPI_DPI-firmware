; Test of 'tools/sapimem.py load nmihi.hex --go' (DPI-1, start by NMI): writes "Hi" to port BFh (the DPI logs it:
; 'bus log port BF') and returns to the interrupted program with RETN, nothing else changed.
; Build: E:\SAPI_GIT\Tools\pasmo-0.5.3\pasmo.exe --hex tests\z80\nmihi.asm tests\z80\nmihi.hex

        org 9000h
start:  push af
        ld a,'H'
        out (0BFh),a
        ld a,'i'
        out (0BFh),a
        pop af
        retn
