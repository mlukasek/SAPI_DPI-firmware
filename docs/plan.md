# DPI-1L, fáze 1: vývojové prostředí, první program, oživení na SAPI-1

> Složky vývojových kroků (`01_hello` … `21_rtc`), na které se tu odkazuje, jsou od 2026-10-15 v gitu pod tagem
> `kroky-01-21` (`git checkout kroky-01-21`). Aktuální firmware je ve složce `firmware/`.

## Stav (2026-10-15)

| Krok plánu | Projekt | Stav |
|---|---|---|
| 0 repo a prostředí | – | hotovo (SDK 2.3.1, toolchain 15_2_Rel1, picotool 2.3.1) |
| 1 první program | `01_hello` | hotovo, Pico má RP2350 **A2** (erratum E9) |
| 2 Debug Probe | `01_hello` | hotovo (firmware Probe 2.3.1, F5 s GDB z 14_2_Rel1) |
| 3 piny, test zkratů | `02_pins` | hotovo, `padtest` OK |
| 4 zasunutí do SAPI | `02_pins` | hotovo, `count` (přerušení GPIO) |
| 8 /RTL | `02_pins` | hotovo předem (příkaz `rtl`), /RES 20,7 ms po /RTL |
| 5 první PIO, test vstupů | `03_sniffer` | hotovo, `iotest` PASSED (A0–A7, D0–D7) |
| 6 první emulovaný port | `04_port_in` | hotovo 2026-10-15, `porttest` PASSED, data platná 120–128 ns po /IOR |
| 7 RDY | `05_wait` | hotovo 2026-10-15, `waittest` PASSED, RDY 88–96 ns po /IOR |
| 9 /HOLD+/HLDA | `06_hold` | hotovo 2026-10-15, /HLDA za 0,4–1,6 µs, JP3 na ARB-1C v AEN |
| 11 microSD | `07_sd` | hotovo 2026-10-15, karta funguje s CS na GND, `sdtest` PASSED |
| 10 /INT0+/INTA | `08_int` | hotovo 2026-10-15, `inttest` PASSED, /INTA 1,0–4,0 µs po /INT0 |
| **fáze 1 hotová** | | další je fáze 2 (výhled níže), JP1/JP2 vrátit do BM |

Výsledky měření jsou v `docs/mereni.md`. Číslování projektů (`NN_`) neodpovídá číslům kroků plánu.

## Kontext

Desky DPI-1L rev 1.1 dorazily a jsou osazené: RN1 100 Ω, slot microSD + RN2 (karta zatím není), Pico 2 W v patici,
lišty J3/J4, JP1/JP2 v poloze BM (/HOLD, /HLDA). Pico je přes USB vidět jako disk F: (RP2350), do SAPI zatím nebylo
zasunuté. Firmware zatím neexistuje.

Cíl fáze 1: rozjet vývojové prostředí, dostat do desky program a ověřit krok za krokem každý pin a každou
funkci desky v SAPI-1. Teprve potom začne vlastní firmware (fáze 2: nakrmení ZRD-1V HEXem přes USB
v režimu BM a emulace DSM-1V, ZRD-1V a ZRMD-1).

Martin se chce učit vývoj pro Pico 2 W:
- Kód píšu většinou já, ale po malých krocích, s výkladem a ukázkou. Martin překládá, nahrává a zkouší.
- Ke každému kroku vysvětlím nové pojmy: CMake a SDK, GPIO a pady, přerušení, PIO, USB CDC, SWD.
- Po každém kroku se zastavíme a jdeme dál, až Martin řekne.

## Rozhodnutí

- **Repo `E:\SAPI_GIT\SAPI_DPI-firmware`:**
  - Nové, společné pro DPI-1 i DPI-1L. Deska se vybírá při překladu (`DPI_BOARD=DPI1L`).
  - `git init`, commity jen lokálně, push jen na pokyn.
  - Do `SAPI_DPI-1L/docs/SOUHRN.md` zapsat rozhodnutí a odkaz na nové repo.
- **Struktura:**
  - `NN_nazev/`: výukové kroky. Každý je samostatný CMake projekt s README v češtině.
  - `z80/`: testovací ROM pro SAPI (pasmo).
  - `tools/`: skripty v Pythonu na PC.
  - `docs/`: poznatky, ať se dá pokračovat z jiného počítače.
  - `CLAUDE.md`: kontext repa pro Clauda.
- **Nástroje:** VS Code + rozšíření Raspberry Pi Pico. Jazyk C (Pico SDK).
  - Rozšíření instaluje nástroje do `~/.pico-sdk`. Používáme SDK 2.3.1, GCC 15_2_Rel1, CMake 4.3.4, Ninja 1.13.2,
    picotool 2.3.1 a OpenOCD 0.12.0+dev. Na ladění se používá GDB ze 14_2_Rel1 (viz README).
  - Ve VS Code je Cortex-Debug a Serial Monitor. Nic dalšího se instalovat nemusí.
  - Visual Studio 2022 tu nepoužijeme, na ARM nemá dobrou podporu.
- **Debug Probe (SWD)** se zapojí od kroku 2 na 3pinový konektor DEBUG na Pico 2 W.
  - UART z Probe použít nejde, protože GP0/GP1 jsou D0/D1.
  - Konzole pro výpisy proto vždy běží přes USB CDC (virtuální COM port Pico).

## Co převezmeme (nepsat znovu)

