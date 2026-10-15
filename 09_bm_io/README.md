# Krok 9: první cykly bus masteru (fáze 2)

JP1/JP2 na DPI-1L v BM, JP3 na ARB-1C v AEN. Konzole na USB (COM14):

| Příkaz | Co dělá |
|---|---|
| `bmout <p> <d> [n]` | n zápisů d na port p (hex) jako bus master, kontrola snifferem |
| `bmin <p> [n]` | n čtení portu p, histogram hodnot |
| `bmtest [n]` | n relací (výchozí 1 000): zápis čítače na B1h, čtení stavu DSM-1V 11h, kontrola |
| `pins`, `snoop`, `snoopw`, `stats`, `rtl` | jako dříve |

## Co je tu nového

- **`common/`:** společné moduly fáze 2 jako knihovna CMake (INTERFACE). Krok ji připojí přes
  `add_subdirectory(../common common)` a `target_link_libraries(... dpi_common)`. Obsahuje:
  - `dpi_bus` a `sniffer` (dosud kopírované);
  - `console` (řádková konzole z `main.c` předchozích kroků);
  - `bm` (bus master).
- **`common/bm.c`:**
  - `bm_begin()`: kontroly (SAPI běží, /HLDA = 1), /HOLD, čekání na /HLDA, strobe jako výstupy v H, adresy;
  - `bm_out()` / `bm_in()`: cyklus jako Z80 na 4 MHz (adresa 100 ns předem, strobe 600 ns, data na konci strobe);
  - `bm_end()`: všechno zpět na vstupy, teprve pak /HOLD.

  Bit-bang z ARM, z RAM, s vypnutými přerušeními, prodlevy čítačem DWT.
- **`dpi_bus_sapi_running()`:** /RES nestačí (při vypnutí po 4,5 ms plave a čte 1). „Běží“ = /RES = 1, GP19 nebo RDY
  v H (pull-upy 1k na JPR-1V), /IOR a /IOW ne obě v L, a to nepřetržitě 200 ms (časovač každou 1 ms).

## Výsledky (2026-10-15, podrobně v `docs/mereni.md`)

- `bmtest 300` PASSED, stav DSM-1V 7Fh, CP/M běží dál.
- Strobe 680–696 ns, data na sběrnici správně, žádný paměťový cyklus Z80 během /HLDA.

Rozbor záznamu: `tools/bm_timing.py` (kanály 13 /HOLD a 14 /HLDA na DKS-1).
