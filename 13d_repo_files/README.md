# Krok 13d: Repository API se SD kartou

Repository API (B0h/B1h) pracuje se soubory a adresáři na microSD. Popis protokolu je v
[docs/unicard.md](../docs/unicard.md).

## Jak to funguje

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
  - `/DPI/SECRET.INI` a dočasně `/DPI.INI` z kroku 12 Repository API nevypíše, neotevře, nepřejmenuje ani nesmaže.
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

## Zajímavá místa v kódu

- `repo_in` v `common/repo.c`: když žádost odešla k jádru 0, smyčka čeká a pak čte znovu (`retry`). Na jádru 0 (konzole)
  si práci udělá samo přes `repo_service()`.
- `devio_hold` v `common/devio.c`: RDY se stáhne instrukcí vloženou do běžícího automatu PIO (`pio_sm_exec`).
- **Statické buffery** v `repo_fs.c`. Zásobník jádra 0 má jen 2 KB a hned pod ním je zásobník jádra 1. Buffery cest
  na zásobníku ho přetekly a jádro 1 pak spadlo do HardFault. Našel to Debug Probe (`docs/mereni.md`).

## Výsledky (2026-10-15, `docs/mereni.md`)

| Zkouška | Výsledek |
|---|---|
| konzole: adresáře, převod a dohledání jmen, MKDIR, RENAME, UNLINK, NEXT, skryté soubory | vše podle očekávání |
| konzole: `rbig 64` (64 KB tam a zpět, SEEK, TRUNC, připsání) | PASSED, zápis 89 ms, čtení 86 ms |
| Z80 `repotest.bin`: adresáře, STAT jmen v KOI-8čs2, soubory, 8 KB tam a zpět | 0 chyb, watchdog 0× |
| RDY (Saleae) | medián 1,34 µs, práce s kartou 1,3–8,1 ms |

## Příkazy konzole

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
