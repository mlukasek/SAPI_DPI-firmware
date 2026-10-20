# bench test: skutečný test karet v rámu (2026-10-20, jen DPI-1)

`bench check` jen čte registry bez vedlejších účinků. **`bench test`** karty z `DPI.INI [bench]` opravdu vyzkouší
bus masterem: zapisuje a čte paměti, pustí tón, pošle znaky, zeptá se na klávesu. Rozsah rozhodl Martin
2026-10-19 v noci (`docs/plan.md`, bod 2). Kód: `firmware/benchtest.c`. Podklady ke kartám: SAPIemu `docs/desky`.

## Jak

- Konzole: `bench test [karta|all]`, odpovědi `bench yes` / `bench no`, `bench stop`, výsledky v `bench`.
- Web: stránka **Rack**, tlačítko **Test** u karty nebo **Test all cards**, otázky s tlačítky Yes / No, Stop.
- MCP: nástroj `console` (`bench test all`, `bench yes`) a `show bench`.
- Nejdřív otázka, jestli opravdu: **paměť SAPI (CP/M, programy) se přepíše, ZRMD-1 se uloží do `/ZRMD/BTEST.BIN`
  a nahraje zpět, na konci reset SAPI.** Po resetu ukáže ECMON menu (podpis zmizel).
- Ne s `[bus] dram=1` (Z80 musí obnovovat DRAM), ne když běží úloha RAM disku, ne na DPI-1L (Z80 se zastavuje
  programem a NMI, na to je potřeba paměť).

## Z80 během testu

Relace bus mastera běží s vypnutými přerušeními Pico (`bm.h`), takže „Z80 stojí po celou dobu“ je řada krátkých relací
(256 B, 4 za průchod hlavní smyčky). Mezi nimi je Z80 v **`DI; HALT`** na 0040h (`sapimem_go` přes NMI): jen čte jednu
adresu a dělá refresh, na paměť a porty nesahá. Pro test klávesnice dostane malý program na 8000h a pak zase HALT.

## Co se testuje

| Karta | Test |
|---|---|
| RAM-1V | 0000h–F7FFh (MAP1 = MAP2 = L), 4 průchody: vzor podle adresy (A0–A15 a datové bity), pak jeho inverze; pak **March C-** dvakrát (níže); totéž ještě **na Z80 v plné rychlosti** po polovinách. Když je RAM-1V emulovaná DPI (`[card.ram1v]`), vynechá se |
| AND-1V | F800h–FFFFh pomalým strobem, 4 průchody a March C- dvakrát, totéž na Z80 (přes RDY karty); pak obrazec: po obvodu čísla sloupců (řádky 0 a 19) a řádků (sloupce 0 a 63), v rozích +, vedle nich volný řádek a sloupec; uvnitř všech 256 znaků (řádky 2–6) a šachovnice (8–17), **otázka** |
| CGA-1V | C000h–FFBFh (MAP1 = MAP2 = H) stránek A i B (CONFIG D1), 4 průchody a March C- dvakrát, totéž na Z80 (obě stránky), registry FFC0h–FFFFh vynechané; pak monoskop (EGA 320×200, COLMASK 1Fh, paleta Bt476): bílý rámeček se značkami po 10 a 50 bodech, mřížka 20×20 na tmavě šedé, velký kruh a čtyři malé v rozích (body jsou čtvercové, kruhy musí být kulaté), 8 barevných pruhů, 8 stupňů šedi, pruhy po 1, 2, 4 a 8 bodech, **otázka** |
| ZRMD-1 | záloha 4 MB (`ramdisk save`), ochrana zápisu S1–S4 (bajt na začátku MB zapsaný obráceně, přečtený, vrácený), 4 MB vzoru zapsat a přečíst (chráněné MB vynechané), nahrání zálohy zpět (`ramdisk load`, čte zpět po 4 KB); hodiny 72421 jen čtení: platné číslice BCD a běží sekundy |
| MPH-1V | STATUS 53h (D2, D1 = 0), čítač 0 82C54 (G0 v IEN, režim 2, měří kmitočet ~55 930 Hz), YM3812 detekce časovačem 1 (status 00h → C0h po 200 µs), **melodie** C E G C, G C dokola na kanálu 0 s otázkou, **tlačítko** joysticku K4 (DPI ho samo uvidí, 60 s) |
| DSM-1V | každý kanál: reset UART (+3 a čtení paměti, které MR uvolní), CRL 0Dh (8N1), status 7Fh, odeslání 3 znaků 55h (délka znaku od konce prvního po konec druhého, odhad rychlosti); volitelně **smyčka** s propojkou TX–RX, nebo PC na kanálu vrací, co přijme (A5h zpět do 100 ms bez chyb) |
| JPR-1V | její porty bus master nevidí: program Z80 čeká na STROBE (01h b0), přečte klávesu (02h, CPL) a uloží ji; **„stiskni klávesu“** (DPI to uvidí samo, 60 s) |

