; ZRDLOAD.COM: a load on an emulated ZRD-1V like the one of Prince of Persia, to compare the eviction of the cache
; of the RAM disk ('ramdisk evict lru|clean N', docs/plan.md point 8; 2026-10-20). PoP has port 60h fixed, where the
; real ZRMD-1 sits, so this one runs on a second emulated disk at 64h ([card.zrd.2]).
;   python tools/sapimem.py --web dpi1.local run tests/z80/zrdload.com      (a key ends it)
; A "frame" as in PoP (SAPI-Prince-of-Persia docs/port.md: only the background buffers DAT_PEEL, 2 x 4 KB, are
; written, every frame; the rest is read): FR whole blocks read from a stream over 1 MB (256 blocks from 100000h),
; then HOT whole blocks written (300000h on). FR 12, HOT 2: 48 KB read to 8 KB written, about as PoP. The address
; counts within a page only (A0-A7), so every page is addressed anew.
; The first version (32 hot blocks of 192 B each 4 pages) wrote far more blocks than PoP: see docs/mereni.md.
; Build: E:\SAPI_GIT\Tools\pasmo-0.5.3\pasmo.exe --equ FR=12 --equ HOT=2 tests\z80\zrdload.asm tests\z80\zrdload.com

ZD      equ 64h                 ; data
ZL      equ 65h                 ; A0-A7
ZM      equ 66h                 ; A8-A15
ZH      equ 67h                 ; A16-A21
BDOS    equ 0005h

        org 0100h
        ld de,hello
        ld c,9
        call BDOS
loop:   ld c,11                 ; a key: back to CP/M
        call BDOS
        or a
        jp nz,0
        ld a,FR
        ld (left),a
rd:     ld a,(blk)              ; A16-A21 = 10h + block / 16, A8-A15 = (block mod 16) * 16 + page
        ld d,10h
        call addr
        ld hl,buf
        ld b,0
        ld c,ZD
rdpg:   ld a,e                  ; the 16 pages of the block
        out (ZM),a
        xor a
        out (ZL),a
        ld hl,buf
        inir
        inc e
        ld a,e
        and 0Fh
        jr nz,rdpg
        ld a,(blk)
        inc a
        ld (blk),a
        ld hl,left
        dec (hl)
        jr nz,rd
        xor a
        ld (hot),a
wr:     ld a,(hot)              ; the hot blocks from 300000h, whole
        ld d,30h
        call addr
        ld hl,buf
        ld b,0
        ld c,ZD
wrpg:   ld a,e
        out (ZM),a
        xor a
        out (ZL),a
        ld hl,buf
        otir
        inc e
        ld a,e
        and 0Fh
        jr nz,wrpg
        ld a,(hot)
        inc a
        ld (hot),a
        cp HOT
        jr nz,wr
        jp loop

addr:   ld b,a                  ; block A from D * 10000h: A16-A21 out, E = (A mod 16) * 16 (page 0)
        rrca
        rrca
        rrca
        rrca
        and 0Fh
        add a,d
        out (ZH),a
        ld a,b
        and 0Fh
        add a,a
        add a,a
        add a,a
        add a,a
        ld e,a
        ret

hello:  db 'ZRDLOAD: ZRD-1V 64h, a frame reads FR blocks and writes HOT; a key ends', 13, 10, '$'
blk:    db 0
left:   db 0
hot:    db 0
buf:    ds 256
