# Paměť SAPI z PC: nahrání a spuštění programů, zprávy na AND-1V (jen DPI-1)

DPI-1 jako bus master čte a zapisuje celou paměť SAPI (0000h–FFFFh, `common/bm_dpi1.c`). Z80 se při tom na
chvíli zastaví (/HOLD), mezi kusy běží dál. Program se spouští přes **NMI** (bit INT1 latche U9 → /INT1 → Z80
skočí na 0066h). Kód: `firmware/sapimem.c`, příkazy v `firmware/commands.c`, nástroj `tools/sapimem.py`.

## Z PC: `tools/sapimem.py` (na Windows i `tools\sapimem.cmd`)

```text
sapimem load PROG.HEX [--go [ADDR]]        Intel HEX na své adresy (start: záznam 03/05, jinak nejnižší adresa)
sapimem load PROG.BIN --addr 8000 [--go]   binárně od --addr (.COM bez --addr od 0100h)
sapimem run PROG.COM [PARAMETRY ...]       program CP/M, jako by ho někdo napsal za A>
sapimem go 8000                            spustit, co už v paměti je
sapimem dump OUT.HEX|OUT.BIN --addr 0 --len 10000
sapimem say "Hotovo, můžeš"                pruh se zprávou nahoře na obrazovce AND-1V
sapimem say                                řádek pod zprávou zpět
```

- **Cesta k DPI:** konzole na USB (`--port`, výchozí proměnná prostředí `DPI_PORT`, jinak COM8), nebo Wi-Fi
  (`--web dpi1.local`): soubor jde na SD do `/DPI/LOAD/<jméno>` a DPI ho nahraje odtamtud. Heslo k webu jen
  z proměnné prostředí (`--password-env`, výchozí `DPI_PASSWORD`), nikdy na příkazové řádce. `dump` jen přes USB.
- **Rychlost přes USB:** zápis 256 B na příkaz `memput` (DPI každý kus přečte zpět, vadný kus se pošle znovu),
  64 KB za 16 s. Čtení (`memdump`) 64 KB za 3,5 s. Přes Wi-Fi se soubor nahraje celý a DPI ho zapíše sám.
- Port konzole nesmí mít otevřený jiný program (Tera Term).

## Příkazy konzole DPI

| Příkaz | Co dělá |
|---|---|
| `bus peek <addr> [n]`, `bus poke <addr> <bajty…>` | čtení / zápis paměti (hex) |
| `bus dump <addr> [n] [map]` | výpis hex a text (ASCII a česká písmena KOI-8čs2 C0h–FFh), nejvýš 4 KB (výchozí 256 B); od F800h pomalý strobe (AND-1V), `map` (bity 7–6 portu 63h, `C0` = CGA-1V) přepnutý na dobu čtení (2026-10-20) |
| `bus load <soubor> [addr]` | soubor ze SD do paměti: `.HEX` na své adresy, jinak binárně od addr (výchozí 0100h) |
| `bus go <addr>` | spuštění přes NMI |
| `bus run <soubor.COM>\|- [parametry]` | program CP/M ze SD (`-`: už je na 0100h) jako od CCP |
| `bus map <b7b6> peek\|poke\|fill …` | paměť s MAP1/MAP2 na chvíli přepnutými přes port 63h (CGA-1V: `C0`) |
| `bus map <b7b6>\|FF probe <adresa> [n] [slow]` | je tam paměť? každý bajt čtený se sběrnicí nabitou na 00h a FFh, `*` = nic nebudí (prázdná sběrnice vrátí nabití); `FF` = mapa jak ji má Z80, `slow` = strobe 1,5 µs pro grafické karty; totéž dělá `bench check` (`konfigurace.md`) |
| `bus say [text]`, `bus say "text?"` | zpráva na horním řádku AND-1V; bez textu řádek zpět; `?` jen v uvozovkách |
| `memput <addr> <hex> <součet>`, `memdump <addr> <len>` | pro `tools/sapimem.py` (neukazují se v nápovědě) |

## Jak se spouští

