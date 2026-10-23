// The memory of SAPI through the bus master of the DPI-1 (docs/dpi1.md, step 5): loading programs, starting them
// by NMI, messages on the AND-1V screen. DPI-1 only (memory cycles need U7/U8); tools/sapimem.py on the PC.
//
// Every function takes the bus for a short piece at a time (bm_begin ... bm_end), the Z80 runs in between.
// Returns NULL or an error text.

#pragma once

#include <stdint.h>
#include <stdbool.h>

// Write n bytes from addr, every piece read back. From F800h (AND-1V) with the slow strobe (bm_mem_slow).
const char *sapimem_write(uint16_t addr, const uint8_t *d, uint32_t n);
const char *sapimem_read(uint16_t addr, uint8_t *d, uint32_t n);

// A file from the SD card into the memory: Intel HEX (.HEX, the addresses of the file, records 00 and 01; *start
// = the address of record 05 or 03, else the lowest one) or binary from addr. *lo/*hi: the lowest address and the
// one after the highest written.
const char *sapimem_load(const char *path, uint16_t addr, uint16_t *lo, uint32_t *hi, uint32_t *start);

// Start the program at addr by NMI: JP addr at 0066h, a pulse on /INT1, the 3 bytes at 0066h back 2 ms later.
// The stack stays that of the interrupted program (one return address more), interrupts are off (IFF1 = 0).
const char *sapimem_go(uint16_t addr);

// CP/M: the top of the TPA (the CCP base, (0006h) - 6 - 800h), or an error when 0000h and 0005h are not JP.
const char *sapimem_cpm_tpa(uint16_t *top);

// CP/M: start the program that is already at 0100h (up to 'end') as the CCP would: the FCBs 005Ch and 006Ch and the
// command tail 0080h from args, a stub under the CCP (SP = (0006h), return address 0000h, RETN to 0100h), NMI held
// until the stub waits (a second NMI goes back by RETN at 0066h). Only while the CCP waits for a command (the NMI
// breaks off whatever the Z80 does).
#define SAPIMEM_CPM_STUB 46u                // bytes of the stub just under the CCP
const char *sapimem_cpm_start(int argc, char **argv, uint32_t end);

// With MAP1/MAP2 switched for a moment, within ONE bus hold (the Z80 never sees the other map): port 63h (RAM-1V,
// ZRMD-1) = map (b6 MAP1, b7 MAP2) with b0-5 as the Z80 left them, n bytes from addr written from w (unless NULL)
// and read into d, 63h back. *seen: MAP1 | MAP2 << 1 read in U6 while switched. At most 1 KB (~4 ms); refused while
// the Z80 uses the RAM disk. CGA-1V (author): C000h at MAP1 = MAP2 = H, so map = C0h.
const char *sapimem_mapped(uint8_t map, uint16_t addr, const uint8_t *w, uint8_t *d, uint32_t n, uint8_t *seen);
// Is there memory? n bytes from addr (every step bytes) read twice in one bus hold with D0-D7 charged to 00h (a) and
// FFh (b) first (bm_mem_read_charged): an empty bus reads the charge back, a memory its byte. map as above, or FFh:
// as the Z80 has it (63h not written). slow: the strobe of 1.5 us for the graphics cards. At most 256 bytes.
const char *sapimem_probe(uint8_t map, uint16_t addr, uint16_t step, uint32_t n, bool slow, uint8_t *a, uint8_t *b,
                          uint8_t *seen);

// The RAM-1V emulated by the DPI (memwin.h), or about to be: does a memory card answer in 0000h-BFFFh as well (the card
// RAM-1V left in the rack: both would drive D0-D7)? SAPIMEM_RAM_PROBES bytes as 'bench check' reads them, on the bus
// (the PIO stands still meanwhile); *answers: how many of them answered. SAPIMEM_RAM_CARD or more: a card is there.
#define SAPIMEM_RAM_PROBES 12
#define SAPIMEM_RAM_CARD 8
const char *sapimem_ram_card(int *answers);

// The guard of the RAM-1V emulation (main loop, 'status', 'cards', the rack on the web). Checked 1 s after SAPI runs
// (the start of the DPI, a power on, a reset): a card that answers turns the emulation off in DPI.INI ([card.ram1v]
// enable=0, stopped=<bytes that answered>) and restarts the DPI; the Z80 goes on with the card. 'stopped' stays until 'bus ram1v on|off'.
enum {
    SAPIMEM_R1_OFF,                     // not emulated
    SAPIMEM_R1_WAIT,                    // emulated, not checked yet (SAPI off, or less than 1 s on)
    SAPIMEM_R1_OK,                      // emulated, no card answers
    SAPIMEM_R1_UNCHECKED,               // emulated, the bus master could not check
    SAPIMEM_R1_STOPPED,                 // turned off: the card answered (now, or before the last start)
};
void sapimem_ram1v_poll(bool running);
int sapimem_ram1v_state(int *answers);
void sapimem_ram1v_clear(void);         // 'bus ram1v on|off': the note 'stopped' goes

// A message bar on the top line of the AND-1V screen (F800h, 64 characters, text in UTF-8 -> KOI-8cs2). The line
// under it is kept and put back by sapimem_say(NULL), unless the screen has changed it meanwhile (scrolled).
const char *sapimem_say(const char *text);
