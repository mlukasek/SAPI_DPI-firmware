; RAMTEST.COM: a memory test of the whole TPA under CP/M on the Z80 at full speed, without the DPI (2026-10-24; for
; anyone with a SAPI-1 or another CP/M Z80 machine; docs/funkce/ramtest.md). Born from the bad chip of the RAM-1V
; (docs/mereni.md 2026-10-23/24): a weak cell read wrongly only as an operand right after an opcode fetch (M1 and
; its refresh), never in ordinary data reads. So the main test makes every byte of the TPA an operand: triplets
; "op n RET" (op = XOR n, LD A,n, ADD A,n or OR n with A = 0) everywhere, each run by CALL and A compared with n:
; the exact address and the bits read wrongly. 24 patterns (00, FF, 55, AA, walking 1, walking 0, the address,
; a hash of it), each in the 3 positions; then the data tests (March C- on 4 backgrounds, the address pattern,
; LFSR data, walking bits, alternating b / /b, hammer). Rounds until a key, the register I 00h, 40h, 80h, C0h in
; turn (the refresh address). The table of weak places at the end. A dot every second or two: when the dots stop,
; the program has crashed, which is a result too (most likely the memory). RAMTEST H: the deep mode (chains of
; operands, docs/funkce/ramtest.md); RAMTEST L: the loop mode (the loop of ZRDT that found the bad chip, slid
; over the memory byte by byte); RAMTEST [H|L] lo hi: only the range lo..hi (hex).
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
NTAB    equ 21
RST38   equ ST+117              ; the 3 bytes of CP/M at 0038h (the trap is there during a test)
RLO     equ ST+122              ; the range given (default 0000h-FFFFh)
RHI     equ ST+124
COL     equ ST+126              ; dots on the line
MODE    equ ST+127              ; 0 normal, 1 deep (RAMTEST H), 2 loop (RAMTEST L)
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
        call args               ; [H] [lo hi] (before the state clears the command tail)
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
        ld a,(mode0)
        ld (MODE),a
        ld hl,0038h
        ld de,RST38
        ld bc,3
        ldir
        ld hl,(rlo0)
        ld (RLO),hl
        ld hl,(rhi0)
        ld (RHI),hl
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
        ld hl,(RLO)             ; a range given
        ld a,h
        or l
        jr nz,bg4
        ld hl,(RHI)
        inc hl
        ld a,h
        or l
        jr z,bg5
bg4:    ld de,msgrange
        call puts
        ld hl,(RLO)
        call phex4
        ld e,'-'
        call putc
        ld hl,(RHI)
        call phex4
        ld de,crlf
        call puts
bg5:    ld a,(MODE)
        or a
        jr z,cont
        ld de,msgdeep
        dec a
        jr z,bg6
        ld de,msgloopm
bg6:    call puts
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
        ld hl,(AEND)            ; the range: the end of the program .. below the BDOS, within RLO..RHI
        ld de,(TOPHI)
        call clamp
        call c,trange
        call keyq
        ld hl,bimg              ; the copy to 8000h, the place of the program tested from there
        ld de,HIGHORG
        ld bc,bimg_end-bimg
        ldir
        jp HIGHORG+3

; the command tail at 0080h: [H] [lo hi] into mode0, rlo0, rhi0
args:   xor a
        ld (mode0),a
        ld hl,0
        ld (rlo0),hl
        dec hl
        ld (rhi0),hl
        ld hl,0080h
        ld b,(hl)
        inc hl
        call skipsp
        ret z
        ld a,(hl)
        and 0DFh
        ld c,1
        cp 'H'
        jr z,ag0
        inc c
        cp 'L'
        jr nz,ag1
ag0:    ld a,c
        ld (mode0),a
        inc hl
        dec b
        call skipsp
        ret z
ag1:    call gethex
        ret c
        ld (rlo0),de
        call skipsp
        ret z
        call gethex
        ret c
        ld (rhi0),de
        ret
