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
- **Nová verze na GitHubu** (2026-12-27): v téže dlaždici **Check on GitHub** (Zkontrolovat na GitHubu):
  - prohlížeč se zeptá API GitHubu na poslední vydání `mlukasek/SAPI_DPI-firmware`, jen po kliknutí; DPI sama na
    internet nechodí a PC musí mít přístup na internet;
  - když je vydání novější, ukáže poznámky a odkaz na `.uf2` pro tuhle desku. Soubor se stáhne do PC a nahraje
    se tlačítkem Update firmware ve stejném okně;
  - rovnou do DPI to nejde: server, ze kterého GitHub soubory posílá, stránce čtení nepovolí (chybí CORS);
  - text z GitHubu se vkládá jen jako text a odkaz se bere jen z vydání tohoto repa.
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
- **zapíše se, když se od běžícího firmwaru liší v jakémkoli bajtu**, tedy i na starší verzi;
- **SAPI stojí a pak se resetuje;**
- **soubor poslouží jednou** (Martin 2026-12-04 odpoledne): jakmile jeho firmware běží, nebo když už běžel, přejmenuje
  se na **`DPI-1.OLD`**. Nic ho pak nevrátí, ani firmware nahraný později kabelem nebo přes BOOTSEL. Dřív soubor
  zůstával a firmware z jiného zdroje by při startu přepsal zpátky.

Jak to probíhá (Martin 2026-12-04: hned při startu, ne později, kdy by zamrznutí SAPI nikdo nečekal):
1. **Hned při startu DPI**, po načtení `DPI.INI`, ještě před kartami, Wi-Fi a jádrem 1. **Bez souboru** se nic
   nekontroluje, start se nezdrží. Firmware ve zkoušce (po aktualizaci, ještě nepotvrzený) nic nekontroluje, rozhodne
   až ten, který zůstane.
2. **Se souborem** se kontroluje celý soubor (~2 s, porovnání stránek s flash).
   - **Stejný firmware, jako běží:** soubor se přejmenuje na `.OLD` a start pokračuje.
   - **Jiný:** firmware se zapíše hned, ještě při startu (asi 15 s, LED DPI-1 bliká 10 Hz, web a konzole ještě
     neběží). SAPI stojí:
     - **po zapnutí** ho drží brána studeného startu (`fwupdate_boot` drží WAIT i přes její 5s limit);
     - **po restartu DPI** ho DPI podrží sama.

     Do `/DPI/UPDATE/AUTO.TXT` se zapíše CRC zapsaného firmwaru, velikost a čas souboru a „tried“. DPI se restartuje
     do nového firmwaru. Ten studeným startem drží SAPI, než naběhnou karty, a pak ho resetuje.
3. **Nový firmware** se potvrdí 3 s po startu a hned přejmenuje soubor na `.OLD` (a smaže `AUTO.TXT`).
4. **Když se nový firmware nepotvrdí** a zavaděč vrátí starý, starý to hned při startu pozná podle `AUTO.TXT`:
   stejný soubor, ale jiné CRC běžícího firmwaru (přes DMA, 28 ms, soubor se nečte). Soubor přejmenuje na
   **`DPI-1.BAD`** (log, `dpi update`), takže se nezkouší při každém startu. Stejně skončí soubor, který neprojde
   kontrolou. Kdyby DPI vypnul někdo mezi potvrzením a přejmenováním, pozná to stejně (CRC sedí) a dá `.OLD`.

**Ruční aktualizace** (web, konzole, MCP) jde stejnou cestou: zdrojový soubor se do restartu přejmenuje na
`DPI-1.UF2` (případný starší tam čekající se smaže), po potvrzení nového firmwaru skončí jako `DPI-1.OLD`, po
nezdaru jako `.BAD`. `dpi update` ukáže i výsledek kontroly při startu.

**Při vývoji:** soubor po úspěchu zmizí, takže firmware nahraný kabelem už nic nepřepíše. Jen když tam soubor čeká
(nikdo ho ještě nezpracoval), zapsal by se při dalším startu: `tools/probe_load.py` ho proto pro jistotu přejmenuje
na `.OLD` sám.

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
   - **Studený start** (aktualizace s podrženým SAPI, i ze SD): potvrdí se už v bráně studeného startu, když karty
     běží a SAPI stejně stojí před resetem. SAPI se tak potom znovu nezastaví.
   - **Když potvrzení nevyjde** (jádro 1 zrovna čeká na jádro 0, třeba na blok RAM disku), zkouší se znovu každých
     0,25 s až 10 s.
   - **Kdyby se potvrzovalo za běhu SAPI s DRAM nebo namapovanou pamětí DPI-1**, SAPI se na to podrží a pak resetuje.
6. **Když se nepotvrdí** (spadne, zasekne se), zavaděč RP2350 se po 16,7 s vrátí ke starému oddílu.

**Pojistky** (kontrola kódu 2026-12-04, ověřeno na DPI-1):
- **Firmware ve zkoušce** (ještě nepotvrzený) další aktualizaci odmítne („not confirmed yet“). Mazal by jinak druhý
  oddíl, ve kterém je jediný potvrzený firmware.
