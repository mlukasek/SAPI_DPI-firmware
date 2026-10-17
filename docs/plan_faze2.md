# Fáze 2: bus master, ZRD-1V a Repository API (návrh 2026-10-15)

> Složky vývojových kroků (`01_hello` … `21_rtc`), na které se tu odkazuje, jsou od 2026-10-15 v gitu pod tagem
> `kroky-01-21` (`git checkout kroky-01-21`). Aktuální firmware je ve složce `firmware/`.

## Stav

| Krok | Stav |
|---|---|
| `common/` (dpi_bus, sniffer, console, bm) | hotovo 2026-10-15 |
| 09_bm_io | hotovo 2026-10-15, `bmtest` PASSED, strobe 680–696 ns, žádný cyklus Z80 během /HLDA |
| 10_zrd_read | hotovo 2026-10-15, záloha 4 MB za 8,6 s, shoda s `ba-ramdisk.bin` |
| 11_zrd_write | hotovo 2026-10-15, 4 MB zapsáno a ověřeno za 16,2 s, z PC 50 KB/s |
| 12_wifi (vedlejší krok) | hotovo 2026-10-15: scan, připojení k DomaciSit s heslem zadaným za běhu, DHCP, DNS |
| Rozbor Unicard a karet | hotovo 2026-10-15: [unicard.md](unicard.md), [unicard_mzpico.md](unicard_mzpico.md), [emulace_karet.md](emulace_karet.md), návrh [konfigurace.md](konfigurace.md) |
| 13a_rdy_timing | hotovo 2026-10-15: RDY musí být v L do 320 ns po sestupu /IOR (v čase PIO 270 ns) |
| 13b_devio | hotovo 2026-10-15: `common/devio`, PIO + DMA tabulka, RDY 136–160 ns po /IOR, jádro 1 odpoví do 0,66 µs, watchdog, 100 000 ozvěn bez chyby, CP/M nedotčené |
| 13c_repo_core | hotovo 2026-10-15: `common/repo` (stav, parametry, RESET, STSR, STORNO, REV, REVD, BOOT, INTCALLER, RTC 60–63, INFO), konzole `repo`, Z80 `repotest.bin` |
| 13d_repo_files, 1. část | hotovo 2026-10-15: cesty a adresáře přes jádro 0 (FatFs), KOI-8čs2 s dohledáním, skrytý `SECRET.INI` a `/DPI.INI`; CHMOD/UTIME vrací 1 (`FF_USE_CHMOD 0`) |
| 13d_repo_files, 2. část | hotovo 2026-10-15: soubory (OPEN, čtení, zápis, SEEK, TRUNC, SYNC, CLOSE, TELL, SIZE), stránka 4 KB, zastavení Z80 při zápisu přes hranici stránky (`devio_hold`); ze Z80 8 KB tam a zpět bez chyby, RDY nejdéle 8,1 ms |
| 13e_dpi_com | hotovo 2026-10-15: `cpm/dpi.c` → `DPI.COM` (INFO, DIR, CD, PWD, GET, PUT, DEL, REN, MD), přenos do CP/M XMODEMem (`tools/xmodem_send.py`, `DOCPM10.COM`), ovládání z PC `tools/cpm_run.py` |
| 14_net, část 14a | hotovo 2026-10-15: Wi-Fi (`common/wifi`, `common/ini`) spolu s Repository API při 250 MHz, WIFISTATUS 93h, INFO bit Wi-Fi, úsporný režim vypnutý (ping průměr 2 ms) |
| 14_net, část 14b | hotovo 2026-10-15: TCP/DNS 80–89 (`common/net.c`), stav spojení v TCPSTATUS bajtu 1, řízení toku, limity DNS 5 s a spojení 10 s; HTTP GET 51 KB bez ztráty |
| 14_net, část 14c | hotovo 2026-10-15: NET A0–A9 (`common/netgame.c`), WebSocket na api.mzpico.com ověřen s druhým hráčem na PC (`tools/net_peer.py`); REVD zůstává „D“, NET v INFO bit 08h. TCP s řádky JSON i WebSocket ověřené také proti lokální `relay.py` |
| 15_config | hotovo 2026-10-15: `common/config` (`/DPI/DPI.INI` výchozí s komentáři, `[bus] [repo] [net]`, `LOG.TXT`), heslo přesunuto z `/DPI.INI` do `/DPI/SECRET.INI` přejmenováním, GETCONFIG 92h / SETCONFIG 99h (komentáře zůstávají), Repository API ověřené ze Z80 na C0h |
| 16_usb | hotovo 2026-10-15: `common/usb` (CDC + reset + MSC), SD karta půjčená PC jako USB disk (`sdcard pc/sapi`, `DPI SDCARD [PC|SAPI]`, SDCARD B0h), 676/742 KB/s, „Vysunout“ ve Windows pozná DPI podle ticha 5 s |
| 17_dpp1 | hotovo 2026-10-15: první emulovaná karta, DPP-1 s PMD32-SD (28–2Fh, `common/i8255`, `pmd32`, `dpp1` převzaté ze SAPIemu). ECMON/CP/M: „PMD32-SD OK“, D: a E: z obrazů v `/PMD32`, čtení 11 KB/s, zápis 5 KB/s (limit je BIOS). |
| 18_ide1 | hotovo 2026-10-15: IDE-1 (58–5Fh), disk IDE z obrazu `/IDE/SAPI_HDD.IMG` (128 MB, vytvoří se), B: a C: v CP/M, čtení 26 KB/s, zápis 12 KB/s; PMD32-SD jde připojit k DPP-1 i k IDE-1 (ověřeno s ECMON pro IDE-1). `DPI.INI`: `[card.dpp]`, `[card.ide]`, `[pmd32]`, `common/cards.c`. |
| 19_dsm1, část 19a | hotovo 2026-10-15: DSM-1 / DSM-1V (`common/dsm1`), PC strana přes druhý COM port USB (COM18) nebo telnet/raw TCP po Wi-Fi (`common/tcpser`), DCD podle připojení; ozvěna ze CP/M na 18h a 1Ch bez chyby |
| 19_dsm1, část 19b | hotovo 2026-10-15: kazeta DSM-1 (`common/tape`, formát `.DTP` „bajty s mezerami“), `tools/tape.py` (WAV ↔ DTP, nahrávky z archivu bez chyby); přehrání TOOL 80 do Z80 30/30 bloků, nahrávání ověřeno. MIKOS zatím netestován (DSM-1V v rámu na 10h) |
| 20_ramdisk | hotovo 2026-10-15: ZRD-1V / ZRMD-1 (`common/ramdisk`), obraz 4 MB na SD, cache 48 × 4 KB s předčítáním a zpožděným zápisem; na 68h: 4 MB součty shodné, 1 MB sekvenčně 1 chybějící blok, plná rychlost `INIR`. Na 60h po přepojení fyzické ZRD-1V (Bad Apple, boot CP/M). |
| 21_rtc | hotovo 2026-10-15: hodiny RTC 72421 ze ZRMD-1 na 70h (`common/rtc72421`), systémový čas DPI (`common/systime`: AON timer, pásmo `[time] tz`) z NTP (`common/ntp`); stejný čas pro Unicard GETTIME a časy souborů. `RTC421.COM` J. Bíby ukazuje čas. |
| 21, opravy | hotovo 2026-10-15: Wi-Fi se po výpadku připojuje znovu samo (3× po 2 s, pak po minutě), NTP se zeptá hned po návratu sítě; test `wifi drop <s>` |
| `firmware/` | 2026-10-15: kroky sloučené do jednoho firmwaru `firmware/` (verze 0.2, z `21_rtc`), kroky jen pod tagem `kroky-01-21` (lokálně `archiv/kroky/`), popisy funkcí a karet v `docs/funkce/` a `docs/karty/`, testy pro Z80 v `tests/z80/` |
| RPD-1 | hotovo 2026-10-15: řadič 8" disket (`common/rpd1`, ze SAPIemu), disketa se točí podle času Pico, ECMON volba 1 s disky B: a C:; čtení i zápis ověřené (TYPE, PIP, obraz na SD shodný), 0 přeskočených bajtů; `load.py --boot N` |
| RTC-1, DSP-1 | hotovo 2026-10-15: `common/rtc1` (čítač dvousekund podle NTP, 8253 dopočítávaný z času, watchdog na /RTL), `common/dsp1` (2× 8251, backendy jako DSM-1, `usb_serial_claim`), `tools/xmodem_tcp.py` |
| bus master | hotovo 2026-10-15: v hlavním firmwaru vedle `devio` (jádro 1 stojí, D0–D7 půjčené, vlastní cykly ze snifferu pryč), `common/zrdhw` (úlohy v hlavní smyčce, `.bin` a `.hex` s 04 po 64 KB), 4 MB za 6,7 s / 11,7 s, ověřené zápisem a porovnáním; `tools/zrd.py` dump/load i `.hex` |
| kolize portů | hotovo 2026-10-15: `[bench]` (fyzické karty), kontrola v `devio_map`, karta s kolizí při čtení se nepřipojí vůbec, zápisy jen varování, konzole `ports` |
| **další** | `[bus] dram`, emulace na skutečných adresách (DSM-1 10h, RAM disk 60h), bus master (záloha ZRD-1V) v hlavním firmwaru, další karty podle `emulace_karet.md` |

Rozhodnutí Martina 2026-10-15:
- Repository API **kompatibilní s Unicardem NOBOMI** (`unicard-mk3b` včetně větve `net-bombernet`), ale **ne klon**:
  vlastní návrh pro Pico, chyby originálu nepřebírat (opravy pak do Unicardu s NOBOMIM);
- porty jen B0h/B1h; chybové kódy podle MZPico; rozšíření MZPico 90–9Ah a A0–A9h převzít (rozhraní, ne kód);
- síť: NET A0–A9 přes `api.mzpico.com` (WebSocket, hraní napříč platformami), volitelně TCP relay, + TCP/DNS 80–89;
- klient: program pod CP/M (z88dk) z AND-1V i COM17 + příkazy v konzoli DPI pro test bez SAPI;
- konfigurace v `/DPI` (`DPI.INI`, skrytý `SECRET.INI`, `LOG.TXT`); DSM-1 i přes druhý virtuální COM port;
- REVD `major, minor, 'D', deska`; jména souborů v KOI-8čs2 (sada SAPI); jádro 1 = porty, jádro 0 = FatFs, síť, USB (`unicard.md` §8a);
- pořadí: rámec a Repository, konfigurace, karty;
- propojky JP1/JP2 trvale v BM (software SAPI přerušení karet nepoužívá).

