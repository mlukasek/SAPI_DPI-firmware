// Intel 8255 PPI (MHB8255A) as seen by the Z80, step 17. Modes 0, 1 and 2 of port A and modes 0 and 1 of port B,
// ported from SAPIemu (src/chips/i8255.*, the same author's emulator). Input pins: pins_a/b/c (FFh = nothing wired;
// IDE-1 puts the IDE data bus there).
// The peripheral side of the strobed modes (PMD32-SD on DPP-1) uses i8255_ack_a / i8255_strobe_a.
// No locking here: the card (dpp1.c) holds its lock around every call, core 1 (Z80) and core 0 (device) share it.

#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint8_t ctrl;                       // control word, 9Bh after reset (mode 0, all inputs)
    uint8_t out_a, out_b, out_c;        // output latches
    uint8_t in_a, in_b;                 // strobed input latches (modes 1, 2)
    bool obf_a, ibf_a, inte1, inte2;    // port A handshake: output full, input full, interrupt enables
    bool obf_b, ibf_b, inte_b;          // port B mode 1
    uint8_t pins_a, pins_b, pins_c;     // levels on the input pins (set by the peripheral, FFh = open)
} i8255_t;

// What the Z80 set, for warm.c: the control word, the output latches, the interrupt enables. Not the pins and
// the handshake flags: the peripheral sets those (pmd32.c, ide1.c) and starts from its idle state.
typedef struct {
    uint8_t ctrl, out_a, out_b, out_c;
    uint8_t inte;                       // bit 0 INTE1, 1 INTE2, 2 INTE_B
} i8255_kept_t;
void i8255_save(const i8255_t *p, i8255_kept_t *k);
void i8255_restore(i8255_t *p, const i8255_kept_t *k);

void i8255_init(i8255_t *p);                    // power on: pins open (FFh), then reset
void i8255_reset(i8255_t *p);                   // /RES: mode 0, all ports inputs
uint8_t i8255_read(i8255_t *p, int reg);        // reg 0..3 = PA, PB, PC, control (reads FFh)
void i8255_write(i8255_t *p, int reg, uint8_t v);

// peripheral side of port A in mode 1 or 2
static inline bool i8255_a_output_full(const i8255_t *p) { return p->obf_a; }  // the Z80 wrote, not taken yet
static inline bool i8255_a_input_full(const i8255_t *p) { return p->ibf_a; }   // not read by the Z80 yet
uint8_t i8255_ack_a(i8255_t *p);                // /ACK pulse: take the Z80 byte, /OBF goes high
void i8255_strobe_a(i8255_t *p, uint8_t data);  // /STB pulse: a byte for the Z80, IBF high
