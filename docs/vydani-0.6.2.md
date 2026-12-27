# Vydání 0.6.2 (2026-12-27)

Drobné změny webu (Martin 2026-12-27: „dal bych to jako verzi 0.6.2, jsou to drobné změny“). `DPI.COM` a vzorová karta
se od 0.6.0 nezměnily, ve vydání jsou znovu, aby poslední vydání mělo všechno. Poznámky pro GitHub jsou mezi čarami.

---

## Poznámky k vydání (text pro GitHub)

Firmware DPI pro SAPI-1, verze 0.6.2 (2026-12-27): **drobná vylepšení webu**.

**Novinky**
- **Prohlížení obrazů na stránce Disky a kazeta:** oko u vložené diskety, disku IDE, kazety a obrazu emulovaného RAM
  disku ukáže obsah jen ke čtení, u disku rovnou adresář CP/M. Obraz přitom zůstává v mechanice.
- **Disk IDE** karty IDE-1 je na stránce Disky a kazeta. Prohlížeč, i na stránce Soubory, ukáže adresáře všech jeho
  slotů po 8 MB (B: je slot 0, C: slot 1).
- **Zkontrolovat na GitHubu:** tlačítko na Přehledu v dlaždici DPI zjistí, jestli je novější firmware, ukáže poznámky
  k vydání a odkaz na správný soubor pro tuhle desku. Ptá se prohlížeč a jen po kliknutí, DPI na internet nechodí.

**Aktualizace z 0.6.0 a 0.6.1:** na webu DPI dlaždice DPI, tlačítko **Update firmware**, soubor `SAPI_DPI-1L_v0.6.2.uf2`
(DPI-1 a DPI-1S: `SAPI_DPI-1_v0.6.2.uf2`). Když nahrání z 0.6.0 skončí „too large“, stačí to zkusit znovu.

**Nová karta nebo firmware starší než 0.6.0:** jednou kabelem: SAPI vypnout, Pico na USB s podrženým BOOTSEL, na disk
`RP2350` napřed `SAPI_DPI_partitions.uf2`, pak firmware (podrobně v README firmwaru a ve vydání 0.6.0).

**Soubory**
- `SAPI_DPI-1L_v0.6.2.uf2`: firmware karty [DPI-1L](https://github.com/mlukasek/SAPI_DPI-1L)
- `SAPI_DPI-1_v0.6.2.uf2`: firmware karty [DPI-1](https://github.com/mlukasek/SAPI_DPI-1) (i DPI-1S)
- `SAPI_DPI_partitions.uf2`: tabulka oddílů flash, jen pro první nahrání kabelem
- `DPI.COM`, `DPI.HEX`: klient Repository API pro CP/M, beze změny od 0.6.0
- `DPI_SD_DEMO-0.6.0.zip`: vzorová SD karta, beze změny od 0.6.0
- `SHA256SUMS.txt`

**Ověřeno** na DPI-1 rev 1.2 v SAPI-1, web v Chrome: diskety a disk IDE v použití, kontrola GitHubu včetně stažení
souboru, aktualizace po síti. Oko u kazety a u emulovaného RAM disku a stránka ve Firefoxu vyzkoušené nejsou. DPI-1L má
stejný web, 0.6.2 je pro ni jen přeložená.

---
