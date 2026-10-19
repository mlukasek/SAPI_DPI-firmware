# Záloha a nahrání fyzické ZRD-1V (bus master)

DPI umí převzít sběrnici (/HOLD, /HLDA, propojky JP1/JP2 v BM) a samo číst a zapisovat skutečný RAM disk
**ZRD-1V** nebo **ZRMD-1** v rámu. Obsah 4 MB jde uložit na SD kartu a zpět, jako binární obraz nebo jako
**Intel HEX** ve stejném formátu jako obrazy autora (záznamy po 32 B, záznam 04 Extended Linear Address před každými
64 KB). Do PC se soubory dostanou přes SD kartu jako USB disk, nebo přímo po konzoli (`tools/zrd.py`).
Kód: `common/bm.c` (cykly sběrnice), `common/zrd.c` (registry karty), `common/zrdhw.c` (úlohy, soubory, konzole).

## Jak to jde dohromady s emulací karet

Rámec `devio` má D0–D7 a RDY v PIO a jádro 1 odpovídá Z80 na portech emulovaných karet. Relace bus masteru:

1. `bm_begin`: /HOLD, čeká se na /HLDA. Z80 je mimo sběrnici a žádný jeho cyklus nečeká na jádro 1.
2. `bm_bus_taken` (devio): jádro 1 se zastaví, D0–D7 přejdou z PIO na SIO.
3. Cykly DPI: adresa 61h–63h, pak data přes 60h po stránkách 256 B. **Jedna relace má nejvýš 512 B** (asi 0,6 ms),
   mezi relacemi Z80 běží 300 µs (`zrd.c`, od 2026-10-18): UART DSM-1V drží jeden znak (1,04 ms při 9600 Bd)
   a relace 4 KB (4,6 ms) ztrácely znaky z terminálu. Úloha `ramdisk` dál čte a zapisuje SD po 4 KB.
   **Od 2026-10-19 relace počká na tichou linku** (`common/bm_wait.c`): sniffer si všímá, kdy Z80 čte data UART karet
   DSM z `[bench]` (báze+2, kanál B +6) a kdy zapne RTS (bit 0 do báze+0, kanál B +4; DOCPM10 a DOPC10 ho zapínají,
   když čekají na bajt). Linka je tichá, když Z80 aspoň 3 ms nepřečetl znak (vložený řádek) a aspoň 1 s nezapnul
   RTS (běží přenos). Úloha `ramdisk` na rušné lince neblokuje: vrátí se do hlavní smyčky a zkusí to znovu, dokud
   přenos neskončí (`ZRD_UART_BUSY`). Příkazy konzole a `bench check` čekají nejvýš 2 s, pak jdou i tak. Psaní
   rukou nic nezdrží.
4. Registry 61h–63h se vrátí na hodnoty, které tam nechal Z80 (sleduje je jádro 1 v každém cyklu). Bity MAP1/MAP2
   v 63h zůstanou.
5. `bm_bus_giving_back` (devio): vlastní cykly se zahodí ze snifferu (jádro 1 je nesmí brát za cykly Z80), D0–D7
   zpět do PIO, jádro 1 běží.
6. `bm_end`: /HOLD pryč, Z80 pokračuje.

- Mezi relacemi Z80 běží (1 ms). Když Z80 RAM disk zrovna používá (přístup za posledních 200 ms), relace se odloží.
- **Když Z80 sběrnici nepustí** („no /HLDA within 2 ms“: čeká ve WAIT na jádro 0, např. příkaz Repository API, blok
  RAM disku, stopa RPD-1): úloha `ramdisk` to zkusí znovu z hlavní smyčky (do minuty). Příkazy konzole (`bus peek`,
  `bus poke`, `bus in/out`, `sapimem`, NMI) a `bench check` používají `bm_begin_retry(2000)`: obslouží mezitím
  požadavky jádra 0 (`bm_hold_refused` v `firmware/main.c`: `repo_service`, `ramdisk_poll`, `rpd1_poll`), Z80 tak
  dokončí čekání a sběrnici pustí. Počty v `ramdisk` v režimu expert (řádek `waits`).
- Úlohy běží po kouscích v hlavní smyčce, takže konzole i emulované karty jedou dál.
- Porty, na kterých DPI samo něco emuluje, bus master odmítne (DPI by si odpovídal sám).

## Konzole

Od 2026-10-16 patří záloha a nahrání do skupiny `ramdisk` (běžný režim), jeden cyklus bus masteru do `bus`
(po `expert`). Stará jména `bm …`, `zrdsave`, `zrdload`, `zrdverify`, `bmin`, `bmout` fungují dál.
Když DPI na portu fyzické karty emuluje RAM disk, `ramdisk save|load|verify` pracují s emulovaným
(od 2026-10-17, [ramdisk_hex.md](ramdisk_hex.md)).

| Příkaz | Co dělá |
|---|---|
| `ramdisk`, `ramdisk stop` | běžící úloha a výsledek poslední (červeně chyba nebo rozdíly, i v `LOG.TXT`), přístupy Z80; po `expert` i registry, jak je nechal Z80, a časy poslední relace |
| `ramdisk save [soubor] [addr len]` | RAM disk → SD; `.hex` = Intel HEX, jinak binárně. Bez jména `/ZRMD/ZRDnnn.BIN` (první volné číslo) |
| `ramdisk load <soubor> [addr]` | SD → RAM disk, každé 4 KB přečtené zpět a porovnané. U `.hex` se `addr` přičte k adresám záznamů |
| `ramdisk verify <soubor> [addr]` | jen porovnání: počet rozdílných bajtů a první z nich |
| `zrddump`, `zrdput`, `echo off` | řádkový protokol pro `tools/zrd.py` |
| `bus in <port>`, `bus out <port> <hodnota>` (po `expert`) | jeden cyklus bus masteru (hex), třeba stav fyzické DSM-1V |

Port karty: `[bus] zrd_port=60h` v `DPI.INI` (výchozí 60h).

## Do PC a zpět

- **Nejrychleji přes SD kartu:** `ramdisk save /ZRMD/X.HEX`, `sd pc` (karta je v PC jako USB disk), zkopírovat,
  `sd sapi`. Opačně soubor na kartu a `ramdisk load`.
- **Po konzoli** (bez SD): `python tools/zrd.py dump X.bin` nebo `X.hex`, `python tools/zrd.py load X.bin` nebo
  `X.hex` (`--addr`, `--len` hex). Asi 53 KB/s čtení a 33 KB/s zápis s ověřením.

## Výsledky (2026-10-15, `docs/mereni.md`)

| Zkouška | Výsledek |
|---|---|
| `bus in 10`, `bus in 11` při běžícím `devio` | F0h (DCD neaktivní, COM17 zavřený), 7Fh |
| relace 4 KB | /HOLD → /HLDA 0,4–1,2 µs, sběrnice držená 4,05 ms, uvolnění 0,3–0,4 µs |
| `ramdisk verify` proti původnímu obrazu `SAPI_CPM_Martin_2019-10-07.bin` | systém 0000–7FFFh shodný, rozdíly od adresáře 81C1h (soubory přidané od nahrání) |
| `ramdisk save /ZRMD/DPIBM.BIN` (4 MB) | 6,7 s, CRC32 9621B625 |
| `ramdisk save /ZRMD/DPIBM.HEX` (4 MB) | 11,7 s, 10 093 645 B, stejný CRC32; formát jako obraz autora (64× záznam 04, 131 072 × 32 B, CRLF) |
| `ramdisk verify` proti BIN / HEX | 0 rozdílů, 7,3 s / 13,2 s |
| zápis 4 KB na 3FE000h, ověření, vrácení | 4081 bajtů jinak, pak vráceno; celý disk znovu shodný se zálohou |
| `ramdisk load DPIBM.HEX` (4 MB, stejný obsah) | 19,1 s se zpětným čtením; CP/M dál běží |
| `tools/zrd.py dump` 64 KB do BIN a HEX, `load` HEX | 53 KB/s, 33 KB/s, 0 opakování |
