# Programy pro CP/M na SAPI-1

## `DPI.COM`: soubory na SD kartě DPI-1L z CP/M

Klient Repository API (porty B0h/B1h, [docs/unicard.md](../docs/unicard.md)), napsaný v C pro z88dk.

```
DPI INFO                     karta, verze, aktuální adresář, volné místo, Wi-Fi (IP, jméno, signál), verze DPI.COM
DPI DIR [cesta]              výpis adresáře (FILELIST)
DPI CD cesta     DPI PWD     změna a výpis adresáře na SD
DPI GET sd [cpm]             SD -> CP/M (jméno pro CP/M: ASCII 8.3 z jména na SD)
DPI PUT cpm [sd]             CP/M -> SD (celé 128bajtové záznamy, jak je CP/M drží)
DPI DEL sd   DPI REN a b   DPI MD adresář
DPI SDCARD [PC|SAPI]         kde je SD karta; do PC jako USB disk; zpět pro SAPI (krok 16, SDCARD B0h;
                             zpět ne během zápisu z PC: „The PC is still writing“, zkusit znovu)
```

- Jména na SD jsou v KOI-8čs2 (znaková sada SAPI). `DIR` je ukazuje česky.
- Chyby píše textem s kódem, např. `GET: file not found (FatFs 4)`, `CD: path not found (FatFs 5)`.
- **CCP převede příkazový řádek na velká písmena.** Soubory, které CP/M vytvoří na SD, mají proto velká jména.
  FAT na velikosti písmen při hledání nezáleží.
- **Česká písmena na příkazovém řádku CP/M nedojdou nikdy,** ani z klávesnice AND-1V (Martin 2026-10-15): BDOS 2.2
  při čtení řádku (funkce 10) maskuje každý znak `AND 7FH`, takže ž (DAh) je Z (5Ah). Na sériové konzoli to dělá
  navíc i BIOS ECMONu (`DSMIN`, `ANI 7FH`). Proto DPI hledá jméno i bez diakritiky a velikosti písmen:
  `DPI GET ZABA.TXT` najde `žába.txt` (viz [docs/funkce/repository.md](../docs/funkce/repository.md)).
- GET zjistí velikost (SIZE) a přenese přesně tolik bajtů. CP/M soubor pak končí na hranici 128 B.
- **Data jdou v blocích po 128 B** (`INIR` / `OTIR` na B1h, od 2026-10-25). Dřív bajt po bajtu (`fputc(inp())`,
  ~4000 T na bajt) jen ~1 KB/s na kterýkoli disk; teď 40 KB na A: (ZRMD-1) za ~3 s, na B: (IDE) ~4 s, na D:
  (PMD32-SD) ~9 s, víc nedovolí zápis na disk (BIOS). DPI samo dá přes 30 KB/s (`tests/z80/rdbench.asm`).

## `SSTEST.COM`: test pro porovnání se SAPIemu

Vypíše svůj příkazový řádek, verzi BDOS a soubory jednotky jako `DIR`, čtyři na řádek, a jejich počet. Je to
program pro `tools/sapisync.py run`, kde je hned vidět, jestli jsou disky na železe a v emulátoru stejné
([docs/funkce/sapisync.md](../docs/funkce/sapisync.md)): `sstest`, `sstest d:`, `sstest b:*.com`.

## Překlad

```sh
export ZCCCFG=E:/SAPI_GIT/Tools/z88dk-nightly/lib/config       # z88dk-nightly (staré z88dk 2.4 mělo chyby, Martin ho smazal)
export PATH="/e/SAPI_GIT/Tools/z88dk-nightly/bin:$PATH"
zcc +cpm -O2 -o dpi.com dpi.c                                       # DPI.COM, asi 13 KB
E:/SAPI_GIT/Tools/pasmo-0.5.3/pasmo.exe hello.asm hello.com         # nejmenší test přenosu
E:/SAPI_GIT/Tools/pasmo-0.5.3/pasmo.exe sstest.asm sstest.com       # test pro tools/sapisync.py run
```

`DPI.COM` má vlastní verzi (`DPI_COM_VERSION` v `dpi.c`, 2026-12-04): firmware, se kterým přišel, „+“ = po tom
vydání. Ukáže ji nápověda (`DPI`) a `DPI INFO`. Při vydání se nastaví spolu s `DPI_VERSION`, `tools/release.py`
to kontroluje.

`.com` se do gitu nedávají (`.gitignore`), vznikají překladem.

## Jak dostat program do SAPI (XMODEM)

1. Na RAM disku musí být `DOCPM10.COM`. Je na obrazu `ZRMD/SAPI_CPM_Martin_2019-10-07.bin`. Do fyzické ZRD-1V se nahraje
   příkazem `ramdisk load ZRMD/SAPI_CPM_Martin_2019-10-07.bin` (bus master, emulace RAM disku na 60h vypnutá). Bad Apple je zálohovaný v
   `ZRMD/ZRD000.BIN`.
2. Konzole CP/M na sériové lince: `python tools/load.py --reset serial` (fyzická DSM-1V na COM17), nebo s
   `--com COM18` pro emulovanou DSM-1 na 10h (druhý USB port DPI). Ostatní nástroje pak s `--port COM18`.
3. `python tools/xmodem_send.py cpm/dpi.com DPI.COM [--run]`. Napíše `DOCPM10 DPI.COM` a pošle soubor
   (součet, 128 B, 9 600 Bd, asi 1,2 KB/s).
4. Příkazy CP/M z PC: `python tools/cpm_run.py "DPI INFO" "DPI DIR"`. Česká písmena píše jako KOI-8čs2.

Pasti XMODEM přes `DOCPM10`:
- `DOCPM10` vypisuje stav na stejnou linku a mezitím nečte UART. Paket poslaný během výpisu přijde o bajty, proto
  vysílač před každým paketem čeká, až linka 50 ms mlčí.
- Text „Cekam paket“ obsahuje „C“: CRC se proto přijímá jen s `--crc`. `DOCPM10` začíná NAK, tedy součtem.
- Po neúspěchu se `DOCPM10` zeptá „K - konec, O - opakování“.
