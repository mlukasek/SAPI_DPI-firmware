; RAMX: thorough tests of the RAM of SAPI on the Z80 at full speed (2026-10-24, after the bad chip of the RAM-1V;
; docs/mereni.md). The bad chip read wrongly only operands right after an opcode fetch, which the memory test of the
; bench test (data reads) never does; so besides the data tests (March C-, the address pattern, LFSR data, walking
; bits, alternating 00/FF, hammer) there is test 7: the PC fills the tested range with random ALU instructions
; (tools/ramx.py), the Z80 runs them and A and the carry are compared with what the PC computed.
; The PC (the DPI) loads the program (BASE 8000h tests 0000h-7FFFh, BASE 0100h tests 8000h-F7FFh), writes the block
; at BASE+2, starts it by NMI (bus go) and reads the results there until done = 1. The program waits ~10 ms first:
; bus go puts the 3 bytes at 0066h back 2 ms after the NMI. Interrupts off; at the end DI, HALT.
; Build: pasmo --equ BASE=32768 tests/z80/ramx.asm ramx8000.bin (and BASE=256), tools/ramx.py does it.

        org BASE
        jr start
test:   db 0            ; +2  1 March C-, 2 address pattern, 3 LFSR data, 4 walking bits, 5 alternating, 6 hammer,
                        ;     7 run the code in the range
ival:   db 0            ; +3  the register I during the test (the refresh address A8-A15)
lo:     dw 0            ; +4  the first address tested
hi:     dw 0            ; +6  the last one
passes: dw 1            ; +8
seed:   dw 1            ; +10 1: the background byte, 2 and 6: the pattern key, 3: the LFSR state, 5: the byte
expv:   dw 0            ; +12 7: the expected A (low) and carry (high)
rbc:    dw 0            ; +14 7: BC, DE, HL when the code starts (A = 0, carry 0)
rde:    dw 0            ; +16
rhl:    dw 0            ; +18
errs:   dw 0            ; +20 wrong reads (stops at FFFFh)
first:  dw 0            ; +22 the first wrong address (7: the pass)
bits:   db 0            ; +24 the bits that were wrong (OR)
done:   db 0            ; +25 1 = through
got:    db 0            ; +26 the first wrong byte
exp:    db 0            ; +27 and what it should have been
pass:   dw 0            ; +28 the pass running
log:    ds 32           ; +30 the first 8 errors: address, got, expected
cnt:    dw 0            ; +62 hi - lo + 1
ssum:   dw 0            ; +64 lo + hi (hammer)
tmpa:   dw 0
tmpg:   db 0
wv:     db 0

start:  di
        ld sp,stack
        ld bc,1000              ; ~10 ms (40 T a turn)
wt:     ex (sp),hl
        ex (sp),hl
        dec bc
        ld a,b
        or c
        jr nz,wt
        ld a,(ival)
        ld i,a
        ld hl,(hi)
        ld de,(lo)
        or a
        sbc hl,de
        inc hl
        ld (cnt),hl
        ld hl,0
        ld (pass),hl
ploop:  ld hl,(pass)
        ld de,(passes)
        or a
        sbc hl,de
        jr nc,fin
        ld a,(test)
        call dispatch
        ld hl,(pass)
        inc hl
        ld (pass),hl
        jr ploop
fin:    ld a,1
        ld (done),a
        di
        halt
        jr fin

dispatch:
        dec a
        jp z,march
        dec a
        jp z,apat
        dec a
        jp z,lfsr
        dec a
        jp z,walk
        dec a
        jp z,alt
        dec a
        jp z,ham
        dec a
        jp z,exec
        ret

; a wrong read: HL the address, A what was read, E what it should have been (all registers kept)
err:    push af
        push bc
        push de
        push hl
        ld (tmpg),a
        ld (tmpa),hl
        xor e
        ld c,a
        ld a,(bits)
        or c
        ld (bits),a
        ld hl,(errs)
        ld a,h
        or l
        jr nz,err1
        ld hl,(tmpa)
        ld (first),hl
        ld a,(tmpg)
        ld (got),a
        ld a,e
        ld (exp),a
        ld hl,0
err1:   ld a,h
        or a
        jr nz,err2
        ld a,l
        cp 8
        jr nc,err2
        add a,a
        add a,a
        ld c,a
        ld b,0
        push hl
        ld hl,log
        add hl,bc
        ld bc,(tmpa)
        ld (hl),c
        inc hl
        ld (hl),b
        inc hl
        ld a,(tmpg)
        ld (hl),a
        inc hl
        ld (hl),e
        pop hl
err2:   inc hl
        ld a,h
        or l
        jr z,err3
        ld (errs),hl
err3:   pop hl
        pop de
        pop bc
        pop af
        ret

; D everywhere, upwards
fillup: ld hl,(lo)
        ld bc,(cnt)
fu1:    ld (hl),d
        inc hl
        dec bc
        ld a,b
        or c
        jr nz,fu1
        ret
; read E, write D, upwards / downwards
rwup:   ld hl,(lo)
        ld bc,(cnt)
ru1:    ld a,(hl)
        cp e
        call nz,err
        ld (hl),d
        inc hl
        dec bc
        ld a,b
        or c
        jr nz,ru1
        ret
rwdn:   ld hl,(hi)
        ld bc,(cnt)
