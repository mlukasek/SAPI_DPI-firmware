# RAMTEST.COM: důkladný test paměti pod CP/M (bez DPI)

Program `tests/z80/RAMTEST.COM` (zdroj `tests/z80/ramtest.asm`, sestavení `python tools/gen_ramtest.py`) otestuje
paměť TPA na Z80 v plné rychlosti. DPI k tomu není potřeba, běží na SAPI-1 i na jiném počítači s CP/M a Z80.
Vznikl 2026-10-24 po vadě karty RAM-1V ([mereni.md](../mereni.md)): slabé buňky čipu 62256 se četly špatně jen při
běhu programu (operand hned po čtení instrukce, smyčka s DJNZ a čtením dat z druhé patice). Běžné testy paměti,
které čtou jen data (March C-, `bench test`), je nenašly.

## Spuštění

```text
A>RAMTEST              běžný režim: každý bajt jako operand + datové testy (kolo ~6,5 min na SAPI-1)
A>RAMTEST H            hloubkový režim: řetězy operandů, víc čtení každého bajtu (kolo ~25 min)
A>RAMTEST L            režim smyčky: smyčka z ZRDT posouvaná po bajtu (kolo ~3,5 h přes celé TPA)
A>RAMTEST L 1100 11FF  totéž jen na úseku 1100h-11FFh (hex; do 4 KB se každá poloha opakuje 1024x)
```

```text
RAMTEST: test pameti TPA na Z80 v plne rychlosti
Rozsah 1AC5-D5FF a misto programu. Klavesa = konec.
Tecky = bezi. Kdyz prestanou, program zamrzl (chyba).
Vadna pamet muze program rozhodit: zalohujte RAM disky.
............................................................
kolo 1 (I=00h), chyb celkem 0
            (klávesa)
RAMTEST konec, kol 1, chyb celkem 0
Zadna chyba.
```

- **Tečky:** aspoň jedna za 1–3 s, 60 na řádek (AND-1V má 64 sloupců, všechny hlášky se do nich vejdou). Když
  přestanou přibývat, program zamrzl. **I to je výsledek:** vadná paměť rozhodila samotný program (špatně
  přečtená instrukce). Člověk nebo automat to pozná z obrazovky nebo konzole během pár sekund (dva pohledy
  s odstupem pár sekund, ne jeden).
- Kola běží dokola s různým registrem I, dokud se nestiskne libovolná klávesa. Kontroluje se u každé tečky,
  program tedy skončí do 1–3 s se souhrnem (i uprostřed kola; místo programu vrátí kopie zpět). Ctrl-S / Ctrl-C
  BIOS SAPI během výpisu nekontroluje.
- Chyba se hned vypíše, nejvýš 12 za kolo:
  - `chyba na 119C: precteno FF, ma byt F7 (bity 08)` (běžný režim a datové testy: přesná adresa),
  - `chyba v bloku 1100: …` (hloubkový režim: blok 256 B, „bity“ jsou překlopené bity součtu XOR),
  - `chyba smycky na 1194: …` (režim smyčky: poloha smyčky, slabá buňka je jeden z jejích 10 bajtů),
  - `skok mimo z 1104: …`: chybně přečtená instrukce poslala program na FFh (`RST 38h`), past na 0038h ho chytila
    a test pokračuje.
- Na konci přijde tabulka slabých míst: adresa, vadné bity (OR všech chyb) a počet (až 21 adres).
- **Pozor:** vadná paměť může program rozhodit tak, že zapíše cokoli kamkoli, i na RAM disk (stalo se při vývoji).
  **RAM disky a data předem zazálohovat.**

## Co testuje

- **Rozsah:** od konce programu až pod BDOS (`(0006h) − 7`), pak místo programu samého. Program se do něj
  přesune jako kopie na 8000h, místo si uloží, otestuje ho a vrátí zpět. Netestuje se stránka 0 (0000h–00FFh,
  stav testu je v 0080h–00FFh) ani BDOS a BIOS. CCP se přepíše, CP/M ho na konci nahraje znovu (teplý start).
  Zadaný rozsah `lo hi` se ořízne na totéž.
