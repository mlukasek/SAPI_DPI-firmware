; Sets the ECMON boot choice in RAM (003Bh) to 3 = CP/M from the ZRD-1V RAM disk, then stops.
; Use when ECMON stays in its menu after the PicoROM content was changed while the Z80 was running.
; Then load ECMON again (with SAPI held in reset) and reset: ECMON boots CP/M.
;
; Build: E:\SAPI_GIT\Tools\pasmo-0.5.3\pasmo.exe z80\setopt3.asm z80\setopt3.bin

        org 0000h

        di
        ld a,3
        ld (003Bh),a            ; ECMON boot choice: 3 = HDD (ZRD-1V)
stop:   jr stop

        ds 2048-$,0FFh
