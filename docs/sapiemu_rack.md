# Zadání: SAPIemu podle skutečného SAPI s DPI a jeden program na obou

Předávací zadání pro vývoj SAPIemu (2026-12-03), Martin ho předá Claudovi SAPIemu.

**Co Martin chce:**
- Emulátor se nastaví podle skutečného SAPI s kartou DPI: karty, porty, ROM a vložené obrazy. Obsahy disků
  a RAM disků se přenesou jen na přání.
- Stejný program CP/M jde pustit v emulátoru i na skutečném SAPI.
- Porovnání stačí přibližné, obrazovky vedle sebe: program může ovlivnit třeba ovladač karty.
- Skript ručně pouštět nebude, proto to patří do GUI SAPIemu.
- **Jednoduše:** velký návrh (testovací port, referenční výsledky, měření času) Martin odmítl.

**Vzor je ověřený skript** `tools/sapisync.py` v tomto repu (`..\SAPI_DPI-firmware`, GPLv3, stejný autor, kód jde
převzít). Ověřený je 2026-12-03 na DPI-1 rev 1.2 a SAPIemu release 0.7.1-beta.

| Co | Kde |
|---|---|
| celý postup (sestava, obrazy, spuštění programu) | `tools/sapisync.py` (`build_machine`, `Media`, `emu_run`, `low_page`) |
| popis a výsledky ověření | [funkce/sapisync.md](funkce/sapisync.md) |
| karty, které DPI nezná (Martinův rám) | `tools/sapisync/rack_v.sapi` |
| testovací program (výpis adresáře) | `cpm/sstest.asm` |
| web API a MCP DPI | [funkce/web.md](funkce/web.md), [funkce/mcp.md](funkce/mcp.md), `firmware/web_api.c`, `firmware/mcp.c` |
| `bus run` (program CP/M přes NMI) | [funkce/sapimem.md](funkce/sapimem.md) |
| `DPI.INI` | [konfigurace.md](konfigurace.md) |

Firmware DPI se kvůli tomu nemění, všechno potřebné umí. Zpátky na DPI se nic nezapisuje, kromě programu do
`/DPI/RUN/` a zálohy RAM disku do `/SAPISYNC/`.

## 1. Co přibude v SAPIemu

1. **Soubor → „Sestava podle SAPI s DPI…“** (EN „Machine like the SAPI with a DPI…“):
   - dialog s adresou DPI (výchozí `dpi1.local`, pamatuje si poslední) a heslem (jen na dobu běhu, neukládat);
   - základ s kartami, které DPI nezná (§3), a dvě volby: „i obrazy disků“, „i obsah RAM disku v rámu“;
   - SAPIemu sestaví sestavu (§3), stáhne obrazy (§4), uloží ji do Mých sestav a zapne ji;
   - upozornění (co nejde převést) ukáže v seznamu.
2. **Stroj → „Spustit program CP/M…“** (EN „Run a CP/M program…“):
   - soubor `.COM`, parametry a dvě zaškrtávátka „v emulátoru“ a „na SAPI (DPI)“ (§5);
   - druhé jen když je známá DPI-1 (z dialogu 1 nebo zadaná adresa).
3. **Okno „Obrazovka SAPI (DPI)“:** text AND-1V skutečného SAPI vedle obrazovky emulátoru, řádky, které se liší,
   označené (§6). Otevře se samo po bodu 2 se zaškrtnutým SAPI.
4. **Volitelně MCP**, aby to šlo i bez GUI:
   - `dpi_machine {host, password?, images, ramdisk}`;
   - `cpm_run {path, args, sapi}`;
   - `dpi_screen {}`.

## 2. Přístup k DPI

- **HTTP na portu 80**, adresa jméno nebo IP. `dpi1.local` přeloží Windows sám (mDNS, ověřeno `getaddrinfo`).
- **Web API `/api/v1/…`:**
  - každý dotaz potřebuje hlavičku `X-DPI: 1`, jinak 403 (ochrana proti CSRF);
  - s heslem navíc `X-Password: <heslo>`. Heslo zadá uživatel. Na DPI je v `/DPI/SECRET.INI`, ten nikdy nečíst.
- **MCP:** `POST /mcp`, `Content-Type: application/json`, s heslem `Authorization: Bearer <heslo>`.
  - JSON-RPC 2.0 `tools/call` s `{"name":…, "arguments":{…}}`, bez relace a bez SSE.
  - Odpověď: `{"result":{"content":[{"type":"text","text":"…"}],"isError":false}}`.