- **`go`:** na 0066h se na chvíli zapíše `JP addr`, puls NMI, za 2 ms se tři původní bajty vrátí (pokud je program
  mezitím sám nepřepsal). Program dostane zásobník přerušeného programu (o návratovou adresu víc) a **vypnutá
  přerušení** (NMI nuluje IFF1). Když skončí `RETN`, vrátí se do přerušeného programu (test `tests/z80/nmihi.asm`).
  NMI je tu krátký puls: kdyby se vzalo dvakrát (2026-10-23, [debug.md](debug.md) „Dvojité NMI“), skočí podruhé na
  `addr` za pár µs, dřív než program cokoli udělá. Programům, které se nevracejí (`bench test`, `bus go` vlastních
  programů), to nevadí. Program končící `RETN` by v tom případě proběhl dvakrát a vrátil se s vypnutým přerušením.
  Ošetření jako u `run` by chtělo čekací smyčku v půjčené RAM a její vrácení se může potkat s testem paměti
  0000h–7FFFh z `bench test`, proto ne.
- **`run` (CP/M):** jen když **CCP čeká na příkaz**. NMI přeruší cokoli, co Z80 právě dělá, třeba i zápis na disk.
  - Kontrola, že na 0000h a 0005h je `JP`; CCP začíná na `(0006h) − 6 − 800h` (CP/M 2.2, tady CE00h).
  - Program na 0100h, nejvýš po začátek CCP (CCP během nahrávání pořád běží).
  - FCB 1 (005Ch), FCB 2 (006Ch) a ocas příkazu (0080h) jako od CCP: velká písmena, `d:`, `*` → `?`.
  - Těsně pod CCP můstek 46 B (`SAPIMEM_CPM_STUB`): `LD SP,(0006h)`, `LD A,I` a `PUSH AF` (P/V = přerušení CCP),
    HERE = 1 a čeká na GO; pak vrátí 3 bajty FCB 1 pod skokem na 0066h, na zásobník 0000h (konec programu = teplý
    start) a 0100h, `EI` jen když CCP měl přerušení zapnutá, `RETN` na 0100h.
  - **Proti dvojitému NMI** (2026-10-23): DPI drží /INT1 dole, dokud můstek nehlásí HERE (do 300 ms, jinak chyba
    a FCB zpět), zapíše na 0066h `RETN`, pustí /INT1, po 200 µs zapíše GO. Druhé NMI od náběžné hrany se tak vrátí
    do čekání můstku; dřív by po vrácení FCB skočilo do dat FCB. Ověřeno s 3 NMI navíc v čekání (dočasný firmware):
    FCB, FCB 2, ocas i 0066h–0068h správně, přerušení CCP zachovaná (s `DBGCOND`, vypnutá i zapnutá); `HELLO.COM`
    (BDOS 9 a `RET`) 10× vypsal text a vrátil se do CCP.
- Na DPI-1L nic z toho není (jen I/O cykly, žádné /INT1).

## Přepnuté mapování (MAP1/MAP2)

- Port 63h zapisují RAM-1V (b6 MAP1, b7 MAP2) i ZRMD-1 (b0–5 = A16–A21 RAM disku, b6–7 přes JP2 na MAP).
  `sapimem_mapped()` v **jednom** držení sběrnice zapíše 63h = (b0–5, jak je Z80 nechal, podle `zrd_shadow`) | mapa,
  přečte MAP1/MAP2 v U6, čte nebo zapisuje paměť (pomalý strobe) a 63h vrátí. Z80 jiné mapování nikdy neuvidí.
- Nejvýš 1 KB na jedno držení (asi 4 ms s vypnutými přerušeními v Picu), `fill` jde po 1 KB. Odmítne, když Z80
  posledních 50 ms pracoval s RAM diskem (60h–63h).
- CGA-1V autora: C000h při MAP1 = MAP2 = H (`bus map C0 …`). RAM-1V má při MAP1 = H díru na C000h–FFFFh.

## Zprávy na AND-1V

- VRAM AND-1V je v tomto SAPI na F800h (MAP1 = L), 64 × 20 znaků, řádek = 64 B, znaky KOI-8čs2, bez atributů.
- `bus say` napíše na řádek 0 pruh: 3× plný blok (BFh, semigrafika 2×3), mezera, text (UTF-8 → KOI-8čs2, nejvýš
  58 znaků, delší se ořízne), mezera, zbytek plné bloky. Původní obsah řádku si DPI pamatuje a `bus say` bez textu ho vrátí,
  pokud se řádek mezitím nezměnil (když obrazovka odrolovala, nechá ho být).
