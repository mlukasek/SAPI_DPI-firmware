// Intel 8255 PPI, see i8255.h. Ported from SAPIemu src/chips/i8255.cpp (without the pin model: nothing is wired).
// Runs on core 1 (Z80 accesses) and core 0 (the peripheral): from RAM.

#include "pico.h"
#include "i8255.h"

// Control word (bit 7 = 1): D6-D5 group A mode (00 = 0, 01 = 1, 1x = 2), D4 PA input, D3 PC upper input,
// D2 group B mode, D1 PB input, D0 PC lower input. Bit set/reset (bit 7 = 0): D3-D1 bit number, D0 value.

static inline bool mode2_a(const i8255_t *p) { return (p->ctrl & 0x40) != 0; }
static inline bool mode1_a(const i8255_t *p) { return (p->ctrl & 0x60) == 0x20; }
static inline bool strobed_in_a(const i8255_t *p) { return mode2_a(p) || (mode1_a(p) && (p->ctrl & 0x10)); }
static inline bool strobed_out_a(const i8255_t *p) { return mode2_a(p) || (mode1_a(p) && !(p->ctrl & 0x10)); }
static inline bool strobed_in_b(const i8255_t *p) { return (p->ctrl & 0x06) == 0x06; }

void i8255_init(i8255_t *p) {
    p->pins_a = p->pins_b = p->pins_c = 0xFF;
    i8255_reset(p);
}

void __not_in_flash_func(i8255_reset)(i8255_t *p) {
    i8255_write(p, 3, 0x9B);
}

// INTRA as a level: output buffer empty with INTE1, or input buffer full with INTE2
static bool __not_in_flash_func(intr_a)(const i8255_t *p) {
    return (p->inte1 && !p->obf_a) || (p->inte2 && p->ibf_a);
}

static uint8_t __not_in_flash_func(pc_value)(const i8255_t *p) {
    uint8_t v = 0;
    if (mode2_a(p)) {
        // PC7 /OBF, PC6 INTE1, PC5 IBF, PC4 INTE2, PC3 INTRA
        v |= p->obf_a ? 0 : 0x80;
        v |= p->inte1 ? 0x40 : 0;
        v |= p->ibf_a ? 0x20 : 0;
        v |= p->inte2 ? 0x10 : 0;
        v |= intr_a(p) ? 0x08 : 0;
    } else if (mode1_a(p)) {
        uint8_t io = (p->ctrl & 0x08) ? p->pins_c : p->out_c;    // the two free upper lines, per D3
        if (p->ctrl & 0x10) {           // input: PC5 IBF, PC4 INTE, PC3 INTR; PC6, PC7 free
            v |= p->ibf_a ? 0x20 : 0;
            v |= p->inte2 ? 0x10 : 0;
            v |= io & 0xC0;
        } else {                        // output: PC7 /OBF, PC6 INTE, PC3 INTR; PC4, PC5 free
            v |= p->obf_a ? 0 : 0x80;
            v |= p->inte1 ? 0x40 : 0;
            v |= io & 0x30;
        }
        v |= intr_a(p) ? 0x08 : 0;
    } else {                            // mode 0: upper half per D3, PC3 per D0
        v |= (p->ctrl & 0x08) ? (p->pins_c & 0xF0) : (p->out_c & 0xF0);
        v |= (p->ctrl & 0x01) ? (p->pins_c & 0x08) : (p->out_c & 0x08);
    }
    if (strobed_in_b(p)) {              // group B mode 1 input: PC2 INTE_B, PC1 IBF_B, PC0 INTR_B
        v |= p->inte_b ? 0x04 : 0;
        v |= p->ibf_b ? 0x02 : 0;
        v |= (p->ibf_b && p->inte_b) ? 0x01 : 0;
    } else if (p->ctrl & 0x04) {        // group B mode 1 output: PC2 INTE_B, PC1 /OBF_B, PC0 INTR_B
        v |= p->inte_b ? 0x04 : 0;
        v |= p->obf_b ? 0 : 0x02;
        v |= (p->inte_b && !p->obf_b) ? 0x01 : 0;
    } else {
        v |= (p->ctrl & 0x01) ? (p->pins_c & 0x07) : (p->out_c & 0x07);
    }
    return v;
}