## BomberNet na SAPI (Martin 2026-10-16, priorita)

Cíl: síťový BomberNet na skutečném SAPI s DPI-1L proti SAPIemu, webu mzpico.com (MZ-800), ZX, CPC, PC a komukoli
přes relay `ws://api.mzpico.com/net`.
- **A. SAPIemu:** síťovou část DPI-1L (Repository API + NET, bez emulace karet) udělá Claude SAPIemu podle
  předávacího zadání [sapiemu_dpi.md](sapiemu_dpi.md) (s referenčními záznamy ze skutečné DPI-1L). Do `..\SAPIemu`
  odsud nic nezapisovat.
- **B. Hra:** nové repo `..\SAPI-BomberNet`: C jádro BomberNetu (submodul, stejný build a hashe), platforma SAPI
  podle `SAPI-Bomberman/sapi/platform.asm` (CGA-1V, YM3812, 82C54, klávesnice), `uc_sapi.c` na B0h/B1h.
- **C. Hraní** napříč platformami, pak na skutečném SAPI.

**Stav 2026-10-16:**
- A hotovo: SAPIemu 0.6.0 má kartu DPI-1L, dvě instance spolu hrají přes produkční relay.
- B hotovo: `BOMBNET.COM` (z88dk, noční build: 2.4 špatně překládá `net_lockstep_poll`), nahrávky z PC dávají
  na SAPI stejné hashe, při 4 MHz medián 46 ms na snímek (2 MHz nestačí, TURBO nutné).
- C: **skutečné SAPI (host) × SAPIemu hraje**, i víc zápasů po sobě. Jednou desync (nezopakoval se, `mereni.md`).
  Zbývá web mzpico.com (MZ-800) a další platformy.
- Firmware cestou: opravy NET (`mereni.md` 2026-10-16), **SD karta dvakrát selhala** → úkol níže.
- **Další úkoly firmwaru:**
  1. SD karta: SPI 12,5 MHz, zotavení po chybě (ukončovací token, FFh, znovu inicializace, opakování), zápis první
     chyby (operace, sektor, kód ovladače). CS je na zemi a volný GPIO na DPI-1L není.
  2. COM18 (druhý USB CDC) po hodinách bez dat: **2026-10-17 nalezeno a opraveno** (`mereni.md`): znak z PC v DSM-1
     po 35,8 min klidu čekal na přetečení `time_us_32`, opraveno v DSM-1 i DSP-1. Ověřeno: po 37 min klidu došla
     klávesa do CP/M za 0,31 s. Dříve: SOF zapnout i po probuzení USB (`tud_resume_cb`), počítadlo SOF
     a přenesených bajtů v `status`.
- Hra: repo `github.com/mlukasek/SAPI-BomberNet` (veřejné), `BOMBNET.COM` na A: (RD60.BIN) i na SD.

## Další plán (Martin 2026-10-15)

Karty (pořadí):
1. ~~**RTC-1**~~ **hotovo 2026-10-15** (`karty/rtc1.md`): `RTCZ.COM` ukazuje čas z NTP, nastavení funguje.
2. ~~**DSP-1**~~ **hotovo 2026-10-15** (`karty/dsp1.md`): `DOPCP`/`DOCPMP` oba směry po raw TCP, oba kanály.
3. ~~**RMD-1 / RMD-1Z**~~ **hotovo 2026-10-17** (`karty/rmd1.md`): 1 MB na 40h, `RMDT` bez chyby, CP/M J. Bíby
   z diskety přes emulovaný RPD-1 (MON271111 v PicoROM) s C: na RMD-1: `IRMD40`, PIP, programy z C:.
   Zbývá Peřinův CP/M a ELIS (jiné bootovací médium).