- AND-1V obsluhuje CPU jen ve svém okně (jednou za 397 ns) a čeká přes RDY. Bus master DPI-1 RDY nevidí, proto
  cykly od F800h mají strobe 1,5 µs místo 600 ns (`bm_mem_slow`).
- **Dohoda s Martinem (2026-10-18):** když Claude používá SAPI (testy, resety), napíše to na AND-1V
  (`sapimem say "Claude: …"`), a až skončí nebo potřebuje Martina, napíše to tam taky.

## Na webu: stránka Memory (2026-10-20, plán bod 7)

Kód `firmware/memweb.c` (API) a stránka **Memory** ve `firmware/web/index.html`, jen DPI-1.

- **Oblast:** RAM, jak ji Z80 vidí teď (0000h–FFFFh); obrazovka AND-1V (F800h, 2 KB); stránka CGA-1V (C000h, 16 KB,
  MAP1 = MAP2 = H přepnuté na dobu každého kusu). Pak adresa, délka výpisu (256 B, 1 KB, 4 KB), ◀ ▶ po stránkách,
  **Read** a volitelně obnova každých 5 s (každé čtení na chvíli zastaví Z80, proto ne samo).
- **Výpis:** hex a text po 16 bajtech (ASCII a česká písmena KOI-8čs2 na C0h–FFh, tabulka jako `common/koi8.c`;
  semigrafika 80h–BFh a prázdné pozice jako tečka); bajty, které se od minulého čtení změnily, jsou zvýrazněné. **Klik na bajt**:
  zapsat jeden nebo víc bajtů od té adresy (hex, `3E 41 C9`), DPI je přečte zpět.
- **Download BIN / HEX:** celá zvolená oblast (64 KB za 0,2 s, Intel HEX 0,3 s), kontrola CRC32 jako u souborů.
- **Load a file:** `.bin`, `.com`, `.rom` od zadané adresy (`.com` od 0100h), nebo Intel HEX na své adresy; každý kus
  přečtený zpět. Potom volitelně spustit: jako program CP/M (`bus run -`, CCP musí čekat u `A>`) nebo přes NMI na
  adrese (`bus go`).
- API: `GET /api/v1/mem?addr=&len=[&map=]` JSON pro výpis (nejvýš 4 KB), `format=bin|hex` stažení, `PUT` nahrání
  (`format=bin` od `addr`, `format=hex` na své adresy; odpověď: bajty, od, do, start ze záznamu 03/05, CRC32).
  Při bench testu se zápis odmítne. Popis v `firmware/memweb.h`, seznam v [web.md](web.md).
- **Ověřeno 2026-10-20:** `bus dump` 0000h, F800h (AND-1V se zprávou), C000h s `C0`; stažení 64 KB BIN a HEX
  (stejný obsah, CRC32 shodné s DPI); nahrání malého programu CP/M jako BIN i HEX a `bus run -`: vypsal svůj text na
  COM17; vadný HEX odmítnut s číslem řádku; na stránce výpis a zápis bajtů kliknutím.
- **KOI-8 ověřeno 2026-10-20:** „Žluťoučký kůň úpěl“ zapsané na 0200h ukáže `bus dump` i sloupec na webu.
- **Zatím ne:** debugger (plán bod 7).

### Obrazovka AND-1V a CGA-1V z videopaměti, uložení PNG (2026-10-20)

Karta **Screen** na stránce Memory: přečte videopaměť a obraz vykreslí prohlížeč stejně jako SAPIemu
(`src/cards/and1v.cpp`, `cga1v.cpp`); **Save PNG** uloží `AND-1V-<datum>-<čas>.png` nebo `CGA-1V-….png`.

