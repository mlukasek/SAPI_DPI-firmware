# Paměť firmwaru (2026-10-17)

Kolik RAM a flash zabírá který modul. Čísla jsou z mapy linkeru po překladu, zopakovat jde příkazem
`python tools/memmap.py` (`--modules` po modulech, `--top 40` největší kusy). Volná halda za běhu je v konzoli
v `dpi` po `expert`.

## RP2350 na Pico 2 W

| Paměť | Velikost | Co v ní je |
|---|---|---|
| SRAM 0x20000000–0x2007FFFF | 512 KB | proměnné, kód z RAM, halda |
| scratch X 0x20080000 | 4 KB | spodní 2 KB zásobník jádra 1, nad tím začátek zásobníku jádra 0 |
| scratch Y 0x20081000 | 4 KB | zásobník jádra 0 (celkem 6 KB, `common/stackmon.h`) |
| flash (XIP) 0x10000000 | 4 MB | program, data jen pro čtení, firmware čipu Wi-Fi |

PSRAM Pico 2 W nemá. SD karta je jen úložiště souborů, do paměťového prostoru se nemapuje.

## Rozložení SRAM

```
0x20000000  vektory přerušení                            272 B
0x20000110  stav karet přes restart (warm.c, neinicializováno) 664 B
0x200003A8  .data: kód v RAM (obsluhy portů, __not_in_flash) 24 KB
            a inicializované proměnné                     4 KB
0x20007400  .bss: nulované proměnné a buffery             468 KB
0x2007C4C8  halda (malloc) až po zásobníky                14,8 KB
0x20080000  scratch X, Y: zásobníky obou jader            8 KB
```

Statická RAM má **497 KB z 512**, haldě zbývá **14,8 KB**. Za běhu je z haldy volných asi **4,5 KB** (Martinova
konfigurace se čtyřmi TCP linkami, 2026-10-17).

## RAM podle funkcí

| Funkce | RAM | % z 512 KB | Největší kusy |
|---|---:|---:|---|
| RAM disk ZRD-1V / ZRMD-1 | 184,7 KB | 36 % | cache 44 bloků × 4 KB (176 KB; do 2026-10-18 48 bloků; na DPI-1 si 4 z nich půjčí okno paměti `memwin.c`), mapa bloků 2 KB, blok E5h 4 KB |
| lwIP, Wi-Fi | 61,8 KB | 12 % | 24 bufferů pro příjem (PBUF_POOL, 36 KB), halda lwIP `MEM_SIZE` (16 KB) pro odesílaná data, stav CYW43 |
| web | 56,0 KB | 11 % | odpovědi 16 KB, kruh pro nahrávání 16 KB, 4 spojení 9 KB, kruh pro stahování 8 KB |
| emulované karty | 44,0 KB | 9 % | RPD-1 (2 mechaniky 8 KB a 4 KB kódu v RAM), PMD32-SD (disky 2,7 KB), IDE, RTC, kazeta, tiskárna 2 KB |
| Repository API, NET | 32,1 KB | 6 % | příjem TCP 16 KB (víc než okno TCP), soubor Unicardu 4 KB, NET 2 KB |
| ZRD-1V jako bus master | 24,2 KB | 5 % | řádky HEX 12 KB, dva bloky po 4 KB (čtení a kontrola) |
| konzole | 22,4 KB | 4 % | 3 terminály (USB, telnet, rezerva) 7 KB, záznam portu `bus log` 4 KB, čítače portů 2 KB, výstup pro web 2,4 KB |
| konfigurace, `DPI.INI` | 14,9 KB | 3 % | čtení a přepis `DPI.INI` 2 × 4 KB, seznam problémů 1 KB |
| SD karta, FatFs | 14,1 KB | 3 % | buffery `sd stress` 9 KB, struktury FatFs |
| USB | 12,0 KB | 2 % | USB disk 4 KB, druhý COM port 2 × 1 KB, ovladač |
| devio (porty, jádro 1) | 8,3 KB | 2 % | tabulky 256 portů (obsluhy, vlastníci), jména |
| ostatní: SDK, libc | 6,4 KB | 1 % | malloc, zámky, dělení 64 bitů |

## Halda (14,8 KB)

Z haldy si berou:
- `tcpser`: 2 KB za každý TCP server linky. Martin má 4 (DSM-1 2323, DSP-1 2325 a 2326, tiskárna 9100).
- FatFs: 512 B na dlouhé jméno při každém volání, které pracuje se jménem (`FF_USE_LFN 3`).
- `f_mkdir`: až 32 KB. Když je nedostane, vrátí chybu (`PICO_MALLOC_PANIC=0`).
- knihovna newlib.

Každý statický buffer navíc haldu zmenšuje. Když dojde, FatFs vrací 17 (`FR_NOT_ENOUGH_CORE`). Vypadá to pak jako
chybějící soubory (`SECRET.INI missing`) a Wi-Fi se nepřipojí. Stalo se to 2026-10-17 s kruhem tiskárny 4 KB.

## Flash (667 KB ze 4 MB, volné 3,3 MB)

| Funkce | Flash |
|---|---:|
| lwIP a Wi-Fi (z toho ovladač a firmware čipu CYW43 236 KB) | 300 KB |
| SDK, newlib (tabulky znaků Unicode 27 KB), main | 136 KB |
| SD karta, FatFs | 56 KB |
| web (stránka gzip 27 KB) | 47 KB |
| emulované karty | 43 KB |
| konzole | 28 KB |
| ostatní | 57 KB |

Flash je dost i pro Bluetooth (BTstack). Úzké místo je RAM.

## Kde jde RAM ušetřit, když bude potřeba

Podle velikosti a rizika:
1. **Cache RAM disku** (192 KB): každý blok navíc je 4 KB. 40 bloků místo 48 uvolní 32 KB a předčítání stále
   stačí (3 bloky dopředu). Pro Bluetooth by to byl hlavní zdroj.
2. **Buffery, které se nikdy nepoužijí naráz**, mohou sdílet jedno místo:
   - `sd stress` 9 KB, jen vývojářský test;
   - bus master ZRD-1V 20 KB, jen při `ramdisk save|load`;
   - přepis `DPI.INI` 8 KB, jen při uložení;
   - záznam `bus log` 4 KB.

   Jeden společný pracovní buffer s vlastníkem by uvolnil asi 20–25 KB.
3. **lwIP:** 24 bufferů pro příjem (36 KB) je dimenzováno na okno TCP 8 × 1460 B. Menší okno zpomalí nahrávání
   na web.
4. **Web:** kruh pro nahrávání 16 KB a odpovědi 16 KB se používají jen při nahrávání a u velkých výpisů.

Zatím se nic z toho nedělá, RAM stačí.

## Pro stahování a nahrávání RAM disku v HEXu

Nové velké buffery nebudou potřeba:
- **Stahování:** HEX se vyrábí za běhu po řádcích do kruhu pro stahování (8 KB, `web.c`). Data jdou z obrazu na SD
  (emulovaný RAM disk) nebo po blocích přes bus master (fyzická ZRD-1V, buffery `zrdhw`).
- **Nahrávání:** HEX přichází kruhem pro nahrávání (16 KB). Řádky se zpracují hned a zapisují po blocích.