; spaces at HL (B chars left): Z when nothing is left
skipsp: ld a,b
        or a
        ret z
        ld a,(hl)
        cp ' '
        jr nz,sk1
        inc hl
        dec b
        jr skipsp
sk1:    or a                    ; NZ (a char)
        ret
; a hex number at HL into DE: carry when there is none
gethex: ld de,0
        ld c,0                  ; digits
gh1:    ld a,b
        or a
        jr z,gh3
        ld a,(hl)
        sub '0'
        jr c,gh3
        cp 10
        jr c,gh2
        and 0DFh                ; a-f, A-F: 'A' - '0' = 11h
        sub 11h
        jr c,gh3
        cp 6
        jr nc,gh3
        add a,10
gh2:    ex de,hl
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,hl
        or l
        ld l,a
        ex de,hl
        inc hl
        dec b
        inc c
        jr gh1
gh3:    ld a,c
        cp 1                    ; carry when no digit
        ret
        endif

; a key during the test: read it, the end
        if HICOPY = 0
abort:  ld sp,stack
        ld c,1
        call BDOS
        jp exit
        endif

; ---- the copy at 8000h ----
        if HICOPY
abort:  ld sp,stack
        ld c,1
        call BDOS
        ld hl,save              ; the program back to 0100h (saved before its place was tested)
        ld de,0100h
        ld bc,(AEND)
        dec b
        ldir
        jp exit
begin:
cont:   ld sp,stack
        di
        ld hl,0100h             ; save the program, test its place, put it back
        ld de,save
        ld bc,(AEND)
        dec b                   ; - 0100h
        ldir
        ld hl,(AEND)            ; the range: the place of the program, within RLO..RHI
        dec hl
        ex de,hl
        ld hl,0100h
        call clamp
        call c,trange
        ld hl,save
        ld de,0100h
        ld bc,(AEND)
        dec b
        ldir
        ld hl,(ROUND)
        inc hl
        ld (ROUND),hl
        call nl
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
trange: ld a,0C3h                ; the trap: JP trap at 0038h (RST 38h, where a run-away program goes most often)
        ld (0038h),a
        ld hl,trap
        ld (0039h),hl
        ld hl,(hi)
        ld de,(lo)
        or a
        sbc hl,de
        inc hl
        ld (cnt),hl
        ld de,msgerr
        ld (emsg),de
        ld a,(MODE)
        cp 2
        jp z,loopm
        or a
        jp nz,deep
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
tr3:    ld de,msgerr
        ld (emsg),de
        xor a                   ; the data tests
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

; the deep mode: chains of operands over blocks of 256 bytes (the operand reads ~14 times as many as with the
; triplets), each block run 256 times with A = 0 and A compared: the block and the bits read wrongly.
;   ctype 0: XOR n XOR n ... (the patterns of dpats), 4 variants: operands at odd / even offsets, blocks from lo /
;            lo + 128 (every byte an operand, the block edges move)
;   ctype 1: DJNZ 0, INC A ... (an opcode fetch of 5 T and then the operand 00, as the bad read of the RAM-1V; a bit
;            read as 1 jumps elsewhere and A, the count, is wrong), 6 variants: 3 positions x 2 block starts
;   ctype 2: XOR (HL), XOR n ... with HL in the other half of the memory (the memory socket changes before every
;            operand, as in the loop that found the bad chip), the patterns of xpats, 6 variants
deep:   ld de,msgblk
        ld (emsg),de
        xor a
        ld (ctype),a
        ld hl,dpats
dp1:    ld a,(hl)
        cp 0FFh
        jr z,dp3
        ld (pkind),a
        inc hl
        ld a,(hl)
        ld (pval),a
        inc hl
        push hl
        xor a
dp2:    ld (dvar),a
        call dsweep
        ld a,(dvar)
        inc a
        cp 4
        jr c,dp2
        pop hl
        jr dp1
dp3:    ld a,1
        ld (ctype),a
        call dsw6
        ld a,2
        ld (ctype),a
        ld hl,xpats