4. **RKD-1** (40h–4Ch): kazetový disk Tesla CP/M, malý užitek, koliduje s RMD-1 a DSP-1.
5. ~~**Tiskárna LST:**~~ **hotovo 2026-10-17** (`funkce/tiskarna.md`): úlohy do `/PRINT`, živě na TCP 9100. ECMON
   posílá znak `OUT 03h` (port P2 karty JPR), stav `IN 03h` (bit 7 = tiskárna chybí, bit 6 = busy), strobe
   `OUT 02h` 1 a 3. Porty 01–03 obsluhuje fyzická JPR-1V, DPI jen odposlouchává: `bus log port 03` po ^P zachytil
   `DIR B:` celé, CP/M nevisel (bez tiskárny ECMON znak zahodí).

Nejdou: FDC-1, MFC-1A (DMA). ROM-1 jde, ale nemá software.

Nápady Martina 2026-10-17:
- ~~**RAM disk v HEXu přes web a konzoli**~~ **hotovo 2026-10-17** (`funkce/ramdisk_hex.md`): emulovaný přímo
  (web 11 s / 19 s za 4 MB, konzole se souborem na SD), fyzická ZRD-1V přes soubor na SD a bus master (tlačítka
  webu, s kartou v rámu zatím nevyzkoušeno).
- **MIKOS a MIKOS/D** potřebují původní JPR-1 (8080, porty v paměti, klávesnice na kartě), případně JPR-1X nebo
  JPR-1S; na JPR-1A/1Z/1ZI/1V (karty pro CP/M) nejdou. SAPIemu (jen čteno) má MIKOS ve všech sestavách s JPR-1
  a REM-1 (`machines/zps/ZPS-2_MIKOS*.sapi`, ROM `roms/mikos/`). Test RPD-1 s MIKOS/D a kazety MIKOS na DSM-1 tedy až
  s takovou deskou v rámu.
- **Joystick z gamepadu přes Bluetooth** (Xbox): Pico 2 W umí Bluetooth (CYW43, BTstack, HID host) vedle Wi-Fi.
  Emulovat registr JOY karty MPH-1V (+4) nebo vstup joysticku JPR-1S. Cena: RAM a čas jádra 0, sdílené rádio
  s Wi-Fi. Nejdřív zkusit, kolik to stojí.

Dotáhnout:
- **emulace na skutečných adresách** po přestavbě rámu: ~~DSM-1 na 10h~~ **hotovo 2026-10-15** (konzole ECMONu na
  COM18, kazeta TOOL 80 30/30; MIKOS z PicoROM zatím ne), ~~RAM disk na 60h~~ **hotovo 2026-10-15** (CP/M
  zaveden a používán z emulované ZRD-1V, fyzická venku; **Bad Apple z emulace plynule**, Martin 2026-10-15),
  RAM disk na 60h (boot CP/M; Bad Apple chce CGA-1V);
- **RPD-1 s MIKOS/D** (ROM `SAPIemu/roms/mikos` přes PicoROM);
- ~~**kontrola kolizí portů**~~ **hotovo 2026-10-15** (`[bench]`, `ports`, `funkce/konfigurace.md`);
- ~~**bus master v hlavním firmwaru**~~ **hotovo 2026-10-15** (`funkce/zrd_bm.md`);
- **web / telnet konzole** (stav, výměna obrazů, konfigurace).

Čeká na Martina: test češtiny z klávesnice AND-1V (viz Otevřené otázky), vyndání DSM-1V.

## Cíl

1. Pico jako **bus master** (režim BM) čte a zapisuje porty jiných karet.
2. **Záloha obsahu ZRD-1V** (4 MB) na microSD a přes USB do PC, teprve potom **nahrávání HEX** do ZRD-1V.
3. **Repository API** z Unicardu (přes MZPico-firmware) na portech **B0h/B1h**, klient pro Z80.
4. Později emulace portových karet (DSM-1V, ZRD-1V/ZRMD-1) v okně **B0–BFh** nebo na jejich původních adresách.

Rozhodnutí autora (2026-10-15):
- data ZRD-1V na microSD i přes USB;
- přenos s PC přes konzoli (COM14) a skript v Pythonu, data v textových řádcích s kontrolním součtem;
- okno DPI B0–BFh, API na B0h/B1h (`docs/porty.md`).

Podmínky: JP1/JP2 na DPI-1L v BM, JP3 na ARB-1C v AEN. Pravidla BM 1–8 z `SAPI_DPI-1L/docs/navrh.md`.

## Společný kód

Od fáze 2 se moduly přestanou kopírovat do každého kroku. Vznikne `common/` jako knihovna CMake (INTERFACE),
kterou kroky připojí přes `add_subdirectory(../common …)`:
- `dpi_bus`, `sniffer` (io_cycle.pio), `console` (řádková konzole);
- později `bm` (bus master), `hw_config` pro microSD.

Kroky 01–08 zůstanou, jak jsou (výuka, ověřené).

## Kroky

### 09_bm_io: první cykly bus masteru

- Funkce `bm_out(port, data)` a `bm_in(port)` uvnitř `bm_hold` (z RAM, přerušení vypnutá):
  1. /HOLD, čekat na /HLDA;
  2. /IOR a /IOW jako výstupy v H, pak A0–A7 (a D0–D7 při zápisu);
  3. strobe v L asi 500 ns (jako /IOR Z80 při 4 MHz s rezervou), při čtení vzorek dat těsně před koncem;
  4. všechno zpět na vstupy, teprve pak pustit /HOLD.
- Nejdřív z ARM (bit-bang, srozumitelné), PIO až když bude potřeba rychlost.
- Ověření:
  - `bmout b1 5a`: zápis na volný port. Vlastní sniffer i Saleae musí vidět `W B1 5A` se správným časováním;
  - `bmin 11`: čtení stavu DSM-1V (bit 6 TBRE = 1, bity 5–0 = 1, tedy 7Fh nebo FFh). Porovnat se čtením ze Z80;
  - Saleae: šířka strobe, adresa a data platné před strobe a po něm, žádná kolize s budiči 8282 (AEN);
  - CP/M běží dál (`stats` před a po), test tisíckrát po sobě.

### 10_zrd_read: záloha ZRD-1V

- Čtení po stránkách 256 B. Nízký bajt adresy se na ZRD-1V inkrementuje jen uvnitř stránky (61h), bez přenosu do 62h.
  - Jedna dávka: /HOLD, zápis 61h = 00, 62h = stránka, 63h = blok, pak 256× `IN 60h`, /HOLD pustit.
  - Asi 256 × 1 µs = 0,3 ms, v mezích pravidla 5. Celkem 16 384 stránek, tedy asi 5–10 s (s přenosem víc).
- **Obnovení stavu (pravidlo BM 6), pozor na 63h:**
  - port 63h je zároveň **MAP registr RAM-1V** (bit 6 MAP1, bit 7 MAP2). Zápis do 63h kvůli adrese změní
    i paměťovou mapu, a pod CP/M by to bylo fatální;
  - sniffer od resetu sleduje poslední zápisy Z80 do 61h, 62h, 63h a počet přístupů na 60h;
  - při zápisu 63h Pico vždy zachová bity 6 a 7 z posledního zápisu Z80 (MAP1/MAP2);
  - po dávce vrátí 61h a 62h tak, aby čítač ukazoval tam, kde ho Z80 nechal (poslední zápis + počet přístupů na 60h,
    jen v rámci stránky), a 63h na poslední hodnotu;
  - když od resetu Z80 do 63h nezapsal, platí **MAP1 = MAP2 = 0** (podle autora „MAP 0 0 bývá obvykle vždy RAM“);
  - zálohu dělat, když systém stojí (prompt CP/M nebo menu ECMON), ne během přenosu z RAM disku.
- Výstup:
  - soubor na microSD (`ZRMD/ZRD-1V_zaloha_<datum>.bin`, 4 MB);
  - příkaz pro přenos do PC: řádky s adresou, daty v hex a kontrolním součtem;
  - skript `tools/zrd.py` uloží `.bin` a porovná ho s obrazy na SD (`ZRMD/*.bin`) a v SAPIemu
    (`media/zrmd-1/SAPI_CPM_Martin_2019-10-07.bin`).
- Kontrola správnosti: přečíst stejnou oblast dvakrát a porovnat; porovnat s tím, co čte Z80 při bootu
  (sniffer vidí `INIR` z 60h od 006000h).

### 11_zrd_write: nahrávání do ZRD-1V

- Zápis po stránkách stejně jako čtení (`OUT 60h`), ověření zpětným čtením.
- Formáty: Intel HEX z PC (`tools/zrd.py`) a obraz `.bin` ze SD.
- Nejdřív do volné oblasti RAM disku (ověřit, že CP/M ji nepoužívá, podle adresáře na 0x8000), teprve pak oblast systému.
- Před prvním zápisem musí být hotová záloha z kroku 10.

### 13–16: Repository API, síť, konfigurace, USB (hotovo)

Původní záměr převzít kód MZPico se změnil (rozhodnutí výše): Repository API je vlastní návrh kompatibilní
s Unicardem NOBOMI. Popis je v README kroků `13a`–`16_usb`, `cpm/README.md` a v `docs/unicard.md`, `docs/devio.md`,
`docs/net.md`, `docs/konfigurace.md`.

### Později

- Emulace karet (17+): podle `docs/emulace_karet.md`. Vzory: DSM-1V `SAPIemu/src/cards/dsm1.cpp`, ZRD-1V/ZRMD-1
  `zrmd1.cpp`, ROM-1.
- Webové rozhraní, NTP (RTC zatím od 1. 1. 1980), DSM-1 přes telnet a druhý CDC.
- Domluvit s NOBOMIM rozsahy kódů (90–9Fh, A0–AFh, B0–BFh; SDCARD B0h je předběžný) a opravy originálu.

## Otevřené otázky

- **Čeština z klávesnice AND-1V (Martin 2026-10-15 večer):** `DPI DIR /DPITEST` ukazuje česká jména správně.
  `DPI GET žába.txt` ne: na příkazovém řádku se ž změní na Z. Příčina je v CP/M, ne v klávesnici: BDOS 2.2
  funkce 10 (čtení řádku, `RDBUF2` v `SAPI-karty/ZRMD-1/SRC/BDOS22.MAC`) dělá u každého znaku `AND 7FH`
  (DAh → 5Ah). Z příkazového řádku se tedy 8bitový znak do programu nedostane nikdy.
  **Hotovo 2026-10-15:** DPI najde jméno bez diakritiky (jen ASCII jméno, při více shodách FatFs 6), `DPI.COM`
  hlásí chyby textem (`funkce/repository.md`).

- **SAPI po některých resetech zatuhne ve smyčce nad UART DSM-1V (port 11h)**, 2026-10-15 dvakrát: po vypnutí
  a zapnutí a po `rtl` z DPI-1L. Prověřit: souvisí to s DPI-1L (pulz /RTL z Pico 100 ms, PicoROM 300 ms; stav
  DCD na COM17)? Zkusit sérii resetů přes `rtl` a přes PicoROM a porovnat. Viz `docs/mereni.md`.
  **Vyřešeno 2026-10-15 (`mereni.md`):** nejde o zatuhnutí, ale o konzoli CP/M na DSM-1V. ECMON ji zvolí, když
  je DCD aktivní, tedy když má nějaký program COM17 otevřený (DTR). Resety `rtl` se zavřeným COM17 končí na AND-1V,
  s otevřeným na COM17 (CP/M odpovídá). COM17 „otevře“ i Windows (serenum, asi 4 s po připojení Pico k USB),
  proto `tools/load.py`. Nevyzkoušeno: zapnutí SAPI. Reset z PicoROM se chová stejně (délka pulzu nerozhoduje).
- **Chyba snifferu (`common/io_cycle.pio`), opraveno 2026-10-15 (`mereni.md`):** část čtení se počítá jako zápis a nese data z doby po konci
  cyklu (`mereni.md`). Oprava: jedno čtení pinů do Y, test strobe na jeho invertované kopii, do ISR jen snímek
  se strobe v L:
  `mov y, pins` / `mov osr, ~y` / `out null, 16` / `out x, 2` / `jmp !x, done` / `mov isr, y` / `jmp check`.
  Ověřit `stats` na smyčce `DSMIN` (11h jen čtení) a testy `iotest`, `porttest`, `bmtest`.
- **Délka WAIT a DRAM:** Z80 během WAIT neobčerstvuje paměť. RAM-1V a moderní karty mají SRAM (Martin), ale
  RAM-1 a RAM-1Z mají DRAM s refreshem ze Z80 (`SAPIemu/docs/desky/RAM-1.md:23`, `RAM-1Z.md:14`). Firmware proto
  bude mít **nastavení** „DRAM v sestavě“, které omezí délku WAIT (návrh v `unicard.md` §1 a `konfigurace.md`).
  Změřit nejdelší WAIT Repository API (OPEN, READDIR). Pozor i na pokus o připojení Wi-Fi bez sítě: blokuje jádro 0
  až 41 ms, Z80 čekající na jádro 0 (RAM disk, Repository) pak čeká o tolik déle (`karty/rtc.md`).

- Používá CP/M ZRD-1V i mimo boot (disk A:), a tedy může zálohu narušit souběžný přístup? (pravděpodobně ano,
  záloha jen v klidu)
- Formát záznamu ZRMD na SD: shodný s obrazy autora (lineární 4 MB, jako SAPIemu).

## Další postup: SD karta, COM18, analyzátor (rozhodnuto 2026-10-16)

**2026-10-17 večer:** SD karta (SanDisk Ultra 32 GB) potřetí zamrzla při zápisu obrazu RMD-1. Za živa: `sd probe`
jen FFh, analyzátor 3V3 3,23–3,30 V, SCK a MOSI běží, MISO stále 1. Karta vyměněna za Patriot VX V30 16 GB, s ní
1 MB zápisů RMD-1 bez chyby. Sledovat. Kdyby se porucha vrátila i s jinou kartou: nižší takt (`[sd] spi_mhz=12`),
v další revizi desky CS na GPIO nebo spínané napájení karty.

Martin je do večera jen vzdáleně, na hardwaru se nic nedělá. Až bude u SAPI:

Výsledek 2026-10-17 (`mereni.md`): 3V3 karty při zápisech a vysílání Wi-Fi nejníž 3,24 V, VSYS 4,73 V; napájení
jako příčina vyloučené. Porucha karty se neobjevila. Zbývá: při další poruše nevypínat (bod 5), případně ji
zkusit vyvolat dlouhým během se záznamem SPI, nebo pro rezervu snížit takt (`[sd] spi_mhz=12`).

