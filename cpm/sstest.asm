; SSTEST.COM: a small program for tools/sapisync.py run. It prints its command line, the BDOS version and the files
; of a drive like DIR (4 in a row, then how many), so the screens of the real SAPI and of SAPIemu show at once whether
; the disks are the same:  sstest  |  sstest d:  |  sstest b:*.com
; Build: E:\SAPI_GIT\Tools\pasmo-0.5.3\pasmo.exe cpm\sstest.asm cpm\sstest.com

BDOS    equ 0005h
FCB     equ 005Ch
DMA     equ 0080h

        org 0100h
        ld sp,stack
        ld de,title
        call print
        ld hl,DMA               ; the command line: its length, then the text
        ld b,(hl)
        inc hl
tailch: ld a,b
        or a
        jr z,taildn
        ld a,(hl)
        call putc
        inc hl
        dec b
        jr tailch
taildn: ld de,crlf
        call print
        ld de,vertxt            ; BDOS 12: the version in L
        call print
        ld c,12
        call BDOS
        ld a,l
        call hex8
        ld de,crlf
        call print

        ld a,(FCB+1)            ; no name given: all files of the drive
        cp ' '
        jr nz,search
        ld hl,FCB+1
        ld b,11
allq:   ld (hl),'?'
        inc hl
        djnz allq
search: xor a
        ld (FCB+12),a           ; extent 0 only: each file once
        ld c,17                 ; search first
        ld de,FCB
        call BDOS
entry:  cp 0FFh
        jr z,nomore
        add a,a                 ; the entry at DMA + 32 * A
        add a,a
        add a,a
        add a,a
        add a,a
        ld l,a
        ld h,0
        ld de,DMA+1
        add hl,de
        ld b,8
name:   ld a,(hl)
        and 7Fh
        call putc
        inc hl
        djnz name
        ld a,'.'
        call putc
        ld b,3
ext:    ld a,(hl)
        and 7Fh
        call putc
        inc hl
        djnz ext
        ld hl,count
        inc (hl)
        ld a,(col)
        inc a
        cp 4
        jr nz,samerow
        xor a
        ld (col),a
        ld de,crlf
        jr nextf
samerow:
        ld (col),a
        ld de,gap
nextf:  call print
        ld c,18                 ; search next
        ld de,FCB
        call BDOS
        jr entry
nomore: ld a,(col)
        or a
        ld de,crlf
        call nz,print
        ld a,(count)
        call hex8
        ld de,files
        call print
        jp 0                    ; the warm boot

putc:   push hl                 ; A to the console
        push bc
        ld e,a
        ld c,2
        call BDOS
        pop bc
        pop hl
        ret

print:  ld c,9                  ; the text at DE up to '$'
        jp BDOS

hex8:   push af                 ; A as two hex digits
        rrca
        rrca
        rrca
        rrca
        call hex4
        pop af
hex4:   and 0Fh
        add a,90h
        daa
        adc a,40h
        daa
        jp putc

title:  db 'SSTEST (tools/sapisync.py):$'
vertxt: db 'BDOS version $'
gap:    db '  $'
files:  db 'h files',13,10,'$'
crlf:   db 13,10,'$'
col:    db 0
count:  db 0
        ds 64
stack:
