# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

# SAPI_DPI-firmware – kontext

Firmware pro karty DPI-1 a DPI-1L (Raspberry Pi Pico 2 W na sběrnici SAPI-1, Z80). Autor Martin Lukášek,
komunikace **česky**. **Všechno v kódu anglicky**: identifikátory, komentáře, výpisy, CMakeLists, skripty. Česky jen dokumentace (README, docs/).

## Způsob práce (důležité)

- Martin se na projektu **učí vývoj pro Pico**. Postupovat po malých krocích, každý krok vysvětlit (nové pojmy SDK,
  pady, PIO, přerušení, USB, SWD), po kroku se zastavit a počkat na Martina.
- Kód píše většinou Claude, Martin překládá, nahrává a zkouší. Kód musí být čitelný a komentovaný jako výukový.
- Plán fáze 1 a výhled fáze 2: `docs/plan.md`.

## Kde co je

- `NN_nazev/`: výukové kroky, každý samostatný CMake projekt (Pico SDK 2.3.1, `PICO_BOARD pico2_w`).
- Hardware a pravidla pro firmware (mapa GPIO, open-drain, /RES, BM): `..\SAPI_DPI-1L\docs\navrh.md`.
- Laboratorní sestava (PicoROM v JPR-1V, COM13 DSM-1V 9600 Bd, Saleae): `..\SAPIemu\tools\hwbench\`.
- Vzor architektury (Pico bez logiky na sběrnici Z80, Repository API z Unicardu): `..\MZPico-firmware`.

## Překlad

Nástroje jsou v `~/.pico-sdk` (nejsou v PATH). Git Bash, ve složce kroku:

```sh
P=~/.pico-sdk
export PATH="$P/cmake/v4.3.4/bin:$P/ninja/v1.13.2:$P/toolchain/15_2_Rel1/bin:$PATH"
cmake -S . -B build -G Ninja && cmake --build build
```

Nahrání: `~/.pico-sdk/picotool/2.3.1/picotool/picotool.exe load -x build/<x>.elf --ser A2B45BF3FCC5DE2A -f`
(na USB je i PicoROM, bez `--ser` picotool odmítne; sériové číslo = ID desky Pico na DPI-1L).

## Bezpečnost sběrnice (dodržovat v každém kroku)

- Dokud krok výslovně netestuje výstup, firmware na GP0–22 nesahá nebo je nastaví jako vstupy bez pull rezistorů.
- RDY, /INT0 nebo /HOLD a /RTL jsou open-drain: OUT=0, mění se jen směr. Nikdy je nebudit do H.
- D0–D7 budit jen během vlastního /IOR (nebo /INTA) a jen při /RES=H.
- Testovací ROM pro Z80: `OUT (C),A` s B=0 (PicoROM vidí A10), nepsat na 00h (vypne BOOT ROM), 63h (MAP RAM-1V)
  ani do 60h (ZRD-1V nese Martinův CP/M disk).

## Git

Commity jen lokálně, push na GitHub jen na výslovný pokyn.
