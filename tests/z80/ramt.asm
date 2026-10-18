; RAMT.COM: memory test under CP/M for the RAM-1V emulated by the DPI-1 (docs/funkce/ram1v.md).
;   1. the TPA from the end of RAMT up to the CCP ((0006h) - 6 - 800h): four patterns (H xor L, its complement,
;      55h, AAh), each written whole and then read back; the differences counted
;   2. the hole at MAP1 = MAP2 = H (OUT 63h,0C0h; the bank bits of ZRMD-1 0, as CP/M leaves them here): the CGA-1V
;      is at C000h then; 256 bytes written and read back there. A difference means somebody else drives too.
; Build: E:\SAPI_GIT\Tools\pasmo-0.5.3\pasmo.exe tests\z80\ramt.asm tests\z80\ramt.com

BDOS    equ 0005h

        org 0100h
        ld (oldsp),sp
        ld sp,stack
        ld hl,(0006h)           ; the BDOS entry
        ld de,0806h
        or a
        sbc hl,de               ; the CCP base
        ld (top),hl
        ld de,hello
        ld c,9
        call BDOS
        xor a
        ld (pat),a
pass:   ld hl,free              ; fill
fill:   call value
        ld (hl),a
        inc hl
        ld de,(top)
        or a
        push hl
        sbc hl,de
        pop hl
        jr c,fill
        ld hl,free              ; check
        ld bc,0
chk:    call value
        cp (hl)
        jr z,ok
        inc bc
ok:     inc hl
        ld de,(top)
        or a
        push hl
        sbc hl,de
        pop hl
        jr c,chk
        push bc
        ld de,mpass
        ld c,9
        call BDOS
        ld a,(pat)
        call hexdig
        ld de,mdiff
        ld c,9
        call BDOS
        pop bc
        push bc
        ld a,b
        call hex2
        pop bc
        ld a,c
        call hex2
        ld de,crlf
        ld c,9
        call BDOS
        ld a,(pat)
        inc a
        ld (pat),a
        cp 4
        jr c,pass
        ; the hole: CGA-1V at C000h with MAP1 = MAP2 = H
        ld a,i
        push af
        di
        ld a,0C0h
        out (63h),a
        ld hl,0C000h
cw:     ld a,l
        xor 5Ah
        ld (hl),a
        inc l
        jr nz,cw
        ld hl,0C000h
        ld bc,0
cr:     ld a,l
        xor 5Ah
        cp (hl)
        jr z,cok
        inc bc
cok:    inc l
        jr nz,cr
        xor a
        out (63h),a
        pop af
        jp po,noei
        ei
noei:   push bc
        ld de,mhole
        ld c,9
        call BDOS
        pop bc
        push bc
        ld a,b
        call hex2
        pop bc
        ld a,c
        call hex2
        ld de,crlf
        ld c,9
        call BDOS
        ld sp,(oldsp)
        ret

; A = the pattern byte for HL
value:  ld a,(pat)
        or a
        jr nz,v1
        ld a,h
        xor l
        ret
v1:     dec a
        jr nz,v2
        ld a,h
        xor l
        cpl
        ret
v2:     dec a
        ld a,55h
        ret z
        ld a,0AAh
        ret

hex2:   push af
        rrca
        rrca
        rrca
        rrca
        call hexdig
        pop af
hexdig: and 0Fh
        add a,90h
        daa
        adc a,40h
        daa
        ld e,a
        ld c,2
        jp BDOS

hello:  db 'RAMT: the TPA up to the CCP, 4 patterns',13,10,'$'
mpass:  db 'RAMT: pattern $'
mdiff:  db ', differences $'
mhole:  db 'RAMT: the hole at MAP1 = MAP2 = H (CGA-1V), differences $'
crlf:   db 'h',13,10,'$'
oldsp:  dw 0
top:    dw 0
pat:    db 0
        ds 64
stack:
free:
