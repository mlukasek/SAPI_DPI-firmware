; RAMTEST.COM: a memory test of the whole TPA under CP/M on the Z80 at full speed, without the DPI (2026-10-24; for
; anyone with a SAPI-1 or another CP/M Z80 machine; docs/funkce/ramtest.md). Born from the bad chip of the RAM-1V
; (docs/mereni.md 2026-10-23/24): a weak cell read wrongly only as an operand right after an opcode fetch (M1 and
; its refresh), never in ordinary data reads. So the main test makes every byte of the TPA an operand: triplets
; "op n RET" (op = XOR n, LD A,n, ADD A,n or OR n with A = 0) everywhere, each run by CALL and A compared with n:
; the exact address and the bits read wrongly. 24 patterns (00, FF, 55, AA, walking 1, walking 0, the address,
; a hash of it), each in the 3 positions; then the data tests (March C- on 4 backgrounds, the address pattern,
; LFSR data, walking bits, alternating b / /b, hammer). Rounds until a key, the register I 00h, 40h, 80h, C0h in
; turn (the refresh address). The table of weak places at the end.
; The range: from the end of the program to below the BDOS ((0006h) - 7), then the program's own place from a copy
; at 8000h (the copy saves it, tests it and puts it back). Page 0 and the BDOS / BIOS are not tested; the CCP is
; overwritten (CP/M loads it again at the end, warm boot). A bad chip can make the program run away: back up RAM
; disks first.
; Build: tools/gen_ramtest.py (pasmo twice: the copy for 8000h, then the program at 0100h with it inside).

BDOS    equ 0005h
ST      equ 0080h               ; the state kept over the rounds: page 0 (the command tail), never tested
ROUND   equ ST+0                ; rounds through (word)
TOTAL   equ ST+2                ; wrong reads in all (word, stops at FFFFh)
NENT    equ ST+4                ; entries in the table
SHOWN   equ ST+5                ; errors printed this round
IORIG   equ ST+6                ; I and IFF2 of CP/M
AEND    equ ST+8                ; the end of the program at 0100h (for the copy)
TOPHI   equ ST+10               ; the last address tested
TABLE   equ ST+12               ; the weak places: address (2), bits (1), count (2)
NTAB    equ 23
HIGHORG equ 8000h

        if HICOPY
        org HIGHORG
        else
        org 0100h
        endif
        jp begin                ; +0: the program from CP/M (unused in the copy)
        jp cont                 ; +3: the copy: phase 2; the program: the next round (from the copy)

; ---- the program at 0100h ----
        if HICOPY = 0
begin:  ld sp,stack
        ld a,i                  ; P/V = IFF2
        di
        ld (IORIG),a
        ld a,0
        jp po,bg1
        inc a
bg1:    ld (IORIG+1),a
        ld hl,ST+2
        ld b,126
bg2:    ld (hl),0
        inc hl
        djnz bg2
        ld hl,0
        ld (ROUND),hl
        ld hl,aend
        ld (AEND),hl
        ld hl,(6)               ; the BDOS entry: its base is 6 below
        ld de,7
        or a
        sbc hl,de
        ld (TOPHI),hl
        ld de,HIGHORG+(bimg_end-bimg)+(aend-0100h)+64
        or a
        sbc hl,de
        jr nc,bg3
        ld de,msgsmall
        call puts
        jp exit
bg3:    ld de,msghello
        call puts
        ld hl,(AEND)
        call phex4
        ld e,'-'
        call putc
        ld hl,(TOPHI)
        call phex4
        ld de,msghello2
        call puts
cont:
round:  ld sp,stack
        di
        xor a
        ld (SHOWN),a
        ld a,(ROUND)            ; I = 00h, 40h, 80h, C0h in turn
        rrca
        rrca
        and 0C0h
        ld i,a
        ld hl,(AEND)
        ld (lo),hl
        ld hl,(TOPHI)
        ld (hi),hl
        call trange
        call keyq
        ld hl,bimg              ; the copy to 8000h, the place of the program tested from there
        ld de,HIGHORG
        ld bc,bimg_end-bimg
        ldir
        jp HIGHORG+3
        endif

