; INT0T.COM: test of /INT0 from the DPI-1 under CP/M ('bus int0', docs/funkce/sapimem.md).
;   python tools/sapimem.py run tests/z80/int0t.com      then in the DPI console: bus log port BF, bus int0 100
; IM 1 with a handler at 0038h (RST 38h; the 3 bytes there go back at the end), I = 0 as in SAPI-FXS4 (the graphics
; cards and INTA). The handler counts the interrupts and writes the count to port BFh (the DPI logs it). Ends after
; 100 interrupts or about 20 s, prints the count (hex) and goes back to CP/M with interrupts off (as SAPI-FXS4).
; Build: E:\SAPI_GIT\Tools\pasmo-0.5.3\pasmo.exe tests\z80\int0t.asm tests\z80\int0t.com

N       equ 100
BDOS    equ 0005h

        org 0100h
        di
        ld hl,0038h
        ld de,save
        ld bc,3
        ldir
        ld a,0C3h               ; JP isr at 0038h
        ld (0038h),a
        ld hl,isr
        ld (0039h),hl
        im 1
        xor a
        ld i,a
        ld (count),a
        ld de,hello
        ld c,9
        call BDOS
        ld b,24                 ; about 24 x 0.85 s at 4 MHz
        ld hl,0
        ei
wait:   ld a,(count)            ; 13
        cp N                    ; 7
        jr z,done               ; 7
        dec hl                  ; 6
        ld a,h                  ; 4
        or l                    ; 4
        jr nz,wait              ; 12: 53 T per round, 65536 rounds
        djnz wait
done:   di
        ld hl,save
        ld de,0038h
        ld bc,3
        ldir
        ld de,result
        ld c,9
        call BDOS
        ld a,(count)
        rrca
        rrca
        rrca
        rrca
        call hexdig
        ld a,(count)
        call hexdig
        ld de,crlf
        ld c,9
        jp BDOS                 ; and from there back to the warm boot (the return address on the stack)

hexdig: and 0Fh
        add a,90h               ; 0-9 -> '0'-'9', A-F -> 'A'-'F'
        daa
        adc a,40h
        daa
        ld e,a
        ld c,2
        jp BDOS

; RST 38h (IM 1): count, report, EI before RET
isr:    push af
        ld a,(count)
        inc a
        ld (count),a
        out (0BFh),a
        pop af
        ei
        ret

hello:  db 'INT0T: IM 1, waiting for /INT0 (bus int0 100)',13,10,'$'
result: db 'INT0T: interrupts $'
crlf:   db 'h',13,10,'$'
save:   ds 3
count:  db 0
