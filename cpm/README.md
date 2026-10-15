# Programy pro CP/M na SAPI-1

## `DPI.COM`: soubory na SD kartě DPI-1L z CP/M

Klient Repository API (porty B0h/B1h, [docs/unicard.md](../docs/unicard.md)), napsaný v C pro z88dk.

```
DPI INFO                     karta, verze, aktuální adresář, volné místo
DPI DIR [cesta]              výpis adresáře (FILELIST)
DPI CD cesta     DPI PWD     změna a výpis adresáře na SD
DPI GET sd [cpm]             SD -> CP/M (jméno pro CP/M: ASCII 8.3 z jména na SD)
DPI PUT cpm [sd]             CP/M -> SD (celé 128bajtové záznamy, jak je CP/M drží)
DPI DEL sd   DPI REN a b   DPI MD adresář
DPI SDCARD [PC|SAPI]         kde je SD karta; do PC jako USB disk; zpět pro SAPI (krok 16, SDCARD B0h)
```

- Jména na SD jsou v KOI-8čs2 (znaková sada SAPI). `DIR` je ukazuje česky.
- **CCP převede příkazový řádek na velká písmena.** Soubory, které CP/M vytvoří na SD, mají proto velká jména.
  FAT na velikosti písmen při hledání nezáleží.
- **Česká písmena v příkazu z COM17 nedojdou.** BIOS ECMON čte znaky z DSM-1V s `ANI 7FH`, takže ž (DAh) se změní
  na Z. Z klávesnice AND-1V zatím nevyzkoušeno.
- GET zjistí velikost (SIZE) a přenese přesně tolik bajtů. CP/M soubor pak končí na hranici 128 B.

## Překlad

```sh
export ZCCCFG=E:/SAPI_GIT/Tools/z88dk/lib/config
export PATH="/e/SAPI_GIT/Tools/z88dk/bin:$PATH"
zcc +cpm -O2 -o dpi.com dpi.c                                       # DPI.COM, asi 11 KB
E:/SAPI_GIT/Tools/pasmo-0.5.3/pasmo.exe hello.asm hello.com         # nejmenší test přenosu
```

`.com` se do gitu nedávají (`.gitignore`), vznikají překladem.

## Jak dostat program do SAPI (XMODEM)

1. Na RAM disku musí být `DOCPM10.COM`. Je na obrazu `ZRMD/SAPI_CPM_Martin_2019-10-07.bin`. Do ZRD-1V se nahraje
   firmwarem kroku `11_zrd_write` (tag `kroky-01-21`, bus master zatím není v hlavním firmwaru):
   `zrdload ZRMD/SAPI_CPM_Martin_2019-10-07.bin`. Bad Apple je zálohovaný v
   `ZRMD/ZRD000.BIN`.
2. Konzole CP/M na COM17: `python tools/load.py --reset serial`.
3. `python tools/xmodem_send.py cpm/dpi.com DPI.COM [--run]`. Napíše `DOCPM10 DPI.COM` a pošle soubor
   (součet, 128 B, 9 600 Bd, asi 1,2 KB/s).
4. Příkazy CP/M z PC: `python tools/cpm_run.py "DPI INFO" "DPI DIR"`. Česká písmena píše jako KOI-8čs2.

Pasti XMODEM přes `DOCPM10`:
- `DOCPM10` vypisuje stav na stejnou linku a mezitím nečte UART. Paket poslaný během výpisu přijde o bajty, proto
  vysílač před každým paketem čeká, až linka 50 ms mlčí.
- Text „Cekam paket“ obsahuje „C“: CRC se proto přijímá jen s `--crc`. `DOCPM10` začíná NAK, tedy součtem.
- Po neúspěchu se `DOCPM10` zeptá „K - konec, O - opakování“.
