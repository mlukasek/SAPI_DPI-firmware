; MEMST: a memory stress test for the RAM-1V emulated by the DPI-1, the patterns of CP/M: LDIR copies, PUSH/POP,
; CALL/RET, INIR from a port of ours, all mixed. Without CP/M, like IORDT: sapimem.py load tests\z80\memst.bin
; --addr 8000, then go 8000; the results at 8000h (dump --addr 8000 --len 20). Runs until reset; the counters wrap.
; Memory: the program 8000h-80FFh, the stack below 9000h, A = 9000h-93FFh, B = 9400h-97FFh, C = 9800h-98FFh.
;   1. A filled with a pattern (n + L xor H), LDIR A -> B, B compared with the pattern         -> e_ldir
;   2. 64 PUSHes of BC = pattern, 64 POPs compared                                            -> e_stack
;   3. a CALL chain 32 deep, each level checks its return address on the stack                -> e_call
;   4. INIR 256 bytes from 58h (the IDE-1 8255 port A latch = n) into C, C compared           -> e_inir
; Build: E:\SAPI_GIT\Tools\pasmo-0.5.3\pasmo.exe tests\z80\memst.asm tests\z80\memst.bin

BUFA    equ 9000h
BUFB    equ 9400h
BUFC    equ 9800h

        org 8000h
        jr start
pass:   dw 0                    ; 8002h: passes
e_ldir: dw 0                    ; 8004h
e_stack: dw 0                   ; 8006h
e_call: dw 0                    ; 8008h
e_inir: dw 0                    ; 800Ah
f_addr: dw 0                    ; 800Ch: the first bad byte of LDIR or INIR
f_got:  db 0                    ; 800Eh
f_want: db 0                    ; 800Fh
n:      db 0                    ; 8010h: the pattern of this pass
c_hl:   dw 0                    ; 8011h: CALL test: the return address found
c_sp:   dw 0                    ; 8013h: SP then
c_b:    db 0                    ; 8015h: the level (B)

start:  di
        ld sp,9000h
        ld hl,pass
        ld b,c_b - pass + 1
clr:    ld (hl),0
        inc hl
        djnz clr
        ld a,80h
        out (5Bh),a

loop:   ; 1. fill A, LDIR A -> B, check B
        ld hl,BUFA
fill:   ld a,l
        xor h
        ld b,a
        ld a,(n)
        add a,b
        ld (hl),a
        inc hl
        ld a,h
        cp high BUFB
        jr nz,fill
        ld hl,BUFA
        ld de,BUFB
        ld bc,400h
        ldir
        ld hl,BUFB
chk1:   ld a,l
        xor h
        xor 04h                 ; B is A + 400h: H differs by 4
        ld b,a
        ld a,(n)
        add a,b
        cp (hl)
        jr z,ok1
        ld de,e_ldir
        call bad
ok1:    inc hl
        ld a,h
        cp high BUFC
        jr nz,chk1

        ; 2. PUSH/POP
        ld a,(n)
        ld b,a
        ld c,64
psh:    push bc
        inc b
        dec c
        jr nz,psh
        ld c,64
pop1:   dec b
        pop de
        ld a,d
        cp b
        jr z,ok2
        ld hl,(e_stack)
        inc hl
        ld (e_stack),hl
ok2:    dec c
        jr nz,pop1

        ; 3. CALL chain
        ld b,32
        call deep

        ; 4. INIR from 58h
        ld a,(n)
        out (58h),a
        ld hl,BUFC
        ld bc,0058h
        inir
        ld hl,BUFC
        ld a,(n)
        ld c,a
chk4:   ld a,(hl)
        cp c
        jr z,ok4
        push bc
        ld b,c
        ld de,e_inir
        call bad1
        pop bc
ok4:    inc l
        jr nz,chk4

        ld a,(n)
        inc a
        ld (n),a
        ld hl,(pass)
        inc hl
        ld (pass),hl
        jp loop

; the CALL chain: B levels; each checks that its return address is on the stack
deep:   pop hl                  ; the return address
        push hl
        ld a,l
        cp low (back)
        jr nz,dbad
        ld a,h
        cp high (back)
        jr z,dok
dbad:   ld a,b                  ; the first level returns to the caller above: 'back' only below it
        cp 32
        jr z,dok
        ld (c_hl),hl            ; the first wrong return address: keep the state and stop
        ld (c_sp),sp
        ld a,b
        ld (c_b),a
        ld hl,(e_call)
        inc hl
        ld (e_call),hl
        jr $
dok:    dec b
        ret z
        call deep
back:   ret

; a bad byte at HL: count at (DE), keep the first; the wanted value is in B (bad1) or computed for LDIR (bad)
bad:    ld b,(hl)               ; got; wanted = A
        push af
        ld a,b
        ld (f_got),a
        pop af
        ld (f_want),a
        jr bad2
bad1:   ld a,(hl)
        ld (f_got),a
        ld a,b
        ld (f_want),a
bad2:   ld (f_addr),hl
        ex de,hl
        ld e,(hl)
        inc hl
        ld d,(hl)
        inc de
        ld (hl),d
        dec hl
        ld (hl),e
        ret
