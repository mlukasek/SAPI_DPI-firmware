# Krok 6: režim BM, část 1: /HOLD a /HLDA (bez buzení sběrnice)

JP1/JP2 na DPI-1L v poloze BM (2–3), JP3 na ARB-1C v poloze AEN. Konzole na USB (COM14):

| Příkaz | Co dělá |
|---|---|
| `hold [us]` | vezme sběrnici na us mikrosekund (výchozí 10, nejvýš 500), vypíše časy a piny |
| `holdtest [n] [us]` | n žádostí (výchozí 1 000), statistika, kontrola, že SAPI běží dál |
| `pins`, `stats`, `rtl` | jako v předchozích krocích |

## Jak to funguje (`bm_hold.c`)

1. Kontrola /RES = 1 a /HLDA = 1 (pravidla BM 8 a 1 z `navrh.md`). Při /HLDA = 0 má sběrnici jiný master.
2. /HOLD stáhnout (open-drain, Z80 /BUSRQ) a čekat na /HLDA = 0 (Z80 /BUSAK), s časovým limitem 2 ms.
3. Sběrnici držet (zatím jen čekat), nejvýš 500 µs (pravidlo 5).
4. /HOLD pustit a počkat, až /HLDA zase stoupne.

- Celé je to s vypnutými přerušeními (`save_and_disable_interrupts`), aby nic držení neprodloužilo.
- **Čítač taktů DWT CYCCNT** jádra Cortex-M33 měří s rozlišením 6,67 ns. Musí se zapnout přes DEMCR.TRCENA
  a DWT_CTRL.CYCCNTENA.
- **`__not_in_flash_func`:** funkce běží z RAM. Z flash přes XIP cache byl první běh pomalejší.

## Výsledky (2026-10-15, podrobně v `docs/mereni.md` a `docs/casovani.md`)

- /HOLD → /HLDA 373–1 633 ns, uvolnění 326–386 ns. 1 200 žádostí bez chyby, ECMON běží dál.
- Během držení jsou /IOR a /IOW v H a adresy i data plavou, sběrnici nikdo nebudí.
