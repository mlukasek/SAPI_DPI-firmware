; WINT.COM <63h>: test of the memory window of the DPI-1 under CP/M (docs/funkce/okno.md, 'bus win on').
;   python tools/sapimem.py run tests/z80/wint.com 01        (01 = what the Z80 last wrote to 63h: 'bus win')
; 63h is the map register of RAM-1V (b6 MAP1, b7 MAP2) and of ZRMD-1 (b0-5 = A16-A21 of the RAM disk A:): the
; program keeps b0-5 as given, maps the window (b7-6 = 01), and writes the given value back at the end.
; While mapped, C000h-FFFFh is the DPI (the BDOS, the BIOS and the CCP are not there): no BDOS calls, no interrupts,
; an own stack below C000h.
;   1. 64 bytes from C000h (text put there by 'bus win text C000 "...$"') into 'text'
;   2. C000h-FFFFh := H xor L, read back, the differences counted
;   3. 63h back, the text and the count printed.
; Build: E:\SAPI_GIT\Tools\pasmo-0.5.3\pasmo.exe tests\z80\wint.asm tests\z80\wint.com

BDOS    equ 0005h

        org 0100h
        ld (oldsp),sp
        ld sp,stack
        ld hl,0081h             ; the command tail: a hex byte
        call gethex
        ld (old63),a
        and 3Fh
        or 40h                  ; MAP1 = H, MAP2 = L
        ld (new63),a
        ld de,hello
        ld c,9
        call BDOS
        ld a,i                  ; P/V = IFF2: were interrupts on?
        push af
        di
        ld a,(new63)
        out (63h),a             ; the window is there now (the DPI swaps its PIO program meanwhile)
        ld hl,0C000h
        ld de,text
        ld bc,64
        ldir                    ; 1. what the DPI holds
        ld hl,0C000h
wr:     ld a,h                  ; 2. the pattern
        xor l
        ld (hl),a
        inc hl
        ld a,h
        or l
        jr nz,wr
        ld hl,0C000h
        ld de,0
rd:     ld a,h
        xor l
        cp (hl)
        jr z,same
        inc de
same:   inc hl
        ld a,h
        or l
        jr nz,rd
        ld (errs),de
        ld a,(old63)
        out (63h),a             ; 3. RAM-1V again
        pop af
        jp po,noei
        ei
noei:   ld de,head
        ld c,9
        call BDOS
        ld b,64                 ; the text up to '$' or 64 characters
        ld hl,text
pt:     ld a,(hl)
        cp '$'
        jr z,ptend
        push hl
        push bc
        ld e,a
        ld c,2
        call BDOS
        pop bc
        pop hl
        inc hl
        djnz pt
ptend:  ld de,diffs
        ld c,9
        call BDOS
        ld a,(errs+1)
        call hex2
        ld a,(errs)
        call hex2
        ld de,crlf
        ld c,9
        call BDOS
        ld sp,(oldsp)
        ret

; A as two hex digits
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

; HL -> a hex number in the text (spaces before it), A = its low byte (0 when there is none)
gethex: ld c,0
gh1:    ld a,(hl)
        cp ' '
        jr nz,gh2
        inc hl
        jr gh1
gh2:    ld a,(hl)
        sub '0'
        jr c,ghend
        cp 10
        jr c,gh3
        sub 7                   ; 'A'-'F' -> 10-15
        cp 10
        jr c,ghend
        cp 16
        jr nc,ghend
gh3:    ld b,a
        ld a,c
        add a,a
        add a,a
        add a,a
        add a,a
        or b
        ld c,a
        inc hl
        jr gh2
ghend:  ld a,c
        ret

hello:  db 'WINT: the memory window of the DPI-1 at C000h',13,10,'$'
head:   db 'WINT: C000h said: $'
diffs:  db 13,10,'WINT: 16 KB written and read back, differences $'
crlf:   db 'h',13,10,'$'
old63:  db 0
new63:  db 0
errs:   dw 0
oldsp:  dw 0
text:   ds 64
        db '$'
        ds 64
stack:
