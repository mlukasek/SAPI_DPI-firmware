# Aktualizace firmwaru po síti

Od 2026-12-04, plán bod 18 (`docs/plan.md`). Kód: `common/fwupdate.c` (aktualizace) a `common/flashop.c` (operace
s flash za běhu SAPI, oddíly, potvrzení).

## Jak aktualizovat

**Hlavní cesta je web** (Martin 2026-12-04). Soubor na SD kartě je nouzová cesta, když web nejde (bez Wi-Fi,
kamarád bez sítě), viz níže.

- **Web:** úvod, dlaždice DPI, **Update firmware** (Aktualizovat firmware):
  - vybereš `.uf2` z PC;
  - web ho nahraje do `/DPI/UPDATE`, spustí aktualizaci a ukazuje průběh;
  - po restartu napíše, jaká verze běží a z kterého oddílu.
- **Konzole:**
  - `dpi update SOUBOR.uf2` (jméno v `/DPI/UPDATE`, nebo celá cesta);
  - `dpi update` ukáže stav, `dpi update stop` zastaví;
  - `dpi update SOUBOR.uf2 hold`: SAPI stojí celou aktualizaci a pak se resetuje (viz níže).

  Soubor tam dostaneš přes FTP nebo stránku Files.
- **MCP:** nástroj `firmware_update` (`file`, bez něj stav, `hold`, `stop`).

Aktualizace trvá 10–20 s. SAPI při ní běží dál. Z80 se zastaví:
- na každou operaci s flash, nejvýš asi 40 ms (smazání sektoru 4 KB);
- na začátku nového firmwaru na asi 80 ms (potvrzení);
- během restartu DPI. Emulované karty jsou pak asi 1,5 s pryč a vrátí se ve stavu, v jakém je SAPI nechalo (jako
  `dpi restart`).

**SAPI stojí celou aktualizaci a pak se resetuje** (Martin 2026-12-04: „při aktualizaci firmware s tímto každý
počítá“), když:
- je v rámu dynamická RAM (`[bus] dram=1`), protože ta by se při zastavení Z80 neobnovovala;
- jsou na DPI-1 namapované okno do paměti nebo RAM-1V (jádro 1 je musí stále držet v souladu s mapou SAPI);
- nebo to chceš sám (`hold`).

Jak to probíhá:
- Z80 se podrží po kontrole souboru a pustí až nový firmware.
- Nový firmware naběhne **studeným startem** jako po zapnutí: drží SAPI ve WAIT, dokud karty neběží, pak ho resetuje.
  Na DPI-1 se zobrazí menu ECMONu.
- Když aktualizace selže nebo ji zastavíš, DPI SAPI pustí a resetuje.

**LED DPI-1 bliká během aktualizace 10 Hz**, ať je `[bus] led` jakýkoli. DPI-1L vlastní LED nemá.

## Nouzově ze SD karty: bez obsluhy při startu (jako `unicard.app` u Unicardu)

Na SD kartu do `/DPI/UPDATE/` dáš soubor **`DPI-1.UF2`** (DPI-1 a DPI-1S), resp. **`DPI-1L.UF2`**, a DPI zapneš nebo
restartuješ. Rozhodnutí Martina 2026-12-04:
- **jméno podle desky:** jedna SD karta unese obě a soubor pro jinou desku se nezkouší;
- **soubor je pravda:** zapíše se, když se od běžícího firmwaru liší v jakémkoli bajtu, tedy i na starší verzi;
- **SAPI stojí a pak se resetuje.**

Jak to probíhá (Martin 2026-12-04: hned při startu, ne později, kdy by zamrznutí SAPI nikdo nečekal):
1. **Hned při startu DPI**, po načtení `DPI.INI`, ještě před kartami, Wi-Fi a jádrem 1, proběhne rychlá kontrola.
   - `/DPI/UPDATE/AUTO.TXT` drží CRC firmwaru ze souboru, jeho délku a velikost a čas souboru.
   - Když se soubor nezměnil, stačí CRC běžícího firmwaru z flash přes DMA: **28 ms**, soubor se nečte. O tolik se
     start prodlouží.
   - Firmware ve zkoušce (po aktualizaci, ještě nepotvrzený) nic nekontroluje, rozhodne až ten, který zůstane.
2. **Když se soubor nebo firmware změnil,** kontroluje se celý soubor (~2 s, porovnání stránek s flash).
   - **Stejný:** jen se zapíše `AUTO.TXT` a start pokračuje.
   - **Jiný:** firmware se zapíše hned, ještě při startu (asi 15 s, LED DPI-1 bliká 10 Hz, web a konzole ještě
     neběží). SAPI stojí:
     - **po zapnutí** ho drží brána studeného startu (`fwupdate_boot` drží WAIT i přes její 5s limit);
     - **po restartu DPI** ho DPI podrží sama.

     Do `AUTO.TXT` se zapíše „tried“ a DPI se restartuje do nového firmwaru. Ten studeným startem drží SAPI, než
     naběhnou karty, a pak ho resetuje.
3. **Nový firmware** se potvrdí 3 s po startu a hned zapíše „runs“.
4. **Když se nový firmware nepotvrdí** a zavaděč vrátí starý, starý to hned při startu pozná podle „tried“, stejného
   souboru a jiného CRC. Soubor přejmenuje na **`DPI-1.BAD`** (log, `dpi update`), takže se nezkouší při každém startu.
   Stejně skončí soubor, který neprojde kontrolou.

**Ruční aktualizace** (web, konzole, MCP) z jiného souboru ho po úspěchu uloží jako `DPI-1.UF2`. Soubor tak vždy
odpovídá běžícímu firmwaru a žádný starší ho při dalším startu nevrátí. `dpi update` ukáže i výsledek kontroly při
startu.

**Při vývoji:** firmware nahraný kabelem by DPI po restartu přepsala firmwarem ze souboru.
- `tools/probe_load.py` proto soubor napřed přejmenuje na `.OLD`.
- Při jiném nahrávání (picotool, `load.py`) ho přejmenovat ručně.

## Co se děje

1. **Kontrola celého souboru** (po 8 blocích na průchod hlavní smyčkou):
   - bloky UF2 rodiny `rp2350-arm-s`; blok rodiny `absolute` na 10FFFF00h (obejití chyby E10) se přeskočí;
   - adresy v rozsahu oddílu;
   - IMAGE_DEF v prvních 4 KB;
   - **značka desky** `DPI-FIRMWARE;DPI-1;0.5.3;` v obrazu.

   Obraz pro jinou desku odmítne („a firmware for another board“). Firmware bez značky, tedy starší než
   2026-12-04, odmítne taky. Do té doby se nic nezapisuje.
2. **Smazání** potřebných sektorů druhého oddílu, jeden na průchod.
3. **Zápis po stránkách 256 B**, každá se přečte zpět. **Stránka s IMAGE_DEF se zapíše až nakonec**, s nastaveným
   příznakem „try before you buy“ (TBYB). Nedokončený oddíl tak zavaděč nikdy nevybere, ani po výpadku napájení.
4. **`dpi keep`** (stav karet do `/DPI/WARM.BIN`) a **restart „flash update“** do nového oddílu.
5. **Nový firmware se potvrdí** (`explicit_buy`) **3 s po řádném startu**. Na Wi-Fi nečeká: karta musí jít i bez ní
   a firmware může nahrát i někdo mimo Wi-Fi (Martin 2026-12-04).
6. **Když se nepotvrdí** (spadne, zasekne se), zavaděč RP2350 se po 16,7 s vrátí ke starému oddílu.

**Proč operace s flash drží Z80:**
- Během mazání a zápisu flash vrací čtení z flash chybu sběrnice.
- Jádro 1 (obsluha sběrnice) z RAM celé neběží (`tools/flashref.py`).
- Proto při každé operaci: RDY low ze SIO (Z80 stojí na příštím cyklu), jádro 1 zaparkuje v RAM, jádro 0 smaže nebo
  zapíše, pak vše dál. Programy PIO se nemění.
- Jedna operace na průchod hlavní smyčkou: blok hlavní smyčky přes ~3 s zasekl PMD32-SD (`docs/mereni.md`
  2026-12-04).

## Rozdělení flash (`firmware/partitions.json`)

| Oddíl | Fyzicky | Velikost |
|---|---|---|
| tabulka oddílů | 000000h–001FFFh | 8 KB |
| firmware A | 002000h–181FFFh | 1536 KB |
| firmware B | 182000h–301FFFh | 1536 KB |
| data | 302000h–3FCFFFh | 1004 KB (zatím nevyužitý; `dpi flash test` v něm zkouší od 380000h) |
| volné | 3FD000h–3FFFFFh | 12 KB (obejití chyby E10 a úložiště Bluetooth, varování picotoolu) |

- Firmware s firmwarem Wi-Fi čipu má asi 0,9–1 MB, rezerva je ~560 KB.
- **Výběr oddílu** (zdroják zavaděče `pico-bootrom-rp2350`, `varm_flash_boot.c`):
  - vyšší verze vyhraje, při stejné vyhraje A;
  - obraz s příznakem TBYB se bez „flash update“ startu nevybere;
  - po potvrzení oddílu, který verzí nevyhrává, zavaděč smaže první sektor druhého, takže příště naběhne nový.

  Čísla verzí v obrazu proto nastavovat nemusíme.
- `dpi flash` ukáže oddíly, z kterého firmware běží, typ posledního startu a jestli se nový firmware už potvrdil.

## Převod karty na oddíly (jednou, kabelem)

Bez tabulky oddílů `dpi update` odmítne („load the firmware once by cable“).

- **Přes Debug Probe:** `python tools/probe_load.py dpi1 --pt`. Zapíše tabulku oddílů, smaže první sektor B
  a firmware dá do A.
  - Další nahrávání kabelem: `python tools/probe_load.py dpi1` (do A, bez `--pt`), z VS Code úloha Flash a F5
    (`probe_load.py --elf`). Konfigurace F5 s vlastním openocd píše ELF s posunem 2000h (`flash write_image erase
    dpi.elf 0x2000`): ověřeno 2026-12-04, tabulka oddílů zůstala a DPI-1 naběhla z A.
  - **Pozor:** `openocd … program dpi.elf` a gdb `load` píšou od 10000000h přes tabulku oddílů, už je nepoužívat.
- **Přes USB (BOOTSEL, picotool):**
  1. tabulka oddílů `SAPI_DPI_partitions.uf2`: vzniká při každém překladu (`firmware/CMakeLists.txt`, picotool
     `partition create … --abs-block`), stejná pro obě karty a stejná jako ta, kterou dá `probe_load.py --pt`;
  2. nahrát ji, pak `picotool reboot -u`;
  3. nahrát firmware `.uf2` (zavaděč ho zapíše do oddílu podle rodiny).

  **Ještě neověřeno** (DPI-1L, DPI-1S).
- **Stav:** DPI-1 rev 1.2 č. 1 převedená 2026-12-04, DPI-1L a DPI-1S zatím ne.

## Ověřeno 2026-12-04 (DPI-1 rev 1.2, SAPI s CP/M u `A>`)

| Zkouška | Výsledek |
|---|---|
| aktualizace A → B (B prázdný) | 8 s, start z B „after an update“, potvrzení po 4 s, A smazán |
| aktualizace B → A (zbytky starého obrazu v A) | 16 s (mazání 9 s), potvrzení, B zůstal (A při stejné verzi vyhrává) |
| přes MCP `firmware_update` | totéž, stav po 0,5 s až do `done` |
| obraz DPI-1L | „a firmware for another board“, flash netknutá |
| soubor, který není UF2 (`PIP.COM`) | „not a UF2 file“ |
| obraz bez značky desky | „no mark of the board in the image“ |
| zkušební verze, která se nepotvrdí (`-DDPI_TEST_NO_BUY=1`) | start z B „not bought yet“, po ~17 s zpět na A, start normal |
| SAPI po všech zkouškách | CP/M u `A>`, SSTEST na B: a D:, problémy 0 |
| `dpi update … hold` | během mazání a zápisu `bus stats` bez provozu (předtím 12 895 čtení 01h/s); nový firmware studeným startem drží SAPI 1,4 s, reset, menu ECMONu; potvrzení |
| `hold` a `dpi update stop` během mazání | SAPI puštěné a resetované („SAPI reset“ v logu), provoz zpět, firmware dál z A |
| automatická: `NEW.UF2` ručně | po úspěchu uložen jako `DPI-1.UF2`, po potvrzení „runs“; při dalším startu rychlá kontrola 28 ms (CRC z DMA) |
| automatická: jiný obraz (`DPI_TEST_ALT`) jako `DPI-1.UF2`, `dpi restart cold` | hned při startu kontrola 2 s a zápis 15 s (bez webu), studený start, potvrzení, běží nový |
| automatická: verze bez potvrzení jako `DPI-1.UF2`, `dpi restart` | SAPI podržené při startu, zápis, zkouška, po 17 s zpět; starý při startu soubor přejmenoval na `DPI-1.BAD` |

- Z80 stál nejdéle 42 ms (mazání), 78 ms (potvrzení).
- Tlačítko na webu jsem v prohlížeči nezkoušel. Volá ale tatáž API, která jsem vyzkoušel přímo, a české texty sedí
  (zkouška vzorů překladu).

## Ještě zbývá

Před veřejným vydáním (`docs/plan.md`, bod 19):
- převést DPI-1L a DPI-1S, ověřit první nahrání přes USB a BOOTSEL (bez Debug Probe) a picotool s oddíly;
- tlačítko Update firmware vyzkoušet v prohlížeči (Edge i Firefox).

Hotové 2026-12-04: tabulka oddílů jako `.uf2` (překlad, `tools/release.py`), úloha Flash a F5 ve VS Code do oddílu A.

Postup v README firmwaru (Nahrání do Pico) je hotový, chybí v něm jen ověřené BOOTSEL.