- **Stahování je pomalé:** 128 MB obrazu IDE trvá asi 3 minuty (0,74 MB/s). Patří do vlákna na pozadí s průběhem
  a možností zrušit. Najednou běží na DPI jen jedno stahování.

| Dotaz | Odpověď |
|---|---|
| `GET /api/v1/status` | JSON: `board` (`DPI-1` / `DPI-1L`), `fw`, `wifi.host`, `cards`, `off` (§7) |
| `GET /api/v1/file?path=/DPI/DPI.INI` | text `DPI.INI` |
| `GET /api/v1/view?cmd=disk` | bloky JSON, PMD32-SD: kde je a co má vložené **teď** (§7) |
| `GET /api/v1/view?cmd=ramdisk` | bloky JSON, stav úlohy `ramdisk save` (§7) |
| `GET /api/v1/files?dir=/PMD32` | `{"dir":…, "files":[{"n":jméno, "s":velikost, "d":0/1 složka, "t":"RRRR-MM-DD HH:MM", "u":1 v použití}]}` |
| `GET /api/v1/file?path=/X/Y` | soubor, přesně `s` bajtů. Obraz, který má karta otevřený, se čte přes kartu, jak je v tu chvíli |
| `POST /api/v1/cmd?expert=1`, tělo = řádek konzole | text odpovědi |
| `POST /api/v1/mkdir?path=/X` | 409 `{"error":"exists"}`, když už je: nevadí |
| `PUT /api/v1/file?overwrite=1&path=/X/Y`, tělo = soubor | nahrání. Bez `overwrite=1` existující soubor 409 |
| MCP `screen` `{"rows":20}` | 20 řádků textu AND-1V v UTF-8, bez mezer na konci; jen DPI-1 |
| MCP `run` `{"file":"/DPI/RUN/X.COM","args":"…"}` | `/DPI/RUN/X.COM at 0100h, started by NMI (the CCP at CE00h)`; chyba `isError:true`; jen DPI-1 |

## 3. Sestava

Postup je `build_machine` v `tools/sapisync.py`.

**Základ s kartami, které DPI nezná** (procesorová karta s ROM, propojky, sloty):
- Je to běžná sestava `.sapi`. Dodat ji jako `machines/dpi/sapi1v_dpi.sapi` s obsahem `tools/sapisync/rack_v.sapi`
  (Martinův rám: JPR-1V s ECMON, RAM-1V, AND-1V, ZRD-1V nebo ZRMD-1, CGA-1V, MPH-1V; propojky jako `sapi1v.sapi`).
- V dialogu jde vybrat jiná sestava, třeba z Mých sestav.
- **Z karet základu se vezme:**
  - procesorová karta (JPR…) vždy;
  - ostatní jen ty, které jmenuje `[bench]` v `DPI.INI`, z každého typu první (základ může mít na jednom slotu
    ZRD-1V i ZRMD-1 jako dvě možnosti).

**`[bench]` v `DPI.INI`** (fyzické karty v rámu):
- Tvar je `ports=JPR-1V:00-02,ZRD-1V:60-63`, `write=RAM-1V:63`, `other=AND-1V,CGA-1V`.
- **Porty jsou šestnáctkově bez „h“.**
- Base fyzické ZRD-1V, ZRMD-1 a MPH-1V = první port jejich rozsahu.
- Typ z `[bench]`, který základ nemá, se ohlásí a vynechá.

**ROM:**
- V PicoROM je ECMON 2 KB, stejný soubor jako `roms/jpr-1zi/JPR-1ZI_ECMON_2k_Martin.bin` (ověřeno `cmp`).
- PicoROM ho opakuje přes celých 8 KB 28C64. Obraz menší než 8 KB se proto zopakuje (`sapisync` píše `rom_8k.bin`,
  stejně jako `tools/hwbench/emu_run.py`).

**`DPI.INI`:** řádky `klíč=hodnota`, komentář od `;` za mezerou, sekce a klíče bez ohledu na velikost písmen.
Porty jako `28h`.

**Karty, které DPI emuluje:** sekce platí, když nemá `enable=0` a není v `status.off[].section`.

| `DPI.INI` | karta SAPIemu |
|---|---|
| `[card.dpp]` `base`, `pmd_channel` | DPP-1 `base`, `pmd_channel`; `pmd32sd`, když je PMD32-SD na DPP-1 |
| `[card.ide]` `ide_base`, `pmd_base`, `image`, `readonly` | IDE-1 `ide_base`, `pmd_base`, `ide {image, create_mb:0, readonly}`; `pmd32sd`, když je PMD32-SD na IDE-1 |
| PMD32-SD podle `view disk` (ne podle `[pmd32]`: mechaniky jdou měnit za běhu) | `pmd32sd {sd_card: složka kopií, drives:[A–D], card_locked:false, startup_ms:0}` |
| `[card.dsm]` `type=DSM-1V`, `base`, `baud`, `base_b`, `baud_b` | DSM-1V `a {enabled, base, baud, connected:false}`, `b` totéž (bez `base_b` `enabled:false`) |
| `[card.dsm]` `type=DSM-1` | DSM-1 `base`, `baud`, `connected:false`; kazetu `.DTP` jen ohlásit (WAV: `tools/tape.py dtp2wav`) |
| `[card.zrd]` `type` ZRD-1V / ZRMD-1, `base`, `image` | ten typ, `base`, `image`, `mode:"nosave"` |
| `[card.rtc]` (72421) | `rtc:true` na ZRMD-1 v sestavě, jinak ohlásit (samostatné 72421 SAPIemu nemá) |
| `[card.rpd]` `folder`, `drive_a/b`, `wp_a/b` | RPD-1 `drive_a/b {image, write_protect}` |
| `[card.rmd]` `base`, `size`, `image` | RMD-1 `size_kb`, `image`; jen base 40h, jinak ohlásit |
| `[card.rtc1]` `base` | RTC-1 `base` |
| `[card.dsp]` | DSP-1 s výchozími propojkami, ohlásit |
| `[card.fdc]`, `[card.mfc]`, `[card.ram1v]` (jen DPI-1) | `sapisync` zatím jen ohlásí; SAPIemu ty karty zná, převod klíčů může doplnit (`common/fdc.c`, [konfigurace.md](konfigurace.md)) |
| `[repo]` `port`, `[net]` `relay` (host:port), `transport` | DPI-1L `base`, `net {transport, host, port}`, `sd.folder` = `work/dpi/<jméno>/sd` |

**Další pravidla:**
- `connected:false` u linek DSM: na železe je konzole CP/M na AND-1V, dokud se při startu nepřipojí terminál (DCD).
- DPI-1 je v emulátoru taky DPI-1L. Má jen Repository API a NET, bus master a okno do paměti nejsou potřeba.
- **Sloty:** karty základu na svých slotech, emulované karty do volných slotů od nejnižšího. Když se nevejdou do
  osmi, sběrnice `ARB-1C` se 14 pozicemi.
- **Jméno:** „SAPI-1 jako dpi1 (datum čas)“ (`wifi.host` ze `status`). Popis: odkud a co je fyzické a co emulované.

Pro Martinův rám dnes vyjde:

```
X1 JPR-1V   rom_8k.bin (ECMON)            X5 ZRD-1V  base 60h, image ZRD60.BIN (obsah fyzické karty)
X2 RAM-1V                                 X6 IDE-1   58h, 5Ch, SAPI_HDD.IMG (128 MB)
X3 AND-1V   F800h                         X7 DSM-1V  A 10h 115200 Bd, B 14h 38400 Bd
X4 DPP-1    28h, PMD32-SD kanál 2:        X8 DPI-1L  B0h
            DEMO.2MB, SLUZEB_A.8SD
```

## 4. Obrazy

- **Kopie** jsou v `work/dpi/<jméno>/` (`pmd32/`, `ide/`, `ramdisk/`, `rpd/`, `rmd/`, `sd/`) a sestava na ně ukazuje
  absolutní cestou. `media_path` u cest mimo `media/` pracovní kopii nedělá, emulátor tedy zapisuje přímo do nich.
- **`images.cfg`** ze složky PMD32-SD se stáhne vždy. Je malý a bez něj PMD32-SD obraz nevloží („error 9“).
- **Bez volby „i obrazy“** se nestahuje nic. Použijí se dřívější kopie. Mechanika bez kopie zůstane prázdná
  a ohlásí se.
- **S volbou „i obrazy“** se stáhnou jen změněné obrazy. Ke každé kopii se zapíše:
  - cesta na DPI;
  - velikost `s` a čas `t` z výpisu `/api/v1/files`;
  - čas kopie na PC.

  Stahuje se znovu, když se cokoli z toho liší: změna na DPI, nebo zápis v emulátoru. `sapisync` to drží
  v `sapisync.json`.
  - FAT má čas po minutách a obraz v použití ho mění až při zápisu na SD, proto se hodí tlačítko „stáhnout vše“.
- **Obsah fyzického RAM disku v rámu** (volba „i obsah RAM disku“, ZRD-1V nebo ZRMD-1 z `[bench]`):
  1. `POST /api/v1/cmd?expert=1` s tělem `ramdisk save SAPISYNC/ZRD60.BIN` (jméno `<ZRD|ZRMD><base>.BIN`; složku
     napřed `mkdir /SAPISYNC`);
  2. každou sekundu `GET /api/v1/view?cmd=ramdisk`, blok s `info` obsahujícím `real card`:
     - řádek `job` různý od `none` = běží;
     - pak řádek `last job` musí obsahovat jméno souboru a ne `stopped` ani `failed`;
  3. stáhnout (4 MB) a dát kartě `mode:"nosave"`.

  Uložení 4 MB trvá asi 10 s a stažení 5 s. DPI čte kartu jako bus master po kusech a Z80 mezi nimi běží, proto
  jen když SAPI čeká u `A>`. Bez volby se vezme dřívější kopie, nebo obraz ze základu.
- Zpátky na DPI se nic nekopíruje.

## 5. Spustit program CP/M

**V emulátoru** (`emu_run` a `low_page` v `sapisync.py`):
1. CP/M musí čekat u výzvy: na 0000h a 0005h je `JP`, BDOS = slovo na 0006h.
   - Po zapnutí sestavy je na obrazovce menu ECMONu a uživatel napřed zvolí 3.
   - Když poslední neprázdný řádek obrazovky není `A>`…`P>`, upozornit (program by přerušil, co běží).
2. Program nesmí sahat do CCP: 0100h + délka ≤ BDOS − 6 − 800h.
3. Zastavit emulaci a zapsat 005Ch–00FFh jako CCP:
   - FCB 1 z prvního parametru, FCB 2 z druhého. Tvar `[d:]jméno[.typ]`, velká písmena, `*` doplní `?`, jinak mezery,
     ostatní bajty 0.
   - Na 0080h délka příkazového řádku a pak text ` PARAM1 PARAM2` velkými písmeny, nejvýš 126 znaků.
4. Program na 0100h.
5. SP = (0006h) − 2 a na zásobník 0000h: `RET` programu jde na teplý start.
6. PC = 0100h a pustit emulaci.

Přerušení zůstanou, jak je měl CCP. Na DPI-1 dělá totéž můstek přes NMI (`firmware/sapimem.c`
`sapimem_cpm_start`).

**Na SAPI** (jen DPI-1):
1. `status.board` musí být `DPI-1`. DPI-1L nemá bus master do paměti, zaškrtávátko je pak nedostupné s vysvětlením.
2. MCP `screen`: poslední neprázdný řádek musí být `A>`…`P>`. Jinak nespouštět a ukázat proč.
3. `mkdir /DPI/RUN`, pak `PUT /api/v1/file?overwrite=1&path=/DPI/RUN/<JMÉNO.COM>`.
4. MCP `run` s `file` a `args` (parametry oddělené mezerou). Text odpovědi ukázat, `isError` jako chybu.

**Martinovo SAPI je skutečný počítač.** Na zkoušky na jeho rámu se nejdřív zeptat Martina. `run` přeruší, co SAPI
dělá. Proto jen u `A>` a jen na pokyn uživatele.

## 6. Okno „Obrazovka SAPI (DPI)“

- Text 64 × 20 z MCP `screen`, při otevřeném okně jednou za sekundu, a tlačítko „Obnovit“.
  - Každé čtení zastaví Z80 asi na 150 µs na řádek, tedy 3 ms za sekundu.
  - Číst jen při otevřeném okně a nejvýš 1× za sekundu.
- Vedle obrazovka emulátoru (`screen_text`). Řádky, které se liší, označené. Kurzor, který SAPIemu kreslí na konci
  řádku (`▒`), se nepočítá, AND-1V na skutečném SAPI ho ve VRAM nemá.
- Písmo a barva jako AND-1V v emulátoru, když to jde snadno. Jinak stačí text.
- `screen` je jen na DPI-1 a jen když je MAP1 = L (CP/M). Program s CGA-1V na C000h obrazovku AND-1V nepřečte.

## 7. Skutečné odpovědi DPI-1 (2026-12-03)