; ---- the copy at 8000h ----
        if HICOPY
begin:
cont:   ld sp,stack
        di
        ld hl,0100h             ; save the program, test its place, put it back
        ld de,save
        ld bc,(AEND)
        dec b                   ; - 0100h
        ldir
        ld hl,0100h
        ld (lo),hl
        ld hl,(AEND)
        dec hl
        ld (hi),hl
        call trange
        ld hl,save
        ld de,0100h
        ld bc,(AEND)
        dec b
        ldir
        ld hl,(ROUND)
        inc hl
        ld (ROUND),hl
        ld de,msground          ; "round n (I=xx): errors in all n"
        call puts
        ld hl,(ROUND)
        call pdec
        ld de,msgi
        call puts
        ld a,i
        call phex2
        ld de,msgtot
        call puts
        ld hl,(TOTAL)
        call pdec
        ld de,crlf
        call puts
        call keyq
        jp 0103h
        endif

; ---- the tests of the range lo..hi ----
trange: ld hl,(hi)
        ld de,(lo)
        or a
        sbc hl,de
        inc hl
        ld (cnt),hl
        ld hl,pats              ; the triplets: kind, value, opcode; 3 positions each
tr1:    ld a,(hl)
        cp 0FFh
        jr z,tr3
        ld (pkind),a
        inc hl
        ld a,(hl)
        ld (pval),a
        inc hl
        ld a,(hl)
        ld (topc),a
        inc hl
        push hl
        xor a
tr2:    ld (toff),a
        call tfill
        call tchk
        ld a,(toff)
        inc a
        cp 3
        jr c,tr2
        pop hl
        jr tr1
tr3:    xor a                   ; the data tests
        ld (seed),a
        call march
        ld a,55h
        ld (seed),a
        call march
        ld a,33h
        ld (seed),a
        call march
        ld a,0Fh
        ld (seed),a
        call march
        ld a,5Ah
        ld (seed),a
        call apat
        ld hl,0ACE1h
        ld (lseed),hl
        call lfsr
        ld hl,(ROUND)
        set 0,l
        ld (lseed),hl
        call lfsr
        call walk
        xor a
        ld (seed),a
        call alt
        ld a,55h
        ld (seed),a
        call alt
        ld a,0A5h
        ld (seed),a
        jp ham

; the pattern value for the operand at HL (keeps BC, DE, HL): 0 the value, 1 H xor L xor value, 2 a hash
pnext:  ld a,(pkind)
        or a
        jr nz,pn1
        ld a,(pval)
        ret
pn1:    push bc
        ld c,a
        ld a,(pval)
        ld b,a
        dec c
        jr nz,pn2
        ld a,h
        xor l
        xor b
        pop bc
        ret
pn2:    ld a,h
        rlca
        rlca
        rlca
        xor l
        add a,b
        ld c,a
        rrca
        rrca
        xor c
        add a,l
        pop bc
        ret

; the triplets "op n RET" over the range, the position at lo = toff (0 op, 1 n, 2 RET)
tfill:  ld hl,(lo)
        ld bc,(cnt)
        ld a,(toff)
        ld (tk),a
tf1:    ld a,(tk)
        or a
        jr nz,tf2
        ld a,(topc)
        jr tf4
tf2:    dec a
        jr nz,tf3
        call pnext
        jr tf4
tf3:    ld a,0C9h
tf4:    ld (hl),a
        ld a,(tk)
        inc a
        cp 3
        jr c,tf5
        xor a
tf5:    ld (tk),a
        inc hl
        dec bc
        ld a,b
        or c
        jr nz,tf1
        ret
; every whole triplet run by CALL with A = 0: A must be n
tchk:   ld hl,(lo)
        ld bc,(cnt)
        ld a,(toff)
        ld (tk),a
tc1:    ld a,(tk)
        or a
        jr nz,tc9
        ld a,b                  ; a whole triplet left?
        or a
        jr nz,tc2
        ld a,c
        cp 3
        ret c
