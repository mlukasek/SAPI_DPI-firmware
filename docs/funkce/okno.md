# Okno paměti DPI-1 na C000h (emulace paměti, krok 6)

DPI-1 umí být pamětí SAPI: 16 KB RAM Pica, které Z80 vidí na **C000h–FFFFh**, když si okno namapuje zápisem
na port 63h s **MAP1 = H a MAP2 = L** (`OUT 63h,40h`). RAM-1V tam pak má díru a CGA-1V autora není vybraná (ta je
na C000h při MAP1 = MAP2 = H), takže se DPI s nikým nepřetahuje.

**Čtení i zápisy bez čekacích taktů**, i operační kódy (program může běžet přímo v okně). Ověřeno 2026-10-18
(`mereni.md`). Kód: `common/mem1.pio`, `common/sniffer_dpi1.c` (přepínání, obsluha I/O, kontrola U6),
`common/memwin.c`, `common/ramdisk.c` (`ramdisk_borrow`). Konzole: `bus win`.

## Mapa paměti sestavy (změřeno 2026-10-18, `mereni.md`)

| 63h b7–b6 | MAP1, MAP2 | 0000h–BFFFh | C000h–F7FFh | F800h–FFFFh |
|---|---|---|---|---|
| 00 | L, L | RAM-1V | RAM-1V | AND-1V |
| 40 | H, L | RAM-1V | nic (díra RAM-1V) | nic (AND-1V jen při MAP1 = L) |
| 80 | L, H | RAM-1V | RAM-1V | AND-1V (MAP2 se nikde nepoužívá) |
| C0 | H, H | RAM-1V | CGA-1V | CGA-1V |

Okno DPI je stav 40: na C000h–FFFFh tam nikdo jiný neodpovídá. MAP2 sám pro DPI rezervovat nebudeme (Martin:
Libor má DGD-1V spolu s CGA-1V, MAP2 se bude používat).

## Použití

```text
bus win on                     OUT 63h s b7-b6 = 01 smí přepnout do okna (výchozí off)
bus win fill 00                obsah okna
bus win load /CESTA/SOUBOR     soubor ze SD do okna (nejvýš 16 KB od C000h)
bus win text C000 "text$"      text do okna
bus win peek C000 64           obsah okna, jak ho DPI má
bus win                        stav: zapnuto, namapováno, přepnutí, kontroly U6, zápisy, poslední 63h
```

Na Z80 (program pod C000h, s vlastním zásobníkem pod C000h a s DI, protože BDOS, BIOS i CCP jsou při
namapovaném okně pryč):

```text
        ld a,(bity 0-5 od ZRMD-1) or 40h
        out (63h),a             ; okno je tu (DPI mezitím přepne program PIO, Z80 čeká asi 85 us)
        ...                     ; čtení, zápisy i kód v C000h-FFFFh jdou do DPI
        ld a,(původní 63h)
        out (63h),a             ; zpět RAM-1V
```

**Port 63h nese i banku RAM disku ZRMD-1 (b0–5)**, ze kterého běží CP/M. Program ji musí zachovat a na konci vrátit.
Port je jen pro zápis; poslední hodnotu od Z80 ukáže `bus win` (`63h last written by the Z80`). Testy:
`tests/z80/wint.asm` (text z okna, 16 KB zapsat a přečíst; parametr = hodnota 63h), `tests/z80/winx.asm` (10 000
volání podprogramu v okně, kód `tests/z80/winx_c000.bin` přes `bus win load`), `tests/z80/winloop.asm` (smyčka
čtení pro měření a test resetu).

## Jak to funguje

- **Normálně** běží `devio1.pio` (jen I/O). Každý OUT čeká na jádro 1. Když jádro 1 uvidí `OUT 63h` s b7–b6 = 01
  a `bus win on`, ještě během toho OUTu (Z80 stojí ve WAIT) vymění program za **`mem1.pio`**. Při jiném zápisu na 63h
  vrátí stejně `devio1`. WAIT pustí až úplně nakonec, když běží DMA i automat (`release_cycle`, z RAM).
