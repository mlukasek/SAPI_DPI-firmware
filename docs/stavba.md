# Sestavení a nahrání firmwaru

Co je potřeba k překladu, jak firmware přeložit a nahrát do Pico (i poprvé, s tabulkou oddílů), co je kde v repozitáři a nástroje na PC.

## Co je potřeba

- Karta **DPI-1L** nebo **DPI-1** s Raspberry Pi Pico 2 W a microSD kartou (FAT32 nebo exFAT).
- **SAPI-1** se sběrnicí ARB-1C (propojka JP3 v poloze AEN) a procesorovou deskou, ověřeno s JPR-1V (Z80).
- Pro překlad: [Pico SDK](https://github.com/raspberrypi/pico-sdk) 2.3.1, ARM GCC 15.2 (`15_2_Rel1`), CMake, Ninja,
  picotool 2.3.1. Nejjednodušší je VS Code s rozšířením **Raspberry Pi Pico**, které všechno stáhne do
  `~/.pico-sdk`.
- Pro programy pod CP/M: [z88dk](https://github.com/z88dk/z88dk) (nightly; 2.4 mělo chyby). Pro testovací ROM:
  [pasmo](https://pasmo.speccy.org/) 0.5.3. Skripty v `tools/`: Python 3 s `pyserial`.


## Sestavení

```sh
git clone --recurse-submodules https://github.com/mlukasek/SAPI_DPI-firmware.git
cd SAPI_DPI-firmware/firmware
cmake -S . -B build -G Ninja
cmake --build build
```

Výsledek je `firmware/build/dpi.uf2` (a `dpi.elf`) pro **DPI-1L**. Pro **DPI-1** se překládá do vlastní složky:

```sh
cmake -S . -B build-dpi1 -G Ninja -DDPI_BOARD=DPI1
cmake --build build-dpi1
```

Vedle `dpi.uf2` a `dpi.elf` vznikne při každém překladu jejich kopie se jménem karty a verze, jako jsou soubory ve
vydání: `SAPI_DPI-1L_v0.5.4.uf2`, `SAPI_DPI-1_v0.5.4.uf2` (a `.elf`). Čisté jméno má jen překlad přesně na tagu
vydání `v<verze>` bez necommitnutých změn; jinak je ve jméně i commit a případně `-dirty`
(`SAPI_DPI-1L_v0.5.3-c41b4cf-dirty.uf2`), aby se zkušební překlad nedal splést s vydáním
(`firmware/release_name.cmake`).

Firmware pro jinou desku se při startu pozná podle odporů na kartě a sběrnice nechá být. Bez `--recurse-submodules` je potřeba dodatečně
`git submodule update --init` (knihovna FatFs v `lib/no-OS-FatFS`).

Nástroje z rozšíření VS Code jsou v `~/.pico-sdk`. Na příkazové řádce (Git Bash) je stačí přidat do `PATH`:

```sh
P=~/.pico-sdk
export PATH="$P/cmake/v4.3.4/bin:$P/ninja/v1.13.2:$P/toolchain/15_2_Rel1/bin:$PATH"
```

Ve VS Code stačí otevřít složku `firmware/`. Rozšíření Pico pozná `CMakeLists.txt` a nabídne Compile, Run (picotool)
a ladění přes Debug Probe (F5).


## Nahrání do Pico

Od verze 0.6.0 je flash rozdělená na **oddíly** (`firmware/partitions.json`):
- tabulka oddílů v prvních 8 KB;
- dva oddíly po 1,5 MB pro firmware (A a B): nový firmware jde vždy do toho, ve kterém zrovna neběží;
- 1 MB pro data.

Díky tomu jde firmware aktualizovat po síti. Kabelem se nahrává jen poprvé.

- **Běžně: po síti**, na webu tlačítko Update firmware ([funkce/aktualizace.md](funkce/aktualizace.md)).
- **Poprvé, kabelem** (nová karta, nebo karta s firmwarem 0.5.3 a starším):
  - **Debug Probe (SWD):** `python tools/probe_load.py dpi1l --pt` (DPI-1 a DPI-1S: `dpi1`). Zapíše tabulku
    oddílů a firmware dá do oddílu A.
  - **USB a BOOTSEL** (bez Debug Probe): podržet BOOTSEL, připojit USB a na disk `RP2350` přetáhnout napřed
    tabulku oddílů `SAPI_DPI_partitions.uf2` (vzniká při překladu, je ve vydání). Disk zůstane připojený, pak na něj
    přetáhnout firmware `.uf2`. Zavaděč ho zapíše do oddílu a spustí. SAPI musí být vypnuté: v zapnutém rámu
    Pico napájí sběrnice a BOOTSEL se čte jen při jeho zapnutí. Ověřeno na DPI-1 a DPI-1L ve Windows.
- **Při vývoji kabelem** (karta už oddíly má):
  - **Debug Probe:** `python tools/probe_load.py dpi1l` dá firmware do oddílu A. Soubor nouzové aktualizace
    `/DPI/UPDATE/<deska>.UF2`, pokud tam čeká, napřed přejmenuje na `.OLD`, jinak by ho DPI při startu zapsala.
  - **VS Code:** úloha Flash a F5 volají `probe_load.py --elf` (karta podle značky v obrazu, DPI se hledá jako
    `$DPI_HOST`, `dpi1.local` / `dpi1l.local`, pak `dpi.local`). Konfigurace s vlastním openocd píše ELF o 2000h
    výš, do oddílu A; soubor nouzové aktualizace tam přejmenuj sám.
  - **Nepoužívat `openocd … program dpi.elf` ani gdb `load`:** píšou od adresy 10000000h přes tabulku oddílů.
    Karta pak běží bez oddílů a `dpi update` odmítne, napraví to `probe_load.py --pt`.
  - **USB a BOOTSEL, nebo picotool** (`picotool load -x firmware/build/dpi.elf -f`, `python tools/load.py
    firmware`): s oddíly jde nový firmware vždy do oddílu, ve kterém zrovna neběží, a zavaděč ho spustí. Tabulka
    oddílů zůstane. `-f` restartuje běžící Pico do BOOTSEL. Když je na USB víc zařízení Raspberry Pi (třeba PicoROM
    nebo Debug Probe), přidat `--ser <sériové číslo Pico>`.
- UART z Debug Probe použít nejde, GP0/GP1 jsou datová sběrnice. Konzole je vždy na USB.

**Po nahrání firmwaru nebo restartu DPI je jistota reset SAPI** (na webu tlačítko RESET, v konzoli `sapi reset`).
DPI se snaží, aby to nebylo nutné: emulované karty si přes restart drží stav, který jim SAPI nastavilo (obvody
8255, adresu RAM disku, polohu hlav RPD-1, nastavení UARTů), a CP/M u výzvy obvykle běží dál. Záruka to ale
není: ztratí se rozdělaná operace (sektor, příkaz PMD32-SD, přenos), RAM disk nezapíše změny, které ještě neodešly
na SD kartu (nahrání firmwaru přijde bez varování), a program může spoléhat na stav, který karta nepředává.


## Struktura repozitáře

| Složka | Obsah |
|---|---|
| `firmware/` | hlavní program (`main.c`, příkazy konzole `commands.c`, API webu `web_api.c`, stránka `web/index.html`), sestavení (CMake), nastavení VS Code |
| `common/` | moduly: sběrnice (`dpi_bus`, `devio`, PIO), Repository API (`repo`, `repo_fs`), síť (`wifi`, `net`, `netgame`, `ntp`), karty (`cards`, `dpp1`, `pmd32`, `ide1`, `dsm1`, `dsp1`, `tape`, `ramdisk`, `rdhex`, `rtc72421`, `rtc1`, `rpd1`, `printer`), `config`, `usb`, `systime`, bus master `bm`, `zrd`, `zrdhw`, konzole `shell`, `telnet`, web server `web`, hloubka zásobníků `stackmon` |
| `lib/no-OS-FatFS/` | knihovna FatFs pro SD kartu (git submodul) |
| `cpm/` | `DPI.COM` pro CP/M (z88dk) |
| `sd/` | vzorová SD karta: `DPI.INI`, `README.TXT`, `CTIMNE.TXT`; skládá ji `tools/make_demo_sd.py` do `sd/out/` ([sd/README.md](../sd/README.md)) |
| `tests/host/` | testy částí firmwaru na PC s náhradami Pico SDK a lwIP v `stub/` (terminál, kroky Z80, webový server `web_test.c`; příkaz je v hlavičce každého testu) |
| `tests/z80/` | testy emulace pro CP/M (z88dk) |
| `z80/` | testovací ROM pro oživení desky (pasmo, PicoROM) |
| `tools/` | skripty na PC (Python): nahrání, konzole, CP/M přes sériovou linku, XMODEM, kazety, Saleae |
| `docs/` | dokumentace: funkce, karty, rozbory, měření ([README.md](README.md)) |

### Nástroje na PC (`tools/`)

| Skript | Co dělá |
|---|---|
| `probe_load.py` | firmware přes Debug Probe do oddílu A (`--pt` napoprvé i s tabulkou oddílů, `--elf` pro VS Code); napřed `dpi keep` a přejmenování souboru nouzové aktualizace |
| `release.py`, `mkhex.py` | soubory vydání do `work/release/v<verze>/`: `.uf2` obou karet, tabulka oddílů, `DPI.COM` a `DPI.HEX` (Intel HEX od 0100h), vzorová karta, `SHA256SUMS.txt` (ostatní programy jen na vzorové kartě); napřed kontrola, že verze všude souhlasí |
| `load.py` | před nahráním pošle DPI `dpi keep` (změny na SD, stav karet), nahraje firmware (picotool) a resetuje SAPI s konzolí CP/M na AND-1V nebo na sériové lince, `--boot N` zvolí systém v ECMONu |
| `web_proxy.py`, `web_i18n_check.mjs` | stránka z disku s `/api` přeposlaným do DPI (zkouška bez nahrání firmwaru); kontrola, co na české stránce zůstalo anglicky |
| `web_embed.py` | stránku webu zabalí do firmwaru (gzip, C pole; spouští CMake) |
| `gen_and1v_font.py` | generátor znaků AND-1V (ROM 32 KB ze SAPIemu) do stránky webu pro obraz obrazovky |
| `gen_memz80.py` | test paměti pro Z80 (`tests/z80/memz80.asm`) přeloží pro 8000h a 0100h do `firmware/memz80.h` |
| `gen_dbgstub.py` | obsluha NMI lehkého debuggeru (`tests/z80/dbgstub.asm`, 0066h) do `firmware/dbgstub.h` |
| `web_eval.mjs` | spustí JavaScript stránky webu v headless Chromu (Node): funkce stránky jde vyzkoušet bez klikání |
| `web_eval_ff.mjs` | totéž ve Firefoxu bez okna; kontrola rozložení oken `hwtest/web_viewer_tabs.js` jde pustit v obou |
| `memmap.py` | mapa paměti z překladu: RAM a flash po funkcích a modulech, halda, největší buffery |
| `mdns_claim.py` | z PC se vydává za `<jméno>.local` (test, jak DPI řeší obsazené jméno) |
| `dpi_console.py` | pošle příkazy do konzole DPI a vypíše odpověď (sám přepne `expert`, `--user` ne) |
| `cpm_run.py`, `xmodem_send.py` | příkazy CP/M a přenos souborů XMODEMem přes sériovou linku SAPI; `--baud 115200`, `--pace` (psát po znacích a čekat na echo, CP/M při 115200 nestíhá celý řádek), `xmodem_send --rtscts` (řízení toku jen pro pakety). `load.py` má také `--baud` |
| `xmodem_tcp.py` | XMODEM přes TCP s emulovanou sériovou kartou (DSP-1, DSM-1): protistrana `DOPCP`/`DOCPMP` |
| `tape.py` | kazety DSM-1: nahrávka WAV ↔ `.DTP` |
| `net_peer.py` | druhý hráč NET na PC (test síťové hry) |
| `rom.py` | PicoROM: ECMON, monitor J. Bíby (`jb-rpd`) nebo testovací ROM do patice ROM na JPR-1V, pak reset SAPI přes /RTL |
| `logic_capture.py`, `*_timing.py` | záznam a vyhodnocení analyzátoru Saleae Logic |
| `gen_ramtest.py` | `tests/z80/RAMTEST.COM`: test paměti pod CP/M bez DPI ([funkce/ramtest.md](funkce/ramtest.md)) |
| `ramx.py` | důkladné testy RAM SAPI na Z80 v plné rychlosti přes web DPI-1 (`tests/z80/ramx.asm`; paměť SAPI se přepíše) |
| `power_on_capture.py` | zapnutí SAPI pod Saleae: power-on reset, /M1, WAIT od DPI, reset po startu (studený start i DPI na USB; najde zapnutí i v záznamu, který začal se zapnutým SAPI) |
| `zrd.py` | fyzická ZRD-1V ↔ PC po konzoli (`.bin`, `.hex`), porovnání obrazů |
| `sd_soak.py` | zátěž SD skutečnou prací: XMODEM na disk A: dokola, po každém kole stav SD |
| `repo_record.py` | referenční záznamy Repository API přes konzoli (pro SAPIemu) |
| `sdput.py` | soubor z PC na SD kartu: přes USB (karta se na chvíli půjčí do PC, i `/DPI/SECRET.INI`, obsah se nevypíše) nebo `--web` přes Wi-Fi |


## Poznámky pro vývoj

- **Pico na první DPI-1L i na DPI-1 rev 1.2 č. 1 má RP2350 A2.** Erratum E9: interní pull-down nepoužívat, plovoucí vstup může zůstat na
  asi 2,2 V. Firmware žádné pull-down nepoužívá.
- **Ladění (F5) s GDB z toolchainu 15_2_Rel1 padá** („no response from gdb“): GDB odpovídá až po 3–10 s.
  `firmware/.vscode/launch.json` proto používá GDB z `14_2_Rel1`, který je potřeba mít také nainstalovaný.
- **Takt 250 MHz** (VREG 1,15 V) kvůli odezvě na sběrnici. Výš se Pico nepřetaktovává.
