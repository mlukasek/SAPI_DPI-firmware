# Vydání 0.6.1 (2026-12-05)

Opravné vydání (Martin 2026-12-05: „označ to asi jako 0.6.1, je to docela významná oprava“). `DPI.COM` a vzorová karta
se od 0.6.0 nezměnily, ve vydání jsou znovu, aby poslední vydání mělo všechno. Poznámky pro GitHub jsou mezi čarami.

---

## Poznámky k vydání (text pro GitHub)

Firmware DPI pro SAPI-1, verze 0.6.1 (2026-12-05): **oprava nahrávání souborů přes web**.

**Oprava**
- Nahrání souboru přes web (stránka Files, tlačítko Update firmware, nástroje na PC) mohlo náhodně skončit chybou
  „413 too large“: když se na Wi-Fi ztratil první paket, DPI pak dostala několik paketů najednou a odmítla je. Stávalo
  se to spíš u velkých souborů, ale mohlo i u malých. Velikost souboru web neomezuje, 128 MB jde asi 840 KB/s.
- Nástroje na PC v repu (`tools/sapisync.py`, `sdput.py`, `sapimem.py`) čekají na velký soubor déle, dřív nahrání nad
  asi 95 MB (`sdput` nad 48 MB) vypršelo.

**Aktualizace z 0.6.0:** na webu DPI dlaždice DPI, tlačítko **Update firmware**, soubor `SAPI_DPI-1L_v0.6.1.uf2`
(DPI-1 a DPI-1S: `SAPI_DPI-1_v0.6.1.uf2`). Ve verzi 0.6.0 je ještě ta chyba, takže když nahrání skončí „too large“,
stačí to zkusit znovu.

**Nová karta nebo firmware starší než 0.6.0:** jednou kabelem: SAPI vypnout, Pico na USB s podrženým BOOTSEL, na disk
`RP2350` napřed `SAPI_DPI_partitions.uf2`, pak firmware (podrobně v README firmwaru a ve vydání 0.6.0).

**Soubory**
- `SAPI_DPI-1L_v0.6.1.uf2`: firmware karty [DPI-1L](https://github.com/mlukasek/SAPI_DPI-1L)
- `SAPI_DPI-1_v0.6.1.uf2`: firmware karty [DPI-1](https://github.com/mlukasek/SAPI_DPI-1) (i DPI-1S)
- `SAPI_DPI_partitions.uf2`: tabulka oddílů flash, jen pro první nahrání kabelem
- `DPI.COM`, `DPI.HEX`: klient Repository API pro CP/M, beze změny od 0.6.0
- `DPI_SD_DEMO-0.6.0.zip`: vzorová SD karta, beze změny od 0.6.0
- `SHA256SUMS.txt`

**Ověřeno** na DPI-1 rev 1.2 v SAPI-1: test webového serveru na PC se ztraceným prvním paketem (se starým firmwarem
„413“, s 0.6.1 v pořádku), přes web 20 MB a 128 MB, 300 nahrání 1 B až 24 KB s kontrolou CRC, testy souborů na webu
17/17, aktualizace po síti. DPI-1L má stejný webový server, 0.6.1 je pro ni přeložená.

---
