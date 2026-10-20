# RAM disk ZRD-1V / ZRMD-1 z obrazu na SD

**Dva kusy** (2026-10-19): `[card.zrd.2]` (64h, `/RAMDISK/RD2.BIN`). Všechny RAM disky (ZRD i RMD) sdílejí
jednu cache z poolu (`docs/funkce/pamet.md`), blok v cache je disk + blok v něm, každý disk má vlastní mapu bloků
(2 KB) a registry z poolu. Web a záloha bus masterem pracují s diskem na portu `zrd_port`, jinak s prvním.
Ověřeno z MBASICu: zápis 123, 45 na 64h a čtení zpět.

DPI emuluje RAM disk **ZRD-1V** nebo **ZRMD-1**: 4 MB za čtyřmi porty, obsah je obraz
na SD kartě a v RAM Pico je cache s předčítáním. Sekvenční čtení (boot CP/M, dema jako Bad Apple, které čtou data
průběžně) tak na SD kartu skoro nečeká.

## Registry (SAPIemu `docs/desky/ZRMD-1.md`)

| Port | Zápis | Čtení |
|---|---|---|
| +0 | data, po přístupu A0–A7 + 1 (adresa se otočí v rámci 256 B, bez přenosu do A8) | data, totéž |
| +1 | A0–A7 | ZRD-1V: FFh a FFh se tím zapíše do A0–A7; ZRMD-1: nic neodpovídá |
| +2 | A8–A15 | ZRD-1V: FFh do A8–A15 |
| +3 | A16–A21 (b0–5) | ZRD-1V: FFh do A16–A21 |

- **ZRD-1V:** /RES nic nenuluje. Zámek zápisu rev 2.1 se neemuluje (Martin má rev 1.1).
- **ZRMD-1:** /RES nuluje registr +3, zápis podle přepínačů S1–S4 po 1 MB (`write_enable`). Hodiny RTC ZRMD-1 na 70h jsou samostatně v `[card.rtc]` ([rtc.md](rtc.md)).

## Cache a předčítání (`common/ramdisk.c`)

```
Z80 IN 60h ─► jádro 1: map[blok] → slot → bajt (hned, bez čekání)
                       blok chybí → „miss“, Z80 čeká ve WAIT, než ho jádro 0 načte
                       Z80 vstoupil do nového bloku → hlášení do fronty
              jádro 0: miss první, pak načte 3 bloky před každým hlášeným blokem,
                       změněný blok zapíše 4 s po jeho první změně (nebo při vyhození)
```

- **48 slotů po 4 KB = 192 KB RAM.** `map[1024]` najde slot bloku jedním krokem. Vyhazuje se blok, který Z80 použil
  nejdávněji (LRU podle čítače `tick`).
- **Předčítání:** jádro 1 hlásí každý blok, do kterého Z80 vstoupí, a jádro 0 načte 3 bloky za ním. Tím pokryje
  i více proudů najednou (Bad Apple čte video a hudbu z různých míst, CP/M adresář a soubor).
- **Zápis:** do cache hned. Na SD jde blok `write_delay_ms` po své **první** změně (výchozí 4000 ms), i když do něj
  Z80 dál zapisuje. Dál při vyhození, při `ramdisk flush`, před restartem DPI a před zapůjčením SD karty PC.
  Po vypnutí SAPI se tak ztratí nejvýš poslední ~4 s zápisů (Martin 2026-10-20: do 5 s je to v pořádku).
  Do 2026-10-20 platilo 0,5 s po **posledním** zápisu: blok, do kterého Z80 psal pořád, se na SD nedostal, dokud
  ho cache nevyhodila, a blok zapisovaný v dávkách šel na SD po každé pauze (Prince of Persia: 1570 bloků za
  hodinu). Položka adresáře (čas, velikost, `f_sync`) se zapisuje nejvýš jednou za `write_delay_ms`, dřív po
  každém bloku: byl to nejčastěji přepisovaný sektor karty. Kolik karta dostala celkem, ukáže `sd`
  ([funkce/sd.md](../funkce/sd.md)).
  Po vrácení karty se cache zahodí (PC mohl obraz změnit). Po vrácení karty se cache zahodí (PC mohl obraz změnit).
  Blok jde na SD **z kopie** (4 KB z poolu): jádro 1 do bloku dál zapisuje a ovladač SD počítá CRC během DMA ze
  stejného bufferu, takže zápis Z80 v tu chvíli dal chybu CRC a karta blok odmítla (2026-10-20, Prince of Persia).
  Když zápis vyhazovaného bloku selže, blok zůstane v cache.
- **Obraz:** surový, offset = A21..A0. Když chybí, vytvoří se 4 MB vyplněné E5h.
- Na čtení bloku ze SD (`f_read` 4 KB) připadají asi 2–4,5 ms.

