# Paměť firmwaru (2026-10-17, od 2026-10-19 pool podle karet)

Kolik RAM a flash zabírá který modul a jak se RAM dělí za běhu. Čísla statické části jsou z mapy linkeru,
zopakovat jde příkazem `python tools/memmap.py` (`--modules` po modulech, `--top 40` největší kusy). Za běhu ukáže
rozdělení příkaz **`mem`**, na webu blok `mem` (`GET /api/v1/view?cmd=mem`).

## RP2350 na Pico 2 W

| Paměť | Velikost | Co v ní je |
|---|---|---|
| SRAM 0x20000000–0x2007FFFF | 512 KB | proměnné, kód z RAM, halda, pool; nahoře 16 KB zásobník jádra 0 (od 2026-10-25) |
| scratch X 0x20080000 | 4 KB | spodní 2 KB zásobník jádra 1, zbytek volný |
| scratch Y 0x20081000 | 4 KB | volný (do 2026-10-25 zásobník jádra 0, 6 KB i s horními 2 KB scratch X) |

Hlavní SRAM má 8 bank po 64 KB, prokládaných po 32bitových slovech: 0x20000000–0x2003FFFF přes SRAM0–3,
0x20040000–0x2007FFFF přes SRAM4–7 (oblast bez prokládání RP2350 nemá). Scratch X a Y jsou samostatné banky SRAM8
a SRAM9. Srážka dvou přístupů v jedné bance stojí typicky takt (4 ns při 250 MHz). Kolize měří `bus perf`
(čítače BUSCTRL): v dolní polovině je i v klidu ~12,7 milionu kolizí za s (kód rychlé cesty jádra 1 v `.data`,
DMA snifferu), v horní ~40 000 (s oknem C000h), proto je zásobník jádra 0 nahoře.
| flash (XIP) 0x10000000 | 4 MB | program, data jen pro čtení, firmware čipu Wi-Fi |

PSRAM Pico 2 W nemá. SD karta je jen úložiště souborů, do paměťového prostoru se nemapuje.

## Rozdělení RAM od 2026-10-19 (`common/pool.c`)

Martin chtěl, aby vypnuté a nepoužité karty nezabíraly RAM (karet bude přibývat), aby halda nepřetekla za žádných
okolností a aby cache RAM disku byla dostatečná, ne co největší, a nezvětšovala se na úkor SD karty nebo webu.

```
0x20000000  vektory, stav karet přes restart (warm.c), .data (kód v RAM), .bss   ~277 KB (DPI-1), ~270 KB (DPI-1L)
end         halda: pevně POOL_HEAP = 32 KB (zarovnáno na 4 KB)
            pool: stránky po 4 KB až do __HeapLimit (0x2007C000)               172 KB (DPI-1), 204 KB (DPI-1L)
0x2007C000  zásobník jádra 0, 16 KB (MSPLIM na dně)                                16 KB
0x20080000  scratch X: zásobník jádra 1 (spodní 2 KB, MSPLIM); scratch Y volný     8 KB
```

- **Halda** má pevnou velikost. Vlastní `_sbrk` v `pool.c` (místo slabého ze SDK) ji nepustí do poolu, počítá
  nejvyšší bod a každé odmítnutí (`mem`, červeně v `dpi`, jednou do `LOG.TXT`).
- **Pool** je všechno nad haldou. Každá změna statických polí ho sama zmenší nebo zvětší, halda zůstane.
- **Linker hlídá rezervu:** `PICO_HEAP_SIZE=0x20000` (`firmware/CMakeLists.txt`). Nad statickou RAM musí zbýt
  128 KB (halda 32 KB, RAM-1V 64 KB, nejmenší cache 32 KB), jinak překlad skončí „region RAM overflowed“.

### Kdo si z poolu bere

