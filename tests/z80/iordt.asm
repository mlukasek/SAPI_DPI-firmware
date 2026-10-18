; IORDT: the bytes the DPI-1 drives in an IN of its own port, with the RAM-1V emulated (mem1: every IN by core 1).
; Without CP/M: tools/sapimem.py load tests\z80\iordt.bin --addr 9000, then go 9000 (NMI); the results stay in
; memory (read them with sapimem.py dump --addr 9000 --len 20). The port: the latch of port A of the IDE-1 8255
; (58h): with control word 80h (every port an output, port C 0: no IDE strobe) IN 58h gives what OUT 58h wrote.
;   IN A,(58h) after OUT: compared at once            -> err1
;   INIR 256 bytes from 58h, then the buffer checked  -> err2 (the INIR stores each byte right after its IN)
; 4096 rounds, the pattern D counts up. Afterwards a reset of SAPI (the 8255 of the HDD is not as CP/M left it).
; Build: E:\SAPI_GIT\Tools\pasmo-0.5.3\pasmo.exe tests\z80\iordt.asm tests\z80\iordt.bin

        org 9000h
        jr start
done:   db 0                    ; 9002h: 0AAh when finished
rounds: dw 0                    ; 9003h
err1:   dw 0                    ; 9005h: IN A,(58h) differed
err2:   dw 0                    ; 9007h: bytes of INIR that differed
first:  dw 0                    ; 9009h: the address of the first bad byte of INIR
fbad:   db 0                    ; 900Bh: its value
fwant:  db 0                    ; 900Ch: the value wanted
in1bad: db 0                    ; 900Dh: the first bad IN A,(58h)
in1want: db 0                   ; 900Eh

start:  di
        ld sp,9800h
        ld hl,done              ; the results to 0 (another 'go' starts afresh)
        ld b,in1want - done + 1
clr:    ld (hl),0
        inc hl
        djnz clr
        ld a,80h
        out (5Bh),a
        ld d,0
round:  ld a,d
        out (58h),a
        in a,(58h)
        cp d
        jr z,in_ok
        ld hl,(err1)
        ld a,h
        or l
        jr nz,in_n
        in a,(58h)              ; not the same byte as above, only for the record
        ld (in1bad),a
        ld a,d
        ld (in1want),a
in_n:   inc hl
        ld (err1),hl
in_ok:  ld hl,buf
        ld bc,0058h             ; B = 0: 256 bytes
        inir
        ld hl,buf
        ld b,0
chk:    ld a,(hl)
        cp d
        jr z,c_ok
        ld e,a
        push hl
        ld hl,(err2)
        ld a,h
        or l
        inc hl
        ld (err2),hl
        pop hl
        jr nz,c_ok
        ld (first),hl
        ld a,e
        ld (fbad),a
        ld a,d
        ld (fwant),a
c_ok:   inc hl
        djnz chk
        inc d
        ld hl,(rounds)
        inc hl
        ld (rounds),hl
        ld a,h
        cp 10h
        jr nz,round
        ld a,0AAh
        ld (done),a
        jr $

        ds 256 - ($ & 0FFh)
buf:    ds 256
