# SAPI_DPI-firmware

Firmware pro karty **DPI-1** a **DPI-1L** počítače SAPI-1, obě s Raspberry Pi Pico 2 W (RP2350).

- Hardware DPI-1L: [SAPI_DPI-1L](../SAPI_DPI-1L). Mapa GPIO a pravidla pro firmware jsou v `docs/navrh.md`.
- Hardware DPI-1: [SAPI_DPI-1](../SAPI_DPI-1).

Firmware vzniká od nuly po malých krocích, zároveň jako výuka vývoje pro Pico. Každý krok je samostatný projekt
v podsložce `NN_nazev/` a má vlastní README s výkladem.

Kde co je:
- **Stav, plán fáze 1 a výhled fáze 2:** `docs/plan.md` (tabulka stavu je nahoře). **Plán fáze 2:** `docs/plan_faze2.md`.
- **Mapa I/O portů všech karet SAPI-1 a volba portů DPI:** `docs/porty.md`.
- **Výsledky měření na SAPI:** `docs/mereni.md`. **Časování sběrnice a odezvy DPI-1L** (referenční tabulka):
  `docs/casovani.md`.
- **Laboratorní pracoviště** (sestava, COM porty, PicoROM, pravidla pro testovací ROM, Saleae, emulátor):
  `docs/pracoviste.md`.
- **Repository API (Unicard) pro DPI:** `docs/unicard.md`, srovnání s MZPico `docs/unicard_mzpico.md`. **Rámec
  portů:** `docs/devio.md`. **Síť a NET:** `docs/net.md`. **Konfigurace:** `docs/konfigurace.md`. **Emulace karet:**
  `docs/emulace_karet.md`.
- **Testovací ROM pro Z80:** `z80/`. **Programy pro CP/M** (`DPI.COM`): `cpm/`. **Skripty na PC:** `tools/`.

Licence: GPLv3 (`LICENSE`), stejně jako hardware. Kód převzatý z Unicardu (GPLv2+) a MZPico-firmware
(Apache-2.0) se dá do GPLv3 zařadit.

## Na jiném počítači

