# Krok 5: RDY (WAIT), odpověď počítá ARM

Konzole na USB (COM14). Kromě `pins`, `snoop`, `snoopw`, `stats`, `rtl`:

| Příkaz | Co dělá |
|---|---|
| `wport <p> <v> [us]` | odpovídá na čtení portu p hodnotou v (hex), Z80 nechá čekat us mikrosekund |
| `wport off` | přestane odpovídat, RDY a D0–D7 uvolní |
| `waittest [us]` | test cesty přes WAIT s testovací ROM `z80/porttest.asm` |

## Jak to funguje

1. **`port_wait.pio`:** při čtení našeho portu (a /RES = 1) PIO stáhne RDY (`set pindirs, 1`, open-drain jako
   /RTL). Z80 vloží čekací takty. Pak PIO pošle požadavek do RX FIFO (`push`) a čeká na bajt v TX FIFO (`pull block`).
2. **`port_wait.c`:** přerušení PIO „RX FIFO není prázdná“ zavolá obsluhu na ARM. Ta bajt vloží do TX FIFO hned,
   nebo nastaví hardwarový alarm (`add_alarm_in_us`) a bajt vloží až jeho obsluha.
3. PIO vystaví data na D0–D7, **pak** pustí RDY, počká na konec /IOR a data pustí.

- Odpověď se počítá v přerušení, ne v hlavní smyčce. Ta může být zaneprázdněná (výpis přes USB) a Z80 by mezitím
  stál.
- Přerušení PIO je na lince 1 jako sdílená obsluha (`irq_add_shared_handler`), protože stejný blok PIO může
  obsluhovat i Wi-Fi čip CYW43.
- **Riziko:** kdyby ARM neodpověděl, Z80 stojí a nepomůže ani RESET (JPR-1V ho vzorkuje jen během /M1).
  `wport off`, konec `waittest`, pojistka /RES i restart Pico RDY vždy pustí.

## Výsledky (2026-10-15, podrobně v `docs/mereni.md`)

- `waittest` PASSED (0 i 20 µs). RDY spadne 88–96 ns po začátku /IOR, ARM odpoví asi za 464 ns.

Rozbor záznamu: `tools/wait_timing.py`.