- **`dpi restart` během aktualizace** se odmítne. Restart vyžádaný jinou cestou počká na konec aktualizace. Dřív by
  aktualizaci přerušil a podržené SAPI pustil bez resetu.
- **Operace s flash, která neproběhla**, protože jádro 1 čekalo na jádro 0, se zopakuje v dalším průchodu (nejvýš
  50×), aktualizace kvůli ní neskončí chybou.
- **`AUTO.TXT` nejde zapsat** (plná karta): aktualizace skončí chybou a soubor dostane `.BAD`. Jinak by se firmware,
  který nenaběhne, zapisoval při každém startu znovu.
- **Zavaděč restart do nového oddílu odmítne:** DPI se restartuje normálně do starého firmwaru.

**Proč operace s flash drží Z80:**
- Během mazání a zápisu flash vrací čtení z flash chybu sběrnice.
- Jádro 1 (obsluha sběrnice) z RAM celé neběží (`tools/flashref.py`).
- Proto při každé operaci: RDY low ze SIO (Z80 stojí na příštím cyklu), jádro 1 zaparkuje v RAM, jádro 0 smaže nebo
  zapíše, pak vše dál. Programy PIO se nemění.
- Jedna operace na průchod hlavní smyčkou: blok hlavní smyčky přes ~3 s zasekl PMD32-SD (odpoledne se to už
  neopakovalo, ani restart DPI uprostřed čtení; `docs/mereni.md`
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
  2. přetáhnout ji na disk `RP2350` (Pico v BOOTSEL);
  3. přetáhnout firmware `.uf2`: zavaděč ho zapíše do oddílu podle rodiny a spustí.

  **Ověřeno 2026-12-04 na DPI-1** (Windows, Pico do BOOTSEL přes `picotool reboot -u -f` místo tlačítka):
  - karta bez oddílů (Debug Probe: firmware od 10000000h, první sektor B smazaný), jako se starým firmwarem;
  - `SAPI_DPI_partitions.uf2` na disk: tabulka zapsaná (`picotool partition info`), **disk zůstal připojený**,
    BOOTSEL není potřeba mačkat znovu;
  - firmware `.uf2` na tentýž disk (13 s): zavaděč ho zapsal do **oddílu B** a spustil („after an update“), DPI se
    potvrdila, karty si podržely stav (`WARM.BIN`), SAPI bez resetu dál u `A>`;
  - **další přetažení** (karta s oddíly): do oddílu, ve kterém neběží (A), spuštění, potvrzení; po `dpi restart`
    dál z A;
  - **`picotool load -x dpi.elf -f`:** „can be downloaded in partition 1“, zapsal do B, spustil, tabulka zůstala.

  **DPI-1 má taky čip RP2350 A2** (Martin 2026-12-04), takže cesta přes BOOTSEL je ověřená i s chybou E10 (UF2 má
  pro A2 navíc blok `absolute` na 10FFFF00h, tabulka oddílů ho dovoluje). DPI-1L zbývá jen převést a projít regresí.
- **Stav:** DPI-1 rev 1.2 č. 1 převedená 2026-12-04, DPI-1L rev 1.2 č. 1 2026-12-05 (BOOTSEL), DPI-1S zatím ne.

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
| ze SD: `NEW.UF2` ručně | do restartu jako `DPI-1.UF2`, po potvrzení nového firmwaru `DPI-1.OLD`, `AUTO.TXT` smazaný |
| ze SD: běžící firmware jako `DPI-1.UF2`, `dpi restart` | při startu celá kontrola 2 s (jen jednou), „holds the running firmware“, `DPI-1.OLD` |
| ze SD: jiný obraz (`DPI_TEST_ALT`) jako `DPI-1.UF2`, `dpi restart cold` | při startu kontrola 2 s a zápis 15 s (bez webu), studený start (SAPI 1,4 s ve WAIT, reset), potvrzení, `DPI-1.OLD` |
| ze SD: verze bez potvrzení jako `DPI-1.UF2`, `dpi restart` | SAPI podržené při startu, zápis, zkouška, po 17 s zpět; starý při startu (28 ms) soubor přejmenoval na `DPI-1.BAD` |

- Z80 stál nejdéle 42 ms (mazání), 78 ms (potvrzení).
- Tlačítko na webu jsem v prohlížeči nezkoušel. Volá ale tatáž API, která jsem vyzkoušel přímo, a české texty sedí
  (zkouška vzorů překladu).

## Ještě zbývá

Před veřejným vydáním (`docs/plan.md`, bod 19):
- převést DPI-1L a DPI-1S stejně jako DPI-1 (BOOTSEL a picotool ověřené 2026-12-04 na DPI-1, čip A2 jako DPI-1L);
- tlačítko Update firmware vyzkoušet ve Firefoxu (v Chrome bez okna prošlo 2026-12-04, viz `docs/mereni.md`).

Hotové 2026-12-04: tabulka oddílů jako `.uf2` (překlad, `tools/release.py`), úloha Flash a F5 ve VS Code do oddílu A.

Postup v README firmwaru (Nahrání do Pico) je hotový, chybí v něm jen ověřené BOOTSEL.
