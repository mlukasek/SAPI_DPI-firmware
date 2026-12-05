# Vydání 0.6.0 (2026-12-05)

První veřejné vydání (`docs/plan.md` bod 19). Martin 2026-12-05: číslo 0.6.0; veřejná budou repa SAPI_DPI-1,
SAPI_DPI-1L a SAPI_DPI-firmware, `unicard-mk3b` zůstává soukromé.

Postup vydání: `CLAUDE.md`, „Postup vydání“ (`DPI_VERSION`, `common/repo.h`, `DPI_COM_VERSION`, tag,
`python tools/release.py 0.6.0 --demo sd/out/DPI_SD_DEMO-0.6.0.zip`). Poznámky pro GitHub jsou níže mezi čarami.

---

## Poznámky k vydání (text pro GitHub)

Firmware DPI pro SAPI-1, verze 0.6.0 (2026-12-05), první veřejné vydání. Hlavní novinky: **aktualizace firmwaru po
síti** (z webu jedním tlačítkem), **FTP server**, **správce souborů na webu**, **víc sítí Wi-Fi a jejich přidání
z konzole** (`wifi add`) a **nová vzorová SD karta**.

**Soubory**
- `SAPI_DPI-1L_v0.6.0.uf2`: firmware karty [DPI-1L](https://github.com/mlukasek/SAPI_DPI-1L)
- `SAPI_DPI-1_v0.6.0.uf2`: firmware karty [DPI-1](https://github.com/mlukasek/SAPI_DPI-1) (i DPI-1S)
- `SAPI_DPI_partitions.uf2`: tabulka oddílů flash, jen pro první nahrání kabelem (stejná pro obě karty)
- `DPI.COM`, `DPI.HEX`: klient Repository API pro CP/M; `.HEX` je Intel HEX od 0100h pro SAPI bez karty DPI
- `RAMTEST.COM`, `RAMTEST.HEX`: důkladný test RAM pod CP/M, DPI nepotřebuje
- `ZRDBENCH.COM`, `ZRDBENCH.HEX`: rychlost RAM disku (fyzického i emulovaného) a paměti CGA-1V v taktech na bajt,
  pro vývojáře her (potřebuje MPH-1V jako stopky)
- `DPI_SD_DEMO-0.6.0.zip`: vzorová SD karta pro obě desky, obsah do kořene karty, návod v `README.TXT`
- `SHA256SUMS.txt`

**Nahrání: od 0.6.0 je flash rozdělená na oddíly**, aby šel firmware aktualizovat po síti. Proto se jednou nahrává
kabelem, i na kartu se starším firmwarem:
1. SAPI vypnout (v zapnutém rámu Pico napájí sběrnice a BOOTSEL se čte jen při zapnutí Pico).
2. Pico na USB s podrženým tlačítkem BOOTSEL: v PC se objeví disk `RP2350`.
3. Na disk přetáhnout `SAPI_DPI_partitions.uf2`. Disk zůstane připojený.
4. Na tentýž disk přetáhnout firmware `SAPI_DPI-1L_v0.6.0.uf2` (DPI-1 a DPI-1S: `SAPI_DPI-1_v0.6.0.uf2`).
   Pico se samo restartuje do nového firmwaru.

Další verze už po síti: na webu DPI dlaždice DPI, tlačítko **Update firmware**. Nouzově bez sítě: soubor
`/DPI/UPDATE/DPI-1L.UF2` (DPI-1: `DPI-1.UF2`) na SD kartě, DPI ho zapíše při startu a přejmenuje na `.OLD`.
Podrobně [docs/funkce/aktualizace.md](https://github.com/mlukasek/SAPI_DPI-firmware/blob/main/docs/funkce/aktualizace.md).

**Wi-Fi:** v konzoli DPI na USB (Tera Term, PuTTY) příkaz `wifi add`: DPI vypíše sítě v dosahu, vyberete číslo
a zadáte heslo. Jen sítě 2,4 GHz s heslem (WPA2).

**Novinky a opravy od 0.5.3**
- **Aktualizace firmwaru po síti:** `.uf2` z webu (Update firmware), přes FTP a `dpi update`, nebo z MCP.
  - DPI soubor zkontroluje (UF2, deska), zapíše do druhého oddílu a spustí. Nový firmware, který do 3 s po startu
    nenaběhne, zavaděč RP2350 sám vymění zpět za starý.
  - SAPI běží dál: Z80 stojí jen na kus zápisu (nejvýš ~40 ms) a při restartu DPI. S dynamickou RAM (`[bus] dram=1`)
    nebo namapovanou pamětí DPI-1 stojí celou aktualizaci a pak se resetuje.
  - Nouzově ze SD karty při startu DPI, soubor poslouží jednou.
- **FTP server** (podle Unicardu mk4): soubory na SD kartě z Total Commanderu, FileZilly a dalších; přesné časy
  (MLSD, MFMT), obraz v použití jde stáhnout.
- **Správce souborů na webu:** výběr položek, přesun a kopie (i přetažením), nahrání celých složek, prohlížeč (text
  KOI-8 / UTF-8, hex), adresář CP/M obrazů disků.
- **Wi-Fi:**
  - víc sítí v `SECRET.INI`: vedle `ssid` i `ssid0` až `ssid9` (s `password0` až `password9`), DPI zůstane u první,
    ke které se připojí;
  - `wifi add` (sítě v dosahu, heslo skrytě) a `wifi forget` na konzoli USB; `wifi scan` každou síť jednou;
  - hlídání spojení: spojení, které visí, i když Wi-Fi hlásí připojení, DPI pozná (broadcast a multicast, ping
    brány) a připojí se znovu.
- **`DPI.COM`** ukazuje svou verzi a v `DPI INFO` i Wi-Fi (IP, jméno, signál; nový příkaz Repository API WIFIINFO
  B1h).
- **MCP:** nástroje pro soubory a `DPI.INI` (`write_file`, `ini_set`, `move`, `mkdir`, `copy`) a `firmware_update`.
- **`bench check`** ověří i fyzickou ZRD-1V v rámu.
- **Web:** popisky tlačítek (odkud a kam jdou data); DPI-1: obrazovka CGA-1V s režimem z CONFIG a paletami her.
- **Vzorová SD karta 0.6.0:** nové SAPI-Term (terminál pro BBS přes DPI), WorldClock (světové hodiny), JetPac,
  RAMTEST a ZRDBENCH; nový `DPI.COM`; hry, dema a programy i na disku IDE (B:); přepsaný `README.TXT`.
- **Opravy:** hlídání zapnutí podle /RES jednou (DPI-1L rev 1.2 s pull-down R2 na stole bez SAPI hlásila každé 3 s),
  `wifi connect` ke stejné síti nechával stav „connecting“, `SECRET.INI` s BOM na začátku se nenačetl.
- **Verze:** REV `DPI-1L v0.6.0` / `DPI-1 v0.6.0`, REVD `00 06`. Repository API má navíc WIFIINFO B1h.

**Ověřeno** na SAPI-1 (JPR-1V, RAM-1V, AND-1V, CGA-1V, MPH-1V, ZRMD-1, ECMON, CP/M):
- **DPI-1 rev 1.2:** aktualizace po síti A ↔ B, odmítnutí cizího a poškozeného obrazu, návrat ke starému firmwaru,
  aktualizace s podrženým SAPI, nouzová ze SD, první nahrání přes BOOTSEL a picotool, tlačítko Update firmware
  v Chrome, víc sítí Wi-Fi, PMD32-SD při dlouhém bloku hlavní smyčky a restartu DPI.
- **DPI-1L rev 1.2:** převod přes BOOTSEL (i tlačítkem), aktualizace ze SD a z konzole, studený start, aktualizace po
  síti, web 17/17, MCP 26/26, FTP 81/81, `bench check`, CP/M a `DPI INFO`, `wifi add` a `wifi forget`, disk IDE
  vzorové karty.

---

## Text pro README DPI-1L a DPI-1 (krok „nahrát firmware“ při oživení)

> Pico jen na USB a mimo SAPI: z [vydání](https://github.com/mlukasek/SAPI_DPI-firmware/releases/latest) nahrát
> napřed tabulku oddílů a pak firmware. Podržet BOOTSEL, připojit USB a na disk `RP2350` přetáhnout
> `SAPI_DPI_partitions.uf2`; disk zůstane připojený, na něj pak přetáhnout `SAPI_DPI-1L_v0.6.0.uf2` (DPI-1 a
> DPI-1S: `SAPI_DPI-1_v0.6.0.uf2`). Další verze firmwaru se nahrávají po síti z webu DPI (Update firmware).

## Do návodu DPI-1L (2026-12-05)

> Po krátkém vypnutí SAPI si ECMON v RAM pamatuje, že má bootovat sám, ale uložená volba systému se může rozpadnout.
> Pak bez menu nabootuje volbu 0, 1 nebo 2 a zasekne se za „LST: CENTRONIX“: tyto volby čekají na řadič disket
> (FDC-1, RPD-1, MFC-1A), který sestava nemá. Pomůže stisknout `3` hned po resetu (RESET), nebo SAPI vypnout na
> delší dobu. DPI-1 tomu brání sama (po zapnutí smaže podpis ECMONu), DPI-1L do paměti SAPI nevidí.