- **AND-1V:** F800h, 64 × 20 znaků, obraz 640 × 480. Generátor znaků autorovy karty (rev 2.3, font typ 1,
  `SAPIemu/roms/and-1v/font_and1v22_1024.bin`) je ve stránce: `tools/gen_and1v_font.py` z 32 KB ROM vybere
  256 znaků po 24 řádcích 10 bodů tak, jak je čte karta (`const AND1V_FONT`). Barva inkoustu jako propojky S1
  (výchozí jantarová, stránka si ji pamatuje).
- **CGA-1V:** C000h s MAP1 = MAP2 = H, 16 000 B, 320 × 200 zobrazené 2 × 2 (640 × 400 jako na VGA). Převod jako
  karta: P7–P5 barevná doména (řádek / 32), P4–P1 atribut (EGA dolní půlbajt, CGA posunutý), P0 bod (D7 vlevo).
- **Co z CGA-1V přečíst nejde:** RAMDAC Bt476 má nezapojené /RD (SAPIemu `docs/desky/CGA-1V.md`; ověřeno, čtení
  palety vrací jen obsah SRAM pod registry) a CONFIG jde jen zapisovat. Paleta se proto volí na stránce: barvy
  testovacího obrazce (bench test), 16 barev EGA podle atributu, šedá podle čísla barvy, nebo od 2026-12-03 paleta
  známého programu ze zdrojáků:
  - **Flappy:** barvy MZ-800 na začátku hry, MZ paleta n v položce (n & 1) + 16 · (n >> 1), COLMASK 11h;
    `SAPI-Flappy/sapi/platform.asm`, `colours.asm`;
  - **BomberNet:** jeho 32 barev, `SAPI-BomberNet/sapi/tables.c`.

  Flappy na skutečné CGA-1V s ní ukazuje modré logo, červené cihly a žlutý text jako na MZ-800. Čte se stránka, kterou
  má zrovna nastavenou procesor (u programů, které kreslí do skryté stránky, to může být rozkreslený snímek).
- **CONFIG a COLMASK ze SRAM pod registry:** každý zápis do FFC0h–FFFFh jde i do SRAM stránky procesoru a ta se
  čte (D7 je při čtení příznak VBI). Stránka proto bere **COLMASK z FFFEh** (bity 0–6) a ukáže **poslední CONFIG
  z FFFBh**; režim EGA/CGA se podle něj nastaví a jde přepnout. Zápis CONFIG se uloží na stránku, kterou měl
  procesor *před* zápisem (bench test: 00h, 02h, 00h → na stránce A zůstalo 02h), takže je to nápověda, ne jistota.
  Ověřeno 2026-10-20: FFFEh = 9Fh → COLMASK 1Fh jako v bench testu. Paleta tak zjistit nejde (zůstane jen poslední
  zapsaný bajt). Odposlech zápisů do registrů: `docs/plan.md` bod 6, nejnižší priorita.
- **Od 2026-12-03 stránka z CONFIG ukazuje jen režim:**
  - **Bity stránek D0, D1 ve SRAM patří předchozímu CONFIG**, proto je popisek pod obrázkem už neuvádí. Dřív tvrdil
    třeba „CPU page B“, i když měl CPU stránku A.
  - **Volba režimu** má u hodnoty z CONFIG značku „(CONFIG)“.
  - **Popisek** říká „CGA podle CONFIG“, nebo „EGA vybraný tady (CONFIG: CGA)“, když režim přepneš ručně.

  Ověřeno v SAPIemu (SRAM pod registry modeluje stejně): u PoP, CASTLE, REMBRAN1, CGATEST a FLAPPY sedí režim ze SRAM
  15× z 15 se skutečným CONFIG karty. U FLAPPY se liší jen stránky (karta CPU A, SRAM 06h = CPU B). Na skutečné
  CGA-1V s FLAPPY (`bus run /HRY/FLAPPY.COM`) jsou FFFBh–FFFEh `86 91 8C 91`, bajt po bajtu jako v emulátoru:
  - režim CGA;
  - COLMASK 11h, ten FLAPPY opravdu nastavuje (SAPIemu ukazuje kartu se stejnou hodnotou).
- **Ověřeno 2026-10-20:** AND-1V (menu ECMONu se zprávou na horním řádku, font sedí); CGA-1V s monoskopem
  z bench testu (paleta testovacího obrazce): shodný s náhledem obrazce; PNG 11,9 KB.