| Jak | Kdo | Kolik |
|---|---|---|
| `pool_take_at` při startu, jen když běží | okno paměti DPI-1 (`memwin.c`), nebo celá RAM-1V | 16 KB, nebo 64 KB na násobku 64 KB |
| `pool_take` při startu, jen zapnutá karta | RPD-1: dvě mechaniky se stopou | 8 KB |
| | stav každého kusu DPP-1, IDE-1 (s diskem), DSM-1, RAM disku (záznam, mapa bloků 2 KB, obraz) | 80 B až 3 KB |
| | zápis bloku RAM disku na SD z kopie (zapisovatelný RAM disk), stopy RPD-1 z kopie (2026-10-20) | 4 KB, 3,3 KB |
| | linky TCP (`tcpser`: DSM-1, DSP-1, tiskárna, telnet), do 2026-10-19 z haldy | 2,1 KB na linku |
| `pool_lend` na dobu práce | `ramdisk save/load/verify` a `zrddump/zrdput` (fyzická ZRMD-1 bus masterem) | 20 KB |
| | `sd stress` | 9 KB |
| | nový obraz RAM disku (blok E5h) | 4 KB |
| zbytek | **cache RAM disku** (ZRD-1V/ZRMD-1 emulovaná, RMD-1) | DPI-1 dnes 164 KB (41 stránek), s RAM-1V asi 116 KB |

- Malé části si berou stránky odspodu a pokračují v další stránce, aby se jich víc vešlo do jedné. Půjčuje se
  shora. Před předáním stránky se blok RAM disku v ní zapíše na SD (`ramdisk_page_taken`). Když zápis selže
  (SD u PC), stránka zůstane cache a půjčka vrátí NULL. Příkaz to ohlásí, nic nespadne.
- **Pojistky:** cache má vždy aspoň `POOL_CACHE_MIN` = 8 stránek (32 KB). Karta, která by ji zmenšila víc, se
  nespustí a zapíše problém do konfigurace („RPD-1: no … B in the RAM pool“). Půjčka nechá aspoň `POOL_LEND_MIN`
  = 4 stránky.
- **Přepis `DPI.INI`** (`ini_set`, nově i `ini_remove_section`) jde po řádcích ze souboru do `.TMP`. Nepotřebuje
  žádný buffer na celý soubor a INI může mít libovolnou velikost. Do 2026-10-19 to byly 2 × 4 KB a limit 4 KB.

### Halda

Na haldě zůstal jen FatFs (dlouhá jména 1,1 KB na volání, `FF_USE_LFN 3` s exFAT) a newlib (buffer `stdout`
1 KB po prvním `fputs`). FatFs při mazání nové složky chce až 32 KB a bere menší, když nedostane. Obal
`__wrap_ff_memalloc` (`-Wl,--wrap=ff_memalloc`) mu nad `POOL_FATFS_MAX` = 4 KB rovnou řekne ne, takže si nikdy
nevezme skoro celou haldu. Změřeno 2026-10-19: po startu nejvýš 2,7 KB, po nové složce přes web 10,9 KB (newlib
zvětšuje haldu po 4 KB stránkách) z 34,6 KB.

### Co zůstalo statické (DPI-1, 2026-10-19)

| Funkce | RAM | Poznámka |
|---|---:|---|
| lwIP, Wi-Fi | 63 KB | 24 bufferů pro příjem (36 KB), halda lwIP 16 KB; rychlost webu se nemění |
| web | 51 KB | odpovědi 16 KB, kruh pro nahrávání 16 KB, stahování 8 KB, 4 spojení 9 KB |
| kód v RAM (`__not_in_flash_func`) | 36 KB | DPI-1L 29 KB |
| Repository API, NET | 32 KB | příjem TCP 16 KB |
| konzole | 22 KB | 3 terminály 7 KB, `bus log` 4 KB |
| emulované karty | ~30 KB | PMD32-SD, IDE, kazeta, tiskárna, DSM, mapa bloků RAM disku 2,5 KB |
| ~30 objektů FIL | 18 KB | každý s vlastním bufferem sektoru (`FF_FS_TINY=0`; sdílený buffer by zpomalil SD) |

