; DPI-1L Repository API test ROM for SAPI-1 (JPR-1V ROM socket through PicoROM), step 13c
;
; Runs a table of Repository API commands on B0h (command/status) and B1h (data). For every command:
;   OUT (B0h),cmd; OUT (B1h),param...; 4x IN (B0h) status; if status bit 1 (output ready): status byte 2 x IN (B1h)
; Every byte it reads is written to port BFh, which no card decodes; the DPI sniffer records it ('log').
; Then it stops in a loop. Reset SAPI to run it again.
;
; Bench rules (docs/pracoviste.md): I/O with B = 0 (A10 = 0 for PicoROM), code below 0400h, never OUT (00h),
; no RAM, no stack, interrupts off.
;
; Build: E:\SAPI_GIT\Tools\pasmo-0.5.3\pasmo.exe z80\repotest.asm z80\repotest.bin

        org 0000h

CMDP    equ 0B0h
DATP    equ 0B1h
LOGP    equ 0BFh

start:  di
        ld b,0                  ; A8-A15 = 0 for IN r,(C) and OUT (C),r
        ld hl,table
next:   ld a,(hl)               ; command, FFh = end of the table
        cp 0FFh
        jr z,done
        inc hl
        ld c,CMDP
        out (c),a
        ld d,(hl)               ; number of parameter bytes
        inc hl
param:  ld a,d
        or a
        jr z,status
        ld a,(hl)
        inc hl
        ld c,DATP
        out (c),a
        dec d
        jr param
status: ld c,CMDP               ; status byte 0 -> E
        in a,(c)
        ld e,a
        ld c,LOGP
        out (c),a
        ld c,CMDP               ; status byte 1
        in a,(c)
        ld c,LOGP
        out (c),a
        ld c,CMDP               ; status byte 2 -> D (output length)
        in a,(c)
        ld d,a
        ld c,LOGP
        out (c),a
        ld c,CMDP               ; status byte 3
        in a,(c)
        ld c,LOGP
        out (c),a
        bit 1,e                 ; output ready?
        jr z,next
        bit 7,e                 ; not with an error
        jr nz,next
output: ld c,DATP
        in a,(c)
        ld c,LOGP
        out (c),a
        dec d
        jr nz,output
        jr next

done:   jr done

; command, number of parameter bytes, parameters
table:  db 00h,0                ; RESET
        db 06h,0                ; REVD
        db 05h,0                ; REV
        db 95h,0                ; INFO
        db 02h,0                ; SHASCII -> error 1
        db 60h,3,15,10,46       ; RTCSETD 15.10.2026 (46 = 2026 - 1980)
        db 61h,3,12,34,56       ; RTCSETT 12:34:56
        db 62h,0                ; RTCGETD
        db 63h,0                ; RTCGETT
        db 7Fh,0                ; unknown -> error 1
        db 0FFh

        ds 2048-$,0FFh          ; 2 KB image like the other bench ROMs
