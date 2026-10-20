; ZRDLOAD.COM: a load on an emulated ZRD-1V like the one of Prince of Persia, to compare the eviction of the cache
; of the RAM disk ('ramdisk evict lru|clean', docs/plan.md point 8; 2026-10-20). PoP has port 60h fixed, where the
; real ZRMD-1 sits, so this one runs on a second emulated disk at 64h ([card.zrd.2]).
;   python tools/sapimem.py run tests/z80/zrdload.com      (or 'bus run' from the SD card); a key ends it
; A stream reads 1 MB (256 blocks of 4 KB from 100000h) a page at a time; after every 4 pages 192 bytes go to one
; of 32 "hot" blocks (300000h), as the buffers the game writes: 4 KB read to 768 B written. 32 of them, more than
; the cache keeps beside the stream: a hot block grows old before it is written again, as in PoP (most blocks
; written in 14 min were evictions of changed ones). The address counts within a page only (A0-A7), so every page is
; addressed anew.
; Build: E:\SAPI_GIT\Tools\pasmo-0.5.3\pasmo.exe tests\z80\zrdload.asm tests\z80\zrdload.com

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
        xor a
        ld (page),a
pg:     ld a,(blk)              ; A16-A21 = 10h + block / 16
        rrca
        rrca
        rrca
        rrca
        and 0Fh
        add a,10h
        out (ZH),a
        ld a,(blk)              ; A8-A15 = (block mod 16) * 16 + page
        add a,a
        add a,a
        add a,a
        add a,a
        ld b,a
        ld a,(page)
        or b
        out (ZM),a
        xor a
        out (ZL),a
        ld hl,buf
        ld bc,ZD                ; B = 0: 256 bytes
        inir
        ld a,(page)
        and 3
        cp 3
        call z,hot
        ld a,(page)
        inc a
        ld (page),a
        cp 16
        jr nz,pg
        ld a,(blk)
        inc a
        ld (blk),a
        jp loop

hot:    ld a,(cnt)              ; 192 bytes to hot block h = count mod 32, page (count / 32) mod 8
        and 10h                 ; A16-A21 = 30h + h / 16
        rrca
        rrca
        rrca
        rrca
        add a,30h
        out (ZH),a
        ld a,(cnt)              ; A8-A15 = (h mod 16) * 16 + page
        and 0Fh
        add a,a
        add a,a
        add a,a
        add a,a
        ld b,a
        ld a,(cnt)
        rlca
        rlca
        rlca
        and 07h
        or b
        out (ZM),a
        xor a
        out (ZL),a
        ld hl,buf
        ld b,192
        ld c,ZD
        otir
        ld a,(cnt)
        inc a
        ld (cnt),a
        ret

hello:  db 'ZRDLOAD: ZRD-1V 64h, 1 MB stream + 32 hot blocks; a key ends', 13, 10, '$'
blk:    db 0
page:   db 0
cnt:    db 0
buf:    ds 256