- **Běžný režim, každý bajt jako operand po M1:** po celém rozsahu trojice `op n RET` (op = `XOR n`, `LD A,n`,
  `ADD A,n` nebo `OR n`, A = 0), každá spuštěná přes CALL, A musí být n: přesná adresa a vadné bity. 24 vzorů (00,
  FF, 55, AA, putující jednička, putující nula, vzor a směs z adresy), každý ve 3 polohách.
- **Hloubkový režim (`H`):** bloky po 256 B, každý 256× dokola, A porovnané s očekávaným:
  - `XOR n XOR n …` (20 vzorů, operandy na liché i sudé adrese, bloky od začátku i posunuté o 128 B),
  - `DJNZ 0, INC A …` (čtení instrukce 5 taktů a operand 00; bit přečtený jako 1 skočí jinam a počet nesedí),
  - `XOR (HL), XOR n …` s HL ve druhé polovině paměti (mezi operandy se střídá patice paměti).
- **Režim smyčky (`L`):** skutečná smyčka `sumpage` z programu ZRDT (`LD A,(HL); ADD A,E; LD E,A; JR NC; INC D;
  INC HL; DJNZ; RET`, data ve druhé polovině paměti), posunutá postupně na každou adresu, takže každý bajt je jednou
  každým z jejích 10 bajtů. Okolí smyčky (128 B před a za) je vyplněné FFh, takže chybný skok skončí v pasti.
- **Datové testy** (běžný a hloubkový režim): March C- na pozadí 00, 55, 33, 0F; vzor `H xor L xor klíč` a jeho
  inverze; LFSR data (2 semínka); putující bit; střídání b, /b (všech 8 datových vodičů přepíná při každém čtení);
  „kladivo“ (čtení X, zrcadlové adresy, X, zrcadla: přepíná většina adresních vodičů).
- **Registr I** se každé kolo mění: 00h, 40h, 80h, C0h (Z80 ho dává na A8–A15 při refreshi po každém M1).
- Přerušení jsou během testu vypnutá. Na 0038h je během testu past `RST 38h`. Na konci se vrátí registr I, stav
  přerušení i původní 0038h.

## Ověření (DPI-1, SAPI-1 autora, 2026-10-24)

| Stav karty RAM-1V | Test | Výsledek |
|---|---|---|
| vadný čip v A, 22 pF na /CS A | `RAMTEST` 2 kola | 0 chyb |
| vadný čip v A, bez 22 pF (vada se projevuje: `CHIPT5` padá) | `RAMTEST` 3 kola, `RAMTEST H` 2 kola, `RAMTEST H 1100 11FF` 41 kol | 0 chyb: obecné čtení operandů ani řetězy vadu nevyvolají |
| totéž | `RAMTEST L 1100 11FF` 2 kola | **380 chyb** (skoky mimo z poloh 1104h–1142h, nejprve bez pasti zamrzl) |
| totéž | `RAMTEST L 6500 657F` 1 kolo | **25 chyb** (polohy 6506h–6567h) |
| totéž, dobrý čip v B | `RAMTEST L 9100 913F` 1 kolo | 0 chyb (kontrola) |
| **bez DPI-1** (Martin, karta DPI-1 z rámu venku) | `RAMTEST` bez 22 pF / s 22 pF | **chyby najde / bez chyby** |
| vadný čip v A, 22 pF na /CS A (noc 24./25. 10., DPI-1 v rámu, Saleae připojený) | `RAMTEST L` celý rozsah 1BC4h–D5FFh, 2 kola | 0 chyb |

Slabina vadného čipu se tedy projeví jen ve smyčce, která chybu původně našla (DJNZ, čtení dat z druhé patice).
Režim `L` ji najde spolehlivě, ostatní režimy hlídají běžnější vady. Doporučení: na noc `RAMTEST L` přes celé TPA
(jedno kolo ~3,5 h), přes den `RAMTEST` a `RAMTEST H`.
