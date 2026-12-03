# sapisync: SAPIemu podle skutečného SAPI a jeden program na obou

`tools/sapisync.py` (2026-12-03, jen standardní knihovna Pythonu) dělá dvě věci:

- **`config`:** nastaví emulátor SAPIemu podle skutečného SAPI s kartou DPI, tedy karty, porty, ROM a vložené
  obrazy. Obsahy disků a RAM disků přenese jen na přání.
- **`run`:** pustí jeden program CP/M na železe i v emulátoru a ukáže obě obrazovky vedle sebe.

Porovnání je záměrně jen přibližné (Martin 2026-12-03): program může ovlivnit třeba ovladač karty. Firmware DPI se
kvůli tomu neměnil, skript používá web API a MCP DPI a MCP SAPIemu.

```
python tools/sapisync.py config [--images] [--zrmd] [--force] [--start]
python tools/sapisync.py run PROG.COM [PARAMETRY ...] [--wait S] [--until TEXT] [--hw-only | --emu-only] [--png]
python tools/sapisync.py screens [--png]
```

Společné volby:

- `--dpi HOST`: adresa DPI, výchozí `dpi1.local` (proměnná `DPI_HOST`).
- `--password`: heslo, když `SECRET.INI` nastavuje `[web] password` (proměnná `DPI_PASSWORD`; skript `SECRET.INI`
  nečte).
- `--emu-port N`: port MCP serveru SAPIemu, výchozí 8580.
- `--sapiemu DIR`: složka emulátoru, výchozí `E:/SAPI_GIT/SAPIemu-release` (proměnná `SAPIEMU`).

## `config`: sestava podle železa

Výsledek je `work/sapisync/<jméno>/<jméno>.sapi` (jméno = jméno DPI v síti, např. `dpi1`). Ve stejné složce jsou
kopie obrazů. Složka `work/` je mimo git. Když SAPIemu běží (okno i `sapiemu-cli --mcp`), skript do něj sestavu
nahraje (`load_machine`) a emulátor se zapne. S `--start` spustí okno SAPIemu se sestavou. Jinak jde soubor otevřít
v SAPIemu ručně.

**Co DPI neví, je v profilu rámu** `tools/sapisync/rack_v.sapi`: procesorová karta s ROM, propojky a sloty, ve
formátu `.sapi`.

- JPR-1V se vezme vždy, ostatní karty profilu jen ty, které jmenuje `[bench]` v `DPI.INI`. Profil má RAM-1V,
  AND-1V, ZRD-1V nebo ZRMD-1, CGA-1V a MPH-1V s propojkami jako `machines/sapi1v.sapi` v SAPIemu.
- Base fyzického RAM disku a MPH-1V se vezme z portů v `[bench]`.
- ROM: ECMON z PicoROM (`roms/jpr-1zi/JPR-1ZI_ECMON_2k_Martin.bin` v SAPIemu je stejný soubor jako
  `E:/SAPI_GIT/PicoROM/ECMON_2k_Martin.bin`). Obraz 2 KB se zopakuje přes 8 KB jako v PicoROM (`rom_8k.bin`).
  Jinou ROM dá `--rom SOUBOR`.
- Karty, které DPI emuluje, dostanou volné sloty. Když se nevejdou do osmi, sběrnice se změní na ARB-1C se 14 pozicemi.

**Převod `DPI.INI` na karty SAPIemu** (jen zapnuté karty, `/api/v1/status` `off`):

| DPI | SAPIemu |
|---|---|
| `[card.dpp]` | DPP-1 `base`, `pmd_channel` (s PMD32-SD, když je jednotka na ní) |
| `[card.ide]` | IDE-1 `ide_base`, `pmd_base`, `ide.image` (s PMD32-SD při `pmd=1`) |
| PMD32-SD (`disk`) | `pmd32sd`: složka s vloženými obrazy a `images.cfg`, mechaniky A–D jak jsou **teď** vložené |
| `[card.dsm]` DSM-1V | DSM-1V kanály A a B (`base`, `baud`), `connected=false`: konzole na AND-1V jako na železe |
| `[card.dsm]` DSM-1 | DSM-1 (kazetu `.DTP` jen ohlásí, SAPIemu chce WAV: `tools/tape.py dtp2wav`) |
| `[card.zrd]` | ZRD-1V / ZRMD-1 s obrazem, `mode=nosave` |
| `[card.rtc]` | `rtc=true` na ZRMD-1; samostatné hodiny 72421 SAPIemu nemá (ohlásí a vynechá) |
| `[card.rpd]` | RPD-1 `drive_a`, `drive_b` s ochranou zápisu |
| `[card.rmd]` | RMD-1 `size_kb`, `image`; jen na 40h (SAPIemu dekóduje RMD-1 svou PROM) |
| `[card.rtc1]` | RTC-1 `base` |
| `[card.dsp]` | DSP-1 s výchozími propojkami SAPIemu (ohlásí) |
| `[repo]`, `[net]` | DPI-1L `base`, `net`, `sd.folder` (`work/sapisync/<jméno>/sd`). DPI-1 je v SAPIemu taky DPI-1L, jen Repository API a NET |
| `[card.fdc]`, `[card.mfc]`, `[card.ram1v]` | zatím ne (ohlásí) |

Co nejde převést, skript vypíše řádkem s `!` a pokračuje.

**Obrazy:**

- Bez `--images` se nestahuje nic. Mechaniky, které ještě nemají kopii, zůstanou prázdné; už stažené kopie se
  použijí. `images.cfg` PMD32-SD se stáhne vždy, je malý a bez něj SAPIemu nezná geometrii obrazů.
