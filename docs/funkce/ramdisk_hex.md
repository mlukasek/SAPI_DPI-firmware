# Obsah RAM disku na web a z webu, Intel HEX (2026-10-17)

Obsah RAM disku jde stáhnout do PC a nahrát zpět jako **Intel HEX** nebo jako binární obraz. Funguje to
s emulovaným RAM diskem (ZRD-1V / ZRMD-1 z obrazu na SD) i s fyzickou ZRD-1V v rámu. Přenos jde přes web (stránka
Disks & tape) nebo přes konzoli jako soubor na SD kartě. Kód je v `common/rdhex.c`, pro fyzickou kartu
`common/zrdhw.c` ([zrd_bm.md](zrd_bm.md)).

## Formát

Stejný jako zálohy fyzické karty a autorovy 4MB obrazy (například `SAPI_CPM_Martin_2019-10-07.hex`, 10 093 645 B):

```
:020000040000FA                         04: horních 16 bitů adresy, na začátku každých 64 KB
:20000000D521BF00CD...                  00: 32 bajtů dat na řádek
...
:00000001FF                             01: konec
```

- Řádky končí CR LF. 4 MB je 131 072 datových řádků a 64 záznamů 04, celkem 10 093 645 B. Délka je předem
  známá, prohlížeč proto ukazuje průběh.
- **Při nahrávání** se zapíšou jen bajty, které soubor obsahuje, na jejich adresy. Zbytek RAM disku zůstane.
  - Čtou se i záznamy 02 (segment) a řádky libovolné délky. Záznamy 03 a 05 se přeskočí, prázdné řádky a text
    bez `:` také.
  - Chybný součet, záznam za koncem RAM disku nebo nečitelný řádek zastaví nahrávání s číslem řádku. Co bylo
    před ním, už je zapsané.
- **Binární obraz** (`.bin`) jde od adresy 000000 bajt po bajtu. Delší než RAM disk se nepřijme.

## Emulovaný RAM disk

Bajty se berou z RAM disku tak, jak ho vidí Z80. Bloky v cache mají přednost před obrazem na SD kartě, včetně
změn, které na kartu ještě nedošly. Nic se proto nemusí předem zapisovat (`ramdisk_read`, `ramdisk_write`
v `common/ramdisk.c`). Nahrávání zapisuje do bloku v cache, když tam je, jinak rovnou do obrazu. Na konci přenosu
se všechno zapíše na SD (`ramdisk_flush`).

**Web** (Disks & tape, karta RAM disku):
- **Download HEX**, **Download BIN** stáhnou obsah do PC. Jméno je podle obrazu, např. `RD60.HEX`.
- **Upload** nahraje soubor z PC: `.hex` jako Intel HEX, jinak binárně. Před nahráním se zeptá.

**API:** `GET /api/v1/ramdisk[?format=bin]`, `PUT /api/v1/ramdisk[?format=bin]` (tělo = soubor, potřebuje
Content-Length). Odpověď je `{"ok":true,"bytes":…,"records":…,"from":"000000","to":"3FFFFF","ms":…,"crc":…}`
(CRC32 přijatého souboru, stránka ho porovná se svým, [web.md](web.md)), chyba
`{"error":"line 2: wrong checksum"}`.

**Konzole** (soubory na SD kartě; `.hex` = Intel HEX, jinak binárně), když emulace sedí na portu fyzické karty
(`[bus] zrd_port`, výchozí 60h, fyzická karta je tedy venku):
- `ramdisk save [soubor]` uloží celý RAM disk. Bez jména je to `/ZRMD/RDnnn.HEX` s prvním volným číslem.
- `ramdisk load <soubor>` nahraje soubor do RAM disku.
- `ramdisk verify <soubor>` porovná. Výsledek je „the same“, nebo počet rozdílných bajtů a adresa prvního z nich.
- `ramdisk stop` úlohu zastaví. Nedokončený `save` soubor smaže.

