; CHIPT4.COM hi M [ii]: like CHIPT2 but without any I/O (2026-10-23, RAM-1V): is it the I/O traffic of INIR or the changing
; data that makes the chip in socket A read D3 = 1? For 16384 "pages" the loop of ZRDT (sumpage, at hi*256 + 94h)
; sums 256 bytes of a page of memory that changes every time (0000h-CFFFh, page = n mod D0h):
;   M = S: the loop sums the page itself (reads only)
;   M = C: LDIR copies the page into BUF (2000h) first, the loop sums BUF (memory writes as INIR makes, no I/O)
; ii: the register I during the run (the Z80 puts I on A8-A15 in the refresh after every opcode fetch; CP/M has 00h,
; so the refresh hits the chip in socket A; 80h moves it to socket B), back to 00h at the end.
; Prints "CHIPT4: 16384 pages, sum xxxx"; the sum must be the same every run (a bad read changes it or crashes).
; Build: E:\SAPI_GIT\Tools\pasmo-0.5.3\pasmo.exe tests\z80\chipt4.asm tests\z80\chipt4.com

BDOS    equ 0005h
BUF     equ 2000h

        org 0100h
        ld sp,stack
        ld hl,0082h             ; "hi M"
        call gethex
        ld (dest+1),a
        ld (call1+2),a
        ld a,(0085h)
        ld (mode),a
        ld a,(0080h)            ; the length of the tail: " hi M ii" = 7
        cp 7
        jr c,no_i
        ld hl,0087h
        call gethex
        ld i,a                  ; the refresh address high byte from now on
no_i:
        ld de,(dest)
        ld hl,loop
        ld bc,loop_end-loop
        ldir
        ld de,msg1
        ld c,9
        call BDOS
        ld hl,0
        ld (page),hl
        ld (sum),hl
        ld (src),hl
again:  ld hl,(src)             ; the page of memory for this round
        ld a,(mode)
        cp 'C'
        jr nz,direct
        ld de,BUF               ; C: copy it into BUF first
        ld bc,256
        ldir
        ld hl,BUF
direct: ld de,(sum)
        ld b,0
call1:  call 8494h              ; patched: hi*256 + 94h
        ld (sum),de
        ld a,(src+1)            ; the next page, 00h-CFh
        inc a
        cp 0D0h
        jr c,pg_ok
        xor a
pg_ok:  ld (src+1),a
        ld hl,(page)
        inc hl
        ld (page),hl
        ld a,h
        cp 40h                  ; 16384 rounds
        jr nz,again
        ld de,msg2
        ld c,9
        call BDOS
        ld hl,(sum)
        ld a,h
        call hexout
        ld a,l
        call hexout
        ld de,crlf
        ld c,9
        call BDOS
        xor a
        ld i,a                  ; as CP/M had it
        rst 0

gethex: call nib
        add a,a
        add a,a
        add a,a
        add a,a
        ld b,a
        inc hl
        call nib
        or b
        ret
nib:    ld a,(hl)
        sub '0'
        cp 10
        ret c
        sub 7
        and 0Fh
        ret

hexout: push af
        rrca
        rrca
        rrca
        rrca
        call hexdig
        pop af
hexdig: and 0Fh
        add a,'0'
        cp '9'+1
        jr c,hd1
        add a,7
hd1:    push hl
        ld e,a
        ld c,2
        call BDOS
        pop hl
        ret

mode:   db 'S'
page:   dw 0
sum:    dw 0
src:    dw 0
dest:   dw 8494h
; the loop of ZRDT (sumpage), the same bytes: 7E 83 5F 30 01 14 23 10 F7 C9
loop:   ld a,(hl)
        add a,e
        ld e,a
        jr nc,sk
        inc d
sk:     inc hl
        djnz loop
        ret
loop_end:

msg1:   db 'CHIPT4: no I/O, changing pages of memory',13,10,'$'
msg2:   db 'CHIPT4: 16384 pages, sum $'
crlf:   db 13,10,'$'
        ds 64
stack:
