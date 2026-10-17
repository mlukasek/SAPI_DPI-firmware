# Tiskárna LST: (2026-10-17)

DPI zachytí, co SAPI tiskne, a uloží každou tiskovou úlohu jako soubor na SD kartu. Volitelně ji zároveň posílá
živě do PC (TCP, telnet nebo druhý USB COM port). Kód: `common/printer.c`, nastavení `[printer]` v `DPI.INI`,
v konzoli příkaz `printer`.

## Jak ECMON tiskne

Ovladač LST: v ECMONu (`SAPI-karty/ZRMD-1/SRC/ECMONM.MAC`, „CENTRONIX“) používá porty karty JPR: `P0 EQU 1`,
`P1 EQU 2`, `P2 EQU 3`.

```
lst1:   OUT  P2         ; znak na port 03h
LST05:  IN   P2         ; stav tiskárny
        RLC
        RC              ; bit 7 = 1: tiskárna není připojená, konec (znak zahozen)
        RLC
        JC   LST05      ; bit 6 = 1: busy, čekat
        MVI  A,1
        OUT  P1         ; strobe: 02h <- 1
        MVI  A,3
        OUT  P1         ;         02h <- 3
        RET
```

LST: je na tiskárně, když je v IOBYTE nastaveno LPT (ECMON `INITIO 10010101B`). Porty 01h–03h obsluhuje
**fyzická JPR-1V** (záchytné registry 3212, konektor K2, `SAPIemu/docs/desky/JPR-1V.md`). DPI na ně nesmí
odpovídat, jen **poslouchá**, co na port 03h zapisuje Z80. Bez připojené tiskárny čte JPR-1V bit 7 = 1, ECMON znak
po zápisu zahodí a nic nečeká. Znak je ale na portu 03h vždy, takže ho DPI zachytí, i když žádná tiskárna není.

Ověřeno 2026-10-17 na SAPI (JPR-1V, CP/M z emulovaného RAM disku, konzole na DSM-1 přes COM18): ^P, `DIR`, ^P.
DPI zachytilo celý výpis (2218 B), soubor na SD a data na TCP 9100 jsou shodná bajt po bajtu, CP/M nevisel.

## Nastavení

```ini
[printer]               ; tiskárna LST: odposlouchaná na portu JPR
port=03h                ; port, na který Z80 zapisuje znaky; off = bez zachytávání (výchozí)
file=1                  ; úlohy do /PRINT na SD kartě (0 = jen živě)
pause=5                 ; po kolika sekundách bez znaku úloha končí
charset=utf-8           ; soubor v UTF-8 (z KOI-8čs2); raw = bajty, jak přišly
line=raw:9100           ; živě do PC: usb | telnet:<port> | raw:<port> | usb,raw:9100 | none (výchozí)
line_charset=utf-8      ; převod na straně telnetu (jako u DSM-1), raw a USB jdou vždy bajt po bajtu
```

- **Úloha** jsou bajty až do pauzy (`pause`). Každá je soubor `/PRINT/LST-RRRRMMDD-HHMMSS.TXT` podle času začátku.
  Složka `/PRINT` vznikne sama. Soubor se zapisuje průběžně (jednou za sekundu `f_sync`), restart DPI ztratí nejvýš
  poslední sekundu.
- **UTF-8:** bajty C0h–FFh se převedou z KOI-8čs2 na česká písmena (`common/koi8.c`), 80h–BFh na `_`, bajt 00h
  (výplň pro tiskárnu) se vynechá. CR LF z CP/M zůstává, soubor se ve Windows čte dobře.
- **Živě:** `line=` je stejná hodnota jako u linek DSM-1 a DSP-1 (`common/serline.c`), tiskárna je pak vidět
  i v `lines`. Na PC stačí `nc dpi.local 9100` (nebo PuTTY Raw, port 9100), výstup jde i do síťové tiskárny,
  která rozumí textu na portu 9100. Co přijde zpět, DPI zahodí.
- Půjčení SD karty do PC (`sd pc`) úlohu zavře. Zbytek úlohy jde jen živě a další úloha už zase do souboru.

## Konzole

| Příkaz | Co dělá |
|---|---|
| `printer` | stav: port, právě tiskne / čeká, počet úloh a bajtů od startu, poslední soubor, živá linka |
| `printer on [port]` | zapnout zachytávání (výchozí 03h) do restartu, bez úpravy `DPI.INI` |
| `printer off` | vypnout do restartu |
| `bus log port 03` (expert) | syrový záznam zápisů na libovolný port (4 KB), `bus log` ho vypíše |

Úlohy jsou na webu na stránce Files ve složce `/PRINT` (stáhnout, smazat).

## Paměť

Kruh mezi jádry má 1 KB. Z80 v ECMONu tiskne nejvýš asi 20 kB/s, takže kruh vydrží 50 ms zastavené hlavní smyčky.
Víc statické RAM si tiskárna nebere schválně, protože statická RAM ubírá z haldy. Halda má 15 KB a berou si z ní
FatFs (dlouhá jména, 512 B na každé otevření) a každý TCP server linky (2 KB, `tcpser`). Při prvním pokusu
s kruhem 4 KB a linkou `raw:9100` halda došla. FatFs pak hlásil `FR_NOT_ENOUGH_CORE` (17), firmware to vypsal
jako chybějící `SECRET.INI` a `LOG.TXT` a Wi-Fi se nepřipojila. Volnou haldu ukazuje `dpi` po `expert` (řádek
`heap`, červeně pod 2 KB).

## Co dál

- Tiskárna na skutečném konektoru K2 JPR-1V by tiskla zároveň, DPI do toho nezasahuje.
- Tisk z jiných systémů (MIKOS, JPR-1 s porty v paměti) by potřeboval jiný způsob odposlechu: zápisy do paměti
  DPI nevidí.
- Převod pro grafické tiskárny (ESC sekvence) ani stránkování se nedělá, soubor obsahuje přesně to, co poslal Z80.
