; DBGSTUB: the NMI handler of the light debugger (2026-10-20, docs/plan.md point 7; firmware/debug.c). The DPI
; borrows 0066h-00D1h of page 0 (it keeps what was there and puts it back on 'go'), writes this program there and
; pulses NMI. The handler saves every register on its own stack below STK, says "stopped" and waits; the DPI reads
; and may change the registers there (PC at (SSP), the return address the NMI pushed), then writes CMD = 1: the
; handler takes the registers back, says "leaving" and returns with RETN (IFF1 back from IFF2).
; The registers below STK, from the top: AF, BC, DE, HL, IX, IY, AF', BC', DE', HL', then I with the flags of
; LD A,I (P/V = IFF2). A word as the Z80 pushes it: low byte at the lower address.
; An NMI taken twice (2026-10-23: once, a second edge of /INT1 from the first instruction here): the DPI holds /INT1
; low until STATE is 1 and then puts RETN at 0066h, so a further NMI goes straight back into WAIT (its return address
; fits in the two bytes below the registers). Such an NMI clears IFF2, so the DPI puts EI at EIOP when the program
; had the interrupts on (P/V of LD A,I).
; Build: tools/gen_dbgstub.py (pasmo, into firmware/dbgstub.h)

SSP     equ 00B4h               ; SP of the program when it was stopped (the NMI pushed PC there)
RREG    equ 00B6h               ; R
STATE   equ 00B7h               ; 1 stopped, 2 leaving (the DPI zeroes it before the NMI)
CMD     equ 00B8h               ; 1 = go on (the DPI writes it)
                                ; 00BAh-00BBh: the return address of an NMI taken while waiting
STK     equ 00D2h               ; the stack of the handler: the registers at 00BCh-00D1h

        org 0066h
nmi:    ld (SSP),sp
        ld sp,STK
        push af
        push bc
        push de
        push hl
        push ix
        push iy
        ex af,af'
        exx
        push af
        push bc
        push de
        push hl
        exx
        ex af,af'
        ld a,i                  ; A = I, P/V = IFF2
        push af
        ld a,r
        ld (RREG),a
        ld a,1
        ld (STATE),a
wait:   ld a,(CMD)
        or a
        jr z,wait
        pop af                  ; I (the flags of LD A,I are not taken back)
        ld i,a
        exx
        ex af,af'
        pop hl
        pop de
        pop bc
        pop af
        ex af,af'
        exx
        pop iy
        pop ix
        pop hl
        pop de
        pop bc
        ld a,2
        ld (STATE),a            ; the DPI puts page 0 back a little later
        pop af
        ld sp,(SSP)
eiop:   nop                     ; EI from the DPI: the interrupts on again after RETN
        retn
fin:
