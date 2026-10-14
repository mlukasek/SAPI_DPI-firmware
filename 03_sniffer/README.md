# Krok 3: první PIO, pasivní odposlech I/O cyklů SAPI

Konzole na USB (COM14). Příkazy:

| Příkaz | Co dělá |
|---|---|
| `pins` | jednou vypíše všechny signály |
| `snoop [n]` | zachytí dalších n I/O cyklů (čtení i zápisy), pak je vypíše; klávesa zastaví dřív |
| `snoopw [n]` | totéž, jen zápisy (čtení stavových portů by buffer hned zaplnila) |
| `stats` | po dobu 1 s počítá čtení a zápisy pro každý port |
| `rtl` | reset SAPI přes /RTL |

Výpis `snoop`: čas od prvního cyklu, `R` (IN) nebo `W` (OUT), port, data. Stejné cykly za sebou jsou sloučené
do jednoho řádku s počtem `xN`.

## PIO v kostce

- RP2350 má 3 bloky PIO, každý se 4 stavovými automaty (SM), společnou pamětí na 32 instrukcí a frontami (FIFO)
  k ARM jádrům. SM vykoná jednu instrukci za takt, tedy 6,7 ns při 150 MHz, nezávisle na ARM jádrech.
- Instrukcí je jen 9 druhů: `jmp`, `wait`, `in`, `out`, `push`, `pull`, `mov`, `irq`, `set`. Každá umí navíc
  zpoždění a „side-set“ (nastavení pinů souběžně s instrukcí). Side-set zatím nepotřebujeme.
- Program je v souboru `.pio`. Při překladu ho `pioasm` převede na `build/io_cycle.pio.h`: pole instrukcí
  a funkci `io_cycle_program_init()` z bloku `% c-sdk { … %}`.
- Každý SM má svoji konfiguraci:
  - které piny čte `in`/`mov … pins` (IN_BASE);
  - který pin testuje `jmp pin` (JMP_PIN);
  - dělička hodin;
  - spojení FIFO (RX 8 položek místo 4).
- PIO může **číst** libovolný GPIO bez přepnutí jeho funkce. Piny proto zůstávají vstupy pod SIO a odposlech
  nemůže nic budit.
- **Synchronizátor vstupů:** každý vstup jde normálně přes 2 klopné obvody (o 2 takty později). Tady je pro GP0–GP17
  vypnutý (`pio_set_input_sync_bypass_with_mask`), jak říká pravidlo 3 v `navrh.md`.

## Program `io_cycle.pio`

```
    wait 0 jmppin          ; strobe spadne: začíná I/O cyklus
    mov x, pins            ; první vzorek
sample:
    mov y, x               ; y = předchozí vzorek (strobe byl při něm ještě v L)
    mov x, pins            ; x = nový vzorek
    jmp pin, done          ; strobe zpět v H: konec cyklu
    jmp sample
done:
    mov isr, y
    push noblock           ; do RX FIFO pro ARM
```

- Stejný program běží ve dvou SM: jeden má jako JMP pin /IOR, druhý /IOW. Instrukce `wait jmppin` je novinka
  PIO v RP2350 (`.pio_version 1`).
- **Kdy vzorkovat:** při zápisu Z80 drží data po celou dobu strobe. Při čtení karta vystaví data až po své
  přístupové době a Z80 je bere až ke konci strobe. Program proto vzorkuje stále dokola a pošle **poslední
  vzorek, kdy byl strobe ještě v L**, nejvýš 4 takty (27 ns) před náběžnou hranou.
- `push noblock`: když je FIFO plná (ARM nestíhá), cyklus se ztratí, ale SM se nezastaví.

## ARM strana

`snoop` nejdřív v těsné smyčce sbírá cykly z FIFO do pole v RAM a vypisuje je až potom. Výpis přes USB je řádově
pomalejší než sběrnice (ECMON čte stav UART až 60 000× za sekundu).
