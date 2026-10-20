# Repository API (Unicard) na B0h/B1h

Protokol je popsaný v [unicard.md](../unicard.md), tady je implementace v DPI.

## Jádro protokolu (`common/repo`)

Protokol Repository API podle [docs/unicard.md](../unicard.md) na portech **B0h** (příkaz a stav) a **B1h** (data),
postavený na rámci [devio](devio.md). Soubory a adresáře jsou v další části.

### Jak to funguje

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
| 05 | REV | `DPI-1L v0.4.0` (DPI-1: `DPI-1 v0.4.0`), 0Dh na konci |
| 06 | REVD | `00 03 'D' 01`: major, minor, 'D', deska (bit 0: 1 = DPI-1L, 0 = DPI-1); třetí číslo verze jen v REV |
| 07 | BOOT | reset SAPI přes /RTL (jádro 0) |
| 11 | INTCALLER | `00` |
| 60–63 | RTC | hodiny AON v RP2350, výchozí 1. 1. 1980 |
| 95 | INFO | podle MZPico |

Chybové kódy v bajtu 2 jsou podle MZPico. Obsluhy běží na jádru 1. Konzole DPI volá stejný automat (`repo_in`,
`repo_out`) a od jádra 1 ji odděluje spinlock.

### Zajímavá místa v kódu

- `want_params("BBB")`: formát parametrů jako v originálu Unicardu. Volné místo v bufferu je 255 minus jeden bajt
  za každý ukončovací znak řetězce.
- RTC přes `aon_timer_get_time_calendar` a `aon_timer_set_time_calendar` (`struct tm`, roky od 1900). Na SAPI jde
  den, měsíc a rok − 1980.
- Testovací ROM `z80/repotest.asm` nepotřebuje RAM ani zásobník. Tabulku příkazů čte přes HL a výsledky zapisuje na
  BFh, kde je zachytí sniffer.

### Výsledky (2026-10-15)

- **Konzole:** všechny příkazy podle očekávání. Neplatné datum 31. 2. vrátí chybu 2, čtení za koncem výstupu
  vrátí 00 a chybu 4.
- **Z80 (`repotest.bin`):** 78 bajtů na BFh přesně podle tabulky (REVD `00 01 44 01`, REV `DPI-1L v0.1`,
  RTC 15. 10. 2026 12:34:56 zpět, chyby 1 u SHASCII a 7Fh). Všech 78 čtení obsloužilo jádro 1, watchdog 0×.

### Příkazy konzole

```
repo <cmd> [p ...]   příkaz, parametry (hex bajty nebo "text"), 4 stavové bajty, výstup
rin 0|1 [n]          surová čtení: 0 = stav, 1 = data
rout 0|1 <hex>       surový zápis: 0 = příkaz, 1 = data
log [clear]          co Z80 zapsal na BFh (repotest.bin)
status, stats        počítadla rámce, čtení a zápisy na portech za 1 s
pins, rtl            piny sběrnice, reset SAPI
```

## Soubory a adresáře na microSD (`common/repo_fs`)

Repository API (B0h/B1h) pracuje se soubory a adresáři na microSD. Popis protokolu je v
[docs/unicard.md](../unicard.md).

### Jak to funguje

```
Z80 ─OUT/IN─► jádro 1 (common/repo.c)          jádro 0 (common/repo_fs.c, FatFs)
              stav, parametry, výstup
              bajty souboru ve stránce 4 KB ◄──► stránka: zapsat změny, načíst jinou
              příkaz pro SD ──── požadavek ────► OPEN, READDIR, CHDIR, RENAME …
              další přístup Z80 čeká (RDY)  ◄─── výsledek
```

- **FatFs vlastní jen jádro 0.** Jádro 1 mu pošle požadavek. Další čtení Z80 počká ve WAIT, zápisy se zařadí do fronty.
- **Při zápisu do fronty jádro 1 zastaví Z80** (`devio_hold`: RDY přes `pio_sm_exec`). Zápisy nemají WAIT, takže
  bez toho by `OTIR` přes hranici stránky frontu přeplnilo.
- **Bajty souboru** čte a zapisuje jádro 1 ze sdílené stránky 4 KB (`repo_file` v `repo_fs.h`). Mimo stránku požádá
  jádro 0, aby zapsalo změny a načetlo jinou stránku. SEEK, TELL a SIZE vyřídí jádro 1 samo.