- **`mem1.pio`** (32 instrukcí, dělič hodin 2 = 8 ns na takt, každá brána otevřená 40 ns):
  - **Paměťový cyklus** (/MR nebo /MW): A8–A15 (U2), mimo C000h–FFFFh nic dalšího. V okně A0–A7 (U1) a slovo
    `báze | A15–A0` (autopush 16 bitů). Řetěz DMA jako v I/O režimu (A: RX → kruh, B: kruh → adresa čtení C,
    C: bajt z té adresy → TX FIFO) přinese bajt okna. Okno leží na `báze + C000h`, kde báze je násobek 64 KB:
    `memwin.c` si těch 16 KB půjčí z cache RAM disku na takové adrese (`ramdisk_borrow`).
  - **Čtení:** ten bajt přes U3 na sběrnici, dokud /MR nevystoupí. Bez WAIT a bez jádra 1.
  - **Zápis:** D0–D7 (U3) jako druhé slovo `báze | 00h | D` (stránka 0 nikdy není adresa okna). Jádro 1 bajt zapíše
    do okna, slova bere z kruhu v pořadí. Zápis nečeká: /MW padá v T2, kdy Z80 vzorkuje WAIT, a trvá 250 ns. Data
    platí od T1 a snímek je asi 180 ns po /MW.
  - **I/O cyklus:** WAIT, automat stojí na `io_wait`. Jádro 1 ho obslouží samo (`win_io_take`, `win_io_answer`):
    port z U1 a data OUT z U3 přes `exec`, bajt pro IN našeho portu přes SIO a U3, WAIT off, počká, až strobe
    vystoupí, a slovem do TX pustí automat dál. Emulované porty tedy fungují i v okně, každý IN a OUT ale čeká na
    jádro 1 (asi 1 µs).
- **Pojistka proti přetahování s RAM-1V:** jádro 1 čte MAP1, MAP2 a /RES v U6 při každém I/O a navíc nejméně jednou
  za 1 ms (`win_check`). Kontrola začíná hned po sestupné hraně /M1: automat stojí, WAIT je zapnutý a Z80 tak počká
  v M1, ve kterém se nic nezapisuje. Když okno namapované není (reset SAPI vynuluje registr 63h), vrátí se `devio1`.
  Mapa zmizelá bez našeho `OUT 63h` je reset: jádro 1 nastaví totéž co po pulzu /RES (`res_seen_now`), monitor pak
  resetuje emulované karty (od 22. 10.; dřív za namapovaného okna reset karet chyběl, pulz /RES jádro 1 nehlídá).
  Po resetu tedy DPI může budit nejvýš asi 1 ms. Při zkouškách to bylo bez potíží, CP/M naběhlo normálně.
- **Za oknem nefunguje** režim „vše“ snifferu (`bus trace`, `bus cycles all`) ani bus master (`bus peek`, …).
  Stavový registr čte za okna jen jádro 1.

## Časování (změřeno 2026-10-18, 4 MHz)

| | od /MR na sběrnici |
|---|---|
| Z80 bere data u M1 (náběžná T3) | 328 ns |
| Z80 bere data u čtení (sestupná T3) | 456 ns |
| RAM-1V: data platná | 48–56 ns |
| DPI: ~OE_D (U3 začne budit), M1 | 196–240 ns (medián 204) |
| DPI: data platná, M1 | nejpozději 248 ns |
| DPI: data platná, čtení | nejpozději 244 ns |

Rezerva pro M1 je **asi 80 ns** (data nejpozději 248 ns, Z80 je bere ve 328 ns; z toho katalogová přípravná doba
Z80A 35 ns a buffer na JPR-1V). Pro čtení asi 210 ns. Postupně:

| verze | data M1 nejpozději | rezerva M1 |
|---|---|---|
| první rychlá (řetěz DMA A → kruh → B → C) | 288 ns | 40 ns |
| RX přímo do adresy čtení C, kruh až potom (B) | 264 ns | 64 ns |
| PB na výstup už před `pull`, U3 otevřít s `out` | 248 ns | 80 ns |

Dál by šlo zkrátit otevření bran pod 40 ns (vyšší takt PIO), ale 16 ns prokazatelně nestačilo a jiné sestavy mohou
mít časování posunuté, proto ne. **Okno je proto volitelné (`bus win on`, výchozí vypnuto)**. Emulace celé RAM-1V
je „hezké mít“ a tlačí HW na hranu (Martin).

## Ladění: pasti

- `mov isr, x` se do čítače posunu nepočítá (autopush musí být na počet bitů z `in`).
- Odpovídat jen na cyklus, na který automat právě čeká. Jinak se odpovědi posunou o cyklus.
- WAIT pouštět až po spuštění DMA a automatu, z RAM a bez kódu z flash mezi tím (jinak první čtení po
  `OUT 63h` dostala plovoucí sběrnici).
- Kontrolu U6 dělat jen na začátku M1. Kdykoli jindy občas propadl zápis, který právě začal.

## RAM

Okno nemá vlastní RAM: 16 KB si při startu půjčí z cache RAM disku (4 bloky ze 44 už nikdy nedostane cache).
Statická RAM je stejná jako bez okna.
