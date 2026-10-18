; WINLOOP.COM: maps the memory window of the DPI-1 and reads C000h for ever (DI). For the test of a reset of
; SAPI while the window is mapped (docs/funkce/okno.md): after /RTL the map register is 0 and RAM-1V answers at
; C000h again; the DPI must see that in U6 and never drive. Only a reset ends it.
; Build: E:\SAPI_GIT\Tools\pasmo-0.5.3\pasmo.exe tests\z80\winloop.asm tests\z80\winloop.com

        org 0100h
        di
        ld a,40h                ; MAP1 = H, MAP2 = L; b0-5 (the bank of ZRMD-1) 0, as CP/M left it here
        out (63h),a
loop:   ld a,(0C000h)
        ld a,(0FFFFh)
        jr loop