1. **Saleae Logic Pro 16 na lišty J3/J4 DPI-1L** (odpojit z DKS-1). Zapojení:

   | Kanál | Signál | Pin Pica | Režim |
   |---|---|---|---|
   | 0 | GP26 SCK | 31 | digitálně |
   | 1 | GP27 MOSI (data do karty) | 32 | digitálně |
   | 2 | GP28 MISO (data z karty) | 34 | digitálně |
   | 3 | 3V3 (napájení karty) | 36 | analogově |
   | 4 | VSYS | 39 | analogově (volitelně) |
   | GND | zem | 33 nebo 38 | |

2. **Měření napájení:** `sd stress 300` s pingem 1400 B na DPI (Wi-Fi vysílá) a pak se zápisy RAM disku z CP/M
   (`tools/sd_soak.py`). Analogově 3V3 a VSYS: nejnižší hodnota a zvlnění při zápisu karty a vysílání CYW43.
   SD karta potřebuje 2,7–3,6 V. Má-li 3V3 rezervu, pokles napájení jako příčinu vyloučíme.
3. **Zachycení poruchy, kdyby přišla:** záznam SPI ukáže poslední příkaz a odpověď karty. Trigger: MISO dlouho
   v 1 (karta nedrží DO), nebo dlouhý záznam s nižší vzorkovací frekvencí digitálně (24 MHz SPI chce aspoň
   100 MS/s).
4. **COM18:** nic nového nezkoušet, při dalším výpadku `usb` (SOF, `restarted`, uspání, probuzení, DTR, bajty)
   a teprve pak `usb reconnect`. Zapsat do `mereni.md`.
5. **Při poruše SD:** nevypínat hned. Nejdřív `sd` (první chyba, hlášky ovladače) a `sd probe` (po `expert`),
   zapsat, pak vypnout.

Bez hardwaru (vzdáleně) jdou dělat jen „bezpečné“ úpravy: dokumentace, nástroje na PC, kód bez nahrání.

## Konzole (2026-10-16)

Přepracovaná konzole ([funkce/konzole.md](funkce/konzole.md)): `common/shell` + `firmware/commands.c`, přivítání
a `status`, příkazy ve skupinách, režim `expert` (`DPI#`), dvoustupňová nápověda, `?` a Tab, historie a editace
řádku, ANSI barvy (`color`, `[console] color`). Stará jména zůstala jako skryté aliasy. Nástroje (`dpi_console.py`,
`load.py`, `reset_series.py`, `repo_record.py`) poznají novou výzvu a přepnou `expert`. Ověřeno na železe:
nápověda, zámek, editor (Tab, `?`, šipky, historie, Ctrl+C/U/W, UTF-8 uprostřed řádku), `echo off`,
`load.py --reset serial --boot 3`.

Večer podle připomínek autora:
- jednotný vzhled výpisů: tučný název (karta s porty), pod ním „popisek hodnota“, registry a čítače jen po
  `expert` (`sh_head`, `sh_line`, `sh_hint`, `sh_path`, `sh_detail`); `cards` v pořadí portů;
- světlejší šedá (247 místo 90), sloupec nápovědy hned za nejdelším jménem;
- `status`, `sd`: jmenovka, systém souborů, velikost a volné místo SD (jmenovka čtená z kořenového adresáře,
  `FF_USE_LABEL` je v knihovně 0; FAT32 bez FSINFO se v `status` nepočítá, trvalo by to asi 2 s);
- `usb` běžný příkaz: k čemu je druhý COM port („DSM-1 line A, 10h“) a jestli je otevřený;
- `ramdisk save|load|verify|stop` místo `bm` (fyzická ZRD-1V, odmítne, když DPI na stejných portech emuluje),
  `bus in|out`;
- samotný příkaz skupiny (`time`, `ramdisk` …) končí šedým řádkem `also: …`;
- `bench [add|remove]`: fyzické karty v `DPI.INI [bench]`, nový klíč `other=` (CGA-1V nemá I/O porty);
- `dpi`, `dpi restart`: `dpi_sd_leaving()` a watchdog reboot, SAPI běží dál (ověřeno: CP/M `DIR` po restartu);
- buffery v nových funkcích `static`: zásobník jádra 0 má 2 KB.

- hlášky na pozadí rozepsaný řádek nerozbijí (ovladač stdio před `stdio_usb`: smaže řádek, hláška, výzva
  a řádek znovu); ověřeno s první hláškou NTP.