`GET /api/v1/status`, zkráceno:

```json
{"board":"DPI-1","board_ok":true,"fw":"0.5.3","sapi":true,"wifi":{"state":"connected","ip":"192.168.1.173",
 "host":"dpi1"},"password":false,"problems":[],
 "off":[{"name":"ZRD-1V","section":"card.zrd","port":96},{"name":"RMD-1","section":"card.rmd","port":64},
        {"name":"RTC-72421","section":"card.rtc","port":112},{"name":"RPD-1","section":"card.rpd","port":32},
        {"name":"RTC-1","section":"card.rtc1","port":160},{"name":"DSP-1","section":"card.dsp","port":72}],
 "cards":[{"name":"DSM-1","port":16},{"name":"DPP-1","port":40},{"name":"IDE-1","port":88},
          {"name":"Repository","port":176}]}
```

`GET /api/v1/view?cmd=disk`; drive je `jméno, geometrie` nebo `empty`, karta je v `info`:

```json
[{"name":"PMD32-SD","info":"on DPP-1 2Ch","s":0,"lines":[{"l":"folder","v":"/PMD32"},
 {"l":"drive A","v":"DEMO.2MB, 255 tracks x 64 sectors"},{"l":"drive B","v":"SLUZEB_A.8SD, 77 tracks x 26 sectors"},
 {"l":"drive C","v":"empty"},{"l":"drive D","v":"empty"}]}]
```

`GET /api/v1/view?cmd=ramdisk` po úloze:

```json
[{"name":"ZRD-1V","info":"60h-63h, the real card (bus master)","s":0,"lines":[{"l":"job","v":"none"},
 {"l":"last job","v":"saved to /SAPISYNC/ZRD60.BIN: 4194304 bytes in 10343 ms, CRC32 41464F0A","s":1},
 {"l":"Z80","v":"190564 accesses, the last 1124112 ms ago"}]}]
```

`GET /api/v1/files?dir=/SAPISYNC`:

```json
{"dir":"/SAPISYNC","files":[{"n":"ZRD60.BIN","s":4194304,"d":0,"t":"2026-12-03 16:29"}]}
```

`DPI.INI` Martinovy DPI-1, část (celý přes `GET /api/v1/file?path=/DPI/DPI.INI`):

```ini
[repo]
enable=1
port=B0h                ; command/status port, data on port+1
[net]
relay=api.mzpico.com:80
transport=ws
[card.dpp]
type=DPP-1
base=28h
pmd_channel=2
enable=1
[card.ide]
type=IDE-1
ide_base=58h
pmd_base=5Ch
image=/IDE/SAPI_HDD.IMG
pmd=0
enable=1
[card.dsm]
type=DSM-1V
base=10h
baud=115200
base_b=14h
baud_b=38400
enable=1
[card.zrd]
type=ZRD-1V
base=60h
image=/RAMDISK/RD.BIN
enable=0
[bench]
ports=JPR-1V:00-02,ZRD-1V:60-63
write=RAM-1V:63
other=AND-1V
```

## 8. Ověření

Vzorem je výsledek `python tools/sapisync.py config --images --zrmd` ([funkce/sapisync.md](funkce/sapisync.md),
„Ověřeno 2026-12-03“). Skript jde pustit na porovnání: `work/sapisync/dpi1/dpi1.sapi` v repu firmwaru.

1. Sestava z dialogu má stejné karty, porty a obrazy jako `dpi1.sapi` (cesty se liší).
2. Po zapnutí menu ECMONu, po volbě 3 hlášení CP/M:
   - stejné jako na železe;
   - jen řádek `INIT HDD` má jiné jméno IDE disku (`SAPIemu IDE disk` proti `DPI-1 IDE disk`).
3. **Druhé načtení s obrazy** nestáhne nic. Po zápisu na D: v emulátoru stáhne jen obraz D:.
4. **„Spustit program CP/M“** na obou:
   - `cpm/hello.com` vypíše stejný text;
   - `cpm/sstest.com` s parametry `a:`, `b:`, `d:` dá stejný výpis:
     - A: (obsah fyzické ZRD-1V) D6h souborů;
     - B: (IDE) 2Ch;
     - D: (PMD32-SD) 2Ch.

   Okno „Obrazovka SAPI“ neukáže žádný rozdíl kromě `INIT HDD`.
5. **DPI-1L** (`status.board`): sestava se načte, „na SAPI“ a okno obrazovky jsou nedostupné s vysvětlením.
