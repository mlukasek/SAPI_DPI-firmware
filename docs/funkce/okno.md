# Okno paměti DPI-1 na C000h (emulace paměti, krok 6)

DPI-1 umí být pamětí SAPI: 16 KB RAM Pica, které Z80 vidí na **C000h–FFFFh**, když si okno namapuje zápisem
na port 63h s **MAP1 = H a MAP2 = L** (`OUT 63h,40h`). RAM-1V tam pak má díru a CGA-1V autora není vybraná (ta je
na C000h při MAP1 = MAP2 = H), takže se DPI s nikým nepřetahuje. Ověřeno 2026-10-18 (`mereni.md`).

Kód: `common/mem1.pio`, `common/sniffer_dpi1.c` (přepínání, kontrola U6), `common/memwin.c` (16 KB), `devio.c`
(jádro 1). Konzole: `bus win`.

## Mapa paměti sestavy (změřeno 2026-10-18, `mereni.md`)

| 63h b7–b6 | MAP1, MAP2 | 0000h–BFFFh | C000h–F7FFh | F800h–FFFFh |
|---|---|---|---|---|
| 00 | L, L | RAM-1V | RAM-1V | AND-1V |
| 40 | H, L | RAM-1V | nic (díra RAM-1V) | nic (AND-1V jen při MAP1 = L) |
| 80 | L, H | RAM-1V | RAM-1V | AND-1V (MAP2 se nikde nepoužívá) |
| C0 | H, H | RAM-1V | CGA-1V | CGA-1V |

Okno DPI je stav 40: na C000h–FFFFh tam nikdo jiný neodpovídá.

## Použití

```text
bus win on                     OUT 63h s b7-b6 = 01 smí přepnout do okna (výchozí off)
bus win fill 00                obsah okna
bus win load /CESTA/SOUBOR     soubor ze SD do okna (nejvýš 16 KB od C000h)
bus win text C000 "text$"      text do okna
bus win peek C000 64           obsah okna, jak ho DPI má
bus win                        stav: zapnuto, namapováno, přepnutí, čtení, zápisy, odmítnutá čtení, poslední 63h
```

Na Z80 (program pod C000h, s vlastním zásobníkem pod C000h a s DI, protože BDOS, BIOS i CCP jsou při
namapovaném okně pryč):

```text
        ld a,(bity 0-5 od ZRMD-1) or 40h
        out (63h),a             ; okno je tu (DPI mezitím přepne program PIO, Z80 čeká)
        ...                     ; čtení a zápisy C000h-FFFFh jdou do DPI
        ld a,(původní 63h)
        out (63h),a             ; zpět RAM-1V
```

**Port 63h nese i banku RAM disku ZRMD-1 (b0–5)**, ze kterého běží CP/M. Program ji musí zachovat a na konci vrátit.
Port je jen pro zápis; poslední hodnotu od Z80 ukáže `bus win` (`63h last written by the Z80`). Testy:
`tests/z80/wint.asm` (parametr = hodnota 63h), `tests/z80/winloop.asm` (smyčka pro test resetu).

## Jak to funguje

- **Normálně** běží `devio1.pio` (jen I/O). Každý OUT čeká na jádro 1. Když jádro 1 uvidí `OUT 63h` s b7–b6 = 01
  a `bus win on`, ještě během toho OUTu (Z80 stojí ve WAIT) vymění program za **`mem1.pio`**. Při jiném zápisu na 63h
  vrátí stejně `devio1`.
- **`mem1.pio`** (32 instrukcí) bere **každý cyklus**: WAIT, A0–A7 (U1), A8–A15 (U2) a D0–D7 (U3), každá brána
  40 ns. Jádru 1 pošle jedno slovo `stroby << 24 | A0–A7 << 16 | A8–A15 << 8 | D`.
  - Zápis do paměti nečeká: /MW padá v T2, kdy Z80 WAIT vzorkuje, takže by WAIT přišel pozdě. Data platí od T1 a
    snímek je asi 150 ns po /MW, ten trvá 250 ns.
  - Čtení z paměti, IN i OUT čekají na odpověď jádra 1: bajt (budit, DIR_D = 0) nebo pustit. Emulované porty tedy
    fungují i v okně (IN přes stejnou cestu).
- **Odpověď jen na právě čekající cyklus** (`waiting_this`): žádné novější slovo v RX FIFO ani v kruhu. Jinak by
  odpověď pustila až další cyklus a všechny další by dostaly odpověď toho předchozího. To se při ladění stalo:
  čtení dostávala odpověď z M1 před nimi.
- **Pojistka proti přetahování s RAM-1V:** než DPI pustí bajt na sběrnici, jádro 1 na chvíli otevře U6 (automat
  stojí, brány zavřené) a přečte MAP1, MAP2 a /RES (`dpi1_win_mapped`). U6 čte nejméně jednou za 1 ms. Když okno
  namapované není (reset SAPI vynuluje registr 63h), čtení nebudí a při nejbližším čtení se vrátí `devio1`.
- **Rychlost:** každé čtení z paměti v okně čeká na jádro 1, asi 5 čekacích taktů. Smyčka `LD A,(C000h)` běží
  asi 2,3× pomaleji (456 000 čtení za s). Bez namapovaného okna se nic nemění (devio1, jen I/O).
- **Omezení:**
  - Za oknem nefunguje režim „vše“ snifferu (`bus trace`, `bus cycles all`) ani bus master (`bus peek`, …).
  - Stavový registr čte za okna jen jádro 1, monitor /RES je proto slepý. Proto se po resetu kontroluje U6
    při čtení.
  - Zápisy po resetu, než první čtení z C000h+ zjistí ztrátu mapy, se uloží i do okna (do RAM-1V jdou taky).

## RAM

Okno má 16 KB statické RAM. Na DPI-1 je proto cache RAM disku 40 bloků (160 KB) místo 44 (`common/ramdisk.c`).
