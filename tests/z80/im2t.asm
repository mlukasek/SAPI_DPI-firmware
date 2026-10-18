; IM2T.COM: test of the IM 2 vector from the DPI-1 under CP/M ('bus int0 <n> 40', docs/funkce/sapimem.md).
;   python tools/sapimem.py run tests/z80/im2t.com      then in the DPI console: bus log port BF, bus int0 100 40
; I = 04h, the table at 0400h-0500h all 05h: any wrong vector (or the empty bus, when the DPI does not drive it)
; jumps to 0505h ('wrong': writes EEh to BFh, counts). Only the entry of vector 40h points to 0600h ('good': counts,
; writes the count to BFh). Ends after 100 good interrupts or about 20 s, prints both counts (hex), then IM 1, I = 0
; and interrupts off as INT0T.COM leaves them. Only even vectors other than 40h: an odd one reads half an entry.
; Build: E:\SAPI_GIT\Tools\pasmo-0.5.3\pasmo.exe tests\z80\im2t.asm tests\z80\im2t.com

N       equ 100
BDOS    equ 0005h
VEC     equ 40h

        org 0100h
        di
        ld hl,good
        ld (table+VEC),hl
        ld a,high table
        ld i,a
        im 2
        xor a
        ld (count),a
        ld (bad),a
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
        im 1
        xor a
        ld i,a
        ld de,result
        ld c,9
        call BDOS
        ld a,(count)
        call hex2
        ld de,result2
        ld c,9
        call BDOS
        ld a,(bad)
        call hex2
        ld de,crlf
        ld c,9
        jp BDOS                 ; and from there back to the warm boot (the return address on the stack)

hex2:   push af
        rrca
        rrca
        rrca
        rrca
        call hexdig
        pop af
hexdig: and 0Fh
        add a,90h               ; 0-9 -> '0'-'9', A-F -> 'A'-'F'
        daa
        adc a,40h
        daa
        ld e,a
        ld c,2
        jp BDOS

hello:  db 'IM2T: IM 2, I = 04h, waiting for /INT0 with vector 40h (bus int0 100 40)',13,10,'$'
result: db 'IM2T: good interrupts $'
result2: db 'h, wrong vectors $'
crlf:   db 'h',13,10,'$'
count:  db 0
bad:    db 0

        ds 0400h-$
table:  ds 257,05h              ; 0400h-0500h: every entry 0505h

        ds 0505h-$
wrong:  push af                 ; 0505h: a vector other than 40h
        ld a,(bad)
        inc a
        ld (bad),a
        ld a,0EEh
        out (0BFh),a
        pop af
        ei
        reti

        ds 0600h-$
good:   push af                 ; 0600h: vector 40h
        ld a,(count)
        inc a
        ld (count),a
        out (0BFh),a
        pop af
        ei
        reti