## `DPI.INI`

```ini
[card.zrd]
type=ZRD-1V             ; nebo ZRMD-1
base=68h                ; na pracovišti 68h, fyzická ZRD-1V je na 60h
image=/RAMDISK/RD68.BIN ; 4 MB
readonly=0
;write_enable=1111      ; ZRMD-1: S1-S4
;write_delay_ms=4000    ; změněný blok na SD nejpozději po tolika ms (100-60000), platí i pro RMD-1
```

## Konzole

- `ramdisk [flush]`: adresa, obsazení cache, počty čtení, zápisů a chybějících bloků, jak dlouho Z80 čekal, kolik bloků
  se načetlo dopředu. Řádek `written` (po `expert`): kolik bloků šlo na SD a proč (po prodlevě, vyhozením,
  `flush`, pro kartu, která si stránku vzala) a kolikrát `f_sync`. Řádek `evicted`: kolik vyhozených bloků bylo
  nezměněných a změněných.
- `ramdisk evict clean N | lru` (expert): cache vyhazuje nezměněný blok z nejstarší čtvrtiny (1/N) místo staršího
  změněného (výchozí od 2026-10-20), nebo nejdéle nepoužitý blok (LRU). Horké změněné bloky (buffery PoP, adresář
  CP/M) tak zůstanou v cache: při zátěži jako PoP o 67 % méně zápisů na SD a o 55 % méně čekání Z80
  (`docs/mereni.md`). U chybějících bloků i důvod: jestli ještě čekaly ve frontě, byly vyhozené, nebo se nikdy
  nenačetly.
- `bus loop`: nejdelší doba jednotlivých částí hlavní smyčky od posledního `bus loop`. Co v ní běží dlouho, zdrží načtení
  bloku, na který Z80 čeká.

## Zajímavá místa v kódu

- `victim` v `common/ramdisk.c`: stáří slotu se počítá se znaménkem. Jádro 1 posouvá `tick` neustále. Bez znaménka
  vycházel blok právě čtený (nebo právě předčtený) jako „nejstarší“ a cache ho vyhodila, takže chyběl každý šestý
  blok (opraveno při testu).
- `slot_of`: jádro 1 čeká na blok v těsné smyčce na `map[b]`. Proto je `map` `volatile`.
- `load`: slot se nejdřív odpojí z `map` pod zámkem, teprve pak se jeho obsah zapíše a přepíše novým blokem.

## Pozor

- Když čtení bloku ze SD selže, Z80 čeká dál a DPI to zkouší znovu po 100 ms; `ramdisk` ukáže počty chyb SD a poslední
  FatFs. (Dřív se jádro 1 zaseklo navždy, 2026-10-15, `docs/mereni.md`.)
- Po chybě čtení se karta hned zkusí zotavit a blok se načte znovu (`common/sdhealth`, [funkce/sd.md](../funkce/sd.md)).

- Příkaz `bus stats` (počty přístupů za 1 s) zastaví na sekundu hlavní smyčku. Kdo pak čeká na blok, čeká i on (měřeno:
  0,92 s). Totéž zapůjčení a vrácení SD karty (asi 0,1 s).

## Výsledky (2026-10-15, `docs/mereni.md`)

Test `work/zrdtest/zrdt.c` pod CP/M, ZRD-1V na 68h, obraz = kopie zálohy `ZRMD/ZRD000.BIN` (Bad Apple).

| Zkouška | Výsledek |
|---|---|
| `ZRDT S`: 4 MB po stránkách (`INIR` jako Bad Apple), součty po 64 KB | všech 64 součtů shodných s PC, 87 s (včetně sčítání na Z80) |
| `ZRDT T`: 1 MB jen `INIR` | asi 6,3 s (plná rychlost: čtení po 6 µs, RDY dole 0,74 µs), **1 chybějící blok** (studená cache), Z80 čekal 2 ms |
| `ZRDT I`: dva prokládané proudy po 2048 stránkách | 3 chybějící bloky (začátky proudů) |
| `ZRDT R`: 2048 náhodných stránek | skoro každá chybí (náhodný přístup), čekání v průměru 2,7 ms, nejvýš 4,5 ms |
| `ZRDT W`: 64 stránek zápis, kontrola, vrácení | 0 chyb, obraz na PC po testu shodný s originálem |
| zapůjčení SD karty a návrat | obraz zavřený a znovu otevřený, čtení dál v pořádku |
| **Bad Apple na 60h** (fyzická ZRD-1V venku, CGA-1V a MPH-1V v rámu, 2026-10-15) | demo celé, plynule, hudba sedí (Martin); 3,2 MB čtení, 5 chybějících bloků, Z80 čekal 24,8 ms za 3 min 40 s, nejdéle 7 ms |
