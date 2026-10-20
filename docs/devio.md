# Rámec portů `common/devio`: návrh, varianty a měření

> Složky vývojových kroků (`01_hello` … `21_rtc`), na které se tu odkazuje, jsou od 2026-10-15 v gitu pod tagem
> `kroky-01-21` (`git checkout kroky-01-21`). Aktuální firmware je ve složce `firmware/`.

Rámec, přes který emulovaná zařízení odpovídají Z80 na svých portech (kroky 13b–13d). Kód: `common/devio.c`,
`common/devio.pio`, `common/devio.h`. Měření: [mereni.md](mereni.md), souhrn časů: [casovani.md](casovani.md).

## Jak to funguje teď (od commitu `45dbdd6`, 2026-10-15)

```
/IOR ↓ ─► devio_read (PIO): adresa položky tabulky ─► DMA A ─► DMA B ─► položka ─► PIO
          bit 0 = 0: cizí port, Z80 jede bez zdržení
          bit 0 = 1: RDY v L (side-set), irq 0 ─► jádro 1: obsluha čtení ─► 9bitová odpověď (bajt + „budit“)
                     ─► PIO vystaví D0–D7 a pustí RDY ─► po /IOR ↑ uvolní D0–D7
/IOW ↓ ─► devio_write (PIO): stejné hledání v tabulce
          bit 1 = 0: zápis projde hned, jádro 1 ho vezme ze snifferu později („posted“)
          bit 1 = 1 (DEVIO_WRITE_WAIT): RDY v L, irq 1 ─► jádro 1: obsluha zápisu (piny D0–D7, A0–A7) ─► „hotovo“
                     ─► PIO pustí RDY
```

- Oba automaty jsou v **jednom bloku PIO** (RDY může patřit jen jednomu bloku). Mají 18 + 13 = 31 instrukcí
  z 32, a to díky side-set na RDY a `mov pindirs` (PIO v1, RP2350). Každý má svůj pár kanálů DMA.
- **Jádro 1** dělá jen tohle (`devio_core1_loop`, z RAM). Nejdřív kontroluje příznaky PIO, ze snifferu bere jednu
  položku za průchod.
- **Watchdog** (jádro 0): když stejný cyklus čeká 50 ms, odpoví sám (čtení FFh). Pozdní odpověď jádra 1 se zahodí.
  Odpovídá se pod lehkým zámkem `dpi_lock.h`.
- **Takt 250 MHz** (`dpi_clock_init`, VREG 1,15 V). **Víc nechce Martin přetaktovávat (2026-10-15).**

## Ceny (Saleae, `porttest`, 2026-10-15)

| | 150 MHz | 200 MHz | 250 MHz |
|---|---|---|---|
| jednoduché zařízení, IN i OUT s WAIT | 3 čekací takty | 2 | **1** (864 ns) |
| Repository API, IN stavu i OUT dat | 3 | — | **2** (1 120 ns) |

Bez čekání trvá cyklus 616 ns. Nula taktů není možná: Z80 vzorkuje WAIT asi 320 ns po začátku strobe (krok 13a),
RDY je dole za 140 ns a jádro 1 by muselo odpovědět do asi 170 ns.

## Odložená varianta: zápisy bez WAIT + fronta + `devio_hold`

Používala se v kroku 13d, 2. část (commit **`4e3866e`**), a pak ji nahradil WAIT v OUT (commit `45dbdd6`).
Kód je v historii gitu: `git show 4e3866e:common/repo.c`, `git show 4e3866e:common/devio.c`.

- **Jak:** zápisy na porty zařízení byly vždy „posted“. Jádro 1 je bralo ze snifferu. Když zápis nešel hned zpracovat
  (jádro 0 pracovalo se SD, stránka souboru nebyla v RAM), zařadil se do fronty `queue[64]` v `repo.c`. Jádro 1 pak
  stáhlo RDY instrukcí vloženou do běžícího automatu (`pio_sm_exec(set pindirs, 1)`, funkce `devio_hold`). Z80 se
  zastavil v **následujícím** strojovém cyklu (obvykle čtení instrukce z paměti). `repo_service()` po doběhnutí
  jádra 0 frontu zpracovalo a RDY pustilo. Když zrovna čekalo naše čtení, RDY uvolnilo PIO samo. Watchdog pouštěl
  hold po 1 s.