Telnet a web (2026-10-16, [funkce/web.md](funkce/web.md)): shell s více terminály, telnet na portu 23, web
`http://dpi/` s JSON API (pohledy = výpisy příkazů přes `shell_capture`), heslo `[web] password` v SECRET.INI,
ochrana `X-DPI` proti CSRF. Ověřeno: telnet (přivítání, příkazy, Tab, `?`, historie), API, stránky v Chrome,
10 minut dotazů jako otevřená stránka. Verze s mDNS spadla po připojení k Wi-Fi (zásobník 2 KB), mDNS vyhozeno.
Večer: konzole webu barevná (ANSI z `shell_capture` s `color`), příkazy po jednom v pořadí, `cls`/`clear`/Ctrl+L;
logo a ikona záložky = karta DPI-1L; rám na Overview jako čelní panely karet (zdroj ZDR s RESET, fyzické karty,
DPI-1L, emulované karty, pod nimi porty). Ověřeno v Chrome, 3 minuty dotazů 89/89.

Další kroky:
- správce souborů hotový 2026-10-17: výpis a stažení, nahrání (dočasný soubor, zámek na otevřené obrazy),
  smazání, přejmenování, nová složka a editor `DPI.INI` (záloha `DPI.BAK`);
- mDNS `dpi.local` zpět (2026-10-17), obsazené jméno → `dpi-2`, `dpi-3` … (`tools/mdns_claim.py`); zásobník jádra 0 má 6 KB (jádro 1 ve spodních 2 KB scratch X), hloubka
  v `dpi` (expert). Ochrana zásobníku (`PICO_USE_STACK_GUARDS`) zatím ne: hlídá jen 2 KB podle SDK;
- USB po restartu PC zase v pořádku (2026-10-16 večer, verze s barevnou konzolí webu): `load.py`, editor řádku
  na COM14 (Tab, `?`, historie, šipky, UTF-8), CP/M na COM18 (reset SAPI s `--reset serial --com COM18`, ECMON
  volba 3, `DIR`, `DPI INFO`), půjčení SD do PC (`sd pc`: disk F: SAPI_DPI-1L, čtení souboru, `sd sapi` bez chyb;
  Windows při připojení zapíše 8 sektorů). Zbývá hláška na pozadí na USB (`bg_test` potřebuje první odpověď NTP
  po startu);
- ~~restart DPI za běhu SAPI smaže stav emulovaných karet~~ **zmírněno 2026-10-17** (`common/warm.c`, snaha, ne
  záruka: jistý je reset SAPI; drží se i adresa RAM disku, registry RTC 72421, UART DSM-1 a 8251 DSP-1): změřeno
  před opravou B: (IDE) a D:, E: (PMD32 přes DPP-1) visely, A: (RAM disk) šel. Stav 8255 karet DPP-1, IDE-1,
  RTC-1 a poloha hlav a registry RPD-1 se drží v neinicializované RAM (snímek 10× za s, CRC, `WARM_VERSION`) a po
  startu se vrátí kartě stejného jména na stejném portu. Ověřeno po `dpi restart` i po nahrání firmwaru přes
  Debug Probe: A:, B:, D:, E: a RPD-1 B:, C: (ECMON 1) fungují dál. Nahrání přes picotool: zavaděč v režimu
  BOOTSEL tu RAM přepíše (změřeno: D: visel), proto `load.py` napřed pošle `dpi keep` (změny disket a RAM disku
  na SD, stav do `/DPI/WARM.BIN`), start si ho vezme ze souboru a soubor smaže; ověřeno;
- linky DSM-1/DSP-1 na USB i telnetu naráz, `lines`, problémy `DPI.INI` na webu (2026-10-17 dopoledne);
- 2026-10-17 odpoledne: vypínání karet (`enable=0`, web Disable/Enable), `dpi restart` odpoví před restartem
  (Chrome opakoval POST a DPI se restartovalo dokola), pojistka při vracení SD karty, ECMON pro IDE-1
  (`rom.py ecmon-ide`), popisky linek a ZRD/DPI v rámu na webu;
- ~~vzácné zavření spojení bez odpovědi (1 z 296)~~: souběh času v `web_poll`, opraveno 2026-10-17; ověřeno 10 min
  zátěže (každých 0,5 s stránka 19 KB nebo `/api/v1/status`): 1148 z 1148 v pořádku, DPI se nerestartovalo;
- ~~sledovat, jak rychle se DPI po startu připojí k Wi-Fi~~ změřeno 2026-10-17 (bez USB, napájení ze sběrnice):
  web odpovídá 6 s po restartu, vždy na první pokus (poznámka o „wrong password“ při prvním pokusu už neplatí).
  Fáze: start DPI 1,2 s, připojení k routeru 2,9 s (hledání sítě na všech kanálech a WPA2), DHCP 1,9 s (router
  nejspíš ověřuje, jestli adresa není obsazená). Log to píše po každém startu (`Wi-Fi: connected … (joining …,
  DHCP …)`). Zrychlit by šlo zapamatováním kanálu a BSSID (asi −2 s) nebo pevnou IP adresou (asi −1,5 s); zatím
  ne, 6 s stačí. Hlášky na pozadí na USB konzoli po startu (Wi-Fi, NTP) rozepsaný řádek nerozbijí: ověřeno.