tc2:    push hl
        push bc
        inc hl
        call pnext
        ld e,a
        dec hl
        push de
        xor a
        call jphl
        pop de
        pop bc
        pop hl
        cp e
        jr z,tc9
        inc hl
        call err
        dec hl
tc9:    ld a,(tk)
        inc a
        cp 3
        jr c,tc10
        xor a
tc10:   ld (tk),a
        inc hl
        dec bc
        ld a,b
        or c
        jr nz,tc1
        ret
jphl:   jp (hl)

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
; read E and write D, upwards / downwards; read E only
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

; March C- on the background b and its inverse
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

; the pattern H xor L xor key, read; then with the inverse key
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

; LFSR data (16 bits, taps B400h) from lseed, read back
lfsr:   exx
        ld de,(lseed)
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
        ld de,(lseed)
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

; one bit set everywhere, read; one bit clear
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

; b, /b, b, /b ... read; then /b, b ...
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

; the address pattern, then for every X: X, its mirror lo + hi - X, X, the mirror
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

; a wrong read: HL the address, A what was read, E what it should be (all registers kept): into the table, printed
; (12 a round at most)
err:    push af
        push bc
        push de
        push hl
        ld (egot),a
        ld (eadr),hl
        xor e
        ld (ebits),a
        ld a,e
        ld (eexp),a
        ld hl,(TOTAL)
        inc hl
        ld a,h
        or l
        jr z,er1
        ld (TOTAL),hl
er1:    ld hl,TABLE
        ld a,(NENT)
        or a
        jr z,er3
        ld b,a
er2:    ld e,(hl)
        inc hl
        ld d,(hl)
        dec hl
        push hl
        ld hl,(eadr)
        or a
        sbc hl,de
        pop hl
        jr z,er5
        ld de,5
        add hl,de
        djnz er2
er3:    ld a,(NENT)
        cp NTAB
        jr nc,er6
        inc a
        ld (NENT),a
        ld de,(eadr)
        ld (hl),e
        inc hl
        ld (hl),d
        inc hl
        ld a,(ebits)
        ld (hl),a
        inc hl
        ld (hl),1
        inc hl
        ld (hl),0
        jr er6
er5:    inc hl
        inc hl
        ld a,(ebits)
        or (hl)
        ld (hl),a
        inc hl
        ld e,(hl)
        inc hl
        ld d,(hl)
        inc de
        ld a,d
        or e
        jr z,er6
        ld (hl),d
        dec hl
        ld (hl),e
er6:    ld a,(SHOWN)
        cp 12
        jr nc,er7
        inc a
        ld (SHOWN),a
        ld de,msgerr            ; "  error at HHHH: read GG, should be EE (bits BB)"
        call puts
        ld hl,(eadr)
        call phex4
        ld de,msgerr2
        call puts
        ld a,(egot)
        call phex2
        ld de,msgerr3
        call puts
        ld a,(eexp)
        call phex2
        ld de,msgerr4
        call puts
        ld a,(ebits)
        call phex2
        ld de,msgerr5
        call puts
er7:    pop hl
        pop de
        pop bc
        pop af
        ret

; a key: the end (the table, I and the interrupts back, warm boot)
keyq:   ld c,11
        call BDOS
        or a
        ret z
        ld c,1
        call BDOS
exit:   ld de,msgend
        call puts
        ld hl,(ROUND)
        call pdec
        ld de,msgtot2
        call puts
        ld hl,(TOTAL)
        call pdec
        ld de,crlf
        call puts
        ld a,(NENT)
        or a
        jr z,ex3
        ld b,a
        ld hl,TABLE
        ld de,msgtab
        push hl
        push bc
        call puts
        pop bc
        pop hl
ex2:    push bc
        ld e,(hl)
        inc hl
        ld d,(hl)
        inc hl
        push hl
        ex de,hl
        ld de,msgsp
        push hl
        call puts
        pop hl
        call phex4
        ld de,msgsp
        call puts
        pop hl
        ld a,(hl)
        inc hl
        push hl
        call phex2
        ld de,msgsp
        call puts
        pop hl
        ld e,(hl)
        inc hl
        ld d,(hl)
        inc hl
        push hl
        ex de,hl
        call pdec
        ld de,crlf
        call puts
        pop hl
        pop bc
        djnz ex2
        jr ex4
