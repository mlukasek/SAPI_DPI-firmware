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

- **Stav fáze 1 je v tabulce nahoře v `docs/plan.md`.** 2026-10-14: hotové kroky 01_hello, 02_pins a 03_sniffer.
  Ověřeno v SAPI: všechny vstupy (`iotest` PASSED), reset SAPI z Pico přes /RTL.
- **Další na řadě je `04_port_in`:** první aktivní výstup. PIO dekóduje vlastní port (okno 80h–BFh) a během
  vlastního /IOR vystaví D0–D7. Časování ověřit Saleae (Logic 2 spustí Martin), testovací ROM výsledky zapíše na
  jiný volný port, kde je přečte sniffer.
- Potom RDY, /HOLD+/HLDA (JP1/JP2 jsou v BM), /INT0+/INTA (přepnout jumpery), microSD.
- Fáze 2 (výhled v `docs/plan.md`): architektura podle `..\MZPico-firmware`, Repository API z Unicardu na portech
  mimo 50h (na SAPI je tam MPH-1V), práce se ZRD-1V v BM: **nejdřív jen číst (záloha), teprve pak nahrávat HEX.**

## Kde co je

- `NN_nazev/`: výukové kroky, každý samostatný CMake projekt (Pico SDK 2.3.1, `PICO_BOARD pico2_w`) s README.
  Společné soubory (`dpi_bus.c/h`) se zatím kopírují do každého kroku.
- `z80/`: testovací ROM (pasmo). `docs/plan.md` plán, `docs/mereni.md` výsledky, `docs/pracoviste.md` pracoviště.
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
- Testovací ROM pro Z80: viz `docs/pracoviste.md` (`OUT (C),A` s B=0, kód pod 0400h, nepsat na 00h, 60h–63h).

## Git

Repo `github.com/mlukasek/SAPI_DPI-firmware` (soukromé). Commity lokálně průběžně, push jen na výslovný pokyn.