uint8_t __not_in_flash_func(i8255_read)(i8255_t *p, int reg) {
    switch (reg & 3) {
    case 0:
        if (strobed_in_a(p)) {
            p->ibf_a = false;           // reading clears IBF
            return p->in_a;
        }
        return (p->ctrl & 0x10) ? p->pins_a : p->out_a;
    case 1:
        if (strobed_in_b(p)) {
            p->ibf_b = false;
            return p->in_b;
        }
        return (p->ctrl & 0x02) ? p->pins_b : p->out_b;
    case 2:
        return pc_value(p);
    default:
        return 0xFF;
    }
}

static void __not_in_flash_func(set_pc_bit)(i8255_t *p, int bit, bool v) {
    if (mode2_a(p)) {
        if (bit == 6) { p->inte1 = v; return; }
        if (bit == 4) { p->inte2 = v; return; }
        if (bit >= 3) return;           // PC3-PC7 are control lines in mode 2
    } else if (mode1_a(p)) {
        bool in = (p->ctrl & 0x10) != 0;
        if (in && bit == 4) { p->inte2 = v; return; }
        if (!in && bit == 6) { p->inte1 = v; return; }
        if (bit == 3 || (in ? bit == 5 : bit == 7)) return;     // INTR, IBF / /OBF
    }
    if ((p->ctrl & 0x04) && bit <= 2) {
        if (bit == 2) p->inte_b = v;
        return;
    }
    if (v) p->out_c |= (uint8_t)(1u << bit); else p->out_c &= (uint8_t)~(1u << bit);
}

void __not_in_flash_func(i8255_write)(i8255_t *p, int reg, uint8_t v) {
    switch (reg & 3) {
    case 0:
        p->out_a = v;
        if (strobed_out_a(p)) p->obf_a = true;      // /OBF low until the peripheral acknowledges
        break;
    case 1:
        p->out_b = v;
        if ((p->ctrl & 0x06) == 0x04) p->obf_b = true;
        break;
    case 2:
        p->out_c = v;
        break;
    default:
        if (v & 0x80) {                 // mode set: output latches and status flip-flops are reset
            p->ctrl = v;
            p->out_a = p->out_b = p->out_c = 0;
            p->obf_a = p->ibf_a = p->inte1 = p->inte2 = false;
            p->obf_b = p->ibf_b = p->inte_b = false;
        } else {
            set_pc_bit(p, (v >> 1) & 7, (v & 1) != 0);
        }
        break;
    }
}

uint8_t __not_in_flash_func(i8255_ack_a)(i8255_t *p) {
    p->obf_a = false;
    return p->out_a;
}

void __not_in_flash_func(i8255_strobe_a)(i8255_t *p, uint8_t data) {
    p->in_a = data;
    p->ibf_a = true;
}

void i8255_save(const i8255_t *p, i8255_kept_t *k) {
    k->ctrl = p->ctrl;
    k->out_a = p->out_a;
    k->out_b = p->out_b;
    k->out_c = p->out_c;
    k->inte = (uint8_t)((p->inte1 ? 1 : 0) | (p->inte2 ? 2 : 0) | (p->inte_b ? 4 : 0));
}

void i8255_restore(i8255_t *p, const i8255_kept_t *k) {
    if (!(k->ctrl & 0x80)) return;                      // not a control word: keep the reset state
    p->ctrl = k->ctrl;
    p->out_a = k->out_a;
    p->out_b = k->out_b;
    p->out_c = k->out_c;
    p->inte1 = k->inte & 1;
    p->inte2 = (k->inte & 2) != 0;
    p->inte_b = (k->inte & 4) != 0;
}
