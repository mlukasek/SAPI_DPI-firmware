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
| RAM-1V | 0000h–F7FFh (MAP1 = MAP2 = L), 4 průchody: vzor podle adresy (A0–A15 a datové bity), pak jeho inverze. Když je RAM-1V emulovaná DPI (`[card.ram1v]`), vynechá se |
| AND-1V | F800h–FFFFh pomalým strobem, 4 průchody; pak celá znaková sada v horních 4 řádcích a šachovnice pod ní, **otázka** |
| CGA-1V | C000h–FFBFh (MAP1 = MAP2 = H) stránek A i B (CONFIG D1), 4 průchody, registry FFC0h–FFFFh vynechané; pak 8 barevných pruhů (EGA, COLMASK 1Fh, paleta Bt476), **otázka** |
| ZRMD-1 | záloha 4 MB (`ramdisk save`), ochrana zápisu S1–S4 (bajt na začátku MB zapsaný obráceně, přečtený, vrácený), 4 MB vzoru zapsat a přečíst (chráněné MB vynechané), nahrání zálohy zpět (`ramdisk load`, čte zpět po 4 KB); hodiny 72421 jen čtení: platné číslice BCD a běží sekundy |
| MPH-1V | STATUS 53h (D2, D1 = 0), čítač 0 82C54 (G0 v IEN, režim 2, měří kmitočet ~55 930 Hz), YM3812 detekce časovačem 1 (status 00h → C0h po 200 µs), **tón** ~520 Hz na kanálu 0 s otázkou, **tlačítko** joysticku K4 (DPI ho samo uvidí, 20 s) |
| DSM-1V | každý kanál: reset UART (+3 a čtení paměti, které MR uvolní), CRL 0Dh (8N1), status 7Fh, odeslání 2 znaků 55h (TBRE zmizí a vrátí se, změří délku znaku a odhadne rychlost); volitelně **smyčka** s propojkou TX–RX (A5h zpět bez chyb) |
| JPR-1V | její porty bus master nevidí: program Z80 čeká na STROBE (01h b0), přečte klávesu (02h, CPL) a uloží ji; **„stiskni klávesu“** (DPI to uvidí samo, 20 s) |

Ostatní karty z `[bench]`: „no test for this card“. Výsledky jdou do konzole, do `bench` (web, MCP) a do `LOG.TXT`.

## Ověření

- **2026-10-20 v noci:** přeloženo pro obě desky, stránka prošla kontrolou syntaxe. Na kartách zatím **neověřeno**:
  noční test měl sestavu, ZRMD-1 byla mimo rám a MPH-1V ztlumená. Vyzkoušet ráno s Martinem, karta po kartě
  (`bench test RAM-1V` …), ZRMD-1 až po kontrole zálohy superkapacitoru.
