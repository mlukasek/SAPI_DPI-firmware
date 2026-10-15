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
        bit 7,e                 ; error: next command
        jr nz,next
        bit 2,e                 ; directory open: read all records
        jr nz,dirrec
        bit 1,e                 ; output ready?
        jr z,next
output: ld c,DATP
        in a,(c)
        ld c,LOGP
        out (c),a
        dec d
        jr nz,output
        jr next

; directory: D = bytes of the current record (status byte 2); read them, then STSR and the status again
dirrec: ld a,d
        or a
        jr z,next
dirbyte:
        ld c,DATP
        in a,(c)
        ld c,LOGP
        out (c),a
        dec d
        jr nz,dirbyte
        ld c,CMDP
        ld a,03h                ; STSR: status from byte 0 again
        out (c),a
        in a,(c)                ; byte 0: is the directory still open?
        ld e,a
        in a,(c)                ; byte 1
        in a,(c)                ; byte 2: bytes of the next record
        ld d,a
        in a,(c)                ; byte 3
        bit 2,e
        jr nz,dirrec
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
        ; step 13d: SD card (python 13d_repo_files 'fixture' creates /DPITEST)
        db 21h,9,"/DPITEST",0   ; CHDIR
        db 22h,0                ; GETCWD
        db 30h,9,0DAh,0C1h,"ba.txt",0   ; STAT of "žába.txt" in KOI-8cs2 (DAh = ž, C1h = á)
        db 30h,9,"L",0CFh,"dz.txt",0    ; STAT of "Lódz.txt": found as "Łódź.txt" (CFh = ó)
        db 42h,2,".",0          ; FILELIST of the current directory
        db 41h,2,".",0          ; READDIR
        db 30h,16,"/DPI/SECRET.INI",0   ; hidden: error 6, FatFs 4
        db 21h,2,"/",0          ; back to the root
        db 0FFh

        ds 2048-$,0FFh          ; 2 KB image like the other bench ROMs
