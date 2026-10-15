# Krok 11: zápis do ZRD-1V (bus master), z microSD a z PC

JP1/JP2 v BM, JP3 na ARB-1C v AEN. Konzole na USB (COM14), navíc ke kroku 10:

| Příkaz | Co dělá |
|---|---|
| `zrdtest [addr]` | jedna stránka: vzory zapsat a ověřit, originál vrátit (výchozí 3FFF00h) |
| `zrdload <file> [kb]` | obraz 4 MB ze SD do RAM disku, každý úsek ověřen |
| `zrdput <addr> <hex> <sum>` | zápis až 256 B pro program na PC, ověření, odpověď `OK addr` nebo `ERR …` |
| `echo on/off` | echo konzole (skript ho vypíná) |

Na PC (`tools/zrd.py`, COM14 nesmí mít otevřený Tera Term):

```sh
python tools/zrd.py dump zaloha.bin                    # celé 4 MB do PC
python tools/zrd.py load obraz.bin --addr 0            # .bin do RAM disku od adresy
python tools/zrd.py hex program.hex --offset 0         # Intel HEX (záznamy 00, 01, 02, 04)
python tools/zrd.py compare a.bin b.bin                # porovnání obrazů, systém a adresář CP/M
```

## Co je tu nového

- `zrd_write()` v `common/zrd.c` sdílí relaci se čtením: stránky po 256 B, obnovení 61h–63h pro Z80,
  čekání, až Z80 na RAM disk 20 ms nesáhne.
- Každý zápis se hned přečte zpět a porovná.
- Řádkový protokol pro PC: příkaz s daty v hexu a kontrolním součtem, jednoznačná odpověď, skript chybné kusy
  posílá znovu.
- Konzole: delší řádek (640 znaků), vypínatelné echo, zpracování všech čekajících znaků najednou.

## Výsledky (2026-10-15)

- `zrdtest` PASSED, `zrdload` 4 MB za 16,2 s, z PC asi 50 KB/s, disk po všech testech shodný se zálohou.
- **Před nahráním jiného obrazu, než se kterým CP/M běží, a po něm resetovat SAPI** (`rtl`): CP/M má v paměti
  adresář a mapu bloků.