Ostatní karty z `[bench]`: „no test for this card“. Výsledky jdou do konzole, do `bench` (web, MCP) a do `LOG.TXT`.

## Ověření

- **2026-10-20 v noci:** přeloženo pro obě desky, stránka prošla kontrolou syntaxe. Na kartách zatím **neověřeno**:
  noční test měl sestavu, ZRMD-1 byla mimo rám a MPH-1V ztlumená. Vyzkoušet ráno s Martinem, karta po kartě
  (`bench test RAM-1V` …), ZRMD-1 až po kontrole zálohy superkapacitoru.
- **2026-10-20 dopoledne s Martinem, karta po kartě, všechno ok** (ZRMD-1 byla mimo rám, netestovaná):

| Karta | Výsledek |
|---|---|
| RAM-1V | 0000h–F7FFh, 4 průchody bez chyby, 5 s |
| AND-1V | paměť ok, obrazec s čísly po obvodu celý vidět (Martin) |
| CGA-1V | obě stránky ok, monoskop sedí, kruhy kulaté (Martin) |
| MPH-1V | 82C54 55 921 Hz, YM3812 časovač 1 a IRQ ok, melodie zní (Martin); K4 netestované (joystick nebyl po ruce) |
| JPR-1V | klávesa 32h („2“) |
| DSM-1V | A: 87 µs na znak (115 200 Bd), smyčka přes PC (COM17 vracel A5h) ok; B (14h): 1041 µs (9600 Bd), smyčka s propojkou TX–RX na konektoru ok (po vypnutí a zapnutí SAPI, Martin dal propojku); bez propojky „loop FAILED“, test tedy smyčku opravdu ověřuje |

- **2026-10-20 večer, firmware 0.4.0 (DPI-1):** RAM-1V, AND-1V, CGA-1V, MPH-1V, JPR-1V, DSM-1V znovu ok (`mereni.md`);
  K4 dál neotestované (joystick není), smyčka kanálu B přeskočená. ZRMD-1 byla venku.
- **ZRMD-1 (2026-10-20 11:25, vrácená do rámu místo MPH-1V, Martinovo `DPI.INI`):** předem vlastní záloha
  `/ZRMD/PRED1020.BIN` (CRC32 7B7C5578, 0 rozdílů proti noční `/ZRMD/NOC1019.BIN`). `bench test ZRMD-1` ok za 45 s:
  4 MB vzoru zapsané a přečtené, všechny MB zapisovatelné (S1–S4), záloha nahraná zpět, hodiny 72421 běží.
  Potom `ramdisk verify /ZRMD/PRED1020.BIN`: 0 rozdílů, data autora beze změny.
- Úpravy podle Martina během testu: rámeček a čísla po obvodu u AND-1V, monoskop místo pruhů u CGA-1V, melodie místo
  stálého tónu u MPH-1V (při uvolnění klávesy se ztrácely horní bity F-number, tón v doznívání spadl o oktávu:
  „plechové odtrhy“). Dále: otázky s akcí čekají 60 s místo 20 (přes chat nestačilo), délka znaku DSM-1V se měří od
  konce prvního znaku (dřív 63 µs místo 87 při 115 200 Bd), smyčka čeká na znak až 100 ms (PC přes USB převodník).
- Test paměti na Z80 v plné rychlosti: níže.

## March C- (2026-10-20)

