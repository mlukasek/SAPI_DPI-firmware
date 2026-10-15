# Krok 13b: rámec emulovaných portů (`common/devio`)

Základ pro Repository API a pro emulaci karet. Zařízení se zaregistruje na své porty obsluhou čtení a zápisu. Rámec
zajistí, že Z80 při IN na tyto porty počká (RDY) a dostane bajt od obsluhy. Ostatních portů se nedotkne.

## Jak to funguje

```
/IOR ↓ ─► PIO: adresa položky tabulky (báze | port << 2) ─► RX FIFO
          DMA kanál A: RX FIFO ─► READ_ADDR_TRIG kanálu B
          DMA kanál B: položka tabulky ─► TX FIFO
          PIO: 0 = cizí port, Z80 jede dál bez zdržení
               jinak RDY v L, 'irq set 0' ─► jádro 1 zavolá obsluhu čtení ─► bajt do TX FIFO
               PIO vystaví D0–D7, pustí RDY, po /IOR ↑ uvolní D0–D7
/IOW ─► sniffer ─► jádro 1 ─► obsluha zápisu (bez WAIT, zápis jen projde)
```

- **Tabulka 256 slov** (`devio.c`, zarovnaná na 1 KB). O „náš port?“ rozhoduje DMA bez procesoru. Když firmware
  spadne, cizí porty dál fungují a SAPI nezatuhne.
- **Jádro 1** dělá jen tohle (`devio_core1_loop`, z RAM). Před každým čtením zpracuje zápisy, které přišly před ním,
  takže pořadí OUT a IN sedí.
- **Watchdog** (jádro 0, `devio_watchdog`): když stejné čtení čeká 50 ms, odpoví FFh místo jádra 1 a Z80 jede dál.
  Odpověď do TX FIFO dává vždy jen jeden z nich, pod spinlockem a jen dokud příznak čtení trvá.

## Zajímavá místa v kódu

- **Řetězení DMA** (`devio_init`): kanál A zapisuje adresu do registru `al3_read_addr_trig` kanálu B. Zápis do
  aliasu s `_TRIG` kanál rovnou spustí. Kanál A má nekonečný počet přenosů (`dma_encode_endless_transfer_count`,
  jen RP2350) a tempo mu dává RX FIFO automatu (DREQ).
- **Adresa v PIO** (`devio.pio`): `mov isr, y` (báze >> 10), `in pins, 8` (A0–A7), `in null, 2`. ISR se posouvá
  doleva, takže vyjde přesně báze | port << 2.
- **Dvě chyby nalezené při testu**, obě jsou poučné:
  1. Watchdog si začátek ukládal jako `since = now | 1`. Když bylo `now` sudé, vyšlo `now - since` záporně, tedy
     jako obří `uint32_t`, a watchdog zasahoval pořád (17 877× za 1,3 s, 7 % špatných ozvěn).
  2. Watchdog nejdřív resetoval PIO. Opožděná odpověď jádra 1 pak zůstala v TX FIFO a PIO ji při dalším IN přečetlo
     jako položku tabulky. Proto teď watchdog odpovídá sám a pozdní odpověď se zahodí.

## Výsledky (2026-10-15, `docs/mereni.md`)

| Zkouška | Výsledek |
|---|---|
| CP/M, nic namapované | 01h 12 896 čtení/s, 1 948 čtení vždy 616 ns, žádný RDY |
| `porttest`, `test 100000` | 100 000 ozvěn za 1,3 s (76 800/s), 0 chyb |
| /IOR ↓ → RDY ↓ (Saleae) | **136–160 ns** (termín 320 ns) |
| RDY v L (odezva jádra 1) | 424–656 ns, /IOR celkem 1 112 ns (2 čekací takty) |
| `slow 200000` (obsluha visí) | watchdog odpovídá FFh každých 50 ms, Z80 jede, po `slow 0` opět 0 chyb |
| CP/M s namapovaným B0h/B1h | beze změny (12 895 čtení/s, žádný RDY) |

## Příkazy

```
on | off      testovací zařízení na B0h (čítač) a B1h (kontrola ozvěny)
test [n]      kontrola n ozvěn z z80/porttest.bin (výchozí 10000)
slow <us>     obsluha čtení čeká us (zkouška watchdogu), slow 0 = normálně
status        počítadla rámce
stats         čtení a zápisy na portech za 1 s (všechny cykly sběrnice)
pins, rtl     piny sběrnice, reset SAPI
```

Omezení: bus master (`common/bm`) zatím s `devio` běžet nemůže. `devio` si bere D0–D7 a RDY do PIO.