dp4:    ld a,(hl)
        cp 0FFh
        jp z,tr3
        ld (pkind),a
        inc hl
        ld a,(hl)
        ld (pval),a
        inc hl
        push hl
        call dsw6
        pop hl
        jr dp4
dsw6:   xor a
dw1:    ld (dvar),a
        call dsweep
        ld a,(dvar)
        inc a
        cp 6
        jr c,dw1
        ret
; all the blocks of lo..hi for the variant dvar
dsweep: ld a,(ctype)            ; dpad: bytes of NOP first, dshf: blocks from lo + 128
        or a
        ld a,(dvar)
        jr nz,dsw1
        ld b,a
        and 1
        ld (dpad),a
        ld a,b
        and 2
        ld (dshf),a
        jr dsw2
dsw1:   ld b,0
        cp 3
        jr c,dsw1a
        sub 3
        ld b,1
dsw1a:  ld (dpad),a
        ld a,b
        ld (dshf),a
dsw2:   ld hl,(lo)
        ld (bptr),hl
        ld bc,256
        ld a,(dshf)
        or a
        jr z,ds1
        ld bc,128
ds1:    ld hl,(hi)              ; the bytes left
        ld de,(bptr)
        or a
        sbc hl,de
        inc hl
        or a
        sbc hl,bc
        jr nc,ds2
        add hl,bc               ; fewer left than the block: all of them
        ld b,h
        ld c,l
ds2:    ld a,b
        or a
        jr nz,ds3
        ld a,c
        cp 8
        ret c
ds3:    ld (blen),bc
        call dblock
        ld a,(dtk)              ; a dot every 16 blocks (~1 s)
        inc a
        and 15
        ld (dtk),a
        call z,tick
        ld hl,(bptr)
        ld bc,(blen)
        add hl,bc
        ld (bptr),hl
        ld bc,256
        jr ds1
; one block at bptr, blen bytes: dpad NOPs, the elements, NOPs, RET; then run it 256 times
dblock: xor a
        ld (dexp),a
        ld hl,(bptr)            ; the byte read by XOR (HL): the same place in the other half (not page 0 and 1:
        ld a,h                  ; the state of the test is there)
        xor 80h
        cp 2
        jr nc,dbm
        add a,2
dbm:    ld h,a
        ld (dmir),hl
        ld a,(hl)
        ld (dmirc),a
        ld hl,(bptr)
        ld bc,(blen)
        dec bc                  ; the last byte: RET
        ld a,(dpad)
dbp:    or a
        jr z,db0
        ld (hl),0
        inc hl
        dec bc
        dec a
        jr dbp
db0:    ld a,(ctype)
        or a
        jr nz,dbx
db1:    ld a,b                  ; XOR n while 2 bytes are left
        or a
        jr nz,db2
        ld a,c
        cp 2
        jr c,db3
db2:    ld (hl),0EEh
        inc hl
        call pnext
        ld (hl),a
        ld d,a
        ld a,(dexp)
        xor d
        ld (dexp),a
        inc hl
        dec bc
        dec bc
        jr db1
dbx:    ld a,b                  ; 3-byte elements while 3 bytes are left
        or a
        jr nz,dbx1
        ld a,c
        cp 3
        jr c,db3
dbx1:   ld a,(ctype)
        cp 1
        jr nz,dbx2
        ld (hl),10h             ; DJNZ 0, INC A
        inc hl
        ld (hl),0
        inc hl
        ld (hl),3Ch
        inc hl
        ld a,(dexp)
        inc a
        ld (dexp),a
        jr dbx3
dbx2:   ld (hl),0AEh            ; XOR (HL), XOR n
        inc hl
        ld (hl),0EEh
        inc hl
        call pnext
        ld (hl),a
        inc hl
        ld d,a
        ld a,(dmirc)
        xor d
        ld d,a
        ld a,(dexp)
        xor d
        ld (dexp),a
dbx3:   dec bc
        dec bc
        dec bc
        jr dbx
db3:    ld a,b                  ; NOPs up to the RET
        or c
        jr z,db4
        ld (hl),0
        inc hl
        dec bc
        jr db3