**2026-11-18:** statická RAM DPI-1L 261 → 270 KB (hlídání Wi-Fi, kopie souborů `filecopy.c`, FTP `ftpd.c` 2 × 1,3 KB
relace, lwIP 20 bloků TCP a 10 naslouchacích). Kopie si na dobu běhu půjčí 1 stránku poolu, FTP 2 (RETR, LIST)
nebo 4 (STOR); příkazy FTP sdílejí jednu `FILINFO` a cestu (každý vlastní by stál 3,4 KB). Flash 822 KB ze 4 MB
(stránka webu 73 KB gzip), volné 3,2 MB.

## Flash (667 KB ze 4 MB, volné 3,3 MB; 2026-10-17)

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

## Nová karta a paměť

- Velká pole karty nepatří do `.bss`. Karta si je vezme v `*_init` přes `pool_take` až ve chvíli, kdy je zapnutá,
  a když dostane NULL, zapíše `config_problem` a zůstane vypnutá. Do `card_list[]` (`common/cards.c`) se zapíše
  `ram`, aby `card add` a web ukázaly, kolik cache ubude.
- Pole na krátkou práci (příkaz, úloha) si stránky půjčí přes `pool_lend` a vrátí je přes `pool_return`. Pozor
  na všechny cesty konce (chyba, `stop`, SD karta odchází k PC).
- Jádro 1 smí číst jen stránky, které mu jádro 0 dalo při startu (okno, RAM-1V), a cache RAM disku přes `map[]`.

## Pro stahování a nahrávání RAM disku v HEXu

Nové velké buffery nebudou potřeba:
- **Stahování:** HEX se vyrábí za běhu po řádcích do kruhu pro stahování (8 KB, `web.c`). Data jdou z obrazu na SD
  (emulovaný RAM disk) nebo po blocích přes bus master (fyzická ZRD-1V, půjčené stránky `zrdhw`).
- **Nahrávání:** HEX přichází kruhem pro nahrávání (16 KB). Řádky se zpracují hned a zapisují po blocích.

## Zásobníky (2026-10-25)

- **Měření 25. 10.:** při plné zátěži (web dvakrát souběžně, MCP, soubory 256 KB, telnet, `bench check`, RAM disk)
  šlo jádro 0 v 6 KB až na **5176 B**. Statický rozbor (`gcc -fcallgraph-info=su`, sestavení ve scratchpadu,
  skript `stackci.py`): hlavní smyčka až ~3,8 KB (web → `handler` → `shell_capture` → `bench check`, rámec
  `bench_check_run` 1608 B), přerušení lwIP navrch až ~3,6–3,8 KB (`mdns_recv`, rámec
  `mdns_handle_probe_tiebreaking` 2104 B ze SDK) = až ~7,5 KB. Přetečení by přepsalo vrchol zásobníku jádra 1.
- **Od 25. 10.:** zásobník jádra 0 je horních 16 KB hlavní SRAM (`firmware/ld/section_end.incl`: vlastní kopie
  include linkeru SDK přes `pico_add_linker_script_override_path`, `__StackTop` = 0x20080000, `__StackBottom` =
  `__HeapLimit` = `HEAP_LIMIT` 0x2007C000 v `firmware/CMakeLists.txt`). Start SDK nastaví MSP z tabulky vektorů,
  nic se za běhu nepřepíná. Pool končí na `__HeapLimit` (o 4 stránky méně cache). `PICO_USE_STACK_GUARDS=1`:
  MSPLIM na dně zásobníku jádra 0 (0x2007C000) i jádra 1 (0x20080000), ověřeno přes SWD. Přetečení zastaví jádro
  HardFaultem (obsluha `lib/no-OS-FatFS` crash.c končí `bkpt`, bez restartu; záznam a restart možná později),
  místo tichého přepsání cizího zásobníku. Linker hlídá i 64 KB na násobku 64 KB pro RAM-1V (ASSERT).
- **Ověřeno (`docs/mereni.md` 25. 10.):** zásobník jádra 0 pod zátěží nejvýš 4248–4560 B z 16 384 B, jádro 1 nejvýš
  192 B. Čtení z okna C000h (WINLOOP) 210 151/s před i po (0 čekacích taktů); kolize v SRAM4–7 vzrostly z ~41 000
  na ~330 000 za s bez vlivu na okno.
