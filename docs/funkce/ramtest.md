# RAMTEST.COM: důkladný test paměti pod CP/M (bez DPI)

Program `tests/z80/RAMTEST.COM` (zdroj `tests/z80/ramtest.asm`, sestavení `python tools/gen_ramtest.py`) otestuje
celou paměť TPA na Z80 v plné rychlosti. DPI k tomu není potřeba, běží na SAPI-1 i na jiném počítači s CP/M a Z80.
Vznikl 2026-10-24 po vadě karty RAM-1V ([mereni.md](../mereni.md)): slabá buňka čipu 62256 se četla špatně jen jako
**operand hned po čtení instrukce (M1 a jeho refresh)**. Běžné testy paměti, které čtou jen data (March C-, `bench
test`), ji nenašly.

## Spuštění

```text
A>RAMTEST
RAMTEST: test pameti TPA na Z80 v plne rychlosti, kazdy bajt i jako operand po M1
Rozsah 1011-D5FF a misto programu 0100-..., kola dokola, klavesa = konec
kolo 1 (I=00h), chyb celkem 0
kolo 2 (I=40h), chyb celkem 0
            (klávesa)
RAMTEST konec, kol 2, chyb celkem 0
Zadna chyba.
```

- Kola běží dokola, dokud se nestiskne klávesa. Na SAPI-1 (62K CP/M) trvá kolo asi 6,5 min, přes noc tedy kolem 70 kol.
  Klávesa se zkontroluje po každé půlce kola.
- Chyba se hned vypíše (`chyba na 119C: precteno FF, ma byt F7 (bity 08)`, nejvýš 12 za kolo). Na konci přijde
  tabulka slabých míst: adresa, vadné bity (OR všech chyb na té adrese) a počet chyb (až 23 různých adres).
- **Pozor:** vadná paměť může rozhodit i samotný program (špatně přečtená instrukce) a ten pak může zapsat cokoli
  kamkoli, i na RAM disk. **RAM disky a data předem zazálohovat.**

## Co testuje

- **Rozsah:** od konce programu až pod BDOS (`(0006h) − 7`), pak místo programu samého. Program se do něj
  přesune jako kopie na 8000h, místo si uloží, otestuje ho a vrátí zpět. Netestuje se stránka 0 (0000h–00FFh,
  stav testu je v 0080h–00FFh) ani BDOS a BIOS. CCP se přepíše, CP/M ho na konci nahraje znovu (teplý start).
- **Každý bajt jako operand po M1:** po celém rozsahu trojice `op n RET` (op = `XOR n`, `LD A,n`, `ADD A,n` nebo
  `OR n`, A = 0). Každá trojice se spustí přes CALL a A musí být n. Při chybě je známá přesná adresa operandu
  i vadné bity. 24 vzorů: 00, FF, 55, AA, putující jednička (01–80), putující nula (FE–7F), vzor podle adresy
  (2×), směs z adresy (2×). Každý vzor ve 3 polohách, takže každý bajt je jednou operand, jednou operační kód a jednou
  RET.
- **Datové testy:** March C- na pozadí 00, 55, 33, 0F; vzor `H xor L xor klíč` a jeho inverze; LFSR data (2 semínka);
  putující bit (8× jednička, 8× nula v celé paměti); střídání b, /b (všech 8 datových vodičů přepíná při každém
  čtení); „kladivo“ (čtení X, zrcadlové adresy, X, zrcadla: přepíná většina adresních vodičů).
- **Registr I** se každé kolo mění: 00h, 40h, 80h, C0h. Z80 ho dává na A8–A15 při refreshi po každém M1, takže
  refresh postupně míří do různých míst paměti (na RAM-1V do patice A a B).
- Přerušení jsou během testu vypnutá, na konci se vrátí registr I i stav přerušení.

## Ověření (DPI-1, SAPI-1 autora)

- 2026-10-24: s kondenzátorem 22 pF na /CS patice A RAM-1V (vada potlačená) 2 kola bez chyby.
