; MEMZ80: the memory test of the bench test at the full speed of the Z80 (2026-10-20, docs/plan.md point 9;
; firmware/benchtest.c). The bus master has a strobe of 600 ns, the Z80 at 4 MHz reads in about 375 ns: memory
; at the edge of its speed passes the DPI and fails the Z80, so the same elements run here, on the Z80:
;   the 4 passes (pattern of the address written everywhere, read; its inverse written, read) and March C- twice
;   (up w0; up r0 w1; up r1 w0; down r0 w1; down r1 w0; down r0), on the pattern / its inverse and on 00h / FFh.
; The pattern of address HL is H xor L xor 5Ah, as pat() of benchtest.c.
; The DPI loads the program (to 8000h or 0100h: tools/gen_memz80.py assembles it for both), puts lo and hi into
; the block at BASE+2, starts it by NMI (sapimem_go) and reads the results there until done = 1. The program waits
; ~10 ms first: sapimem_go puts the 3 bytes at 0066h back 2 ms after the NMI, that must not hit a tested range.
; Interrupts stay off; at the end DI, HALT (the DPI starts its own HALT loop again).
; Build: tools/gen_memz80.py (pasmo --equ BASE=32768 / 256, into firmware/memz80.h)

        org BASE
        jr start
lo:     dw 0                    ; BASE+2: the first address tested
hi:     dw 0                    ; BASE+4: the last one
errs:   dw 0                    ; BASE+6: wrong bytes (stops at FFFFh)
first:  dw 0                    ; BASE+8: the first wrong address
bits:   db 0                    ; BASE+10: the bits that were wrong (OR)
done:   db 0                    ; BASE+11: 1 = through
firstel: db 0                   ; BASE+12: the element of the first wrong byte (index in table)
elidx:  db 0                    ; BASE+13: the element running now
elem:   db 0                    ; its flags: b0 down, b1 read, b2 the value read is 1, b3 write, b4 the value
                                ; written is 1, b5 the background 00h/FFh instead of the pattern

start:  di
        ld sp,stack
        ld bc,1000              ; ~10 ms at 4 MHz (40 T a turn)
wait:   ex (sp),hl
        ex (sp),hl
        dec bc
        ld a,b
        or c
        jr nz,wait
        ld hl,table
        xor a
        ld (elidx),a
next:   ld a,(hl)
        cp 0FFh
        jr z,finish
        ld (elem),a
        inc hl
        push hl
        call run
        pop hl
        ld a,(elidx)
        inc a
        ld (elidx),a
        jr next
finish: ld a,1
        ld (done),a
        di
stop:   halt
        jr stop

; one element over lo..hi (up) or hi..lo (down)
run:    ld a,(elem)
        ld hl,(lo)
        bit 0,a
        jr z,loop
        ld hl,(hi)
loop:   ld a,(elem)
        bit 1,a
        jr z,nord
        ld c,0
        bit 2,a
        jr z,rd0
        inc c
rd0:    call val
        ld b,a                  ; B = expected
        ld a,(hl)
        cp b
        call nz,wrong
nord:   ld a,(elem)
        bit 3,a
        jr z,nowr
        ld c,0
        bit 4,a
        jr z,wr0
        inc c
wr0:    call val
        ld (hl),a
nowr:   ld a,(elem)
        bit 0,a
        jr nz,down
        ld de,(hi)              ; up: through at hi
        or a
        push hl
        sbc hl,de
        pop hl
        ret z
        inc hl
        jr loop
down:   ld de,(lo)              ; down: through at lo
        or a
        push hl
        sbc hl,de
        pop hl
        ret z
        dec hl
        jr loop

; A = the value of bit C (0 or 1) at address HL
val:    ld a,(elem)
        bit 5,a
        jr nz,solid
        ld a,h
        xor l
        xor 5Ah
        bit 0,c
        ret z
        cpl
        ret
solid:  xor a
        bit 0,c
        ret z
        cpl
        ret

; A = the byte read, B = the one expected, HL the address
wrong:  xor b
        ld c,a
        ld a,(bits)
        or c
        ld (bits),a
        ld de,(errs)
        ld a,d
        or e
        jr nz,count
        ld (first),hl
        ld a,(elidx)
        ld (firstel),a
count:  inc de
        ld a,d
        or e
        ret z                   ; FFFFh: stays
        ld (errs),de
        ret

table:  db 08h, 02h, 18h, 06h                   ; the 4 passes: w0, r0, w1, r1 (all up)
        db 08h, 1Ah, 0Eh, 1Bh, 0Fh, 03h         ; March C- on the pattern
        db 28h, 3Ah, 2Eh, 3Bh, 2Fh, 23h         ; March C- on 00h/FFh
        db 0FFh

        ds 32
stack:
