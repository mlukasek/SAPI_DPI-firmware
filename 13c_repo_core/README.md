# Krok 13c: jádro Repository API (`common/repo`), zatím bez SD

Protokol Repository API podle [docs/unicard.md](../docs/unicard.md) na portech **B0h** (příkaz a stav) a **B1h** (data),
postavený na rámci `devio` z kroku 13b. Soubory a adresáře přijdou v kroku 13d.

## Jak to funguje

Malý stavový automat (`common/repo.c`):

- **OUT B0h (příkaz):** příkaz se buď hned dokončí, nebo chce parametry (fáze PARAMRQ), nebo připraví výstup (DOUTRQ).
- **OUT B1h (data):** jeden bajt parametru. Formát `B` je bajt, `S` je řetězec ukončený libovolným bajtem < 20h. Poslední
  parametr příkaz spustí.
- **IN B1h:** další bajt výstupu. Po posledním se fáze vrátí na DONE.
- **IN B0h:** 4 stavové bajty (hlavní, příkaz, počet nebo kód chyby, výsledek FatFs), pak 00. Každý zápis příkazu
  a každý přístup na data ukazatel stavu vrátí na začátek.

Hotové příkazy:

| Kód | Příkaz | Poznámka |
|---|---|---|
| 00 | RESET | |
| 01 | ASCII | bez účinku |
| 02 | SHASCII | chyba 1 (Sharp) |
| 03 | STSR | |
| 04 | STORNO | |
| 05 | REV | `DPI-1L v0.1` |
| 06 | REVD | `00 01 'D' 01` |
| 07 | BOOT | reset SAPI přes /RTL (jádro 0) |
| 11 | INTCALLER | `00` |
| 60–63 | RTC | hodiny AON v RP2350, výchozí 1. 1. 1980 |
| 95 | INFO | podle MZPico |

Chybové kódy v bajtu 2 jsou podle MZPico. Obsluhy běží na jádru 1. Konzole DPI volá stejný automat (`repo_in`,
`repo_out`) a od jádra 1 ji odděluje spinlock.

## Zajímavá místa v kódu

- `want_params("BBB")`: formát parametrů jako v originálu Unicardu. Volné místo v bufferu je 255 minus jeden bajt
  za každý ukončovací znak řetězce.
- RTC přes `aon_timer_get_time_calendar` a `aon_timer_set_time_calendar` (`struct tm`, roky od 1900). Na SAPI jde
  den, měsíc a rok − 1980.
- Testovací ROM `z80/repotest.asm` nepotřebuje RAM ani zásobník. Tabulku příkazů čte přes HL a výsledky zapisuje na
  BFh, kde je zachytí sniffer.

## Výsledky (2026-10-15)

- **Konzole:** všechny příkazy podle očekávání. Neplatné datum 31. 2. vrátí chybu 2, čtení za koncem výstupu
  vrátí 00 a chybu 4.
- **Z80 (`repotest.bin`):** 78 bajtů na BFh přesně podle tabulky (REVD `00 01 44 01`, REV `DPI-1L v0.1`,
  RTC 15. 10. 2026 12:34:56 zpět, chyby 1 u SHASCII a 7Fh). Všech 78 čtení obsloužilo jádro 1, watchdog 0×.

## Příkazy konzole

```
repo <cmd> [p ...]   příkaz, parametry (hex bajty nebo "text"), 4 stavové bajty, výstup
rin 0|1 [n]          surová čtení: 0 = stav, 1 = data
rout 0|1 <hex>       surový zápis: 0 = příkaz, 1 = data
log [clear]          co Z80 zapsal na BFh (repotest.bin)
status, stats        počítadla rámce, čtení a zápisy na portech za 1 s
pins, rtl            piny sběrnice, reset SAPI
```