db4:    ld (hl),0C9h
        ld bc,256
db5:    push bc
        ld hl,(dmir)
        ld ix,(bptr)
        xor a
        call trun
        ld b,a
        ld a,(dexp)
        cp b
        jr nz,db5a
        call trapq
        jr z,db6
db5a:   ld a,(dexp)
        ld e,a
        ld a,b
        ld hl,(bptr)
        call trpe
db6:    pop bc
        dec bc
        ld a,b
        or c
        jr nz,db5
        ret
jpix:   jp (ix)
; run the code at IX (registers as the caller set them); the trap comes back here when it ran away
trun:   push af
        xor a
        ld (trapped),a
        pop af
        ld (tsp),sp
        jp (ix)
; the trap at 0038h: back to the caller of trun with the stack as it was, trapped = 1
trap:   ld sp,(tsp)
        push af
        ld a,1
        ld (trapped),a
        pop af
        ret
; NZ when the last run ended in the trap
trapq:  ld a,(trapped)
        or a
        ret
; a wrong run: err, with the message of the trap when it ran away (A, E as for err)
trpe:   push af
        ld a,(trapped)
        or a
        jr z,tp1
        pop af
        push de
        ld de,(emsg)
        ld (emsg0),de
        ld de,msgrst
        ld (emsg),de
        pop de
        call err
        push de
        ld de,(emsg0)
        ld (emsg),de
        pop de
        ret
tp1:    pop af
        jp err

; the loop mode: the loop of ZRDT (sumpage: LD A,(HL); ADD A,E; LD E,A; JR NC,$+3; INC D; INC HL; DJNZ; RET)
; at P = lo, lo + 1 ... hi - 9, each placement run lruns times over a buffer of 256 bytes in the other half of the
; memory (as the test that found the bad chip of the RAM-1V); the sum compared: the placement of the loop (the weak
; byte is one of its 10). 1024 runs a placement for a range up to 4 KB, else 64.
loopm:  ld de,msgsm
        ld (emsg),de
        ld hl,(cnt)
        ld de,1001h
        or a
        sbc hl,de
        ld hl,64
        ld a,8
        jr nc,lm0
        ld hl,1024
        ld a,1
lm0:    ld (lruns),hl
        ld (ltkk),a
        xor a
        ld (ltkc),a
        ld hl,(TOPHI)           ; the buffer for a loop in the lower half: C000h, or lower when the TPA is small
        ld de,255
        or a
        sbc hl,de
        ld l,0
        ld de,0C000h
        or a
        sbc hl,de
        add hl,de
        jr c,lm1
        ex de,hl
lm1:    ld (bufl),hl
        ld hl,0
        ld (lbuf),hl
        ld hl,(lo)
        ld (lp),hl
lm2:    ld hl,(lp)              ; a whole loop left?
        ld de,9
        add hl,de
        ex de,hl
        ld hl,(hi)
        or a
        sbc hl,de
        ret c
        call lbufsel
        call moat
        ld hl,lcode
        ld de,(lp)
        ld bc,10
        ldir
        ld bc,(lruns)
lm3:    push bc
        ld hl,(lbuf)
        ld de,0
        ld b,0
        ld ix,(lp)
        xor a
        call trun
        ld hl,(lref)
        or a
        sbc hl,de
        jr nz,lm3a
        call trapq
        jr z,lm4
lm3a:   ld a,(lref)
        ld c,a
        ld a,e
        ld e,c
        ld hl,(lp)
        call trpe
lm4:    pop bc
        dec bc
        ld a,b
        or c
        jr nz,lm3
        ld hl,ltkc
        inc (hl)
        ld a,(ltkk)
        cp (hl)
        jr nz,lm5
        ld (hl),0
        call tick
lm5:    ld hl,(lp)
        inc hl
        ld (lp),hl
        jr lm2