- **Jména** jsou pro Z80 v KOI-8čs2 (`common/koi8.c`, tabulka ze SAPIemu). Co v KOI-8čs2 není, dostane rozumnou
  ASCII podobu nebo `_`. Takto převedené jméno DPI v adresáři zase najde (`look_up`).
- **Tajné soubory:**
  - `/DPI/SECRET.INI` a starý `/DPI.INI` v kořeni karty Repository API nevypíše, neotevře, nepřejmenuje ani nesmaže.
    Ohlásí je jako neexistující.
  - Složku `/DPI` nejde smazat ani přejmenovat.
- **Opravy oproti originálu Unicard:**
  - SEEK opravdu posune pozici;
  - OPEN zavře předchozí soubor;
  - zápis za 4 KB funguje i bez FA_READ, protože soubor se otevírá vždy i pro čtení;
  - zápis do souboru otevřeného jen pro čtení vrátí chybu 4;
  - LFN je v záznamu FILINFO.
- CHMOD a UTIME vrací chybu 1, protože knihovna FatFs má `FF_USE_CHMOD 0`.
- FatFs R0.15 nevrací `.` ani `..`.

### Zajímavá místa v kódu

- `repo_in` v `common/repo.c`: když žádost odešla k jádru 0, smyčka čeká a pak čte znovu (`retry`). Na jádru 0 (konzole)
  si práci udělá samo přes `repo_service()`.
- `devio_hold` v `common/devio.c`: RDY se stáhne instrukcí vloženou do běžícího automatu PIO (`pio_sm_exec`).
- **Statické buffery** v `repo_fs.c`. Zásobník jádra 0 má jen 2 KB a hned pod ním je zásobník jádra 1. Buffery cest
  na zásobníku ho přetekly a jádro 1 pak spadlo do HardFault. Našel to Debug Probe (`docs/mereni.md`).

### Výsledky (2026-10-15, `docs/mereni.md`)

| Zkouška | Výsledek |
|---|---|
| konzole: adresáře, převod a dohledání jmen, MKDIR, RENAME, UNLINK, NEXT, skryté soubory | vše podle očekávání |
| konzole: `rbig 64` (64 KB tam a zpět, SEEK, TRUNC, připsání) | PASSED, zápis 89 ms, čtení 86 ms |
| Z80 `repotest.bin`: adresáře, STAT jmen v KOI-8čs2, soubory, 8 KB tam a zpět | 0 chyb, watchdog 0× |
| RDY (Saleae) | medián 1,34 µs, práce s kartou 1,3–8,1 ms |

### Příkazy konzole

```
repo <cmd> [p ...]   příkaz, parametry (hex bajty nebo "text" i s mezerami), stav, výstup
rdir [cesta]         READDIR, záznamy rozepsané
rlist [cesta]        FILELIST
rget <cesta>         přečte soubor přes protokol
rput <cesta> <text>  zapíše soubor
rbig <cesta> [kb]    test zápisu, čtení, SEEK, TELL, SIZE, TRUNC (výchozí 64 KB)
fixture              vytvoří /DPITEST s jmény pro testy
rin 0|1 [n], rout 0|1 <hex>, log [clear], status, stats, pins, rtl
```

Česká jména v konzoli: terminál posílá UTF-8, konzole ho převede do KOI-8čs2 jako program na SAPI. Výstup
`tools/dpi_console.py` ve Windows potřebuje `PYTHONIOENCODING=utf-8`.

## Jména bez diakritiky (2026-10-15)

Příkazový řádek CP/M je jen 7bitový (BDOS 2.2 funkce 10 dělá `AND 7FH`), česká jména tedy z CP/M napsat nejdou.
`look_up` proto zkouší postupně: přesné jméno, jméno v KOI-8čs2 bez ohledu na velikost písmen, a nakonec **jméno bez
diakritiky** (`koi8_plain`: ž → Z, á → A, Ł → L). Poslední krok jen:
- pro jméno celé v ASCII (jméno s diakritikou se myslí přesně tak: nový `žaba.txt` nesmí přepsat `žába.txt`);
- když pasuje jediný soubor. Víc shod = FatFs 6 (FR_INVALID_NAME), `DPI.COM` píše „invalid or ambiguous name“.

`DPI GET ZABA.TXT` tak najde `žába.txt`. Platí to i pro zápis: `DPI PUT ZABA.TXT` přepíše `žába.txt` (stejně jako
`README.TXT` přepíše `readme.txt`).
