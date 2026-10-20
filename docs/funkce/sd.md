# SD karta: chyby, zotavení, zátěžové testy (2026-10-16)

microSD je na DPI-1L na SPI1 (GP26–GP28) a **CS (DAT3) je trvale na GND**. Volný GPIO na CS není: GP0–22 má
sběrnice, GP23–25 a GP29 CYW43 a GP26–28 SD karta. Karta za běhu dvakrát přestala odpovídat. Šlo o stovky tisíc
chyb FatFs 1 a pomohlo jen úplné vypnutí ([mereni.md](../mereni.md), 2026-10-15 a 16).

## `common/sdhealth` (firmware od `7767ed2`)

- **Hlášky ovladače** (`EMSG_PRINTF` knihovny no-OS-FatFS, dřív nikam) jdou do kruhového záznamu.
- **První a poslední chyba** (kdy, kde, kód FatFs) a počty chyb. Hlásí je RAM disk, IDE, RPD-1 a Repository
  (`sd_health_error`).
- **Otevřené soubory, které FatFs „otráví“:** chyba disku zůstane v `FIL.err` a každá další operace s tím souborem
  pak selže. Moduly svůj dlouho otevřený soubor zaregistrují (`sd_health_track`). Jsou to RAM disk, IDE, obě
  mechaniky RPD-1, kazeta a soubor Repository.
- **Zotavení** (hlavní smyčka, RAM disk hned po chybě: Z80 je ve WAIT a watchdog `devio` po 50 ms odpoví FFh):
  1. karta se zeptá na stav (CMD13). Když odpoví, jen se smaže chyba ve sledovaných souborech;
  2. jinak ukončovací token zápisu FDh, 768 bajtů FFh, čekání, až karta uvolní DO, `deinit` + `init`, zkušební
     čtení sektoru 0;
  3. další pokus po 0,5 s, s každým neúspěchem dvojnásobek, nejvýš 8 s.
- **Co zotavení nespraví:** karta, která **vůbec nedrží DO** (na CMD0, CMD12 i na datový blok se špatným CRC odpoví
  jen FFh, `sd probe`). Vrátí ji jen vypnutí napájení, a to jde na DPI-1L jen s celou kartou.
- **Rychlost SPI:** `[sd] spi_mhz` v `DPI.INI` (výchozí 25, skutečně 24 MHz), za běhu `sd spi <MHz>`.

## Konzole

| Příkaz | Co dělá |
|---|---|
| `sd` | SPI, stav, chyby (první, poslední), hlášky ovladače, zotavení, kolik se na kartu zapsalo |
| `sd reinit` | zotavení teď |
| `sd test` | do sledovaných souborů vloží chybu disku (zkouška cesty zotavení) |
| `sd probe` | syrové odpovědi karty na CMD0, CMD12 a datový blok se špatným CRC |
| `sd stress <s>` | `/SDSTRESS.BIN` 4 MB, pak náhodné zápisy a čtení po 4 KB s kontrolou obsahu (hlavní smyčka mezitím stojí, SAPI má být v klidu) |
| `sd spi <MHz>` | takt SPI |

## Kolik karta dostala (od 2026-10-20)

Martin: RAM disk zapisuje pořád do týchž bloků, neopotřebuje kartu? DPI počítá všechny zapsané sektory: FatFs
(linker obalí `disk_write`, `-Wl,--wrap`) i zápisy PC přes USB. `sd` ukáže řádek `written`: od startu DPI a celkem
pro tuto kartu od data, kdy se začalo počítat. Součet je na kartě samé v `/DPI/SDWEAR.TXT` (`sectors`, `since`),
takže jde s kartou. Ukládá se po 10 minutách, když přibylo, a před restartem DPI a zapůjčením karty PC. Při
vypnutí se ztratí nejvýš posledních 10 minut. Co karta dostala před 2026-10-20, v součtu není.

Odhad: řadič karty (FTL) rozkládá zápisy jednoho logického sektoru po celé paměti a volného místa má dost.
Opotřebení tedy záleží na celkovém množství zápisů, ne na tom, že jdou na jedno místo. Prince of Persia s prodlevou
0,5 s dal asi 6,4 MB dat za hodinu a k tomu 1570 přepisů jednoho sektoru adresáře ([mereni.md](../mereni.md)).
I s velkým zesílením zápisu u levné karty (20–100×) to vychází na roky nepřetržité hry. Pro DPI, které hodně
zapisuje (noční testy), se hodí karta „High Endurance“ (do autokamer).

Na PC: `tools/sd_soak.py SOUBOR [--rounds N]` posílá soubor XMODEMem na disk A: (emulovaný RAM disk) dokola
a po každém kole kontroluje `sd`.

## Výsledky (2026-10-16)

| Zkouška | Výsledek |
|---|---|
| `sd test` + čtení RAM disku z CP/M | první verze: zotavení po 3 s, Z80 mezitím dostával FFh z watchdogu, CP/M spadl; pak zápis na kartu selhal skutečně a karta přestala odpovídat (jen vypnutí) |
| `sd probe` na zaseknuté kartě | CMD0, CMD12, datový blok: vše FFh, karta nedrží DO |
| `sd stress 60`, 24 MHz | 15 967 operací (8 098 zápisů), 0 chyb, nejdelší 10 ms |
| `sd stress 300`, 24 MHz, ping 1400 B na DPI | 80 531 operací (40 251 zápisů, 157 MB), 0 chyb, 0 špatných bloků, nejdelší 20 ms |
| `sd_soak.py`, 10× XMODEM 37 KB na A: | 0 chyb SD, soubor vždy celý |
| `sd stress 30` při 12 MHz | 4 981 operací proti 8 021 při 24 MHz (−38 %), 4 MB zápis 3,5 s proti 1,8 s |

**Závěr zatím:** poruchu se nepodařilo vyvolat, ani zátěží SD, ani zatíženou Wi-Fi, ani skutečným přenosem. Nižší
takt nic nedokazuje a zpomaluje, výchozí zůstává 25 MHz. Při příští poruše `sd` ukáže první chybu a hlášku
ovladače, `sd probe` stav karty. Další možnost: Saleae na lištách DPI-1L, analogově 3,3 V Pica a digitálně
SCK, MOSI a MISO. Ukázalo by, jestli při zápisu nebo vysílání Wi-Fi neklesá napájení karty.

## Třetí porucha a výměna karty (2026-10-17)

- SanDisk Ultra microSDHC 32 GB (class 10) přestala odpovídat potřetí, zase při zápisu (obraz RMD-1 přes cache).
  `sd`: 90 pokusů o obnovu bez úspěchu. `sd probe`: na CMD0, CMD12 i datový blok jen FFh, karta nedrží DO ani v 0.
- Analyzátor na J4 za živa: 3V3 3,23–3,30 V, VSYS 4,73–4,82 V, SCK a MOSI běží (obnova na 400 kHz), **MISO 10 s
  trvale v 1**. Karta má napájení a dostává příkazy, ale nic nevysílá: zamrzlý řadič karty.
- Martin dal do DPI **Patriot VX Series V30 UHS class 10 16 GB** se stejnými daty („DPI-PAT16GB“, SPI 24 MHz).
  Hned potom 1 MB zápisů Z80 do RMD-1 přes SD bez chyby. Podrobně `docs/mereni.md`.