- S `--images` se stáhnou vložené obrazy, ale jen ty, které se od minula změnily.
  - Změnu pozná podle velikosti a času na SD (výpis `/api/v1/files`) a podle času kopie na PC. Stav je
    v `sapisync.json`.
  - Obraz v použití se stahuje přes kartu, jak je v tu chvíli (od 2026-12-03, `sdg_open_read`).
  - SAPIemu zapisuje přímo do kopií, proto změna v emulátoru znamená nové stažení.
  - FAT měří čas po minutách a obraz v použití ho mění jen při zápisu na SD. Při pochybnosti pomůže `--force`.
- `--zrmd` přenese obsah fyzické ZRD-1V / ZRMD-1:
  1. `ramdisk save /SAPISYNC/ZRD60.BIN` na DPI (bus master, 4 MB asi za 10 s);
  2. stažení do `ramdisk/`.

  Čtení není okamžik: Z80 běží mezi kusy po 4 KB. Proto ho dělat, když SAPI čeká u `A>`. Bez `--zrmd` se použije
  starší kopie, nebo obsah z profilu (`media/zrmd-1/...` SAPIemu).
- Zpátky na DPI se nic nepřenáší.

## `run`: stejný program na obou

1. Na obou musí CP/M čekat u `A>`. SAPIemu po zapnutí ukazuje menu ECMONu a dostane volbu `--boot` (výchozí 3).
2. **Železo (DPI-1):** program jde na SD do `/DPI/RUN/` a spustí ho `bus run` (MCP `run`), jako by ho někdo napsal za
   `A>`: přes NMI s FCB a příkazovým řádkem, návrat na teplý start ([sapimem.md](sapimem.md)).
3. **SAPIemu:** totéž bez NMI:
   - emulátor se zastaví (`pause`);
   - FCB 1, FCB 2 a příkazový řádek jdou na 005Ch–00FFh (stejný výpočet jako `fcb_fill` v `firmware/sapimem.c`);
   - program se nahraje na 0100h (`load_binary`);
   - SP = (0006h) − 2 s nulou na zásobníku (RET jde na teplý start), PC = 0100h;
   - emulátor se rozběhne (`resume`).
4. Po `--wait` sekundách (výchozí 3), nebo když je text `--until` na obou obrazovkách, vypíše obrazovky vedle sebe:
   AND-1V přes MCP DPI (`screen`), SAPIemu přes `screen_text`. Řádky, které se liší, mají `*`. Kurzor, který
   SAPIemu kreslí na konci řádku, se nepočítá.
5. `--png` uloží snímek obrazovky SAPIemu do `work/sapisync/`. `--hw-only` a `--emu-only` pustí jen jednu stranu.

**DPI-1L:** `run` na železe neumí, protože DPI-1L nemá bus master do paměti (bez `bus run` a `screen`). Zbývá
`--emu-only` a program na železe spustit ručně (`DPI GET`).

`screens` jen ukáže obě obrazovky.

## Testovací program `cpm/sstest.asm`

`SSTEST.COM` (350 B) vypíše:

- svůj příkazový řádek;
- verzi BDOS;
- soubory jednotky jako `DIR`, čtyři na řádek, a jejich počet.

Rozdíl mezi disky na železe a v emulátoru je tak hned vidět: `sstest`, `sstest d:`, `sstest b:*.com`.

## Ověřeno 2026-12-03

Na DPI-1 rev 1.2 v rámu (`dpi1`, firmware po 0.5.3) a SAPIemu release 0.7.1-beta (`sapiemu-cli --mcp` i okno):

- **`config --images --zrmd`** za 3 min 18 s:
  - ZRD-1V `ramdisk save` 10,3 s a stažení 4 MB 5,4 s;
  - DEMO.2MB 2,7 s;
  - 128 MB IDE 177 s (0,74 MB/s).
- **Druhý `config --images`** za 2 s, nic nestahoval.
- **Sestava v SAPIemu:**
  - karty JPR-1V (ECMON 2 KB → 8 KB), RAM-1V, AND-1V, DPP-1 s PMD32-SD (DEMO.2MB, SLUZEB_A.8SD), ZRD-1V na 60h,
    IDE-1, DSM-1V, DPI-1L na B0h;
  - po zapnutí stejné menu ECMONu jako železo, po volbě 3 stejné hlášení CP/M.
- **`run cpm/hello.com`:** stejný text. Liší se jen řádek `INIT HDD`, jméno IDE disku (`DPI-1 IDE disk` proti
  `SAPIemu IDE disk`).
- **`run cpm/sstest.com`** na A: (obsah fyzické ZRD-1V, D6h souborů), B: (IDE, 2Ch) a D: (PMD32-SD, 2Ch): obrazovky
  stejné.
- **Do běžícího emulátoru** (`load_machine` s absolutní cestou) i **`--start`** (okno SAPIemu s `--machine`
  a `--mcp-port`) funguje.

Na SD kartě DPI po zkouškách zůstaly `/SAPISYNC/ZRD60.BIN` (obsah ZRD-1V) a `/DPI/RUN/` (`HELLO.COM`, `SSTEST.COM`).

## Možná později

- **V SAPIemu přímo z GUI:** předávací zadání [../sapiemu_rack.md](../sapiemu_rack.md) (2026-12-03, Martin ručně
  skript pouštět nebude):
  - Soubor → „Sestava podle SAPI s DPI…“;
  - „Spustit program CP/M…“ v emulátoru i na SAPI;
  - okno „Obrazovka SAPI (DPI)“.
- `run` pro DPI-1L přes konzoli CP/M na emulované lince (MCP `cpm`), když je na ní konzole.
- Přesnější porovnání (výsledek programu přes port, měření času) jen když bude potřeba.