ex3:    ld de,msgnone
        call puts
ex4:    ld a,(IORIG)
        ld i,a
        ld a,(IORIG+1)
        or a
        jr z,ex5
        ei
ex5:    jp 0

; the console
puts:   ld c,9
        jp BDOS
putc:   ld c,2
        jp BDOS
phex4:  ld a,h
        push hl
        call phex2
        pop hl
        ld a,l
phex2:  push af
        rrca
        rrca
        rrca
        rrca
        call phexd
        pop af
phexd:  and 0Fh
        add a,'0'
        cp '9'+1
        jr c,phx1
        add a,7
phx1:   ld e,a
        jr putc
; HL in decimal
pdec:   ld b,0
        ld de,10000
        call pdd
        ld de,1000
        call pdd
        ld de,100
        call pdd
        ld de,10
        call pdd
        ld a,l
        add a,'0'
        ld e,a
        jr putc
pdd:    ld a,'0'-1
pd1:    inc a
        or a
        sbc hl,de
        jr nc,pd1
        add hl,de
        cp '0'
        jr nz,pd2
        bit 0,b
        ret z
pd2:    ld b,1
        push hl
        push bc
        ld e,a
        call putc
        pop bc
        pop hl
        ret

; kind, value, opcode (XOR n EEh, LD A,n 3Eh, ADD A,n C6h, OR n F6h); FFh the end
pats:   db 0,00h,0EEh, 0,0FFh,3Eh, 0,55h,0C6h, 0,0AAh,0F6h
        db 0,01h,0EEh, 0,02h,3Eh, 0,04h,0C6h, 0,08h,0F6h, 0,10h,0EEh, 0,20h,3Eh, 0,40h,0C6h, 0,80h,0F6h
        db 0,0FEh,3Eh, 0,0FDh,0C6h, 0,0FBh,0F6h, 0,0F7h,0EEh, 0,0EFh,3Eh, 0,0DFh,0C6h, 0,0BFh,0F6h, 0,7Fh,0EEh
        db 1,00h,0C6h, 1,0FFh,0EEh, 2,00h,0F6h, 2,5Ah,3Eh
        db 0FFh

msghello:
        db 13,10,'RAMTEST: test pameti TPA na Z80 v plne rychlosti, kazdy bajt i jako operand po M1',13,10
        db 'Rozsah ','$'
msghello2:
        db ' a misto programu 0100-..., kola dokola, klavesa = konec',13,10
        db 'Pozor: vadna pamet muze rozhodit program, RAM disky predem zazalohovat.',13,10,'$'
msgsmall:
        db 13,10,'RAMTEST: malo pameti (potreba TPA az nad 9000h)',13,10,'$'
msground:
        db 'kolo ','$'
msgi:   db ' (I=','$'
msgtot: db 'h), chyb celkem ','$'
msgtot2:
        db ', chyb celkem ','$'
msgerr: db '  chyba na ','$'
msgerr2:
        db ': precteno ','$'
msgerr3:
        db ', ma byt ','$'
msgerr4:
        db ' (bity ','$'
msgerr5:
        db ')',13,10,'$'
msgend: db 13,10,'RAMTEST konec, kol ','$'
msgtab: db 'Slaba mista (adresa, vadne bity, kolikrat):',13,10,'$'
msgnone:
        db 'Zadna chyba.',13,10,'$'
msgsp:  db '  ','$'
crlf:   db 13,10,'$'

lo:     dw 0
hi:     dw 0
cnt:    dw 0
ssum:   dw 0
lseed:  dw 0
seed:   db 0
wv:     db 0
pkind:  db 0
pval:   db 0
topc:   db 0
toff:   db 0
tk:     db 0
egot:   db 0
eexp:   db 0
ebits:  db 0
eadr:   dw 0
        ds 96
stack:

        if HICOPY
save:                           ; the program at 0100h kept here during phase 2
        else
bimg:   incbin "ramtestb.bin"   ; the copy for 8000h
bimg_end:
aend:
        endif