**Pro Pico:** `E:\SAPI_GIT\SAPI_DPI-1\firmware\` (necommitnuté, zatím jen lokálně).
- Krok `01_hello`: `CMakeLists.txt` s blokem pro rozšíření VS Code, `pico_sdk_import.cmake`, `main.c` s LED přes CYW43
  a printf přes USB.
- `README.md`: návod k překladu z příkazové řádky a k nahrání přes UF2, picotool a SWD.
- **Přesunout do nového repa.** README v DPI-1 nechat jen s odkazem.

**Pro SAPI:** `E:\SAPI_GIT\SAPIemu\tools\hwbench\`.
- `bench.py`: upload do PicoROM, reset přes /RTL, čtení COM13, záznam ze Saleae.
- `build.py`: překlad `*.asm` pasmem.
- `hello.asm`: inicializace UART DSM-1V, tedy `OUT +3; OUT +0,0; OUT +1,0Dh` a nutné čtení z RAM `LD A,(8000h)`.
- `logic_stop.py`.

**Vzor architektury pro Pico na sběrnici Z80 bez logiky:** `E:\SAPI_GIT\MZPico-firmware`.
- Konkrétní soubory jsou ve fázi 2.
- Už ve fázi 1 se podle něj dají psát PIO programy (krok 5) a microSD (krok 11).

**Pravidla pro firmware:** `SAPI_DPI-1L/docs/navrh.md` (ř. 61–135 mapa GPIO a obecná pravidla, ř. 172–199 režim BM).

**Pasti laboratorní sestavy:**
- PicoROM sleduje jen A0–A10. I/O s A10=1 trefí jeho okno pro komunikaci, proto v testech `OUT (C),A` s B=0.
  Nikdy `OUT (n),A`, kde horní byte adresy je A.
- `OUT (00h)` vypne BOOT ROM na JPR-1V.
- Do 63h nezapisovat, je to MAP RAM-1V i ZRD-1V.
- ZRD-1V obsahuje Martinův CP/M disk. Ve fázi 1 do 60h nezapisovat.

## Kroky fáze 1

Každý krok má: cíl → co se naučíme → co postavíme → ověření.

### Krok 0: repo a prostředí
- Založit repo, přesunout `01_hello`, napsat README a CLAUDE.md.
- Výklad:
  - jak vypadá projekt Pico SDK: CMake, `pico_sdk_import`, `PICO_BOARD pico2_w`, `target_link_libraries`;
  - co je `.uf2`, `.elf`, `.bin`;
  - k čemu je `pico_cyw43_arch` (LED je na čipu Wi-Fi, ne na GPIO RP2350).
- Ověření: překlad ve VS Code (Compile) i z příkazové řádky.

### Krok 1: první program do desky (01_hello, verze DPI-1L)
- Bliká LED a `printf` přes USB.
- Navíc vypíše revizi čipu (CHIP_ID.REVISION, kvůli erratu E9), unikátní ID desky a frekvenci systému.
- **Firmware nesahá na GP0–22.** Piny zůstanou v klidovém stavu po resetu, tedy jako vstupy.
- Nahrání:
  - přetažením `.uf2` na disk F: (BOOTSEL);
  - pak `picotool load -f -x`, které přepne běžící Pico do BOOTSEL samo.
- Ověření: LED bliká, ve VS Code Serial Monitor (COMx Pico) běží výpis.

### Krok 2: Debug Probe a ladění
- Zapojit Probe na DEBUG (SWCLK, GND, SWDIO).
- Ve VS Code přes F5 nahrát, zastavit na breakpointu, prohlédnout proměnné a registry (peripheral viewer).
- Výklad: SWD, OpenOCD, Cortex-Debug; rozdíl oproti UF2 a picotool.
- Ověření: breakpoint v cyklu blikání, krokování.
- **Zkontrolovat, jestli jde Probe připojit i s kartou v rámu SAPI** (kabel, sousední sloty).

### Krok 3: 02_pins, piny jako vstupy a test zkratů mimo SAPI
- Modul `dpi_bus` s konfigurací pinů podle navrh.md:
  - vstupy bez pull-up a pull-down, Schmitt trigger zapnutý, INPUT_SYNC_BYPASS;
  - open-drain linky s OUT=0 a směrem vstup.
- Konzolové příkazy po USB:
  - `pins`: stav všech signálů pojmenovaně (A, D, /IOR, /IOW, /RES, RDY, /HOLD, /HLDA, /RTL);
  - `watch`: výpis při změně.
- **Test zkratů (jen mimo SAPI, příkaz `padtest`):**
  - Na všech pinech zapne pull-up, pak postupně jeden pin aktivně stáhne do L (výstup, slabý proud 2 mA)
    a přečte všechny ostatní. Na vlastním pinu ověří, že opravdu čte L.
  - Odhalí zkrat mezi piny, na GND a na 3V3 i za RN1, až na straně konektoru FRB.
  - Pull rezistory (~50k) jsou proti 100 Ω zanedbatelné.
  - **Pull-down nepoužívat:** Pico na DPI-1L má RP2350 **A2** (zjištěno v kroku 1, CHIP_ID 0x20004927)
    a erratum E9 dělá interní pull-down nespolehlivým (pin zůstane kolem 2,2 V a čte se jako 1).
- Výklad: pady RP2350, izolace po resetu, 5V tolerance jen při napájeném IOVDD, proč na sběrnici nedávat
  pull rezistory.
- Ověření:
  - `padtest` vyjde čistě;
  - když se pin dotkne drátkem na GND, `pins` to ukáže.

### Krok 4: první zasunutí do SAPI-1, jen poslouchat
- **Postup:**
  - SAPI vypnuté, kartu zasunout.
  - Ve flash je firmware z kroku 3, ten je pasivní.
  - USB může zůstat připojené; D1 a dioda ve VBUS tvoří diodový součet napájení.
- Zapnout SAPI, potom na konzoli Pico:
  - `pins` / `watch`;
  - čítače hran přes GPIO IRQ: /RES (náběh asi 350 ms, tlačítko RESET dá asi 6,2 µs, pollingem by se nechytil),
    /IOR a /IOW za sekundu.
- Výklad: přerušení GPIO, `gpio_set_irq_enabled_with_callback`, proč nepollovat krátké pulzy.
- Ověření:
  - po zapnutí SAPI /RES přejde do H;
  - ECMON běží na COM13 jako dřív;
  - /IOR a /IOW se mění, když se na COM13 píše.

### Krok 5: 03_sniffer, první PIO a test všech vstupů
- **PIO program:** čeká na sestupnou hranu /IOW nebo /IOR, na náběžné hraně přečte `in pins, 18`
  (D0–7, A0–7, /IOR, /IOW) a pošle data do FIFO. ARM pak vypisuje `W 81 55` / `R 11 C0`.
- **Testovací ROM `z80/iotest.asm`** (pasmo, nahraje se do PicoROM, `org 0`, 2 KB):
  - inicializuje UART DSM-1V jako `hello.asm`;
  - posílá `OUT (C),A` s B=0 na volné porty:
    - adresy s postupující jedničkou a postupující nulou (81, 82, 84 … C0h a FE, FD … 7Fh);
    - data 00, FF, 55, AA a postupující jednička i nula;
  - čte status DSM-1V a hlásí výsledky na COM13.
  - Přesný seznam portů projdeme podle `SAPIemu/docs/porty.md` a karet v rámu.
- **Skript `tools/iotest.py`** (vychází z `bench.py`):
  - upload ROM a reset přes PicoROM;
  - čte současně COM13 a USB konzoli Pico;
  - porovná očekávanou sekvenci a vypíše PASS/FAIL pro každý signál A0–A7, D0–D7, /IOR, /IOW.
- Výklad PIO: stavové automaty, `wait`, `in`, `push`, autopush, dělička hodin, pioasm, `.pio` → header.
- Ověření:
  - PASS všech 18 vstupů;
  - kontrola Saleae na DKS-1 (mapování kanálů před měřením zkontrolovat s Martinem).

### Krok 6: 04_port_in, první aktivní výstup (D0–D7)
- PIO dekóduje vlastní port (například B0h z volného okna 80h–BFh) a vystaví data jen během vlastního /IOR.
  Hned po náběžné hraně se vrátí do high-Z.
- Hlídá /RES; při /RES=L nikdy nebudí sběrnici.
- Testovací ROM čte port opakovaně, Pico vrací vzory (čítač, postupující bity), ROM výsledky vypíše na COM13.
- Ověření:
  - data na COM13 sedí;
  - Saleae: odezva je v limitu (≤ 450 ns, TURBO 4 MHz), na sběrnici není kolize.

### Krok 7: RDY (WAIT)
- Na vlastním portu Pico podrží RDY v L po nastavitelnou dobu.
- Ověření: Saleae ukáže prodloužený /IOR, ROM čte správná data.

### Krok 8: /RTL (reset SAPI z Pico)
- Příkaz `rtl`: nejdřív uvolní RDY, pak drží /RTL v L ≥ 100 ms.
- Ověření: čítač /RES se zvýší o 1, na COM13 naběhne ECMON.

### Krok 9: /HOLD a /HLDA (JP1/JP2 v BM, tak jak jsou teď)
- Příkaz `hold`:
  - podmínka /RES=H a /HLDA=H;
  - stáhnout /HOLD a čekat na /HLDA s timeoutem;
  - změřit latenci, uvolnit.
- Sběrnici zatím nebudí.
- Před fází 2 zkontrolovat **JP3 na ARB-1C v poloze 2–3** (odpojení adres 8282 přes /AEN).
- Ověření: Saleae (/HOLD, /HLDA), SAPI běží dál bez chyb.

### Krok 10: /INT0 a /INTA (přepnout JP1/JP2 do INT)
- Testovací ROM s přerušením. Pico stáhne /INT0, uvidí /INTA (volitelně dodá vektor IM2), ROM v obsluze zapíše
  na port Pico a Pico /INT0 uvolní.
- Ověření: počty přerušení sedí na COM13 i v konzoli Pico.
- **Potom jumpery zpět do BM** kvůli fázi 2.

### Krok 11: microSD (SPI1, GP26–28)
- Na tento krok Martin vloží kartu. Nezávisí na SAPI, jde udělat kdykoli.
- **Převzít z MZPico-firmware** (stejné piny GP26–28, SPI1, a také bez CS):
  - knihovnu carlk3 no-OS-FatFS-SD-SDIO-SPI-RPi-Pico v3.6.2+ jako submodul;
  - `src/hw_config.c` (`ss_gpio = -1`, 25 MHz);
  - `src/ffconf.h` (LFN, exFAT).
- Ověření: init karty, CID/CSD, výpis adresáře, zápis a čtení testovacího souboru.

## Výhled: fáze 2 (plánovat podrobně až po fázi 1)

### Vzor: MZPico-firmware (`E:\SAPI_GIT\MZPico-firmware`)

Frugal Board je stejný koncept jako DPI-1L: Pico bez logiky na sběrnici Z80. Architekturu převezmeme.

- **Jádra:** core 1 obsluhuje sběrnici v `listen_loop()` (`src/device.cpp:156`): čte FIFO PIO, nastaví WAIT,
  zavolá obsluhu portu, vystaví data, uvolní WAIT. Core 0 má na starost USB a Wi-Fi.
- **PIO:** `src/bus_io.pio` (`bus_read_frugal`, `bus_write_frugal`, `bus_reset`). Upravíme na signály SAPI
  /IOR, /IOW a /RES (MZ-800 má /IORQ+/RD+/WR) a na mapu GPIO DPI-1L.
- **Obsluha portů:** tabulka 256 obsluh podle A0–A7 (`src/mz_devices.hpp:134-138`), porty jdou nastavit v ini
  (`base_port=`).
- **Konfigurace:** iniparser, soubor `dpi.ini` na sd:/ nebo flash:/.
- **Úložiště:** flash svazek FatFS (`src/flash_fs.c`).

### Repository API (Unicard MZFREPO)

- **Převzít** `src/mz_devices/unicard.cpp`/`.hpp` (dva porty: příkaz/status a data).
- **Porty:** 50h–51h z MZ-800 na SAPI-1 nejdou, tam je MPH-1V (50h–57h). Analýza všech kart (`docs/porty.md`,
  2026-10-15) a **rozhodnutí autora: okno DPI B0–BFh, API na B0h/B1h** (80h/81h ne, tam zrcadlí DMT-1). Původně navrženo:
  například 80h/81h. Pevně se zvolí s rozhraním DPI v okně 80h–BFh (otevřený bod ze SOUHRN) a půjdou přenastavit
  v ini.
- **Klient Z80:** `external/manager/mz-comm.c`/`.h` (z88dk, ten je v `E:\SAPI_GIT\Tools\z88dk`). Stačí změnit
  konstanty portů.
- **Test shody:** `tests/unicard_sim/`.
- **API spoléhá na WAIT.** Pico drží EXWAIT, dokud není bajt připravený, při čtení sektoru SD až asi 3 ms.
  - Na SAPI je to RDY (GP18), ověřené v kroku 7.
  - RAM-1V je SRAM, takže WAIT nevadí obnovování DRAM.
  - Dlouhý WAIT ale zdrží přerušení a příjem na DSM-1V. Řešením je cache a předčítání.
- **Licence:**
  - MZPico je Apache-2.0.
  - Původní Unicard je GPLv2+.
  - `sharpmz_ascii.c` je GPLv3. Ten nepotřebujeme (SharpASCII je jen pro MZ-800), takže ho vynecháme.
  - Licenci repa SAPI_DPI-firmware rozhodneme při založení.

### Pořadí prací se ZRD-1V (BM, JP1/JP2 v BM, JP3 na ARB-1C 2–3)

1. **Stažení obsahu ZRD-1V do PC (jen čtení), jako první krok:**
   - Pico v BM nastaví 61h–63h, čte 60h v krátkých dávkách a posílá data přes USB.
   - Stažená data porovnáme s Z80 `INIR` výpisem a s obrazem `SAPIemu/media/zrmd-1/SAPI_CPM_Martin_2019-10-07.bin`.
   - Vznikne tím i záloha disku před prvním zápisem.
   - **Pozor:** 63h je zároveň MAP registr RAM-1V (bity 6/7 = MAP1/MAP2). Při zápisu 63h v BM je nutné zachovat
     MAP bity a potom obnovit ukazatel ZRD (pravidlo BM 6, snoop posledních zápisů 61h–63h).
2. **Nahrání HEX přes USB do ZRD-1V:**
   - Nejdřív do volné oblasti a ověřit zpětným čtením.
   - Potom podle potřeby oblast systému.
   - Před tím záloha z bodu 1.

### Emulace portových karet

- DSM-1V a ZRD-1V / ZRMD-1, s modelem registrů z SAPIemu (`src/cards/dsm1.cpp`, `zrmd1.cpp`, `chips/mhb1012.h`).
- Repository API jako nová karta SAPI.

## Nápady do budoucna (Martin, 2026-10-19; zatím se nedělají)

Jen zapsané nápady s prvními poznámkami. Pořadí a rozsah se rozhodne, až na ně dojde.

1. **Emulace řadičů s DMA: FDC-1 a MFC-1A (jen DPI-1).** **Hotovo 2026-10-19** (`docs/karty/fdc1.md`; „MFC-1C“
   byl překlep, karta je MFC-1A). DPI-1 má plný bus master (A0–A15, /MR, /MW), takže může
   přenos DMA udělat sama: Z80 zastavit přes /HOLD, sektor zapsat nebo přečíst v RAM SAPI, pustit.
   - Zjistit: obvody na kartách (řadič DMA, FDC), porty, jak je obsluhují BIOSy ECBIF8C/ECBIM8C (sady
     `SAPI-karty/ZRMD-1/SRC`), modely v SAPIemu, pokud jsou.
   - Obrazy disket na SD (jako PMD32-SD a RPD-1), časování jako originál tam, kde na něm BIOS závisí.
   - Pozor na délku relace bus mastera (DSM-1V drží jeden znak, relace teď po 512 B).
2. **Destruktivní test fyzických karet bus masterem („bench test“).** Na rozdíl od `bench check` (jen čte, nic
   nemění) by kartu opravdu vyzkoušel a nakonec vynutil reset SAPI.
   - Paměti (RAM-1V, ZRMD-1, AND-1V, CGA-1V): vzorky po bitech a adresách, celá kapacita, banky přes 63h.
   - I/O karty: registry, 8255 (DPP-1, IDE-1) směry a čtení zpět, hodiny 72421, UART DSM-1V.
   - Se spoluprací uživatele: vzor na obrazovce AND-1V/CGA-1V („vidíš šachovnici?“), loopback do sériového
     portu DSM-1V, tlačítko, LED. Dotazy a výsledky v konzoli i na webu.
   - Předtím varování a souhlas, případně záloha toho, co se přepíše (RAM disk, obsah paměti).
   - **Rozhodnuto (Martin, 2026-10-19 v noci):** `bench test [karta]` v konzoli i na webu (průběh, otázky ano/ne,
     výsledky do logu), jen fyzické karty z `[bench]`. Z80 stojí (/HOLD) po dobu testu karty, nic se neukládá,
     **na konci vždy reset SAPI** (jen ZRMD-1 se zálohuje a obnoví). První verze všechny karty:
     - RAM-1V (0000h–BFFFh, banky přes MAP 63h: datové bity, adresní vodiče, 00/FF/55/AA), AND-1V (2 KB + šachovnice
       a znaková sada s otázkou), CGA-1V (16 KB + barevné pruhy s otázkou);
     - ZRMD-1: registry adresy (A0–A19), přepínače S1–S4, celé 4 MB po záloze (`/ZRMD/`), obnova a kontrola; hodiny
       72421 jen čtení a běh sekund;
     - MPH-1V: časovače YM3812 (detekce jako AdLib: status E0h → C0h), tón s otázkou, tlačítko joysticku K4;
     - DSM-1V: registry UART 6402, přenos s propojkou TX→RX; JPR-1V: „stiskni klávesu“ (latche 3212 na 01h–03h, bus master je nevidí: program Z80).
   - **Napsáno 2026-10-20 v noci** (`docs/funkce/benchtest.md`): Z80 v `DI; HALT` přes NMI mezi krátkými relacemi
     (relace běží s vypnutými přerušeními), klávesnice programem Z80 (porty JPR-1V bus master nevidí), registry
     CGA-1V vynechané. **Ověřeno 2026-10-20 dopoledne s Martinem na všech kartách** (`docs/funkce/benchtest.md`);
     zbývá tlačítko K4 joysticku MPH-1V.
3. **MCP server v DPI-1 (a případně DPI-1L).** Konzole už všechno umí, MCP by přidal:
   - Nástroje s popsanými parametry a výsledky (stav, `bench check`, paměť a porty SAPI, nahrání a spuštění
     programu, soubory na SD, konzole CP/M) přímo pro AI asistenta, bez skriptů na PC a bez USB, i přes Wi-Fi.
   - Prostředky (resources): log, měření, `DPI.INI`, obsah obrazovky AND-1V jako text.
   - Zvážit: protokol (JSON-RPC přes HTTP, streamable HTTP), přihlášení heslem ze SECRET.INI, jen v místní síti
     (TLS na Pico těžko), paměť pro JSON (halda je malá, viz bod 4), co smí bez potvrzení (zápisy, reset).
   - **Rozhodnuto (Martin, 2026-10-19 v noci):** ve firmwaru, `POST /mcp` na webu DPI (JSON-RPC 2.0, streamable HTTP
     jen s JSON odpověďmi, bez stavu), obal nad `POST /api/v1/cmd` (buffery webu, halda se nezvětší). Nástroje:
     obecný `console` a typované (`status`, `cards`, `bench_check`, `log`, `ini`, `screen`, `peek`, `disk`,
     `ramdisk`, `files`; měnící stav `poke`, `run`, `reset_sapi`, `file_put/delete`, `card_*`, `dpi_restart`)
     s označením jen čte / mění stav (Claude Code se před zápisem zeptá). Přístup: Bearer = `[web] password`
     ze SECRET.INI, `[mcp] enable`. Konzole CP/M zatím ne (fyzickou DSM-1V DPI nevidí; později emulovaná DSM-1
     nebo bod 6). Jen místní síť a Claude Code (Desktop a claude.ai chtějí HTTPS).
   - **Hotovo 2026-10-20 v noci** (`docs/funkce/mcp.md`): test na PC, na DPI ověřeno curl (initialize, tools/list,
     show, screen, log). **Z Claude Code připojeno 2026-10-20** (`dpi1`, rozsah uživatele, `docs/funkce/mcp.md`).
4. **Paměť a zdroje.** Funkcí přibývá a halda DPI-1 je malá (2026-10-19: statická pole `bench check` vzala ~4 KB,
   FatFs pak neotevřel SECRET.INI a Wi-Fi zůstala vypnutá).
   **Hotovo 2026-10-19 (etapy 1–3):** halda pevně 32 KB s hlídáním, pool stránek pro zapnuté karty a práci, zbytek
   cache RAM disku (`docs/funkce/pamet.md`); `card add`, `card remove`, `card list`, na webu Add a Remove; vypnutá
   karta zůstává v rámu zašedlá, odebraná zmizí (`docs/konfigurace.md`).
   - Změřit: mapa statické RAM po modulech, nejvyšší využití haldy a zásobníků v náročných situacích (web +
     telnet + FatFs + Repository najednou).
   - Přidělovat paměť podle karet, které jsou v `DPI.INI` zapnuté (při startu, z jedné oblasti), a zbytek dát cache
     RAM disku, s pevnou rezervou haldy, která se nesmí přeplnit ani v nejhorší situaci.
   - Hlídat to: varování v `dpi`/`status` a na webu, když rezerva klesne pod mez.

5. **Více kusů jedné karty** (Martin 2026-10-19, etapa 4 plánu paměti; jen kde to má smysl, o kterých řekne).
   **Hotovo 2026-10-19** pro DSM-1, ZRD-1V/ZRMD-1, RMD-1, DPP-1 a IDE-1, dva kusy (`docs/konfigurace.md`).
   - Sériové karty (DSM-1, DSM-1V; dávaly se dvě DSM-1), RAM disky (ZRD-1V, ZRMD-1, RMD-1), **DPP-1**
     (konfigurovatelná, mohou být dvě) a **IDE-1** (stejná karta jako DPP-1, jen s konektory přímo pro IDE a PMD32-SD).
   - PMD32-SD zůstává jedna jednotka (jeden kabel): připojí se ke kanálu té karty, která ji má v sekci.
   - V katalogu `card_list[]` počet kusů, další kus v sekci `[card.dsm.2]`. Stav karty z globálních proměnných do
     struktury instance, k portu v `devio` ukazatel na instanci (obsluha na jádře 1 zůstane rychlá), ověřit RDY.
   - RAM disky sdílejí cache z poolu, `map[]` dostane každý kus z poolu. Kazeta jen u první DSM-1, TCP port
     každý kus svůj.

6. **AND-1V: odposlech zápisů a rekonstrukce obrazu, případně emulace karty** (Martin, 2026-10-19 v noci; zatím jen
   zapsané, **nejdřív probrat, kolik to vezme zdrojů**).
   - **Odposlech (karta v rámu):** DPI-1 by si všímala zápisů Z80 do F800h–FFFFh (při MAP1 = L) a držela si kopii
     2 KB obrazovky. Obsah obrazovky jako text na webu, v konzoli, pro MCP (bod 3) a pro testy (dnes se čte bus
     masterem `sapimem dump F800`, který zastaví Z80). Na začátku jednou přečíst bus masterem, pak jen zápisy.
   - **Emulace (karta venku):** DPI odpovídá na F800h–FFFFh sama (jako okno a RAM-1V, `memwin.c`) a obraz kreslí
     na webu (případně telnet). Výstup na monitor DPI nemá, takže jen jako náhrada pro sestavy bez AND-1V.
   - **Zdroje k probrání:**
     - PIO: dnes se sledují jen I/O cykly (`devio1.pio`); paměťové cykly vidí jen režim „all“ (`sniff1.pio`, jen na
       chvíli) a okno (`mem1.pio`). Blok PIO je plný (32 instrukcí, programy se střídají). Odposlech zápisů do
       paměti by potřeboval další stavový automat (třetí blok PIO, jeden má CYW43) nebo úpravu `devio1`.
     - DMA kanály a kruh cyklů: zápisů do paměti je mnohem víc než I/O (při 4 MHz až stovky tisíc za sekundu,
       Prince of Persia na CGA-1V), filtr na F800h–FFFFh musí být v PIO, ne na jádře 1.
     - Jádro 1: zápis bajtu do kopie je levný, ale nesmí zdržet odpovědi na porty (RDY).
     - RAM 2 KB (+ atributy a kurzor podle karty), web: obnova obrazu (dotazování nebo WebSocket).
     - CGA-1V (16 KB a více, MAP) by bylo totéž ve větším, zatím ne.
   - Zjistit: přesné mapování AND-1V (řádky × sloupce, kurzor, atributy) ze SAPIemu `docs/desky/AND-1V.md`.
   - **CGA-1V (2026-10-20):** obraz z videopaměti už je na webu (`docs/funkce/sapimem.md`), COLMASK a poslední CONFIG
     ze SRAM pod registry. Paletu (Bt476 má /RD nezapojené) zpětně přečíst nejde.
   - **Zachycení registrů CGA-1V odposlechem: velmi nízká priorita, spíš vůbec** (Martin 2026-10-20: „nechci jakkoli
     navalit stávající zpracování v PIO, bylo to dost ladění a chodí to dobře“). Jediná cesta bez zásahu do
     `devio1`: krátce (~0,2 s) zapnout režim „vše“ (`sniff1`, jako `bus cycles all`) a vybrat zápisy do FFC0h–FFFFh
     (CONFIG, paleta, COLMASK; MAP ze zápisů do 63h). Po tu dobu ale emulované karty neodpovídají (`devio1` je vyjmutý
     z PIO). Trvalý odposlech by znamenal přepsat `devio1` (32 instrukcí, plné): nedělat.

7. **Paměť SAPI v konzoli a na webu, později debugger** (Martin, 2026-10-19 v noci; jen DPI-1).
   - **Hotovo 2026-10-20** (`docs/funkce/sapimem.md`, `firmware/memweb.c`): `bus dump` (hex a text s KOI-8, do 4 KB, `map`),
     stránka **Memory** (RAM, AND-1V, CGA-1V; výpis, zápis bajtu kliknutím, stažení BIN/HEX, nahrání `.bin`/`.com`/HEX
     a spuštění `bus run -` nebo `bus go`), API `/api/v1/mem`. Obraz AND-1V a CGA-1V z videopaměti a PNG (karta Screen).
     KOI-8 ve výpisu hotové. **Debugger etapa 1 i 2 hotové 2026-10-20** (`docs/funkce/debug.md`): `debug stop|go|set`,
     stránka Debug (registry, změna kliknutím, kód Zilog / Intel 8080, zásobník), API `/api/v1/debug`, MCP `debug`.
     Etapa 2: body přerušení RST 30h (`debug break/clear`, klik na řádek kódu), `debug step/over`.
     **Etapa 3 hotová 2026-10-23:** podmíněné body (`if A=03`, `(HL)<>FF`, `every n`), `over` přes celou smyčku,
     `debug to`, web (pole podmínky, Run to) a MCP; obsluha odolná proti dvojitému NMI.
     **Zbývá:** přesná paleta CGA-1V (bod 6, spíš vůbec). Debugger případně dál: stopa posledních instrukcí (ta by
     chtěla PIO, tedy spíš ne).
   - **Dnes už je:** `bus peek`/`bus poke` (hex), `bus load` (soubor .HEX nebo binární ze SD do paměti), `bus run`
     a `bus go` (start přes NMI), `bus map` (CGA-1V při MAP1 = MAP2 = H), `sapimem.py dump/load` na PC. Chybí
     pohodlné rozhraní a web.
   - **Výpis paměti** v konzoli (hex + ASCII/KOI-8, stránkování, `bus dump <od> <délka>`) a na webu (prohlížeč
     a editor hex, obnova na požádání, oblasti RAM-1V, AND-1V, CGA-1V podle MAP).
   - **Nahrání do paměti z webu:** soubor binární (od adresy) nebo Intel HEX (adresy ze souboru), bez kopírování na
     SD; případně spustit (NMI, jako `bus run`).
   - **Stažení obsahu:** celých 64 KB RAM (s dírami podle MAP), obrazovka AND-1V, videopaměť CGA-1V (MAP) jako
     soubor `.bin`/`.hex`; obraz CGA-1V i jako PNG (převod barev jako v SAPIemu)?
   - **Lehký debugger bez zásahu do PIO (rozhodnuto s Martinem 2026-10-20):** zastavení přes NMI do obsluhy v půjčené
     RAM (stránka 0: 0066h–00D1h, obsah se odloží a po pokračování vrátí; vstup musí být na 0066h), registry včetně
     alternativních, I, R a IFF2, změna registrů, pokračování RETN. Body přerušení přes **RST 30h** (vektor 0030h na
     dobu ladění přesměrovaný), krok přes dočasné body na všech možných pokračováních (délka a skoky z disassembleru).
     Disassembler v prohlížeči, **mnemoniky přepínatelné Zilog / Intel 8080**. Web (Debug), konzole, MCP. **Etapa 1:**
     zastavení, registry, pokračování, disassembler; **etapa 2:** body přerušení a krokování. Jen RAM, jen DPI-1.
   - **Debugger (později, s PIO; Martin nechce sahat do `devio1`, tedy spíš ne):**
     - zastavit Z80: WAIT (RDY) na příštím /M1 (DPI-1 vidí /M1 na GP16), nebo /HOLD; pustit dál;
     - krokovat po instrukcích: WAIT na každém /M1 (PIO, adresa fetch z cyklu);
     - registry: obsluha NMI v RAM uloží registry do paměti (jako `bus go`), DPI je přečte a vrátí (RETN);
     - body přerušení: porovnání adresy fetch v PIO nebo na jádře 1 (`devio`), zastavit WAIT; podmínky (port,
       zápis do adresy);
     - zpětný disassembler Z80 v DPI nebo na webu (JavaScript), stopa posledních instrukcí z kruhu cyklů;
     - **k probrání:** zdroje PIO (blok je plný, viz bod 6), kolize s emulací paměti (okno, RAM-1V), WAIT a DRAM
       (`[bus] dram`), co dělat s přerušeními a časovači karet při zastaveném Z80.

8. **RAM disk: při vyhazování z cache dávat přednost nezměněným blokům** (Martin, 2026-10-20; zatím jen zapsané).
   - **Proč:** u Prince of Persia je pracovní záběr hry větší než cache (42 bloků s okny a kartami té sestavy). Po
     změně prodlevy zápisu (4 s od první změny) šlo za 10 min na SD 253 bloků, z toho 154 vyhozením změněného bloku
     a 99 po prodlevě (`docs/mereni.md`, `ramdisk` řádek `written`). Nezměněný blok se vyhodí bez zápisu, změněný
     se musí napřed zapsat (a Z80 na nový blok čeká déle).
   - **Jak:** `victim()` v `common/ramdisk.c` vybírá teď nejdéle nepoužitý blok (LRU). Nově mezi nejstaršími (např.
     nejstarší čtvrtina cache, nebo stáří nad nějakou mez) vzít nejstarší nezměněný; změněný jen tehdy, když
     nezměněný mezi nimi není. Změněné bloky se pak na SD dostanou po prodlevě (`write_delay_ms`) a vyhodí se až
     jako nezměněné.
   - **Pozor:** příliš silná přednost vyhodí čerstvě čtené bloky (víc chybějících bloků, Z80 čeká). Měřit na PoP
     (zápisy na SD podle důvodu, `misses`, čekání Z80) a na sekvenčním čtení (boot CP/M, Bad Apple) proti dnešku.
   - **Zkoušeno 2026-10-20** (`docs/mereni.md`, zátěž `tests/z80/zrdload.asm` na emulované ZRD-1V 64h, protože na 60h
     je fyzická ZRMD-1). S 32 horkými bloky ze 42 horší (2× víc čekání), se zátěží jako PoP (2 bloky přepsané za
     snímek, Martin) při snímku větším než cache o 67 % méně zápisů na SD a o 55 % méně čekání, jinak stejné.
     **Hotovo: výchozí „nezměněné napřed“ (nejstarší čtvrtina)**, `ramdisk evict lru|clean N` (expert). **Zbývá:**
     ~~ověřit na skutečném PoP~~ **ověřeno 2026-10-20 večer na DPI-1L** (17 min PoP: 0 vyhozených změněných bloků,
     na SD jen bloky po prodlevě, 0 chyb SD, Z80 čekal 0,6 % času, nejdéle 5,5 ms; `docs/mereni.md`).

9. **`bench test`: důkladnější test paměti karet** (Martin, 2026-10-20: „aby bylo ověřené, že to fakt funguje“;
   dnešní 4 průchody zůstanou, tyto přibudou za ně, zpomalení nevadí).
   - **March C- hotovo 2026-10-20** (`docs/funkce/benchtest.md`): na vzoru podle adresy i na 00h/FFh, RAM-1V,
     AND-1V, obě stránky CGA-1V; ověřeno modelem s vloženými vadami a na kartách.
   - **Test na Z80 hotovo 2026-10-20** (`tests/z80/memz80.asm`, `docs/funkce/benchtest.md`): stejné prvky v plné
     rychlosti, RAM-1V po polovinách, AND-1V a CGA-1V přes RDY; ověřeno i negativní zkouškou. Bod 9 je hotový.
   - **Dnes:** vzor podle adresy a jeho inverze, vždy zapsat celou oblast a pak přečíst (`mem_passes` ve
     `firmware/benchtest.c`). Chytí bit trvale v 0/1, vadnou adresní linku (adresy lišící se v jednom bitu mají jiný
     vzor) a většinu zkratů datových linek. Nechytí vazby mezi buňkami a časové okraje.
   - **March C- bus masterem:** ⇑w0; ⇑r0w1; ⇑r1w0; ⇓r0w1; ⇓r1w0; ⇓r0, kde 0/1 je vzor podle adresy a jeho inverze
     (a ještě jednou s plnými 00h/FFh). Chytí vazby mezi buňkami (zápis do jedné změní jinou) a chyby dekodéru v obou
     směrech. 10 přístupů na bajt: RAM-1V asi 12 s místo 5 s, AND-1V a CGA-1V pomalým strobem úměrně. Relace bus
     mastera po 256 B jako dnes, čtení a zápis téže adresy v jedné relaci.
   - **Test na Z80 v plné rychlosti:** bus master má strobe 600 ns, Z80 na 4 MHz čte asi za 375 ns, paměť na hraně
     rychlosti tedy u DPI projde a Z80 na ní chybovat může. Malý program (vzor podle adresy, inverze, případně March)
     nahraný bus masterem, spuštěný přes NMI (`sapimem_go`), výsledek (počet chyb, první adresa, bity) uloží do paměti
     a skončí `HALT`; DPI ho přečte. Program musí běžet mimo testovanou oblast: RAM-1V po polovinách (kód v horní při
     testu dolní a naopak), AND-1V a CGA-1V z RAM-1V. U CGA-1V a AND-1V jde Z80 přes RDY (okno karty), to je právě
     to, co se má ověřit.
   - Výsledky do `bench` jako dnes, každý test zvlášť (bus master, March, Z80).

10. **Výkon her a dem: fyzický RAM disk proti emulovanému** (Martin, 2026-10-20; zatím jen zapsané).
    - **Co víme:** fyzická ZRD-1V čte `INIR` za 21,14 T/bajt bez čekání, stejně jako paměť (`ZRDBENCH` z PoP, 8. 10.,
      SAPI-Prince-of-Persia `docs/hw-otazky.md`). Emulovaná na DPI-1L 5,99 µs/bajt, asi +3 T (+14 %, Saleae 15. 10.).
      Na DPI-1 neměřeno (podle `docs/casovani.md` asi 1 čekací takt). K tomu čekání na blok mimo cache (2–5 ms).
      PoP z emulované: 15 000 čekání za hodinu, 55 s (1,5 % času), nejdéle 16 ms (`docs/mereni.md` 20. 10.). Bad Apple
      z emulované (DPI-1L 15. 10.): plynule, za 3 min 40 s čekání 24,8 ms, nejdéle 7 ms.
    - **Měřit:**
      1. `ZRDBENCH.COM` (PoP repo, takty na bajt `IN`, `INIR`, `OTIR`; stopky čítač 0 MPH-1V, **MPH-1V musí být
         v rámu**): fyzická ZRMD-1 na 60h (čte poslední blok a zapisuje zpět stejné bajty; předtím záloha
         `ramdisk save`), emulovaná ZRD-1V jako varianta přeložená na 64h (`[card.zrd.2]`, ZRMD-1 může zůstat v rámu).
      2. **Snímky za sekundu bez zásahu do programu:** DPI-1 vidí všechny cykly sběrnice; počítat přepnutí stránky
         CGA-1V za sekundu (zápis CONFIG FFFBh při MAP1 = MAP2 = H), případně jiný zápis, který hra dělá jednou za
         snímek. PoP z fyzické a z emulované (emulovaná na 60h jen se ZRMD-1 venku), Bad Apple totéž.
      3. Bad Apple: rezerva na snímek jen se zásahem do dema (čekání na časovač); nejdřív stačí 2.
    - Výsledek do `docs/mereni.md` a do README (co od emulovaného RAM disku čekat).
    - **2026-10-20 večer, emulovaná část na DPI-1:** `ZRDBENCH` `INIR` 27,7 T/bajt, `OTIR` 28,7, `IN A,(C)` 31,9
      (fyzická 21,1 / 21,2 / 25,1), tedy +6,5–7,5 T na bajt (`docs/mereni.md`).
    - **2026-10-21 v noci:** příčina nalezena (délka kódu jádra 1 na DPI-1, ne sběrnice) a zkrácená: rychlá cesta
      a `DEVIO_WRITE_ORDER` (`docs/devio.md`). `INIR` 25,6, `OTIR` 24,9, `IN A,(C)` 29,6 T; data ověřená (`ZRDT W`,
      `ZRDT S 64` proti PC). **Zbývá:** případně další zkrácení (`docs/devio.md`), regrese okna a RAM-1V
      emulace a DPI-1L s novým kódem, fyzická ZRMD-1 na DPI-1, snímky za sekundu PoP a Bad Apple, pád `ZRDT S`
      na 049Bh (RAM-1V?, `docs/mereni.md` 21. 10.).
    - **Noc 21. 10.:** PoP 6 h 20 min na DPI-1 s novým kódem bez chyby. Z80 ale čekal na bloky 1,7 % času, nejdéle
      220 ms = nejdelší průchod hlavní smyčkou jádra 0. **Zbývá:** najít, co trvá přes 200 ms (`f_sync`, busy karty?).
    - **21. 10. ráno:** cizí `OUT` na DPI-1 čeká ~1 µs (`OTIR` na fyzickou ZRMD-1 25 T místo 21), protože `devio1`
      čeká na jádro 1 u každého zápisu. Kandidát na změnu PIO (D0–D7 číst v PIO a WAIT pustit hned); Martin: změnu PIO
      navrhnout s rozborem dopadů, jen když je přínosná a nic nerozbije. ZRDBENCH na fyzické ZRMD-1 s fyzickou RAM-1V
      a MPH-1V ještě udělat.
    - **Emulace RAM-1V:** po `dpi restart` za běhu Z80 bez paměti (běžel po prázdné sběrnici) zůstal Z80 ve WAIT
      (RDY dole, `sapi reset` nepomohl, pomohl další `dpi restart`); otevřený bod z 18. 10. (`funkce/ram1v.md`).

11. **ImageDisk (`.imd`) pro FDC-1 a MFC-1A, nízká priorita** (Martin 2026-10-20: zatím ne, „komplikace bez
    velkého přínosu“).
    - **Stav:** obrazy bez hlavičky podle velikosti má DPI stejné jako SAPIemu. Ten má navíc jen IMD
      (`src/chips/floppy.cpp`: `load_imd`, `save_imd`, `format_track`; `i8272.cpp` `search()`, test
      `tests/test_floppy_imd.cpp`, rozhodnutí `docs/rozhodnuti.md`): vlastní čísla sektorů a prokládání, FM/MFM
      a rychlost po stopách, deleted data, chyby CRC, sektory bez dat, komprimované sektory, FORMAT s libovolným
      rozložením. Vzorky v SAPIemu `media/sapiman/prazdna_8_FM_14x256.imd`, `prazdna_8_FM_8x512.imd`. RPD-1
      v SAPIemu bere i standardní 8" IMD. PMD32-SD (`images.cfg`), IDE-1 a RAM disky mají stejné formáty jako
      SAPIemu.
    - **Kdyby se dělalo:** při připojení jen začátky stop (stovky bajtů RAM), stopu rozebrat až při přístupu
      (poslední v cache). Zápis do komprimovaného sektoru mění délku záznamu: IMD připojené pro zápis jednou
      rozbalit (zůstane platné IMD, jen větší). FORMAT se stejným počtem a velikostí sektorů na místě, jiný přes
      dočasnou kopii. READ ID a hledání podle C, H, R, N jako `search()` v SAPIemu. Test na PC (MSVC) proti
      vzorkům SAPIemu, na SAPI s kopiemi obrazů přes CP/M a MFC-1A.
    - **Levná varianta:** jen přidat do tabulky velikostí 8" FM 77 × 14 × 256 (275 968 B) a 77 × 8 × 512
      (315 392 B) jako obrazy bez hlavičky (sektory 1..n po sobě, bez prokládání).

12. **Seznam práce od 21. 10. odpoledne** (Martin: „všechno si poznamenej a postupně to budeme řešit“). Pořadí
    podle Martina, napřed jen rozbory bez změny kódu:
    1. ✔ **Zaseklý telnet 2324 (DSM-1V kanál B):** v celodenním testu 21. 10. ve 12:17 DOCPM čekal na data, ale PC na
       2324 nedostalo za 60 s ani NAK (předtím 35 min klid na 2324, kola předtím i potom ok). Rozbor příčiny.
       **Rozbor 13:00 (`docs/mereni.md`): telnet to není**, DOCPM uvízl v přístupu na D: (PMD32-SD) ještě před první
       zprávou na linku B; DPI nic neviděla. Skript testu teď při zaseknutí napřed zapíše `debug stop` a stav.
    2. ◐ **Jádro 0 občas stojí přes 200 ms** (bod 10, noc 21. 10.: Z80 čekal na blok až 220 ms). Rozbor v kódu.
       **27. 10.:** kontrola kódu agenty a opravy (`docs/mereni.md`): vzájemné čekání při zápisu do latche U9 na DPI-1
       (`bm_begin` ~202 ms, LED), čekání příkazů a webu obsluhují karty (`dpi_serve_ms`). Zbývá podle potřeby:
       `ramdisk flush` po blocích, obnova SD, `bm_uart_quiet`, zápis `DPI.INI` a logu za běhu, RPD-1/FDC po kouscích.
    3. ✔ **Časová razítka a přetečení rozdílů** (27. 10. večer; zbylé nálezy opraveny 28. 10. ve 0.5.3): `off_since = now | 1u` bylo o 1 ms napřed a rozdíl
       `now - off_since` přetekl (DPI-1L mazala `gate_ok` po každém druhém resetu); opraveno ve 0.5.2 i u `ok_since_us`
       (DPI-1L) a `busy_since` (`zrdhw.c`). Kontrola kódu agenty (3 hledači, 8 ověřovatelů) našla další místa téže
       třídy, zatím jen zapsaná: **RTC-1** (`rtc1.c` `clocks()`, střední): čítače 0/1 proti čítači 2 se ořezávají
       na 32 bitů zvlášť, po 35,8 min od nahrání čítače 2 falešně vyprší hlídač 8253 a DPI resetuje SAPI (jen se
       zapnutou RTC-1 a programem s hlídačem); `bench check` po startu SAPI se po ~25 dnech bez spuštění přestane
       spouštět (`retry_at`, se znaménkem); `usb_disk_write_ago_ms` a `rpd1_poll` (čas z jiného jádra/přerušení
       novější než `now`: rozdíl přeteče, zápis RPD-1 na SD dřív); `rpd1.c` `track_ready` (`t0 | 1`, jen
       statistika); RAM disk po chybě SD čeká na nový pokus až 35,8 min (`retry_at` při `ramdisk_sd_back`).
    4. ✔ **Hlídač při zapnutí SAPI (DPI-1, opraveno 28. 10. ve 0.5.3:** odpověď zůstává, při vypnutém nebo po zapnutí
       drženém SAPI se počítá zvlášť a nezapíše do logu; ověřeno: vypnutí a zapnutí = 2 odpovědi jen v novém
       počítadle**)** (27. 10. večer, rozbor 6 agentů, `docs/mereni.md`): zákmit
       /IOR a /IOW na rampě napájení nechá PIO `devio1` ve `write_wait` s cyklem, na který jádro 1 neodpoví (typ
       z prvního vzorku x = 3 nebo čtení cizího portu, `jmp pin` o ~50 ns později podle /IOR); hlídač ho po 50 ms
       pustí (Z80 v resetu, RDY drží přepis padu, nic se nebudí). Odpověď nutná (jinak brána nedostane sběrnici).
       Oprava: `devio_watchdog()` odpovídá dál, ale při `dpi_bus_power_on_held()` (případně `!dpi1_alive`) ji
       nezapíše do logu ani do „answered by the watchdog“, jen do zvláštního počítadla (`bus counters`: „SAPI off
       or held“); do `watchdog_log` přidat PC stavového automatu a poslední slovo z kruhu (x, port). Pozor na regex
       v `tools/hwtest/regr_wd.py` a `stats_fix.py` (číslo hned za textem) a zkrácení řádku v `day_mon.py`. Méně
       pravděpodobné: fantomový IN/OUT na emulovaný port s obsluhou čekající na jádro 0 (změna stavu karty před
       bránou, k Z80 nic); rozhodne doplněný zápis. Návrh „při x = 3 uvolnit v jádru 1“ má souběh (pořadí DMA:
       bajt do TX dřív než slovo do kruhu), nedělat. Ověřit pár zapnutími před a po. Tatáž odpověď hlídače i při
       **vypnutí** SAPI (27. 10. ~21:35, 42 s před zapnutím).
    6. ✔ **XMODEM přes telnet i s češtinou** (2026-10-28, Martin: lidé to zkusí jako jedno z prvního): přenos se pozná
       (hlavička paketu, NAK od SAPI), převod se na jeho dobu vypne a do PC jde jen protokol (texty programů mezi
       pakety mátly Tera Term); bez klíčů jako skutečná karta, vzorová karta a konfigurace autora na 10h `charset=utf-8`
       a `xmodem=1` (DPI-1L doplněno 28. 10.). U DOCPM10
       Send až po „Cekam paket #01“ (výjimku na ten text Martin nechce: může být v návodu). Rychlost, převod a rozpoznávání linek DSM-1V za běhu (`lines set`, web Emulované karty) a na panelu
       v rámu místo K3/K2. Ověřeno na DPI-1 i DPI-1L (matice XMODEM, Tera Term s Martinem, `docs/karty/dsm1.md`);
       DSP-1 totéž (28. 10. odpoledne, Martin: kvůli konzistenci; `docs/karty/dsp1.md`).
    7. ✔ **Vydání 0.5.3** (28. 10. ~22 h, `v0.5.3`): firmware hotový a ověřený na DPI-1L; vzorovou kartu Martin prohlédl na DPI-1
       (~21 h, „za mně dobrý“), přidán BomberNet 0.3.0, PoP ne (`sd/README.md`; nový `DPI_SD_DEMO-0.5.3.zip`:
       `xmodem=1`, `dpi.local`). Navíc Repository API `DIR` bez skrytých a systémových položek (`9890bf8`). Obě desky
       mají finální 0.5.3 (DPI-1 od večera, DPI-1L od ~21:45, se změnou DSP-1 a `DIR`), na SD obou BomberNet 0.3.0.
       Vydáno s `.uf2` obou desek, `DPI.COM`, `RAMTEST.COM`, `RDBENCH.COM`, zip vzorové karty,
       `SHA256SUMS.txt`, poznámky jako u 0.5.2; `gh release create` s plným SHA commitu, zkrácený GitHub odmítne.
    5. ☐ **Víc RAM pro cache emulovaného RAM disku** (nápad 27. 10. večer z měření PoP, `docs/mereni.md`): s emulovanou
       RAM-1V (64 KB z poolu) zbude cache 80 KB (úsporně 92 KB) a PoP pak čeká na SD 17–19 % času (40–60 výpadků/s);
       se 128 KB jen 7 % (14/s). Statická data 293 KB: lwIP 59 KB (pool paketů 36 KB, halda 16 KB), web 50 KB
       (odpověď 16 KB, `u_ring` 16 KB, spojení 9 KB, `s_buf` 8 KB), NET `rx` 16 KB. Možnosti: `rx` a `u_ring` půjčovat
       z poolu jen při použití (jako terminál; +32 KB); s `[web] enable=0` (případně bez Wi-Fi) dát buffery webu
       a lwIP do poolu (~100 KB, cache ~190 KB i s emulovanou RAM-1V). Kód zatím beze změny (Martin: jen zmapovat).
       **Rozbor 13:00 (`docs/mereni.md`):** web, `warm`, `vsys`, NTP ne; nejspíš busy SD karty při zápisu bloku
       RAM disku (`write_back` nemá měřený čas). Ověřit malou změnou (čas `write_back`/`f_sync`, kdy padlo maximum).
       **Měření napsáno 21. 10. odpoledne** (`ramdisk` v expert: nejdelší zápis bloku a `f_sync`, kdy, kolik přes
       50 ms; `bus loop` s časem maxima), na DPI zatím nenahrané.
    3. ✔ **Cizí `OUT` na DPI-1 čeká ~1 µs** (bod 10): rozbor změny PIO `devio1` (D0–D7 číst v PIO a WAIT pustit hned),
       přínos, rizika, co všechno se dotkne. Jen návrh pro Martina. **Rozbor 13:00 v `docs/devio.md`:** doporučení
       zatím nedělat (přínos jen zápisy RAM disku, program plný); kdyby, tak varianta A s tabulkou i pro zápisy.
    4. ✔ **MCP nástroj pro konzoli CP/M:** psát příkazy a číst výstup CP/M přes emulovanou DSM-1V (bod 3 to odkládal
       „až bude emulovaná DSM“). **Napsáno 21. 10. odpoledne** (nástroj `cpm`, odložená odpověď webu), přeloženo,
       na DPI neověřeno (`docs/funkce/terminal.md`). **Ověřeno na DPI 21. 10. večer** (`DIR` za 1,2 s).
    5. ✔ **Terminál CP/M v prohlížeči** na webu DPI (bez PuTTY), linka A nebo B emulované DSM-1V. **Napsáno 21. 10.
       odpoledne** (stránka Terminal, `/api/v1/term`), stránka ověřená na PC proti napodobenému API. **Ověřeno na DPI
       21. 10. večer** s Martinem, k tomu písmo AND-1V (znakový generátor, historie kolečkem) a barva.
    6. ✔ **Měření paměti:** nejvyšší využití haldy a zásobníků při plné zátěži (bod 4, „Změřit“). 22. 10. den testu
       linek (web, telnet, USB, XMODEM, okno): halda nejvýš 2160 B z 34 928 B, celý den stejně. **25. 10.:** zásobník
       jádra 0 šel na 5176 B ze 6 KB (statický nejhorší případ ~7,5 KB): přesunut do horních 16 KB hlavní SRAM s MSPLIM,
       pod zátěží teď nejvýš ~4,5 KB z 16 KB, regrese v pořádku (`docs/mereni.md`, `docs/funkce/pamet.md`).
    7. ✔ **MCP server `dpi1` se 21. 10. nepřipojil do Claude Code** (časový limit 5 s při startu, web a COM8 šly):
       zjistit proč. **Večer:** DPI odpovídá na `initialize` za 5–30 ms, `dpi1.local` se najde; při startu sezení byla
       DPI chvilku nedostupná (restart). Stačí `/mcp` znovu připojit.
    8. ◐ **Joystick z Bluetooth gamepadu (Xbox)** jako registr JOY karty MPH-1V nebo vstup JPR-1S (README, Plány):
       **rozbor hotový 22. 10. (`docs/bt_gamepad.md`), doporučení: v DPI teď nedělat.** PoP čte JOY na 54h a potřebuje
       fyzickou MPH-1V (zvuk), tam DPI budit nesmí; JPR-1S sběrnicí nejde, volné GPIO nejsou. Pro hraní samostatný
       převodník Bluetooth → DB9 do K4 (Unijoysticle 2 / Pico W + Bluepad32). V DPI případně jen krok 0 (překlad s BT,
       změřit RAM; klíče párování ne do flash, `flash_safe_execute` by zastavil jádro 1).
    8a. ✔ **LED D3 a tlačítko SW2 (21. 10. odpoledne, `docs/funkce/led_tlacitko.md`):** LED podle `[bus] led` (výchozí
       stav Wi-Fi a problémů), krátký stisk = IP adresa na obrazovce SAPI (AND-1V, připraveno na další karty), dlouhý =
       SD karta do PC a zpět. **Ověřeno 21. 10. večer** (Martin: tlačítko i LED v pořádku).
    8b. ◐ **Večer 21. 10.:** zaseknutí CP/M v `IsPresent` = reset karet monitorem (`docs/mereni.md`), oprava monitoru
       a záznam událostí (`bus monitor`); hotové také: telnet „nové spojení vyhrává“ a TCP keepalive (mrtvé spojení
       drželo linku 16 min). **Nápady:** volba vysílače Wi-Fi (BSSID) nebo kanálu v `SECRET.INI` (DPI se drží
       nejsilnějšího, i na přeplněném kanálu 1); web: dřívější uvolnění visících spojení (4 sloty) a tiché opakování
       odmítnutého spojení na stránce („Network error“); ✔ **22. 10. hotové a ověřené na DPI-1** (`docs/mereni.md`):
       GET se při chybě sítě nebo 503 tiše zeptá znovu po 0,3 a 1 s (POST, PUT, DELETE ne), stav jen jeden naráz
       (limit 10 s), nepřišlý požadavek drží slot 5 s místo 10 s a při plných slotech ustoupí nejstarší spojení,
       které 1 s mlčí. ✔ **Vyřešené 22. 10. ráno:** zaseknutí po 80 min nebyla
       sběrnice, ale přetečení `time_us_32()` v `dpi_bus_sapi_running()` přesně 2^32 µs po resetu SAPI → reset karet
       (`docs/mereni.md` 22. 10.); oprava příznakem `stable`, i na DPI-1L.
    9. Otevřené z dřívějška:
       - ✔ **regrese DPI-1L** s firmwarem z 21. 10. (i `devio.c`, `ramdisk.c` přes RMD-1): **hotová 21. 10. 22:00–23:00**
         (`docs/mereni.md`), všechno v pořádku, i studený start bez USB (WAIT 1305 ms, pak reset).
       - ✔ regrese okna C000h po rychlé cestě jádra 1: **22. 10. 9:05 v pořádku** (WINT, WINX, WINLOOP 0 čekacích
         taktů, reset uprostřed okna; `docs/mereni.md`);
       - ✔ reset SAPI s namapovaným oknem C000h teď resetuje emulované karty (ztráta mapy podle U6 = reset; 22. 10.
         17:31 ověřeno 3×, `docs/mereni.md`);
       - ✔ Z80 ve WAIT po `dpi restart` v emulaci RAM-1V: 23. 10. 15× restart a nahrání bez zaseknutí, neopakuje se;
       - ◐ pád `ZRDT S` na 049Bh: **vada karty RAM-1V** (23. 10.: s kartou 5/5 pád, s emulací 2/2 v pořádku, posunutý
         program na kartě 2/2 v pořádku; `docs/mereni.md`). **Noc 22./23. 10.: chyceno snifferem** (`bus trace low 256 60`):
         čtení 049Ch občas vrátí FF místo F7 (D3 = 1), 3× stejně; bus master a Saleae (časová rezerva ~400 ns) čisté.
         **23. 10. dopoledne:** chyba jde s čipem 62256 z patice A (prohozené čipy 24/24 v pořádku, zpět 5/5 pád) a jen
         (`tests/z80/chipt*.asm`; I/O potřeba není, `CHIPT4`; refresh to není). **Mapa `CHIPT5`: chyby jen na několika
         adresách čipu (049Ch, 1194h–119Dh, 6594h–659Dh), slabé buňky.** Večer důkaz: čip do patice B a `CHIPT6`
         (chyby na 9194h = vadný čip), případně Saleae na IC10; pak čip vyměnit;
       - ✗ Martinovo `DPI.INI` s fyzickou DSM-1V (`/DPI/DPI_1021_ORIG.INI`): netřeba, emulovaná DSM-1V stačí (Martin
         23. 10. se nevyjádřil proti; fyzickou vrátit jen na přání);
       - ☐ tlačítko K4 joysticku v `bench test` (Martin joystick nemá, odloženo);
       - ✔ snímky za sekundu změřené 25. 10. na aktuálních buildech: Bad Apple 28,7/s (95,7 % z 29,97, celé video
         222,9 s), PoP úvod 3,08/s průměrně, ukázky hry 5–10/s (`docs/mereni.md`);
       - ◐ noc s PoP z emulované ZRD-1V: změřit zápisy na SD (`ramdisk` řádek „SD writes“, `bus loop` s časem;
         rozbor jádra 0 přes 200 ms, bod 12.2); chce ZRMD-1 venku nebo emulovanou ZRD-1V na 64h. **Noc 25./26. 10.:**
         zápis bloku nejvýš 4,3 ms, `f_sync` 9,5 ms, nic přes 50 ms; ale monitor přes `bus stats` vyvolal 1375 odpovědí
         hlídače (chyba `bus stats`, opravena 26. 10.) a ve 2:47 se SAPI zaseklo ve WAIT (bod 10c; `docs/mereni.md`).
         ✔ **Den 26. 10. 9:22–17:22 s opravou:** 8 h bez zaseknutí, hlídač 0×, zápis bloku nejvýš 10,3 ms, `f_sync`
         46 ms, nic za 50 ms (`docs/mereni.md`).
    9a. ✔ **Noc 21./22. 10.:** test linek 23:13–7:43 (`docs/mereni.md` 22. 10.), selhání po 80 min = přetečení času
       v `dpi_bus_sapi_running()`, opraveno a nahráno na DPI-1 7:49. **Dál:** noc nebo den testu linek s opravou
       (čeká se 0 selhání XMODEM B); oprava ověřená 22. 10. 9:04 (72 min po nahrání bez resetu karet), **vydáno 0.4.1**;
       **den 22. 10. 9:10–17:00: XMODEM B 22/22, žádné zaseknutí** (`docs/mereni.md`). DPI-1L nahrát při další výměně.
       Web: tiché opakování GET a dřívější uvolnění slotů ověřené na DPI-1 22. 10. 17:23, sloučené do `main`.
    9b. ◐ **Vzorová SD karta (22. 10. večer, `sd/README.md`):** Martin rozhodl ECMON pro DPP-1, fyzický RAM disk
       v rámu a emulovanou DSM-1V, licence jako SAPIemu bez PoP, `sd/` + zip ve vydání. Hotové: `tools/make_demo_sd.py`
       (zip 16,8 MB, RAM disky v Intel HEX podle Martina), **karta naostro na DPI-1 ověřená** (výchozí `DPI.INI`,
       D:, E: 8" `SLUZEB_A.8SD`, `HRY.HEX` do fyzické ZRMD-1 a zpět; `sd/README.md`), s Martinem naživo hry, Bad Apple
       a PoP, **všechny varianty A–F**; DPI-1L 22. 10. 21:30 firmware z `main`, regrese a varianty A, C, E v pořádku.
       Přetečení času na DPI-1L ověřené (76 min bez resetu karet). ✔ **Vydáno 0.4.2** (22. 10. ~23 h) se zipem karty.
    9c. ✔ **Vydáno 0.4.3** (24. 10. ~22:30): `RAMTEST.COM`, kontrola fyzických karet na portech emulovaných (DPI-1),
       debugger etapa 3, odolnost proti dvojitému NMI; regrese DPI-1L v pořádku (`docs/mereni.md`).
    9d. ✔ **Vydáno 0.5.0** (25. 10. ~23:40; dříve „ve vývoji“, na DPI-1, regrese v pořádku): zásobník jádra 0 v hlavní SRAM s MSPLIM,
       `bus perf`, `DPI.COM` 7–8× rychlejší. ✔ Regrese DPI-1L 25. 10. večer (72/75, zbytek záměr; `docs/mereni.md`).
       Zip vzorové karty znovu (nový `DPI.COM` v `DEMO.2MB`, `HRY.HEX`, `CPM.HEX`), SAPIemu REV/REVD 0.5.0
       (`a10c280`, testy 58/58), vydání s `.uf2`, zipem, `RAMTEST.COM` a `RDBENCH.COM`.
    9e. ✔ **Vydáno 0.5.1** (26. 10. večer): oprava `bus stats`/`bus cycles` (obsluha karet během měření, noc s PoP
       dostávala FFh od hlídače), DPI-1 pozná fyzický RAM disk na portech emulovaného (256 čtení 60h, ztlumený
       nezapisuje data). Den s PoP 8 h bez zaseknutí, test se ZRMD-1, cena kontrol změřená, regrese DPI-1L 72/75
       (zbytek záměr), SAPIemu REV 0.5.1 (`0712c1c`, testy 58/58); zip vzorové karty z 0.5.0 (beze změny).
    9f. ◐ **0.5.2: kontrola fyzických karet napřed, emulace až po ní** (Martin 26. 10.: „vyzkoušet, jestli nejsou
       fyzicky přítomné, než se emulace zapne“). Dnes emulace odpovídá od startu DPI a kontrola (`emu_check`) přijde
       až po rozběhu SAPI: po zapnutí hned po uvolnění WAIT, po resetu nebo `dpi restart` do ~0,2 s; v tom okně
       by fyzická karta mimo `[bench]` budila data s emulovanou. Emulace nesmí čekat se sběrnicí plovoucí (24. 10.:
       BIOS vzal plovoucí 10h za terminál), proto pořadí přes /HOLD, na obou deskách:
       - WAIT (zapnutí SAPI, studený start) → stáhnout /HOLD → pustit WAIT → Z80 dokončí první cyklus a dá /HLDA →
         porty se ztlumenou emulací zkontrolovat (DPI-1: mazání podpisu ECMONu v téže relaci) → zapnout karty, které
         v rámu nejsou → pustit /HOLD. Reset, který dělá DPI (`sapi reset`, `cold_reset`): /HOLD před /RTL.
         `dpi restart` za běhu SAPI: kontrola v relaci bus masteru dřív, než se emulace zapne.
       - Tlačítko RESET: DPI o něm dopředu neví, zůstane kontrola po rozběhu (do ~0,2 s).
       - **DPI-1L:** `emu_check` i tam (bus master I/O má, porty jsou na A0–A7): uvnitř relace dočasně smazat bit
         čtení v tabulce PIO (`devio_mute`), jinak by PIO na vlastní /IOR stáhlo RDY a jádro 1 (stojí) by
         odpovědělo pozdě; bit vrátit před koncem relace. Hlídání zapnutí SAPI (`dpi_bus_power_on_watch`) doplnit
         jako na DPI-1. /HOLD sdílí s /INT0 přes JP1/JP2: v poloze INT jen kontrola podle `[bench]`.
       - Z80 při startu stojí navíc jen po dobu kontroly (~0,1 ms, s emulovaným RAM diskem ~0,5 ms, `docs/mereni.md`).
       - Ověřit: kontrola kódu, skutečné vypnutí a zapnutí SAPI (i s DPI na USB, s Martinem), `sapi reset` v řadě,
         studený start, ECMON menu dál, fyzická karta v rámu mimo `[bench]` (ZRMD-1: hodiny 70h, RAM disk 60h),
         volný port bez ztlumení, regrese obou desek.
       - Rozbor 26. 10. večer (8 agentů, jen čtení): stejná kostra ve dvou nezávislých návrzích; „brána“ nechává emulaci
         zapnutou a ztlumí uvnitř relace (Z80 stojí, nic nevidí); při selhání jede SAPI jako dřív. Pojistky:
         kontrolní čtení volného portu (D8–DF) a dvě kola čtení před ztlumením, cizí /HOLD = žádná brána, falešné
         zapnutí jen s power-on resetem, časové limity. Držet Z80 přes `dpi restart` **ne** (hlídací karty RTC-1/RSW-1,
         okno C000h, data na SD): brána hned po startu, u `dpi restart` varování „jen v klidu“.
       - ✔ **Etapa 1 na DPI-1L** (26. 10. večer, nevydáno): `bm_begin_from_wait`, `bench_check_gate`, hlídání
         zapnutí SAPI na DPI-1L, kontrola emulovaných karet i na DPI-1L (`devio_quiet_reads`), zkušební `bus
         holdtest`. Změřeno: zapnutí s USB a studený start s bránou před první instrukcí, ztlumení fyzických hodin
         branou (`docs/mereni.md`). DPI-1 zatím beze změny (jen pojistky v kontrole).
       - ✔ **Etapa 1 na DPI-1** (26. 10. ~22:40, nevydáno): `bus holdtest` 80/80, brána při zapnutí (teď vždy, ne
         jen s `ecmon_menu=1`) i ve studeném startu, mazání podpisu ECMONu v téže relaci (zpětně přečtené 00 00 00).
         Při okně C000h a emulaci RAM-1V (mem1) se brána vynechá a platí dřívější postup (WAIT do „SAPI běží“).
         Brána čeká jen 10 ms /RES v H (ne 200 ms): zapnutí s USB WAIT 300 ms místo 494 ms. Zbývá: krátké
         vypnutí pod 1,5 s (DPI-1 ho nepozná), DPI-1 nevidí cizí /HOLD (U6, rev 1.1).
         Kontrola 26. 10. ~23:30 (detekce vypnutí a resetu beze změny) a opravy: WAIT jen když ho brána pustila,
         DPI-1 brána až po power-on resetu, /HLDA bez přerušení, podpis i po selhání (`bm_begin_soon`),
         `gated` (`docs/mereni.md`). **DPI-1L má ještě starší zkušební firmware: nahrát, až bude v rámu.**
       - Studený start trvá 1,31 s, než běží emulace (`dpi boot`, `docs/mereni.md`): Wi-Fi 788 ms, karty 383 ms (z
         toho většina zápis řádků logu, ~15–20 ms každý). Možnosti (Martin 26. 10.: zatím nechat): log při startu
         nejdřív do RAM (~0,3 s, malé riziko); Wi-Fi až po `devio_start` (~0,8 s pro menu a fyzické disky; PIO by
         to dovolilo, blok DPI je plný, ale jádro 0 je 0,8 s obsazené a emulované disky by čekaly stejně).
       - ✔ **Etapa 2** (27. 10. v noci, rozbor 4 agenty): **po resetu Z80 nedržet** (ztlumení přežije reset, rám se
         nemění; držení = riziko zamrznutí, tlačítko ve WAIT nezabere). Místo toho ztlumení a `gate_ok` přes teplý
         stav (`dpi restart`, nový firmware), `gate_ok` mazané, `bench check` DPI-1L až po bráně, zapnutí i podle
         /RES ≥ 150 ms, limit 4 s v časovači. „/HOLD před /RTL“ škrtnuto (pod /HOLD nepřijde /M1). Ověřeno na DPI-1.
       - ✔ **Etapa 3:** varování u `dpi restart`; nový firmware do DPI-1L a její zkoušky (27. 10. večer), vydání
         0.5.2 (27. 10.).
       - ✔ **Zkoušky DPI-1L před vydáním** (27. 10. večer, vše prošlo, `docs/mereni.md`; nalezena a opravena chyba
         časového razítka, bod 12.3) (Martin u SAPI; Saleae kanál 4 na /RES lišty J3/J4): nahrát firmware z
         `main`; zapnutí s USB (WAIT ~300 ms, brána, log „start gate“); studený start bez USB (brána, `cold_reset`);
         3× tlačítko RESET (bez držení); 10× `sapi reset` (žádné falešné zapnutí); ztlumení přes `dpi restart`
         (hodiny 72421 na 70h vedle ZRMD-1, ZRMD-1:70-7F dočasně z `[bench]`, pak `DPI.INI` zpět); regrese
         (`l_full`, `l_regr`, XMODEM obě linky). Po vypnutí s DPI-1L: „3“ a reset (Martin), jinak CP/M neběží. Pak
         verze 0.5.2, SAPIemu, README, vydání.
    10. Ležet (malý přínos nebo Martin zatím ne): odposlech a emulace AND-1V (bod 6, PIO), další karty (RKD-1, Z-136,
        RMP-1, DPS-1, ROM-1), další okna paměti (ROM), ImageDisk
        (bod 11; levně jen dvě velikosti 8" FM obrazů).
    10c. ◐ **Zaseknutí SAPI ve WAIT** (RDY trvale dole, WAIT z DPI 0, `sapi reset` nepomůže, protože reset JPR-1V je
        synchronní s /M1): 18. 10. 2× po nahrání firmwaru, 21. 10. po `dpi restart` s emulací RAM-1V (oba pomohl
        `dpi restart`), 25. 10. do 30 s po spuštění aktuálního buildu Bad Apple, Z80 v /INTA (pomohlo vypnutí).
        Příště: `bus pins`, Saleae RDY a /INTA, pak `dpi restart`. Zkusit zopakovat s `BA_BUILD.BIN` (`docs/mereni.md`).
        **Objasněno už dřív** (Martin 26. 10.: neřešit znovu): STSTB při INTA a čekání grafické karty, které nikdo
        neshodí (SAPIemu `docs/desky/JPR-1V.md`, SAPI-FXS4 `docs/SOUHRN.md`, Liborova záplata IC15). Noc 25./26. 10.
        2:47 s PoP: /M1, /INTA, /INT0, RDY 0, WAIT z DPI 0, MAP1 = MAP2 = H, `dpi restart` nepomohl; spouštěčem mohly
        být vadné bajty od hlídače RAM disku (chyba `bus stats`, opravena 26. 10.).
    10b. ☐ **RAM-1V osciloskopem** (Martin objedná díly na sondu, `docs/osciloskop.md`): rušení na /CS A
        (IC10 pin 20) bez kondenzátoru, odporová sonda 1 kΩ + koax 50 Ω, Siglent ovládaný po LAN (SCPI 5025).
        Napřed zkouška: samotný odpor 1 kΩ na pin 20 → 14 a `RAMTEST L 1100 11FF` (maskuje proud do sondy?).
    10a. ◐ **Změřeno 24. 10. v noci** (`docs/mereni.md`): hrany v pořádku, špičky 4–6 ns jen při WAIT od DPI, 100× `debug stop` bez dvojitého NMI. Zbývá případně mechanismus špiček (WAIT/RDY vs. /INT1). **Možný zákmit na /INT1 (Martin 23. 10.: „třeba na to později mrkneme“):** jednou z ~40 zastavení
        debuggeru dvojité NMI (druhé jednotky µs po prvním, asi v náběžné hraně pulsu). Debugger i `bus run` jsou
        odolné (`docs/funkce/debug.md`, „Dvojité NMI“; `docs/funkce/sapimem.md`), `bus go` a `bench test` dávají puls
        (druhé NMI jen restartuje program, vadí jen programu končícímu `RETN`), `bus nmi` holý puls. Změřit Saleae na /INT1 (analogově) a `debug stop` ve smyčce; HW stránka v repu DPI-1
        `docs/navrh.md`.

13. **Soubory na SD po síti: web a FTP** (Martin 2026-11-18: „zatím to nedělej, pojď zvážit možnosti … a naplánovat
    to“; plán schválený, práce až na pokyn). **Hotovo 2026-11-18 dopoledne** (A1–A4 a B; `docs/funkce/web.md`,
    `docs/funkce/ftp.md`, měření `docs/mereni.md`; nevydáno; souběh s CP/M zbývá ověřit se zapnutým SAPI; stažení
    souboru CP/M z obrazu zatím ne). Rozhodnuto: nejdřív web, pak FTP; FTP se stejným heslem jako web
    (`[web] password`, bez hesla volně); prohlížeč text, hex a obsah obrazu disku; klienti Total Commander, Altap
    Salamander, občas FileZilla, stačí základní funkce jako v Unicardu.
    - **Už je:** přetažení souborů z Windows do seznamu (nahraje do aktuální složky), `/api/v1/rename` (`f_rename`)
      umí přesun i mezi složkami, stránka ho nabízí jen jako přejmenování.
    - **A1 přesun:** řádky přetáhnout na složku nebo drobečkovou navigaci, soubor z Windows na řádek složky, výběr více
      položek a akce Přesunout do / Kopírovat do / Smazat. Server odmítne přesun složky s obrazem otevřeným kartou
      (FatFs zamyká jen soubor; `open_images()` podle předpony cesty).
    - **A2 kopie:** `POST /api/v1/copy`, úloha po 2 KB v `web_poll`, do `~DPICPY.TMP` a přejmenovat, CRC32 zdroje
      a kontrolní čtení cíle, buffer 1 stránka z poolu (`pool_lend`) jen po dobu kopie; složky rekurzivně.
    - **A3 prohlížeč:** `GET /api/v1/peek?path=&from=&len=` (do 16 KB, na `web_api_read`), text UTF-8 / KOI-8čs2, hex
      jako stránka Memory, listování.
    - **A4 obraz disku:** adresář CP/M v JS přes `peek` (ZRMD-1 podle `cpmdisk.py`, RMD-1, `.8SD`, PMD32); DPB napřed
      ověřit na skutečných obrazech.
    - **B FTP:** port `ftpd.c` + `vfs.c` z `E:\SHARP_GIT\unicard-mk4\fw\src\` (BSD; lwIP raw API, NO_SYS). Na Pico
      běží callbacky lwIP v přerušení: příkazy a data až v `ftpd_poll()` z hlavní smyčky (jako `web.c`); jen
      absolutní cesty (Repository API používá aktuální adresář FatFs); ochrana cest z `web_api.c` do sdíleného
      `common/sdguard.c`; `sd pc` ukončí přenosy; `OPTS UTF8`; `[ftp] port=21`, pasivní 50000–50019; nejvýš 2 relace;
      buffery přenosu 2 stránky z poolu jen po dobu přenosu; lwIP listen 8 → 10, PCB 16 → 20; opravit časový limit
      zaseknutého datového spojení; log jen změn (STOR, DELE, RNFR, MKD, RMD) a příkaz `ftp`.
    - **Cena:** web flash ~+3 KB firmware a ~+10 KB stránka (gzip), RAM jen 1 stránka poolu při kopii; FTP ~+12–15 KB
      flash, ~2–3 KB statické RAM a 8 KB z poolu během přenosu. Čekaná rychlost jako web (~700 KB/s).
    - **Ověření:** skripty proti API (kopie 4 MB s CRC, přesuny, 409, `peek`), `web_eval.mjs`, `web_i18n_check.mjs`,
      `ftptest.py` z Unicardu (33 kontrol) a `curl`, přenosy za běhu CP/M (bez „R/W err!“, hlídač 0), `sd pc` uprostřed
      přenosu, Total Commander / Salamander / FileZilla (Martin), regrese DPI-1L.

14. **Drobnost z oživení DPI-1S (2026-11-18):** `bus pins` mimo SAPI ukazuje „status U6 FF“, i když U6 čte `E0`
    (řádek „U6 drives PB“). `dpi1_status()` při běžícím rámci portů čte U6 jen ze vzorků mezi cykly (`dpi1_status_sample`),
    a když žádný nepřijde, vrátí poslední hodnotu (výchozí FF). Mimo SAPI by mělo `bus pins` číst U6 přímo
    (`dpi1_status_raw` jako „U6 drives PB“), nebo napsat, že vzorek chybí. Zatím jen zapsané.

15. **Z hardwarového testu DPI-1S v SAPI (2026-11-20, `tools/hwtest/board_test.py`):** deska v pořádku, ve firmwaru
    0.5.3 se ukázaly čtyři věci (zatím jen zapsané, skript je obchází):
    - `bus cycles all` v těsné smyčce I/O počítá M1 špatně: CP/M čeká na klávesu (`IN A,(11h)`, `RLA`, `JP NC`), hlásí
      M1 220/s, MR 210/s, IN 139 000/s, přitom `bus trace any` ukáže 3 M1 a 3 MR na každé IN.
    - `bus trace` (režim „all“) občas ztratí 40–90 cyklů uprostřed záznamu, nebo vloží znovu ~6 posledních cyklů
      (první z nich s adresou nového cyklu a datovým bajtem staršího). Ostatní záznamy bit po bitu správně.
    - `bus int0` bez vektoru (IM 1, `dpi_bus_int0`): čeká na /INTA s přerušeními a z flash a /INT0 pouští přes latch
      až po několika µs. Krátká obsluha (`INT0T.COM`: EI, RET za ~25 µs) tak vezme 10–20 % pulsů dvakrát
      (Z80 100 přerušení, /INTA u 79–86 pulsů ze 100). Cesta s vektorem (IM 2) 100/100.
    - Jedna chyba čtení SD (FatFs 1) při `DIR B:` (IDE-1) hned po resetu SAPI: zotavení karty za 38 ms prošlo, ale
      emulace IDE-1 nechala stav 51h (ERR) a 1 sektor nedočtený, BIOS pak visel ve smyčce na stavu. Po zotavení
      karty by měla IDE-1 čtení zopakovat. Zátěž `sd stress 10` při běžícím SAPI a `PIP B:=D:*.*[V]` pak bez chyby.

16. **Občas „SAPI vypnuté“, i když běží: latch U9 nejspíš dostane hodnotu U6 (2026-11-20, zatím jen zapsané, důležité).**
    Dvakrát, na dvou různých deskách, vždy na konci celé jízdy `tools/hwtest/board_test.py` (po `sd stress 10`
    a `wifi scan`, při zavírání portů), Martin na nic nesahal:
    - DPI-1S č. 1 (bez Wi-Fi) ~01:05:22: monitor „/RES low“ 23 179 ms, U6 `E0` (jako bez SAPI), pak „SAPI switched
      on: held in WAIT 300 ms; start gate“, podpis ECMONu smazaný (F792h) a ECMON menu.
    - Nová DPI-1 rev 1.2 (Wi-Fi připojená) ~01:59:29: „/RES low“ 49 327 ms, `status` „SAPI not running“, U6 `20`
      (jako bez SAPI; CFG1/CFG2 v 0 kvůli propojkám), bus master odmítal („SAPI off or in reset“), latch podle
      firmwaru `80`; pak opět menu ECMONu.
    - Martin: SAPI se v resetu tak dlouho nedrží, **/RTL na JPR-1V reaguje jen na náběžnou hranu**. Vysvětlení, které
      sedí na obě: zápis do latche U9 ve chvíli, kdy je otevřený U6 (`~OE_ST` = L, PB budí stav), uloží do latche
      hodnotu U6 `23` / `E3` = **MASTER, HOLD, MAP1_O** (u `E3` i MAP2_O a LED). HOLD zastaví Z80 (/HLDA = 0), MASTER
      pustí U7/U8 a U4 na sběrnici, /RES během HOLD asi nikdo nebudí a R7 ho stáhne do L, takže DPI hlásí „vypnuté“.
      Až další řádný zápis latche (LED, `led=status`) vrátí správnou hodnotu, DPI to vezme jako zapnutí SAPI:
      brána, smazání podpisu ECMONu a reset (proto menu).
    - Nevyvolalo se schválně: 3× `wifi scan` se zapnutým SAPI, 3× etapa `wifi`, 2× `sd` + `wifi` (se zavřením
      portů). Jde o souběh, ne o vadnou desku (obě desky, stejný obraz).
    - Možná souvisí: 2 chybné vektory ze 100 v IM 2 v téže jízdě na nové DPI-1 (potom 4 × 100/100 bez chyby).
    - Další krok: Saleae na /HOLD, /HLDA, /RES a CLK_CTL (GP21) se spouští na /HOLD bez `bus` příkazu, celé jízdy
      `board_test.py` dokola; ve firmwaru projít všechna místa, která zapisují latch (`dpi1_latch_write`,
      `latch_bit`, LED a stav Wi-Fi, hodiny), z jakého kontextu (jádro, přerušení, async_context CYW43) a zda je PB
      vždy převzatá od PIO s `~OE_ST` = H. Pojistky: monitor ať „/RES low“ s /HLDA = L nebere jako vypnutí, brána
      po „zapnutí“ jen po skutečném „no power“, a latch přepisovat pravidelně správnou hodnotou.

17. ✔ **`DPI.COM`: vlastní verze a Wi-Fi v `DPI INFO`** (obojí 2026-12-04, Wi-Fi přes WIFIINFO B1h, `docs/unicard.md` 8a) (Martin 2026-11-20: „později“, zatím jen zapsané).
    - Martin se ptal, jak z `DPI.COM` zjistit IP adresu: zatím nejde. Repository API nemá příkaz s IP DPI (TCPSTATUS
      vrací IP protistrany, WIFISTATUS 93h jen stav). Teď: krátký stisk BTN (IP na horním řádku AND-1V), `status`
      nebo `wifi` v konzoli DPI.
    - Návrh: nový příkaz Repository API (např. 94h WIFIINFO: stav, IP 4 B, signál dBm, jméno `name.local`; SSID
      jen když to Martin chce) a v `DPI INFO` řádek „Wi-Fi: 192.168.1.173 (dpi.local), −60 dBm“; s firmwarem bez
      příkazu chyba 5 (neimplementováno) → řádek vynechat.
    - `DPI.COM` nevypisuje svou verzi, takže kopie na discích nejde rozlišit (2026-11-20 na nové DPI-1 vypadaly jako
      starší, byly ale stejné jako `cpm/dpi.c` z 25. 10.). Přidat verzi (např. „DPI.COM 0.5.4“) do `DPI INFO`
      a do nápovědy.

18. **Nahrání firmwaru po síti** (Martin 2026-12-03: „může být fajn“; 2026-12-04 podrobný plán, udělat před prvním
    veřejným vydáním, aby kamarádi kabelem nahráli jen jednou).
    - **Dnes jen kabelem:**
      - USB a BOOTSEL (přetažení `.uf2` na disk `RP2350`);
      - USB bez tlačítka (1200 Bd na konzoli, `picotool load -f`, `tools/load.py` s `dpi keep`);
      - Debug Probe (`openocd`).
    - **Vzor:** oficiální `pico-examples/pico_w/wifi/ota_update` (Pico 2 W, pico-sdk 2.x; máme 2.3.1):
      - tabulka oddílů A/B, obraz UF2 se zapisuje do oddílu, který neběží (`rom_get_uf2_target_partition`,
        `rom_flash_op`);
      - restart `rom_reboot(REBOOT2_FLAG_REBOOT_TYPE_FLASH_UPDATE, …)`;
      - nový obraz má „try before you buy“ (`PICO_CRT0_IMAGE_TYPE_TBYB=1`): když do 16,7 s nezavolá
        `rom_explicit_buy`, zavaděč se vrátí ke starému oddílu;
      - mezi platnými oddíly vybírá zavaděč podle čísla verze obrazu.

      Inspirace i Unicard (`unicard.app` přes FTP na SD, `RESTART`).
    - **Rozdělení flash 4 MB** (Martin 2026-12-04: počítat i s konfigurací a daty ve flash a s rezervou na růst):

      | Oddíl | Velikost | Na co |
      |---|---|---|
      | tabulka oddílů | 8 KB | zavaděč RP2350 ji hledá na začátku flash |
      | firmware A | 1,5 MB | obraz i s firmwarem Wi-Fi čipu |
      | firmware B | 1,5 MB | druhý obraz pro aktualizaci |
      | data | ~1 MB (1016 KB) | konfigurace a data; aktualizace firmwaru ho nemění |

      - **Růst firmwaru** (obraz bez UF2):
        - DPI-1: 734 KB (0.3.0, 18. 10.), 855 KB (0.4.0), 907 KB (0.5.3, 28. 10.), 955 KB (3. 12.);
        - DPI-1L: 712 → 866 KB;
        - za první dva týdny vývoje +170 KB, za posledních pět týdnů +48 KB.

        Oddíl 1,5 MB nechává ~560 KB rezervy, tedy víc než polovinu dnešní velikosti.
      - **Rozdělení jde později změnit jen přepsáním tabulky oddílů** (kabelem, nebo rizikovou aktualizací, která
        přepíše začátek flash), proto rezervy hned teď.
      - **Data:** oddíl s rodinou `data` (jde nahrát i jako UF2). Souborový systém až bude potřeba, nejspíš LittleFS:
        snese výpadek napájení a rozkládá zápisy.
        - Na konfiguraci a malá data stačí; flash vydrží ~100 000 smazání sektoru, takže ne na RAM disky.
        - Zápis má stejné riziko s jádrem 1 jako aktualizace (krok 1 ho ověří i pro data).
        - Možné použití: kopie `DPI.INI` a přístupu k Wi-Fi, aby DPI zůstala na síti i se zamrzlou SD kartou (viz
          zamrzání SD 16. a 17. 10.); malé ROM a fonty.
    - **Návrh (nejmenší užitečná verze):**
      - Firmware Wi-Fi čipu zůstane v obrazu, ne ve zvláštním oddílu jako ve vzoru (jednodušší, aktualizace 1 MB).
      - `.uf2` přijde na SD do `/DPI/UPDATE/` (web, FTP).
      - `dpi update <soubor>` (konzole, tlačítko na webu) napřed celý soubor zkontroluje, a teprve pak sáhne na flash.
        Kontroluje bloky UF2, rodinu `rp2350-arm-s`, že se vejde do oddílu a značku desky v obrazu (nový řetězec
        `DPI-FW:DPI-1L:<verze>` nebo `DPI-1`; obraz pro jinou desku odmítne).
      - Zápis do druhého oddílu po krocích z hlavní smyčky (web a telnet běží dál, průběh v `dpi`). Odhad 5–10 s
        (mazání bloků 64 KB a zápis stránek).
      - Potom `dpi keep` (teplý stav karet) a restart s `FLASH_UPDATE`. SAPI běží dál jako u `tools/load.py`.
      - Nový firmware se potvrdí (`rom_explicit_buy`), až se připojí na Wi-Fi. Firmware, který rozbije Wi-Fi, se tak
        sám vrátí ke starému a další aktualizace po síti zůstane možná.
      - Verze obrazu pro zavaděč se při každém překladu zvyšuje (číslo sestavení), aby nový obraz vždy vyhrál.
      - Hesla: jako ostatní zápisy na webu (`X-DPI`, volitelné `[web] password`). Podpis obrazu ne (domácí síť).
    - **Riziko, které se ověří jako první:** během zápisu do flash nejde z flash číst (XIP).
      - Jádro 1 (obsluha sběrnice) má běžet celé z RAM (`devio_core1_loop`, obsluhy portů `__not_in_flash_func`).
      - Ověřené to ale není: konstantní tabulky (`const` ve flash), volání funkcí SDK, přerušení na jádru 1.
      - Když jádro 1 sáhne do flash během mazání, DPI spadne nebo SAPI zamrzne.
      - Náhrada, kdyby to nešlo: po dobu zápisu (~10 s) držet Z80 přes RDY (jako brána při studeném startu). SAPI se
        na chvíli zastaví, ale nic se neztratí.
      - Na jádru 0 přerušení během jedné operace vypnutá (~50 ms na blok), Wi-Fi to snese.
    - **Kroky (každý ověřený na DPI-1 v rámu):**
      1. **Hotovo 2026-12-04** (`common/flashop.c`, `dpi flash test`, `docs/mereni.md`): jádro 1 z RAM celé neběží,
         proto pro každou operaci podržet Z80 přes RDY a zaparkovat jádro 1; Z80 stojí nejvýš 39 ms, PIP s ověřením
         během 4236 operací bez chyby. Jedna operace na průchod hlavní smyčkou (dlouhý blok zasekl PMD32-SD).
         Původní zadání: zkouška bez tabulky oddílů: mazat a zapisovat nevyužitou horní část flash (nad 2 MB) za běhu SAPI se zátěží
         emulovaných karet: PIP na B: a D:, konzole DSM, `bus stats`.
         - Musí projít: žádný pád, `sniffer overflows 0`, data v pořádku.
         - Jinak najít, co jádro 1 čte z flash (mapa linkeru, `.rodata` v obsluhách), a přesunout do RAM.
      **Kroky 2–4 hotové 2026-12-04** (`docs/funkce/aktualizace.md`, ověřeno na DPI-1):
      - TBYB se nastaví až v zapisovaném obraze, vydání zůstává bez příznaku (nahraje se i kabelem);
      - čísla verzí netřeba: zavaděč při stejné verzi vybere A a po potvrzení druhého oddílu smaže začátek prvního;
      - potvrzení 3 s po startu, bez Wi-Fi (Martin).

      Zbývá krok 5. Původní zadání:
      2. Tabulka oddílů (`picotool partition create`, JSON podle vzoru: A, B a data).
         - TBYB a `rom_explicit_buy` po Wi-Fi, verze obrazu z čísla sestavení.
         - `dpi` ukáže oddíl a verzi.
         - Na DPI-1 jednou kabelem (Debug Probe).
      3. `dpi update`:
         - ověřit střídání A → B → A;
         - obraz pro jinou desku a poškozený soubor musí odmítnout;
         - obraz, který se nepotvrdí (zkušební překlad bez `rom_explicit_buy`), se do 17 s vrátí ke starému;
         - CP/M při tom běží dál.
      4. Web: na stránce DPI „Aktualizovat firmware“: výběr `.uf2`, nahrání, kontrola, zápis, čekání na návrat, nová
         verze. FTP: nahrát soubor, pak `dpi update` v konzoli (telnet).
      5. Vydání:
         - `.uf2` pro BOOTSEL dál funguje, zavaděč ho zapíše do oddílu podle rodiny;
         - pro novou desku navíc `.uf2` s tabulkou oddílů (nebo jeden soubor s tabulkou, ověřit, co zavaděč při prvním
           nahrání udělá);
         - postup do README;
         - DPI-1L a DPI-1S jednou kabelem.
    - **K rozhodnutí (Martin):**
      - potvrzení po Wi-Fi (doporučeno) nebo hned po startu;
      - Wi-Fi čip v obrazu (doporučeno) nebo zvlášť;
      - tlačítko jen na webu, nebo i nástroj MCP.
    - **Rozhodnuto 2026-12-04 (Martin):** potvrdit hned po řádném startu (karta má jít i bez Wi-Fi, firmware může nahrát
      někdo mimo Wi-Fi), firmware Wi-Fi čipu v obrazu, i nástroj MCP, rozdělení 1,5 + 1,5 + 1 MB. Aktualizace za běhu
      SAPI (krok 1 ji ověřil); kdyby dělala potíže, šla by i v bráně po startu (Martinův nápad).
    - **Později (Martin 2026-12-04):** v konfiguraci víc sítí Wi-Fi, firmware je zkouší postupně (kdo se stěhuje,
      nemusí měnit `DPI.INI`). ✔ Hotové týž den (bod 19).
    - **Martin 2026-12-04:** hlavní cesta je web, soubor na SD je nouzová.

19. ✔ **První veřejné vydání** (Martin 2026-12-04: „co nám chybí připravit pro public release?“; vydáno 0.6.0
    2026-12-05, `docs/vydani-0.6.0.md`). Firmware po 0.5.3 je
    hotový a ověřený na DPI-1. Repa firmwaru, DPI-1L a DPI-1 jsou zatím soukromá.
    - **Ověřit na železe (bez toho nevydávat):**
      1. **DPI-1L do rámu:** ✔ převod přes BOOTSEL a regrese bez Wi-Fi (2026-12-05: `bench check`, aktualizace ze SD
         i z konzole, studený start, CP/M a `DPI INFO`); ✔ po síti (2026-12-05: web 17/17, MCP 26/26, FTP 81/81,
         aktualizace webovým API). Co je od 3. 12. na DPI-1L jen přeložené: `bench check`
         ZRD-1V, FTP podle Unicardu, nástroje MCP pro soubory, aktualizace po síti A ↔ B, nouzová ze SD, studený
         start s aktualizací.
      2. ✔ **První nahrání bez Debug Probe** (DPI-1, 2026-12-04): BOOTSEL, tabulka oddílů `.uf2`, disk zůstane,
         firmware `.uf2`; zapsal do B a naběhl. DPI-1 má čip A2 jako DPI-1L (chyba E10 tím pokrytá). 2026-12-05
         DPI-1L převedená přes BOOTSEL (příkazem) a Martin postup ověřil i tlačítkem (SAPI vypnuté, jen USB).
      3. ✔ **picotool na kartě s oddíly:** `load -x -f` píše do oddílu, ve kterém neběží, a spustí ho.
      4. **Tlačítko Update firmware v prohlížeči:** ✔ Chrome (bez okna, 2026-12-04); zbývá Firefox (Martin).
      5. **Martin:** vypnout a zapnout SAPI (brána studeného startu s fyzickou ZRD-1V, zbývá od 3. 12.).
    - **Doplnit** (Martin 2026-12-04: „pusť se do bodu 2“, vzorová karta počká):
      1. ✔ **Tabulka oddílů jako `.uf2`:** `SAPI_DPI_partitions.uf2` při každém překladu (`firmware/CMakeLists.txt`).
      2. ✔ **VS Code:** úloha Flash a F5 přes `tools/probe_load.py --elf` do oddílu A; konfigurace s vlastním
         openocd píše ELF s posunem 2000h (ověřeno na DPI-1, tabulka oddílů zůstala).
      3. ✔ **`.hex` ke každému `.COM` ve vydání:** `tools/release.py` (s `tools/mkhex.py` ze SAPI-WorldClock) složí
         celé vydání do `work/release/v<verze>/` a napřed zkontroluje, že verze souhlasí.
      4. **Vzorová SD karta** znovu (`tools/make_demo_sd.py`), k tomu Martinovy testovací SD karty. **Martin ji chce
         probrat podrobněji**, zatím nedělat.
      5. ✔ **`DPI.COM` s vlastní verzí** (bod 17): `DPI_COM_VERSION`, v nápovědě a `DPI INFO`, ověřeno na SAPI.
      7. ✔ **`wifi add` a `wifi forget`** (Martin 2026-12-05): síť z konzole na USB, heslo skrytě, bez úprav souborů.
      6. ✔ **Víc sítí Wi-Fi** (Martin 2026-12-04, bod 18 „později“): `ssid`, `ssid0` … `ssid9` v `SECRET.INI`, první, ke které
         se připojí (`docs/funkce/sit.md`).
    - **Vydání** (návrh poznámek a textu README karet: `docs/vydani-0.6.0.md`):
      1. **Číslo verze:** doporučuji 0.6.0, protože oddíly mění způsob nahrání. `DPI_VERSION` a `common/repo.h`,
         commit, tag `v0.6.0`.
      2. **Soubory vydání:**
         - obě desky přeložené z tagu, s čistými jmény `SAPI_DPI-1L_v0.6.0.uf2` a `SAPI_DPI-1_v0.6.0.uf2`;
         - tabulka oddílů `.uf2`;
         - `DPI.COM`, `RAMTEST.COM` a `RDBENCH.COM`, každý i s `.hex`;
         - zip vzorové karty;
         - `SHA256SUMS.txt`.
      3. **README firmwaru:**
         - stav a verze;
         - řádky „po 0.5.3“ v historii převést pod novou verzi;
         - ověřený postup BOOTSEL v části Nahrání do Pico.
      4. **README DPI-1L a DPI-1:** verze firmwaru a krok oživení „nahrát firmware“. Dnes je tam přetažení
         `dpi-0.5.3-….uf2`, nově přijde napřed tabulka oddílů.
      5. Volitelně **SAPIemu:** verze emulované DPI (REV), jen zadání pro jeho Clauda.
    - **Repa na public** (firmware, DPI-1L, DPI-1):
      - historie prohledaná 2026-12-04: žádná hesla, tokeny ani `SECRET.INI`, jen vzorové `ssid=MojeSit`;
      - výrobní data rev 1.2 (zip gerberů) jsou v repech a README na ně odkazuje, zveřejní se s nimi;
      - odkazy: `SAPI-BomberNet` a `SAPI_DTR-1` jsou veřejné. `unicard-mk3b` (Martinův fork) je soukromý, v docs
        je jen jako text: zveřejnit, nebo nechat;
      - nakonec push lokálních commitů (firmware 8, DPI-1L 1) a přepnutí viditelnosti (Martin).

## Ověření fáze 1 jako celku

- `iotest.py` hlásí PASS pro všech 18 vstupů.
- Krok 6 ukáže správná data čtená Z80 z portu emulovaného Pico.
- RDY, /RTL, /HOLD+/HLDA a /INT0+/INTA ověřené záznamem ze Saleae.
- microSD zapíše a přečte soubor.
- Výsledky a změřené časy jsou zapsané v `SAPI_DPI-firmware/docs/` a stav v `SAPI_DPI-1L/docs/SOUHRN.md`.