; FFh (RST 38h, the trap) up to 128 bytes before the loop and after it, within lo..hi: a jump of DJNZ gone wrong
; lands there
moat:   ld hl,(lp)
        ld de,128
        or a
        sbc hl,de
        jr c,mt0
        ld de,(lo)
        or a
        sbc hl,de
        add hl,de
        jr nc,mt1
mt0:    ld hl,(lo)
mt1:    ld de,(lp)              ; HL .. lp-1
mt2:    ld a,l
        cp e
        jr nz,mt3
        ld a,h
        cp d
        jr z,mt4
mt3:    ld (hl),0FFh
        inc hl
        jr mt2
mt4:    ld hl,(lp)              ; lp+10 .. min(lp+137, hi)
        ld de,10
        add hl,de
        ld b,128
mt5:    push hl
        ld de,(hi)
        or a
        sbc hl,de
        pop hl
        jr z,mt6
        ret nc
mt6:    ld (hl),0FFh
        inc hl
        djnz mt5
        ret

; the buffer: 4000h for a loop in the upper half, bufl for the lower; the other one when the loop would be in it;
; filled (n * 37 + 11) and its sum in lref when it moves
lbufsel:
        ld hl,(lp)
        ld a,h
        cp 80h
        ld hl,4000h
        jr nc,lb1
        ld hl,(bufl)
lb1:    call lovl
        jr nc,lb2
        ld a,h
        cp 40h
        ld hl,4000h
        jr nz,lb2
        ld hl,(bufl)
lb2:    ld de,(lbuf)
        or a
        sbc hl,de
        add hl,de
        ret z
        ld (lbuf),hl
        ld b,0
        ld c,11
        ld de,0
lb3:    ld (hl),c
        ld a,e
        add a,c
        ld e,a
        jr nc,lb4
        inc d
lb4:    ld a,c
        add a,37
        ld c,a
        inc hl
        djnz lb3
        ld (lref),de
        ret
; carry when the loop at lp (10 bytes) and the buffer at HL (256 bytes) overlap (keeps HL)
lovl:   push hl
        ex de,hl
        ld hl,(lp)
        ld bc,9
        add hl,bc
        or a
        sbc hl,de
        jr c,lv1
        ld hl,255
        add hl,de
        ld de,(lp)
        or a
        sbc hl,de
        jr c,lv1
        pop hl
        scf
        ret
lv1:    pop hl
        or a
        ret
lcode:  db 7Eh, 83h, 5Fh, 30h, 01h, 14h, 23h, 10h, 0F7h, 0C9h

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
tfill:  call tick
        ld hl,(lo)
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
tchk:   call tick
        ld hl,(lo)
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
        push hl
        pop ix
        xor a
        call trun
        pop de
        pop bc
        pop hl
        cp e
        jr nz,tc8
        call trapq
        jr z,tc9
tc8:    inc hl
        call trpe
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
fillup: call tick
        ld hl,(lo)
        ld bc,(cnt)
fu1:    ld (hl),d
        inc hl
        dec bc
        ld a,b
        or c
        jr nz,fu1
        ret
; read E and write D, upwards / downwards; read E only
rwup:   call tick
        ld hl,(lo)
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
rwdn:   call tick
        ld hl,(hi)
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
rup:    call tick
        ld hl,(lo)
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
apw:    call tick
        ld hl,(lo)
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
apr:    call tick
        ld hl,(lo)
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
lfsr:   call tick
        exx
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
        call tick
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
altw:   call tick
        ld hl,(lo)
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
altr:   call tick
        ld hl,(lo)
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
hm1:    ld a,l                  ; a dot every 4 KB
        or a
        jr nz,hm2
        ld a,h
        and 0Fh
        call z,tick
hm2:    push bc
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
        call nl
        ld de,(emsg)            ; "  error at HHHH: read GG, should be EE (bits BB)" (deep: "in the block HHHH")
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
        jp abort
exit:   call nl
        ld de,msgend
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
ex4:    ld hl,RST38             ; 0038h of CP/M back
        ld de,0038h
        ld bc,3
        ldir
        ld a,(IORIG)
        ld i,a
        ld a,(IORIG+1)
        or a
        jr z,ex5
        ei