- **Výhoda:** rychlé zápisy úplně bez čekacích taktů (/IOW 616 ns). Z80 stál jen tehdy, když se opravdu čekalo na SD.
- **Nevýhody:**
  - Z80 se zastavuje uprostřed jiného cyklu (čtení paměti), ne v OUT. Je to méně průhledné.
  - Chyba zápisu je vidět až později.
  - Fronta se při rychlém `OTIR` stihne naplnit o 1–2 bajty, než hold zabere.
  - Proti originálu Unicard je to jiné chování.
- **Kdy se k ní vrátit:** kdyby 1–2 čekací takty na každém OUT někde vadily, třeba u zařízení s velkým tokem
  zápisů. Obě varianty jde kombinovat: `DEVIO_WRITE_WAIT` je volba **pro každý port**, bez ní je zápis „posted“
  a `drain()` ho zpracuje ze snifferu. Pro posted porty s pomalou obsluhou by se `devio_hold` dal vrátit.

## DPI-1: rychlá cesta jádra 1 a `DEVIO_WRITE_ORDER` (2026-10-21)

Na DPI-1 jde každý cyklus přes kruh (DMA) k jádru 1 a odpověď přes týž stavový automat devio1
(`sniffer_dpi1.c`). Do 20. 10. to stálo ~440 taktů na naše `IN` (1,75 µs WAIT, 7 čekacích taktů u `INIR` z RAM
disku): kontroly ostatních režimů, statistiky a 9 uložených registrů v `dpi1_bus_poll` a `dpi1_bus_answer`;
obsluha karty byla menší část. Přístupy k PIO, DMA, SRAM a zámek samy drahé nejsou (0–2 takty, zámek ~10).
Měření a čísla: `docs/mereni.md` 20. a 21. 10.

- **Rychlá cesta** pro běžný případ (ne okno, ne `all`, generace kruhu beze změny) je na začátku
  `dpi1_bus_poll` a `dpi1_bus_answer`. Vše ostatní jde původní cestou (`poll_slow`, `answer_slow`). Statistiky
  `bus win` (mezery smyčky) počítá jen pomalá cesta, tedy hlavně okno.
- **`DEVIO_WRITE_ORDER`** (s `DEVIO_WRITE_WAIT`): zápis, kterému stačí pořadí vůči dalším našim cyklům. Jádro 1
  přečte bajt z PB, odpoví (Z80 jede dál) a teprve pak volá obsluhu. Další náš cyklus čeká v PIO za ním, cizí
  cykly jdou mimo jádro 1. Mají ho porty RAM disku (ZRD-1V, ZRMD-1, RMD-1). Nepatří tam, kde obsluha mění něco,
  co Z80 uvidí jinudy než přes naše porty (přerušení, latch, MAP, PIO). Na DPI-1L se chová jako
  `DEVIO_WRITE_WAIT`.
- Výsledek: `INIR` 27,9 → 25,6 T/bajt, `OTIR` 29,0 → 24,9 (fyzická karta 21,1 / 21,2).
- Dál by šlo: obsluha `rd_read` (~140 taktů s režií smyčky) a odpověď (~90) zkrátit předpočítanými ukazateli
  na registry PIO a DMA, nebo účetnictví RAM disku (LRU, `note_block`, počty) přesunout za odpověď.

## Další možnosti zrychlení (nezkoušeno)

- Předpočítaný stavový bajt Repository API: čtení stavu by bylo jen načtení hodnoty bez výpočtu.
- Odpověď bez zámku pro případ, kdy watchdog není aktivní (zámek teď stojí asi 10–20 taktů).
- Vyšší takt než 250 MHz: **Martin nechce** (2026-10-15).

## Pasti

- Zásobník jádra 0 má 2 KB a pod ním leží zásobník jádra 1: velké buffery dávat statické (13d).
- `devio` si bere D0–D7 a RDY do svého bloku PIO, bus master (`bm`) zatím současně běžet nemůže.
- Do PicoROM nahrávat jen se SAPI v resetu (`tools/rom.py`).