Úlohy běží po kouscích v hlavní smyčce (4 × 512 B za průchod), karty a konzole jedou dál. `ramdisk` ukazuje
průběh (`job`) a poslední výsledek (`last job`), výsledek jde i do `LOG.TXT`. Přenosy se vylučují, naráz běží jen
jeden (web nebo konzole).

Na SAPI by RAM disk během nahrávání neměl nikdo používat: CP/M by viděl napůl nový obsah. Po nahrání nového
systému je nejjistější reset SAPI.

## Fyzická ZRD-1V v rámu

Přenos jde přes soubor na SD kartě. DPI kartu čte a zapisuje jako bus master po 4 KB (v relacích po 512 B), mezi
tím běží Z80 ([zrd_bm.md](zrd_bm.md)).
- Karta se jmenuje podle `[bench]` na jejím portu (ZRD-1V nebo ZRMD-1), na webu i v konzoli a logu.
- **Save**, **Load**, **Verify** pracují se souborem v `/ZRMD` na SD kartě (jako `ramdisk save|load|verify`).
- **Download HEX** spustí `ramdisk save ZRMD/<karta>-RRRRMMDD-HHMM.HEX` (`ZRD-…` nebo `ZRMD-…`), počká na konec
  úlohy a soubor stáhne.
- **Upload** nahraje soubor do `/ZRMD` a spustí `ramdisk load`, které každé 4 KB přečte zpět a porovná.
- V konzoli totéž: `ramdisk save|load|verify`, a navíc rozsah adres.

Soubor v `/ZRMD` po stažení zůstává jako záloha (Martin 2026-10-17). Ověřeno týž den s fyzickou kartou v rámu:
Download HEX (`ZRD-20261017-1615.HEX`), `verify` proti němu 0 rozdílů za 13 s.

## Výsledek úlohy

- Na kartě RAM disku (Disks & tape) je řádek **last job**: zeleně v pořádku, **červeně**, když úloha skončila
  chybou nebo porovnání našlo rozdíly. V konzoli `ramdisk` stejně barevně.
- Když úloha doběhne, web ukáže **toast**: zelený zmizí sám, červený zůstane, dokud na něj neklikneš. Funguje to,
  když je otevřená stránka Disks & tape (ta se obnovuje sama).
- Výsledek jde do `/DPI/LOG.TXT` (Configuration → log): `ZRD-1V: …` u fyzické karty, `RAM disk: …` u emulované.
- Load fyzické karty ověřuje sám (každé 4 KB přečte zpět), při neshodě se zastaví s „read back differs“.

## Změřeno (2026-10-17, emulovaný RAM disk 4 MB, Wi-Fi −52 dBm)

| Přenos | Čas |
|---|---|
| web: stažení HEX (10 MB) | 11 s |
| web: stažení BIN (4 MB) | 5 s |
| web: nahrání HEX | 19 s |
| web: nahrání BIN | 5,7 s |
| konzole: `ramdisk save` HEX na SD | 27 s |
| konzole: `ramdisk load` HEX ze SD | 23 s |
| konzole: `ramdisk load` BIN ze SD | 12,5 s |

Ověřeno:
- Stažený HEX má platné součty a obsahem se shoduje se staženým BIN. Formát i délka jsou stejné jako u vzorového
  obrazu.
- Soubor uložený `ramdisk save` je shodný se staženým z webu.
- Nahrání zpět obsah nezmění. Změna dvou záznamů (jeden blok v cache, druhý jen v obrazu) se projevila přesně
  a šla vrátit.
- Chybný součet, záznam za koncem a příliš dlouhý BIN se odmítnou s důvodem.
- `verify` proti jinému obrazu najde rozdíly, `stop` uložení přeruší a soubor smaže.
- CP/M po všech přenosech běží.

## Paměť

Modul `rdhex` má staticky asi 1,7 KB: řádek parseru 528 B, soubor úlohy, buffer 512 B. Aby to nešlo z haldy,
zmenšil se záznam `bus log` ze 4 na 1 KB ([pamet.md](pamet.md)).