rd1:    ld a,(hl)
        cp e
        call nz,err
        ld (hl),d
        dec hl
        dec bc
        ld a,b
        or c
        jr nz,rd1
        ret
; read E only, upwards
rup:    ld hl,(lo)
        ld bc,(cnt)
rp1:    ld a,(hl)
        cp e
        call nz,err
        inc hl
        dec bc
        ld a,b
        or c
        jr nz,rp1
        ret

; 1: March C- on the background byte b and its inverse: up w b; up r b w /b; up r /b w b; down r b w /b;
; down r /b w b; down r b
march:  ld a,(seed)
        ld d,a
        call fillup
        ld a,(seed)
        ld e,a
        cpl
        ld d,a
        call rwup
        ld a,(seed)
        ld d,a
        cpl
        ld e,a
        call rwup
        ld a,(seed)
        ld e,a
        cpl
        ld d,a
        call rwdn
        ld a,(seed)
        ld d,a
        cpl
        ld e,a
        call rwdn
        ld a,(seed)
        ld e,a
        ld d,a
        jp rwdn

; 2: the pattern H xor L xor key everywhere, read; then with the inverse key
apat:   ld a,(seed)
        ld d,a
        call apw
        call apr
        ld a,(seed)
        cpl
        ld d,a
        call apw
        jp apr
apw:    ld hl,(lo)
        ld bc,(cnt)
aw1:    ld a,h
        xor l
        xor d
        ld (hl),a
        inc hl
        dec bc
        ld a,b
        or c
        jr nz,aw1
        ret
apr:    ld hl,(lo)
        ld bc,(cnt)
ar1:    ld a,h
        xor l
        xor d
        ld e,a
        ld a,(hl)
        cp e
        call nz,err
        inc hl
        dec bc
        ld a,b
        or c
        jr nz,ar1
        ret

; 3: LFSR data (16 bits, Galois, taps B400h) from the seed, read back
lfsr:   exx
        ld de,(seed)
        exx
        ld hl,(lo)
        ld bc,(cnt)
lw1:    exx
        call step
        exx
        ld (hl),a
        inc hl
        dec bc
        ld a,b
        or c
        jr nz,lw1
        exx
        ld de,(seed)
        exx
        ld hl,(lo)
        ld bc,(cnt)
lr1:    exx
        call step
        exx
        ld e,a
        ld a,(hl)
        cp e
        call nz,err
        inc hl
        dec bc
        ld a,b
        or c
        jr nz,lr1
        ret
step:   srl d
        rr e
        jr nc,st1
        ld a,d
        xor 0B4h
        ld d,a
st1:    ld a,e
        ret

; 4: one bit set (01h ... 80h) everywhere, read; then one bit clear (FEh ... 7Fh)
walk:   ld a,1
wk1:    ld (wv),a
        ld d,a
        call fillup
        ld a,(wv)
        ld e,a
        call rup
        ld a,(wv)
        cpl
        ld d,a
        call fillup
        ld a,(wv)
        cpl
        ld e,a
        call rup
        ld a,(wv)
        add a,a
        jr nz,wk1
        ret

; 5: b, /b, b, /b ... (all 8 data lines switch at every read), read; then /b, b, ...
alt:    ld a,(seed)
        ld d,a
        call altw
        call altr
        ld a,(seed)
        cpl
        ld d,a
        call altw
        jp altr
altw:   ld hl,(lo)
        ld bc,(cnt)
        ld a,d
alw1:   ld (hl),a
        cpl
        inc hl
        ld e,a
        dec bc
        ld a,b
        or c
        ld a,e
        jr nz,alw1
        ret
altr:   ld hl,(lo)
        ld bc,(cnt)
        ld e,d
alr1:   ld a,(hl)
        cp e
        call nz,err
        ld a,e
        cpl
        ld e,a
        inc hl
        dec bc
        ld a,b
        or c
        jr nz,alr1
        ret

; 6: the address pattern, then for every X: read X, its mirror Y = lo + hi - X, X, Y (most address lines switch)
ham:    ld a,(seed)
        ld d,a
        call apw
        ld hl,(lo)
        ld de,(hi)
        add hl,de
        ld (ssum),hl
        ld hl,(lo)
        ld bc,(cnt)
hm1:    push bc
        call chk
        push hl
        ld de,(ssum)
        ex de,hl
        or a
        sbc hl,de
        call chk
        ex de,hl
        call chk
        ex de,hl
        call chk
        pop hl
        inc hl
        pop bc
        dec bc
        ld a,b
        or c
        jr nz,hm1
        ret
chk:    push de
        ld a,(seed)
        xor h
        xor l
        ld e,a
        ld a,(hl)
        cp e
        call nz,err
        pop de
        ret

; 7: run the code at lo (random ALU instructions from the PC, RET at the end) with A = 0, carry 0
exec:   ld bc,(rbc)
        ld de,(rde)
        ld hl,(rhl)
        ld ix,(lo)
        xor a
        call jix
        ld b,a
        ld a,0
        rla
        ld c,a
        ld a,(expv+1)
        cp c
        jr nz,exbad
        ld a,(expv)
        cp b
        ret z
exbad:  ld hl,(pass)
        ld a,(expv)
        ld e,a
        ld a,b
        jp err
jix:    jp (ix)

        ds 64
stack:
