# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

# SAPI_DPI-firmware – kontext

Firmware pro karty DPI-1 a DPI-1L (Raspberry Pi Pico 2 W na sběrnici SAPI-1, Z80). Autor Martin Lukášek
(mlukasek), komunikace **česky**. **Všechno v kódu anglicky**: identifikátory, komentáře, výpisy, CMakeLists,
skripty, testovací ROM. Česky jen dokumentace (README, docs/). Licence GPLv3.

## Způsob práce (důležité)

- Martin se na projektu **učí vývoj pro Pico**. Postupovat po malých krocích, každý krok vysvětlit (nové pojmy SDK,
  pady, PIO, přerušení, USB, SWD), po kroku se zastavit a počkat na Martina.
- Kód píše většinou Claude, Martin překládá, nahrává a zkouší. Kód musí být čitelný a komentovaný jako výukový.
- Před hardwarovými akcemi (upload do PicoROM, reset SAPI, nahrání do Pico) Martinovi říct, co se stane.
- Ptát se na nejasnosti, doporučení dávat jako první možnost.

## Stav a další krok

- **Fáze 1 je hotová (2026-10-15)**, stav v tabulce nahoře v `docs/plan.md`, kroky 01_hello až 08_int.
  Ověřeno v SAPI: všechny vstupy (`iotest`), reset SAPI z Pico přes /RTL, výstupy D0–D7 (`porttest`, PIO odpovídá
  na IN za 120–128 ns), RDY (`waittest`, RDY 88–96 ns po /IOR, ARM odpoví z přerušení asi za 464 ns),
  /HOLD+/HLDA (`holdtest`, sběrnice za 0,4–1,6 µs, bez buzení), microSD s CS na GND (`sdtest`, 2 MB/s),
  /INT0+/INTA (`inttest`, IM 1, /INTA za 1–4 µs). Časy souhrnně v `docs/casovani.md`.
- **JP1/JP2 jsou od 2026-10-15 zase v BM. Poloha se mění, před testem ověřit u Martina.** V poloze INT nespouštět `06_hold` (`hold` by
  stáhl /INT0), v poloze BM nespouštět `08_int` (`int` by stáhl /HOLD). **JP3 na ARB-1C je v AEN** (JPR-1V je před
  budiči 8282), buzení adres v BM je tedy možné. Na microSD jsou obrazy ZRMD autora (`ZRMD/`), nemazat.
- **Fáze 2 běží** (`docs/plan_faze2.md`, tabulka stavu nahoře): hotový `common/` a `09_bm_io` (bus master ověřen).
  Další je `10_zrd_read`. Rozpoznání běžícího SAPI: `dpi_bus_sapi_running()`, ne samotné /RES (při vypnutí plave).
- **Další: fáze 2, plán v `docs/plan_faze2.md`** (JP1/JP2 v BM): cykly bus masteru (první čtení statusu DSM-1V 11h a zápis na volný port ověřený snifferem), čtení
  ZRD-1V do PC, Repository API. Kanály Saleae na DKS-1: 0 /RES, 1 RDY, 2 /IOR, 3 /IOW,
  4/5/10/11 data (DB1–DB4), 6 /MR, 7 /MW, 8 STSTB, 12 CLK.
- Testy si Claude spouští sám: `tools/dpi_console.py` (konzole COM14, Tera Term na ní nesmí být připojený),
  PicoROM CLI, `tools/logic_capture.py` (Logic 2 musí běžet). Po testech vrátit do PicoROM ECMON.
- Fáze 2 (výhled v `docs/plan.md`): architektura podle `..\MZPico-firmware`, Repository API z Unicardu na portech
  mimo 50h (na SAPI je tam MPH-1V), práce se ZRD-1V v BM: **nejdřív jen číst (záloha), teprve pak nahrávat HEX.**

## Kde co je

- `NN_nazev/`: výukové kroky, každý samostatný CMake projekt (Pico SDK 2.3.1, `PICO_BOARD pico2_w`) s README.
  Společné soubory (`dpi_bus.c/h`) se zatím kopírují do každého kroku.
- `z80/`: testovací ROM (pasmo). `docs/plan.md` plán, `docs/mereni.md` výsledky, `docs/casovani.md` **časování
  sběrnice a odezvy DPI-1L (při měření doplňovat)**, `docs/pracoviste.md` pracoviště.
- Hardware a pravidla pro firmware (mapa GPIO, open-drain, /RES, BM): `..\SAPI_DPI-1L\docs\navrh.md`.
- Pracoviště (sestava, COM porty, PicoROM, Saleae, emulátor): `docs/pracoviste.md`. Starší měřicí skripty:
  `..\SAPIemu\tools\hwbench\`. Ověřování v emulátoru jen s release `..\SAPIemu-release\` (alpha 0.5.0).

## Překlad a nahrání

Nástroje jsou v `~/.pico-sdk` (nejsou v PATH). Git Bash, ve složce kroku:

```sh
P=~/.pico-sdk
export PATH="$P/cmake/v4.3.4/bin:$P/ninja/v1.13.2:$P/toolchain/15_2_Rel1/bin:$PATH"
cmake -S . -B build -G Ninja && cmake --build build
```

Nahrání: `~/.pico-sdk/picotool/2.3.1/picotool/picotool.exe load -x build/<x>.elf --ser A2B45BF3FCC5DE2A -f`
(na USB je i PicoROM, bez `--ser` picotool odmítne; sériové číslo = ID desky Pico na DPI-1L; výběr zařízení až
za jménem souboru).

Nový krok: zkopírovat `.vscode/` a `pico_sdk_import.cmake` z posledního kroku, `CMakeLists.txt` podle něj
(blok „DO NOT EDIT“ beze změny). Import přes rozšíření Pico padá na ne-ASCII znacích v `CMakeLists.txt`.

## Pasti nástrojů (ověřeno 2026-10-14)

- GDB z 15_2_Rel1 občas odpoví až po 3–10 s a Cortex-Debug to po 5 s vzdá. `launch.json` proto používá GDB
  ze 14_2_Rel1.
- Generátor rozšíření Pico (`pico_project.py`) bere cesty k ninja/cmake bez `.exe`.
- Pico má RP2350 **A2**: erratum E9, nepoužívat interní pull-down (test zkratů je proto přes pull-up).

## Bezpečnost sběrnice (dodržovat v každém kroku)

- Dokud krok výslovně netestuje výstup, firmware na GP0–22 nesahá nebo je nastaví jako vstupy bez pull rezistorů.
- RDY, /INT0 nebo /HOLD a /RTL jsou open-drain: OUT=0, mění se jen směr. Nikdy je nebudit do H.
- D0–D7 budit jen během vlastního /IOR (nebo /INTA) a jen při /RES=H.
- Testovací ROM pro Z80: viz `docs/pracoviste.md` (`OUT (C),A` s B=0, kód pod 0400h, nepsat na 00h, 60h–63h;
  ROM používající RAM zapíše na 003Bh hodnotu 3, aby ECMON po návratu bootoval CP/M).

## Git

Repo `github.com/mlukasek/SAPI_DPI-firmware` (soukromé). Commity lokálně průběžně, push jen na výslovný pokyn.