ex5:    jp 0

; a dot (it runs); a new line after 60 (the AND-1V has 64 columns and breaks the line itself at the 64th)
tick:   push af
        push bc
        push de
        push hl
        ld c,11                 ; a key: the end now (abort puts the program back when the copy runs)
        call BDOS
        or a
        jp nz,abort
        ld e,'.'
        call putc
        ld hl,COL
        inc (hl)
        ld a,(hl)
        cp 60
        jr c,tk1
        ld (hl),0
        ld de,crlf
        call puts
tk1:    pop hl
        pop de
        pop bc
        pop af
        ret
; a new line if there are dots on this one
nl:     ld a,(COL)
        or a
        ret z
        xor a
        ld (COL),a
        ld de,crlf
        jp puts

; lo = max(HL, RLO), hi = min(DE, RHI); carry when lo <= hi (something to test)
clamp:  push de
        ld de,(RLO)
        or a
        sbc hl,de
        add hl,de
        jr nc,cl1
        ex de,hl
cl1:    ld (lo),hl
        pop hl
        ld de,(RHI)
        or a
        sbc hl,de
        add hl,de
        jr c,cl2
        ex de,hl
cl2:    ld (hi),hl
        ex de,hl
        ld hl,(lo)
        or a
        sbc hl,de               ; lo - hi: carry when lo < hi
        ret c
        ld a,h                  ; lo = hi: one byte (too little, but valid)
        or l
        ret nz
        scf
        ret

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
; the deep mode, XOR (HL) chains: kind, value
xpats:  db 0,00h, 0,0F7h, 0,0FFh, 2,0A5h
        db 0FFh
; the deep mode: kind, value
dpats:  db 0,01h, 0,02h, 0,04h, 0,08h, 0,10h, 0,20h, 0,40h, 0,80h
        db 0,0FEh, 0,0FDh, 0,0FBh, 0,0F7h, 0,0EFh, 0,0DFh, 0,0BFh, 0,7Fh
        db 0,00h, 0,0FFh, 2,00h, 2,5Ah
        db 0FFh

msghello:
        db 13,10,'RAMTEST: test pameti TPA na Z80 v plne rychlosti',13,10
        db 'Rozsah ','$'
msghello2:
        db ' a misto programu. Klavesa = konec.',13,10
        db 'Tecky = bezi. Kdyz prestanou, program zamrzl (chyba).',13,10
        db 'Vadna pamet muze program rozhodit: zalohujte RAM disky.',13,10,'$'
msgdeep:
        db 'Rezim H: retezy operandu, bloky 256 B (chyba = blok, bity)',13,10,'$'
msgblk: db '  chyba v bloku ','$'
msgloopm:
        db 'Rezim L: smycka ZRDT posouvana po 1 B (chyba = jeji poloha)',13,10
        db 'Kazda poloha 1024x (rozsah do 4 KB), jinak 64x.',13,10,'$'
msgsm:  db '  chyba smycky na ','$'
msgrst: db '  skok mimo z ','$'
msgrange:
        db 'Jen rozsah ','$'
msgsmall:
        db 13,10,'RAMTEST: malo pameti (TPA musi sahat nad 9000h)',13,10,'$'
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
emsg:   dw 0
mode0:  db 0
rlo0:   dw 0
rhi0:   dw 0
ctype:  db 0
dpad:   db 0
dshf:   db 0
dtk:    db 0
dmir:   dw 0
dmirc:  db 0
lruns:  dw 0
ltkk:   db 0
ltkc:   db 0
bufl:   dw 0
lbuf:   dw 0
lref:   dw 0
lp:     dw 0
tsp:    dw 0
trapped:
        db 0
emsg0:  dw 0
dvar:   db 0
dexp:   db 0
bptr:   dw 0
blen:   dw 0
        ds 96
stack:

        if HICOPY
save:                           ; the program at 0100h kept here during phase 2
        else
bimg:   incbin "ramtestb.bin"   ; the copy for 8000h
bimg_end:
aend:
        endif