Po 4 průchodech (Martin: „aby bylo ověřené, že to fakt funguje“; průchody zůstaly) přijde March C-: ⇑w0; ⇑r0w1;
⇑r1w0; ⇓r0w1; ⇓r1w0; ⇓r0. Každá adresa se v prvku přečte a zapíše dřív, než se jde na další, polovina prvků jde
od konce. Jednou s 0/1 = vzor podle adresy a jeho inverze, jednou s 00h/FFh. Najde i **vazby mezi buňkami** (zápis
do jedné buňky změní jinou) a chyby dekodéru v obou směrech, které 4 průchody (zapsat vše, pak číst vše) minou.
Chyba řekne, ve kterém průchodu nebo prvku vznikla (`… in March C- element 5 (pattern)`). Kód `mem_piece` ve
`firmware/benchtest.c`, po kouscích 256 B v relacích bus mastera jako dřív.

- **Model na PC** (stejná logika, simulovaná paměť s vadami): bit trvale v 1, chybějící A10 a hrubá vazba najdou oba
  testy; **vazba „přechod 0→1 v 2000h nastaví bit 0 v 2100h“ 4 průchody nenajdou, March C- ano** (2100h, prvek 5).
  Přístupů na bajt 24 místo 4.
- **Na kartách 2026-10-20:** RAM-1V ok za ~4 s (1,5 milionu přístupů bus mastera); AND-1V a obě stránky CGA-1V
  paměť bez chyby až k otázce na obraz (test pak zastavený, obraz ověřoval Martin dopoledne). Po testu RAM-1V je
  v RAM, kam boot CP/M nesáhl, samé 00h: poslední zápis March na pozadí 00h/FFh, March tedy opravdu proběhl.
- MPH-1V: Martin omylem zasunul propojku sériové linky do K4 (joystick). Na DB9 propojka obvykle spojí 7–8, tedy
  +5 V přes polyswitch (pin 7) na GND (pin 8); polyswitch má právě tohle vydržet. Potom `bmin 54` = FFh (vstupy
  joysticku na pull-upech v 1, nic neviselo v 0), `bench check` ok (STATUS E0h: F2, F1 a T2 po zapnutí, D2 a D1
  v 0). Tlačítko K4 ověřit s joystickem.

## Test paměti na Z80 v plné rychlosti (2026-10-20)

Bus master má strobe 600 ns, Z80 na 4 MHz čte asi za 375 ns (a grafické karty přes RDY): paměť na hraně rychlosti
by u DPI prošla a u Z80 ne. Proto po testech bus masterem běží stejné prvky (4 průchody, March C- na vzoru i na
00h/FFh) ještě **programem na Z80**: `tests/z80/memz80.asm` (261 B), přeložený pro 8000h a 0100h do
`firmware/memz80.h` skriptem `tools/gen_memz80.py`. DPI ho nahraje, do bloku na +2 dá rozsah, spustí ho přes NMI
a každých 200 ms čte výsledek (počet chyb, první adresa, bity, prvek, hotovo). Program nejdřív počká ~10 ms
(`sapimem_go` po 2 ms vrací bajty na 0066h), běží s DI a skončí DI; HALT, DPI pak obnoví svou smyčku HALT na 0040h.

| Karta | Kde běží program | Co testuje | Doba |
|---|---|---|---|
| RAM-1V | 8000h, pak 0100h | 0000h–7FFFh, pak 8000h–F7FFh | ~85 s |
| AND-1V | 0100h | F800h–FFFFh (přes RDY karty) | ~1 s |
| CGA-1V | 0100h | C000h–FFBFh stránky A, pak B (MAP C0h, CONFIG zapíše DPI) | ~45 s |

- **Ověřeno 2026-10-20:** RAM-1V ok (celý test 93 s), AND-1V a obě stránky CGA-1V bez chyby až k otázce na obraz.
  **Negativní zkouška:** během běhu na Z80 zapsal bus master postupně 12 bajtů do dolní poloviny; výsledek „0000h-7FFFh
  on the Z80: 9 bytes wrong, the first at 1800h in pass 4“ (zápisy, které padly do prvku jen se zápisem, se přepsaly,
  jak mají). Při jednom zápisu se to trefit nemusí (první pokus: zápis padl do prvku w0 a nebyl vidět).