1. Naklonovat vedle `SAPI_DPI-1L` (odkazy v dokumentaci počítají se sousedními složkami v `E:\SAPI_GIT\`)
   a stáhnout knihovnu FatFs: `git clone --recurse-submodules …`, nebo dodatečně `git submodule update --init`.
2. Nainstalovat VS Code a rozšíření **Raspberry Pi Pico**, **Cortex-Debug** a **C/C++**.
3. Otevřít složku kroku, např. `03_sniffer`. Rozšíření podle bloku „DO NOT EDIT“ v `CMakeLists.txt` nabídne
   stažení SDK 2.3.1, toolchainu 15_2_Rel1 a picotoolu 2.3.1 do `~/.pico-sdk`.
4. **Na ladění (F5) je potřeba i toolchain 14_2_Rel1** kvůli GDB (viz Poznámky). Buď ho nainstalovat přes
   rozšíření (příkaz „Switch Pico SDK“ na chvíli přepnout a vrátit), nebo v `.vscode/launch.json` změnit `gdbPath`.
5. Úloha Run vybírá Pico podle sériového čísla `A2B45BF3FCC5DE2A` (`.vscode/tasks.json`). Pro jiné Pico ho
   změnit, číslo vypíše `01_hello` jako „board ID“.
6. Testovací ROM: pasmo 0.5.3 a PicoROM CLI, viz `docs/pracoviste.md`.

## Nástroje

- **Skripty v `tools/`** (Python, `pyserial`): `load.py` (nahrání a reset SAPI), `dpi_console.py` (příkazy konzole
  COM14), `rom.py` (PicoROM), `cpm_run.py` a `xmodem_send.py` (CP/M přes COM17), `sdput.py` (soubor na SD bez výpisu
  obsahu), `zrd.py` (ZRD-1V), `net_peer.py` (druhý hráč NET), `tape.py` (kazety DSM-1: WAV ↔ `.DTP`),
  `logic_capture.py` a `*_timing.py` (Saleae).
- **Programy pro CP/M:** z88dk v2.4 (`zcc +cpm`), návod v `cpm/README.md`. **Testovací ROM:** pasmo 0.5.3.
- VS Code a rozšíření **Raspberry Pi Pico** (`raspberry-pi.raspberry-pi-pico`). Rozšíření samo nainstaluje
  do `~/.pico-sdk` Pico SDK, ARM GCC, CMake, Ninja, picotool a OpenOCD.
- Projekt se ve VS Code otevírá jako složka kroku, např. `01_hello`. Rozšíření pozná CMakeLists s blokem
  „DO NOT EDIT … Pico VS Code Extension“ a nabídne Compile a Run.
- Překlad z příkazové řádky (Git Bash, ve složce kroku):

  ```sh
  P=~/.pico-sdk
  export PATH="$P/cmake/v4.3.4/bin:$P/ninja/v1.13.2:$P/toolchain/15_2_Rel1/bin:$PATH"
  cmake -S . -B build -G Ninja
  cmake --build build
  ```

## Nahrání do Pico

- **UF2:** podržet BOOTSEL a připojit USB. Objeví se disk `RP2350`, na který se přetáhne `build/*.uf2`.
- **Více zařízení Raspberry Pi na USB** (PicoROM, Debug Probe): picotool pak hlásí „Command requires a single
  RP-series device to be targeted“. Úloha Run proto vybírá Pico podle sériového čísla (`--ser A2B45BF3FCC5DE2A`,
  jedinečné ID desky, které vypíše `01_hello`). Po výměně Pico je potřeba ho v `.vscode/tasks.json` změnit.
  Volby výběru zařízení musí být až za jménem souboru: `picotool load -x x.elf --ser … -f`.
- **picotool:** `picotool load -x build/hello.elf --ser A2B45BF3FCC5DE2A -f`. Volba `-f` restartuje běžící Pico do BOOTSEL (funguje, když
  firmware má USB stdio), `-x` po nahrání program spustí.
- **`python tools/load.py <krok> [--reset and|serial]`:** nahraje firmware a volitelně resetuje SAPI s konzolí CP/M
  na AND-1V nebo na COM17. Počká, až ovladač serenum uvolní COM17 (`docs/pracoviste.md`).
- **Od kroku 16** má USB zařízení DPI-1L konzoli (dál COM14), reset rozhraní pro picotool a disk (SD karta půjčená PC,
  `16_usb/README.md`). „Vysunout“ ve Windows odpojí celé zařízení i s konzolí, pomůže přepojení kabelu.
  **Od kroku 19** navíc druhý COM port (u autora COM18) pro linku emulované DSM-1 (`19_dsm1/README.md`).
- **Emulované karty** (od kroku 17): DPP-1, IDE-1, PMD32-SD a DSM-1 / DSM-1V se zapínají sekcemi v `/DPI/DPI.INI`
  (`[card.dpp]`, `[card.ide]`, `[pmd32]`, `[card.dsm]`, `[card.zrd]`, `[card.rtc]`, `[time]`), u RAM disku i ZRD-1V / ZRMD-1. **Po nahrání firmwaru resetovat i SAPI**
  (`load.py --reset …`), jinak emulované 8255 ztratí nastavení, které BIOS dělá jen při startu.
- **Debug Probe (SWD):** ve VS Code „Run“ nebo F5, přes OpenOCD a Cortex-Debug. UART z Debug Probe na DPI-1L použít
  nejde, protože GP0/GP1 jsou datová sběrnice D0/D1. Konzole proto běží vždy přes USB (virtuální COM port Pico).

## Kroky

| Krok | Obsah | Stav |
|---|---|---|
| 01_hello | LED (přes CYW43), `printf` přes USB (COM14), informace o čipu | běží na DPI-1L |
| 02_pins | piny sběrnice jako vstupy, konzole, test zkratů, přerušení GPIO, reset přes /RTL | ověřeno v SAPI |
| 03_sniffer | první PIO: odposlech I/O cyklů, test všech vstupů s testovací ROM | ověřeno v SAPI, iotest PASSED |
| 04_port_in | první emulovaný port (čtení), Pico budí D0–D7, měření Saleae | ověřeno v SAPI, porttest PASSED |
| 05_wait | RDY: čekací stav, odpověď z ARM v přerušení | ověřeno v SAPI, waittest PASSED |
| 06_hold | /HOLD a /HLDA (režim BM), zatím bez buzení sběrnice | ověřeno v SAPI |
| 07_sd | microSD přes SPI1 + FatFs (CS na GND) | ověřeno, sdtest PASSED |
| 08_int | /INT0 a /INTA (JP1/JP2 v INT), IM 1 | ověřeno v SAPI, inttest PASSED |
| **fáze 2** | (`docs/plan_faze2.md`, společný kód v `common/`) | |
| 09_bm_io | první cykly bus masteru (zápis, čtení cizích karet) | ověřeno v SAPI, bmtest PASSED |
| 10_zrd_read | záloha ZRD-1V na microSD a do PC | ověřeno, shoda s ba-ramdisk.bin |
| 11_zrd_write | nahrávání do ZRD-1V (HEX, obraz) ze SD a z PC | ověřeno |
| 12_wifi | Wi-Fi: scan, připojení (heslo za běhu), DHCP, DNS | ověřeno |
| 13a_rdy_timing | termín RDY: musí být v L do 320 ns po sestupu /IOR | změřeno |
| 13b_devio | rámec portů `common/devio`: PIO + DMA tabulka 256 portů, jádro 1 odpovídá, takt 250 MHz | ověřeno v SAPI |
| 13c_repo_core | Repository API (Unicard) na B0h/B1h: stav, parametry, REV, REVD, RTC, INFO | ověřeno, `repotest.bin` |
| 13d_repo_files | soubory a adresáře na microSD, jména v KOI-8čs2, skryté tajné soubory | ověřeno ze Z80 |
| 13e (`cpm/`) | `DPI.COM` pod CP/M: INFO, DIR, CD, GET, PUT, DEL, REN, MD (později SDCARD) | ověřeno v CP/M |
| 14_net | Wi-Fi, TCP/DNS 80–89h, NET A0–A9h (síťová hra přes relay `api.mzpico.com`) | ověřeno |
| 15_config | `/DPI/DPI.INI`, `SECRET.INI`, `LOG.TXT`, GETCONFIG/SETCONFIG | ověřeno |
| 16_usb | SD karta jako USB disk pro PC (`DPI SDCARD PC/SAPI`) | ověřeno |
| 17_dpp1 | první emulovaná karta: DPP-1 s PMD32-SD (28–2Fh), disky D: a E: v CP/M | ověřeno v SAPI |
| 18_ide1 | IDE-1: disk IDE (B:, C:) z obrazu na SD, PMD32-SD i na IDE-1 | ověřeno v SAPI |
| 19_dsm1 | DSM-1 / DSM-1V: sériový kanál na druhém COM portu USB nebo přes telnet, kazeta `.DTP` (`tools/tape.py`) | ověřeno v SAPI |
| 20_ramdisk | RAM disk ZRD-1V / ZRMD-1 z obrazu na SD, cache s předčítáním | ověřeno v SAPI (na 68h) |
| 21_rtc | hodiny RTC 72421 ze ZRMD-1, systémový čas z NTP (i pro Unicard a soubory) | ověřeno v SAPI (`RTC421.COM`) |
| 22+ | kontrola kolizí portů, další karty, pořadí v `docs/plan_faze2.md` | **další na řadě** |

## Poznámky

- **Import projektu do rozšíření Pico padá na češtině v `CMakeLists.txt`** („Could not import new project“).
  Generátor `pico_project.py` z rozšíření 0.23.0 čte soubor v kódování Windows cp1252, ne v UTF-8. Kód včetně
  komentářů píšeme anglicky, takže se to už nemá stát. Kdyby přece, možnosti:
  - nastavit proměnnou prostředí uživatele `PYTHONUTF8=1` a restartovat VS Code;
  - nebo `.vscode/` zkopírovat z hotového kroku a v bloku „DO NOT EDIT“ v `CMakeLists.txt` nastavit stejné verze.
    Takhle vznikl krok `01_hello` (SDK 2.3.1, toolchain 15_2_Rel1, picotool 2.3.1).
  - Pozor: generátoru se cesty k `ninja` a `cmake` předávají **bez** `.exe`, na Windows si ho přidá sám
    (jinak vznikne `ninja.exe.exe` a Compile selže).
- **Ladění (F5) s GDB z toolchainu 15_2_Rel1 padá** na „Could not start gdb, no response from gdb“. Tento GDB
  občas odpoví na první příkaz až po 3–10 s (změřeno 2026-10-14), Cortex-Debug čeká jen 5 s. GDB z 14_2_Rel1
  odpovídá do 20 ms, proto má `launch.json` natvrdo `gdbPath` na 14_2_Rel1 (s programem přeloženým GCC 15 funguje).
- `.vscode/` je v gitu: cesty v něm jsou přes `${userHome}`, takže funguje na každém počítači s `~/.pico-sdk`.
- **IntelliSense hlásí neznámé hlavičky**, dokud neexistuje `build/compile_commands.json`. Ten vznikne prvním
  překladem (`CMAKE_EXPORT_COMPILE_COMMANDS ON` v `CMakeLists.txt`). Pak Reload Window.
- **Pico na první DPI-1L má RP2350 A2** (koupeno u Mouseru v říjnu 2026, i když Raspberry Pi A2 stáhlo z prodeje).
  Erratum E9: interní pull-down nepoužívat, plovoucí vstup může zůstat na ~2,2 V. Revize A3/A4 to mají opravené,
  `01_hello` vypíše `chip version : 3`.
- LED na Pico 2 W není na GPIO RP2350, ale na pinu WL_GPIO0 Wi-Fi čipu CYW43. Proto `pico_cyw43_arch_none`
  a `cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, …)`. GP23–25 a GP29 jsou na Pico W obsazené rozhraním CYW43.
