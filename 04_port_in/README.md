# Krok 4: první emulovaný port (IN), Pico budí datovou sběrnici

Konzole na USB (COM14). Kromě příkazů z kroku 3 (`pins`, `snoop`, `snoopw`, `stats`, `rtl`):

| Příkaz | Co dělá |
|---|---|
| `port <p> <v>` | odpovídá na čtení portu p hodnotou v (hex), např. `port b0 5a` |
| `port off` | přestane odpovídat, D0–D7 uvolní |
| `porttest` | test výstupů D0–D7 s testovací ROM `z80/porttest.asm` |

## Jak to funguje

- **`port_in.pio`**: celý cyklus obslouží PIO, ARM do něj jen posílá data přes TX FIFO.
  1. Čeká na sestupnou hranu /IOR.
  2. Přečte A0–A7 a /RES a porovná adresu s registrem Y (číslo portu).
  3. Když jde o náš port a /RES = 1, vezme bajt z FIFO, vystaví ho na D0–D7 (`out pins`)
     a přepne piny na výstup (`out pindirs`).
  4. Po náběžné hraně /IOR piny hned pustí.
- **Port jako registr:** když je FIFO prázdná, PIO vystaví znovu poslední bajt (je uložený v ISR, který program
  jinak nepoužívá). `mov x, status` se stavem „TX FIFO < 1“ pozná prázdnou FIFO.
- **Načtení registru Y:** ARM pošle číslo portu do FIFO a nechá automat vykonat instrukce `pull` a `mov y, osr`
  přímo (`pio_sm_exec`).
- **Předání pinů PIO:** `pio_gpio_init()` přepne funkci pinů D0–D7 na PIO. Číst je ale můžou všechny automaty
  i SIO dál.
- **Pojistka /RES** (`port_in.c`): při sestupné hraně /RES (reset nebo vypnutí SAPI) přerušení automat zastaví
  a instrukcí `mov pindirs, null` okamžitě pustí D0–D7. Při vypnutí SAPI čte /IOR trvale L a automat by jinak
  mohl zůstat viset s buzenou sběrnicí.

## Výsledky (2026-10-15, podrobně v `docs/mereni.md`)

- `porttest` PASSED, D0–D7 jako výstupy v pořádku.
- Data platná na sběrnici 120–128 ns po sestupné hraně /IOR, /IOR trvá 616 ns (4 MHz). Rezerva asi 480 ns.

Měření: `tools/logic_capture.py` (záznam přes Logic 2) a `tools/port_timing.py` (rozbor).
