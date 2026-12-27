# Měření na skutečném SAPI-1 (DPI-1L)

> Složky vývojových kroků (`01_hello` … `21_rtc`), na které se tu odkazuje, jsou od 2026-10-15 v gitu pod tagem
> `kroky-01-21` (`git checkout kroky-01-21`). Aktuální firmware je ve složce `firmware/`.

Sestava (2026-10-14): JPR-1V (ECMON v PicoROM), AND-1V (konzole), DSM-1V, ZRD-1V, RAM-1V, DPI-1L s Pico 2 W
(RP2350 **A2**), JP1/JP2 v poloze BM, DKS-1 (Saleae, reset z PicoROM na /RTL).

## 2026-10-14: první zasunutí do SAPI, pasivní poslech (02_pins)

- Klid při běžícím ECMON: /IOR, /IOW, RDY, /HOLD, /HLDA, /RES i /RTL jsou všechny v H.
- ECMON v klidu čte asi **12 900× za sekundu port 01h** (vstup JPR-1V, klávesnice, hodnota FF). Jindy bylo naměřeno
  60 600 /IOR za sekundu, port tehdy nebyl známý.
- Po resetu ECMON zapíše **11×** na porty (/IOW). Zachytíme je v kroku 03_sniffer.
- **Tlačítko RESET** zakmitá na /RTL (např. 3 sestupné hrany na jeden stisk), na /RES z toho JPR-1V udělá jediný pulz.
- **Reset z Pico přes /RTL** (příkaz `rtl`: GP22 jako výstup 0, 12 mA, přes R1 330 Ω, drženo 100 ms):
  - /RTL čte při stažení 0, SAPI se resetuje;
  - **/RES klesne 20,7 ms po stažení /RTL**. 20 µF na JPR-1V se vybíjí přes R1 330 Ω + R13 100 Ω (τ ≈ 8,6 ms)
    pod práh 74LS14, potom se čeká na synchronizaci s /M1;
  - šířka pulzu /RES z časů v přerušení asi **5 µs** (přesnost 1–2 µs; logickým analyzátorem dříve naměřeno 6,2 µs);
  - **10 ms po uvolnění čte /RTL pořád 0:** 20 µF se nabíjí přes R14 10k (τ ≈ 200 ms). Další reset z Pico tedy
    nemá smysl dřív než za ~1 s.

## 2026-10-14: odposlech I/O cyklů přes PIO (03_sniffer)

- **Inicializace ECMON po resetu, 11 zápisů za 47 µs:** `00←00` (vypne BOOT ROM), `01←02`, `2B←AE`, `2F←BB`
  (řídicí slova 8255 na 28–2Fh, DPP-1), `17←BB`, `14←00`, `15←0D` (DSM-1V kanál B), `02←03`, `13←03`, `10←01`,
  `11←0D` (DSM-1V kanál A, 0Dh = 8N1).
- **Boot CP/M ze ZRD-1V (varianta 3, HDD):** `61←00 62←60 63←00`, pak střídavě `61←00/80` a `62←60, 61, 62…`,
  tedy záznamy po 128 B od 006000h. Mezi nimi čtení 60h (`INIR`). Shoduje se s `SAPIemu/docs/software/ECMON.md`.
- Za těmito zápisy byly všechny bity D0–D7 v 0 i v 1, A7 nikdy v 1 (žádný port ≥ 80h). Na úplný test vstupů je
  `z80/iotest.asm` a příkaz `iotest`.
- **`iotest` PASSED (2026-10-14):** testovací ROM `z80/iotest.asm` přes PicoROM, 320 zápisů na 16 portů s 20 vzory,
  0 chyb. Všechny vstupy A0–A7 a D0–D7 čtou správně v 0 i v 1, /IOW funguje. Spolu s `count` a `rtl` z kroku 2
  jsou ověřené všechny vstupy DPI-1L kromě /INTA|/HLDA (zatím jen klidová úroveň H).

## 2026-10-15: první emulovaný port, Pico budí D0–D7 (04_port_in)

- Testovací ROM `z80/porttest.asm`: `IN A,(C)` z B0h a ozvěna `OUT (C),A` na B1h, asi 80 000 čtení za sekundu.
- Konstanty `port b0 5a`, `a5`, `00`, `ff`, `c3`: Z80 čte správně. Bez emulace vrací B0h „open bus“ **78h**
  (druhý bajt instrukce `IN A,(C)` = ED 78 zůstane na sběrnici), shodně se SAPIemu.
- **`porttest` PASSED:** Pico vystavuje 00, 01, 02…, 1 022 ozvěn bez chyby, všechny výstupy D0–D7 v 0 i v 1.
- **Saleae (DKS-1, 125 MS/s, TURBO 4 MHz):**
  - kanály: 2 = /IOR, 3 = /IOW, 4/5/10/11 = D1/D2/D3/D4 (potvrdil autor), 6 = /MR, 7 = /MW, 8 = STSTB, 12 = CLK;
  - /IOR v L 608–624 ns;
  - **data od Pico na sběrnici platná 120–128 ns po sestupné hraně /IOR** (PIO 14 instrukcí = 93 ns + pad,
    RN1 a sběrnice), rezerva do konce /IOR asi 480 ns. Odpověď čistě v PIO tedy RDY nepotřebuje;
  - po náběžné hraně /IOR se data mění nejdřív za 280 ns (další cyklus), žádná kolize.
- Poučení: port jako FIFO, kterou musí ARM průběžně plnit, nestačí. Během výpisu přes USB se FIFO vyprázdnila
  a Z80 četl náhradní hodnotu. PIO proto při prázdné FIFO opakuje poslední bajt (port se chová jako registr).

## 2026-10-15: RDY (WAIT), odpověď počítá ARM (05_wait)

- PIO při čtení vlastního portu stáhne RDY, přes RX FIFO a přerušení PIO požádá ARM o bajt, vystaví ho a pak
  RDY pustí. Zpoždění odpovědi jde nastavit hardwarovým alarmem (`wport b0 5a 20`).
- **`waittest` PASSED** bez zpoždění i s 20 µs: 1 020 ozvěn bez chyby, D0–D7 PASS.
- **Saleae (4 MHz, kanál 1 = RDY):**
  - **RDY spadne 88–96 ns po sestupné hraně /IOR** (8 instrukcí PIO = 53 ns + výstup). Z80 vzorkuje /WAIT
    asi 300 ns po začátku /IOR, rezerva je velká;
  - bez zpoždění drží RDY v L **asi 464 ns** (latence přerušení a obsluhy na ARM, občas až 1,7 µs, když běží
    jiné přerušení, např. USB). /IOR se tím prodlouží z 616 na 864 ns, tedy o jeden čekací takt;
  - se zpožděním 20 µs je RDY v L 20,5–25,5 µs a /IOR trvá 21,1 µs. Z80 čte 30 000× místo 80 000× za sekundu;
  - po uvolnění RDY Z80 dokončí cyklus za 280–540 ns (RDY stoupá pomalu přes pull-up 1k);
  - data jsou na sběrnici už před uvolněním RDY, Z80 si je bere až na konci cyklu.
- Pro Repository API to stačí. Rychlejší odpověď (bez čekacího taktu) by dalo vyhrazené jádro 1 v těsné smyčce,
  jako to dělá MZPico-firmware (`listen_loop`).

## 2026-10-15: /HOLD a /HLDA, režim BM bez buzení sběrnice (06_hold)

- JP1/JP2 na DPI-1L v poloze BM, JP3 na ARB-1C v poloze AEN (JPR-1V je před budiči 8282). ECMON běží.
- Měřeno čítačem taktů Cortex-M33 (DWT CYCCNT, 6,67 ns), s vypnutými přerušeními:
  - **/HOLD L → /HLDA L: 373–1 633 ns, medián asi 800 ns.** Z80 pustí sběrnici až na konci rozpracovaného
    strojového cyklu, proto rozptyl;
  - **/HOLD H → /HLDA H: 326–386 ns;**
  - 1 000 žádostí po 10 µs a 200 po 500 µs bez chyby, ECMON běží dál beze změny (12 895 čtení portu 01h za
    sekundu před i po);
  - během držení sběrnice /IOR i /IOW vždy H (pull-up), A0–A7 a D0–D7 plavou (náhodné hodnoty), tedy ani
    Z80, ani budiče 8282 adresy nebudí. Pro buzení sběrnice v režimu BM dobré znamení.
- Poučení: první spuštění funkce z flash (XIP cache) trvalo déle (držení 12,5 µs místo 10 µs, uvolnění 2,1 µs).
  Časově kritický kód patří do RAM (`__not_in_flash_func`) a nesmí volat funkce z flash.

## 2026-10-15: microSD přes SPI1 a FatFs (07_sd)

- Knihovna carlk3 no-OS-FatFS-SD-SDIO-SPI-RPi-Pico (git submodul `lib/no-OS-FatFS`, commit d5e4534 jako
  MZPico-firmware), `hw_config.c` podle MZPico: SPI1, GP26 SCK, GP27 MOSI, GP28 MISO, `ss_gpio = -1`, 25 MHz.
- **Karta funguje i s CS natrvalo na GND** (hlavní otazník návrhu DPI-1L). SanDisk 32 GB (MID 03, „SP32G“,
  rev 8.0, 05/2024), SDHC, FAT32 s clusterem 32 KB, init 243 ms.
- `sdtest`: 256 KB a 2 MB zapsáno a přečteno bez chyby. Zápis asi **2,1 MB/s**, čtení asi **1,9 MB/s**
  (v čase čtení je i porovnání každého bajtu, skutečné čtení je rychlejší). Teoretické maximum SPI 25 MHz
  je 3,1 MB/s.
- Na kartě je složka `ZRMD` s obrazy RAM disku autora (4 MB): `SAPI_CPM_Martin_2019-10-07.bin`,
  `ZRMD_Martin_seSURVEY_2024-04-04.bin`, `ZRMD_Martin_seSURVEY_2025-07-19_modified.bin`.
- Chyba při vývoji: `card->init()` bez předchozího `sd_init_driver()` skočil na adresu 0 → HardFault → lockup.
  Diagnóza přes Debug Probe (OpenOCD + GDB z příkazové řádky: `pc 0xeffffffe`, „ARM M in lockup state“).
  Pico zamrzlo s otevřeným COM14 a Windows pak port odmítal (chyba 31) i po resetu přes SWD.
  Pomohlo až odpojit a zapojit USB.

## 2026-10-15: přerušení /INT0 a /INTA (08_int)

- JP1/JP2 na DPI-1L v poloze INT. Testovací ROM `z80/inttest.asm`: IM 1, zásobník 0BF00h, smyčka `JR $`, obsluha
  na 0038h počítá přerušení a počet zapíše na B1h (čte ho sniffer).
- Pico stáhne /INT0 a pustí ho hned, jak uvidí sestupnou hranu /INTA (úrovňové přerušení Z80 se nesmí přijmout
  dvakrát).
- **`inttest` PASSED:** 1 000 přerušení, každé s hlášením obsluhy ve správném pořadí, žádné navíc.
- **/INT0 L → /INTA L: 1,0–4,0 µs, medián 1,3 µs** (Z80 dokončí rozpracovanou instrukci, `JR $` má 12 T = 3 µs,
  pak cyklus INTA). Měřeno čítačem DWT z Pico.
- Saleae (0,54 s, 400 přerušení): na každé přerušení přesně 1× /IOW (hlášení), 4× /MW (PC a AF do zásobníku),
  4× /MR (AF a RET ze zásobníku). /INT0 ani /INTA na kanálech DKS-1 nejsou (kanál 9 je tichý), lze je připojit
  volnou sondou na lištu J4 DPI-1L.
- **Saleae s /INT0 a /INTA (2026-10-15, kanály 13 a 14 na J4 DPI-1L, 400 přerušení, `tools/int_timing.py`):**
  - /INT0 L → /INTA L: 1,00–2,32 µs (analyzátor), z Pico 1,17–2,50 µs (včetně latence smyčky);
  - **/INTA v L vždy 368 ns** (1,5 taktu), během něj jedna sestupná hrana CLK;
  - STSTB stoupne 16 ns po začátku /INTA;
  - **Pico pustí /INT0 88–160 ns po začátku /INTA**, tedy 208–280 ns před koncem /INTA, dávno před `EI; RET`
    v obsluze;
  - data D1–D4 na konci /INTA = 1111: v IM 1 nikdo vektor nebudí, sběrnice je v H (při IM 2 by to byl vektor FFh);
  - 11 jednovzorkových zákmitů (8 ns) na /INT0 bez /INTA až po testu: přeslech do sondy (práh analyzátoru
    3,3 V, linka s pull-up 1k na 5 V), ne přerušení.

## 2026-10-15: první cykly bus masteru (09_bm_io)

- JP1/JP2 v BM, JP3 na ARB-1C v AEN, CP/M běží. Pico bere sběrnici (`common/bm.c`), A0–A7, /IOR, /IOW a D0–D7
  budí ze SIO (bit-bang z RAM, prodlevy čítačem DWT), 8 mA, pomalé hrany.
- `bmout b1 5a`: sniffer vidí na sběrnici přesně `W B1 5A`. `bmin 11`: stav DSM-1V **7Fh** (TBRE = 1, DR = 0,
  bity 5–0 = 1), odpovídá skutečná karta. `bmin b5` (neobsazený port): náhodné hodnoty, během /HLDA sběrnici nikdo
  nedrží (Z80 i 74LS245 na JPR-1V jsou odpojené), na rozdíl od běžného provozu, kde Z80 čte poslední bajt.
- **`bmtest 300` PASSED** (každá relace: zápis čítače na B1h a čtení 11h), CP/M běží dál beze změny.
- **Saleae (kanály 13 /HOLD a 14 /HLDA na DKS-1):**
  - /HOLD L → /HLDA L: 272–1 488 ns, medián 768 ns;
  - /HLDA L → první strobe Pico: 480–520 ns (jednou 2,7 µs);
  - **/IOW z Pico 680–688 ns, /IOR 688–696 ns** (nastaveno 600 ns, zbytek je režie GPIO a pomalá hrana);
  - konec posledního strobe → uvolnění /HOLD: 352–368 ns; /HOLD H → /HLDA H: 152–408 ns;
  - D1–D4 na sběrnici při zápisech 300 z 300 správně, při čtení 1111 (7Fh) 300 z 300;
  - **žádný /MR ani /MW Z80 během /HLDA.**
- **Zjištění: při vypnutém SAPI čte /RES 1.** 74LS125 na JPR-1V není napájený, vstup plave a na RP2350 A2
  (erratum E9) se čte jako 1. Samotné /RES tedy na rozpoznání vypnutého SAPI nestačí. Při vypnutí čtou /IOR, /IOW,
  RDY, /HOLD a /RTL 0 (pull-upy bez napájení). Nová funkce `dpi_bus_sapi_running()`: /RES = 1 a zároveň ne obě
  /IOR a /IOW v 0 (běžící Z80 je nikdy nestáhne obě). Používá ji `bm_begin()`. Pojistky v krocích 04 a 05
  (přerušení na sestupnou hranu /RES) spoléhají na to, že /RES při vypínání spadne (MCP100), než začne plavat.

## 2026-10-15: co Pico čte při vypnutí a zapnutí SAPI (`pwatch` v 09_bm_io + Saleae)

Pico napájené z USB, SAPI vypnuto a po 20 s zapnuto (bez RESET), dvakrát. Pico zapisuje změny /RES, RDY,
/HOLD, /HLDA, /RTL a „/IOR i /IOW v L“; Saleae (2 MS/s, práh 3,3 V) kanály /RES, RDY, /IOR, /IOW, /HOLD, /HLDA.

- **Vypnutí:**
  - /RES spadne do 0 (MCP100), takže pojistka na sestupnou hranu /RES funguje;
  - **po 4,5 ms čte Pico /RES zase 1** (vstup plave). Saleae ukazuje na sběrnici krátké zákmity a pak L;
  - současně spadnou /HOLD a RDY (pull-upy 1k na JPR-1V bez napájení);
  - /IOR a /IOW čtou obě 0 až po 1,2–1,7 s (pull-upy 10k drží H, dokud se nevybije +5 V);
  - /RTL spadne po 2–3,5 s.
- **Zapnutí:**
  - /HOLD a RDY naskočí první, za 0,1 ms se uvolní strobe;
  - asi 0,85 ms čte Pico /RES = 1 (plave), než ho budič stáhne do power-on resetu;
  - **/RES v L 291–292 ms** (power-on reset), pak H a Z80 běží. Pico i Saleae shodně, na milisekundu;
  - /RES na sběrnici analogově (Saleae) **4,0–4,3 V** (výstup 74LS125), /HOLD a RDY 5,06 V; `resdiag`: pad GP21
    nastavený správně (IE = 1, bez pull, Schmitt) a čte 1.
- **Oprava omylu:** v prvním vyhodnocení jsem psal, že Pico po zapnutí čte /RES = 0 ještě desítky sekund. To byla
  chyba mého filtru výpisu (grep schoval řádky s /RES = 1), Pico čte /RES správně.
- **Důsledky:**
  - `dpi_bus_sapi_running()` jen podle /RES a strobe je špatně: asi 1,2–2,9 s po vypnutí a asi 1 ms při zapnutí
    hlásí „běží“. Oprava: přidat /HOLD (GP19, pull-up 1k na JPR-1V, při vypnutí spadne za 4,5 ms) a ustálení 200 ms;
  - pod CP/M jde RDY každých 317,6 ms asi na 130 µs do L (nejspíš čekání AND-1V při zápisu kurzoru do videopaměti).
- **Ověření nové kontroly „SAPI běží“ (2026-10-15, třetí vypnutí a zapnutí):**
  - zapnutí: „běží“ = 1 přesně 200,8 ms po náběhu /RES (power-on reset 291 ms);
  - vypnutí: /RES zakmitá (0-1-0-1 za zlomek ms). 1ms časovač pokles minul a „běží“ hlásilo ještě 4 ms (do pádu
    /HOLD). Oprava: přerušení GPIO na sestupnou hranu /RES ustálení hned vynuluje. Ověřeno resetem přes `rtl`
    (pulz /RES 6 µs): „běží“ = 0 na 200 ms;
  - po vypnutí a zapnutí bez vymazané RAM ECMON čekal na sériové konzoli (port 11h 160 000×/s). Pomohl reset
    (`rtl`), pak CP/M nabootoval.

## 2026-10-15: záloha ZRD-1V (10_zrd_read)

- Sniffer předělaný na **jeden automat PIO pro oba strobe** (pořadí čtení a zápisů zachované) a režim přerušení:
  `zrd_track()` sleduje zápisy Z80 do 61h–63h, přístupy na 60h a čas posledního přístupu, i když hlavní smyčka
  zapisuje na SD nebo do USB. FIFO se během testů nikdy nepřeplnila.
- Před čtením `rtl`, aby Pico vidělo nastavení registrů při bootu CP/M: 61h = 80, 62h = FF, 63h = 00 (MAP 00).
- `zrdread 6000 80`: zavaděč CP/M varianty 3 (LD B,3Fh, LD HL,0CE00h, OUT na 63h/61h/62h, INIR z 60h, JP 0E400h,
  text „BOOT“) přesně podle `SAPIemu/docs/software/ECMON.md`.
- **`zrdbackup` (úseky 4 KB, Z80 stojí 4,6 ms, pauza 1 ms): 4 MB za 8,6 s** (čtení sběrnice 4,75 s, zbytek zápis
  na SD). Soubor `ZRMD/ZRD000.BIN`, CRC32 `C0FBD2E2`. CP/M běží dál, RAM disk během zálohy nepoužil.
- `zrdcmp ZRMD/ZRD000.BIN` (druhé čtení proti záloze): **0 rozdílů**.
- **Přes USB do PC** (`tools/zrd.py dump`, úseky 4 KB s kontrolním součtem řádků): CRC32 stejné. Pomalé, 87 s
  (47 KB/s, režie stdio přes USB). V souvislém proudu výpisu se ojediněle ztratila část řádku, proto přenos po
  úsecích s opakováním (tentokrát bez opakování).
- **Obsah ZRD-1V = `SAPIemu/media/zrmd-1/ba-ramdisk.bin` bajt po bajtu** (demo Bad Apple, totožné se
  `SAPI-Bad-Apple/build/ramdisk.bin`). Systémová oblast 0000–7FFFh je stejná jako v obrazu z 2019, adresář a data
  ne (BADAPPLE.COM a BADAPPLE.DAT).

## 2026-10-15: zápis do ZRD-1V (11_zrd_write)

- `common/zrd.c`: `zrd_write()` sdílí relaci s `zrd_read()` (kontroly, stránky, obnovení 61h–63h). Každá stránka
  začíná zápisem do 62h, takže i rev 2.1 se zámkem zápisu (okno 20 ms po přístupu na 62h) by zápis vzala.
- `zrdtest` (stránka 3FFF00h): tři vzory zapsané a ověřené, originál vrácený, **celý disk pak 0 rozdílů proti záloze**.
- **`zrdload ZRMD/ZRD000.BIN` (vlastní záloha zpět, stejný obsah): 4 MB zapsáno a každý úsek ověřen za 16,2 s**,
  pak `zrdcmp` 0 rozdílů. Z80 během toho RAM disk nepoužil.
- **Z PC** (`tools/zrd.py hex` a `load`, příkaz `zrdput` po 256 B s kontrolním součtem a odpovědí OK/ERR,
  echo konzole vypnuté): 4 KB vzoru přes Intel HEX (záznam typu 04 pro 3Fxxxxh) zapsáno a ověřeno, originál
  vrácen přes `.bin`, disk zase 0 rozdílů. Rychlost asi **50 KB/s** (5 ms na 256 B), stahování 53 KB/s.
- Chyba ve skriptu: `s.read(4096)` s časovým limitem portu 3 s blokovalo „čekání na ticho“ (4 KB pak trvaly 12 s).
- **SAPI bylo zatuhlé** (autor nic nespouštěl, musel resetovat): smyčka na portu 11h (57 000 čtení a 102 000 zápisů
  za sekundu, stav a řízení UART DSM-1V). Vzniklo hned po resetu přes `rtl` (`stats` 5 s po resetu už smyčku
  ukazoval), před prvním zápisem do ZRD-1V. Podobně dříve po vypnutí a zapnutí (smyčka na 11h, AND-1V „čurbes“).
  Sniffer v přerušení zátěž zvládal bez přeplnění FIFO.

## 2026-10-15: Wi-Fi (12_wifi, vedlejší krok)

- CYW43 + lwIP (`pico_cyw43_arch_lwip_threadsafe_background`), `lwipopts.h` ze šablon rozšíření Pico.
- `scan`: síť autora **DomaciSit na kanálu 1 s RSSI −51 dBm** (další body sítě na kanálech 7 a 11), dále HostSit
  a „SousedSit“.
- `wifi DomaciSit`: heslo zadal autor ve svém Tera Termu (zobrazené jako hvězdičky, jen v RAM, po pokusu vymazané).
  Připojení funguje (autor 2026-10-15).
- Heslo pro automatické připojení má autor v `E:\SAPI_GIT\secret.ini` mimo repa. **Claude ten soubor nečte.**
  Plán: `DPI.INI` na microSD (sekce `[wifi]`, `ssid`, `password`), přečtený při startu.
- **Automatické připojení z `DPI.INI` (2026-10-15):** `tools/sdput.py E:\SAPI_GIT\secret.ini DPI.INI` zkopíroval soubor
  na SD (41 B, obsah nikde nezobrazen: echo konzole vypnuté, Pico odpovídá jen OK/ERR). Pico při startu přečte
  `[wifi] ssid, password` a připojí se na pozadí (`cyw43_arch_wifi_connect_async`).
  - **Po tvrdém restartu Pico první pokus vždy po 4–5 s skončí „wrong password“** (CYW43_LINK_BADAUTH), přestože
    heslo je správně. Opakování o 2 s později projde (ověřeno pěti restarty). Nejspíš přístupový bod ještě drží staré
    spojení stejného klienta. Firmware proto při neúspěchu zkusí připojení znovu (až 3×). Moje první vysvětlení
    (uvozovky kolem hesla) bylo špatně: autor potvrdil, že v souboru uvozovky nejsou. `inicheck` ukáže jen délku
    a druhy znaků hesla, ne obsah.
  - Od startu do připojení s IP asi 17 s.
  - Pak **připojeno: IP 192.168.1.184, maska 255.255.255.0, brána 192.168.1.1, RSSI −51 dBm**.
  - DNS: www.sapi.cz = 95.129.97.74, github.com = 140.82.121.4.

## 2026-10-15: „zatuhnutí“ nad portem 11h po resetu = konzole CP/M na DSM-1V (DCD z COM17)

Firmware `11_zrd_write` (`rtl`, `stats`, `zrdstate`), skript série resetů (po resetu 4 s, pak `stats`).
COM17 = DSM-1V kanál A (port 10h), adaptér MOXA USB, 9600 Bd. Tera Term nebyl spuštěný.

| Série | COM17 | Výsledek |
|---|---|---|
| 10× `rtl` (/RTL z Pico, 100 ms) | zavřený | 10× konzole AND-1V (port 01h asi 12 900 přístupů/s) |
| ~~10× reset z PicoROM (300 ms)~~ | zavřený | **neplatné:** reset z PicoROM se na /RTL nedostal (zjištěno později, viz níže), SAPI jen běželo dál |
| 5× `rtl` | **otevřený** (pyserial: DTR = RTS = 1) | 5× **konzole CP/M na COM17**: přístupy jen na 11h, asi 160 000/s, AND-1V se nečte |
| 3× `rtl` (+ 3× PicoROM, neplatné) po zavření COM17 | zavřený | 3× konzole AND-1V |

- Reset přes `rtl` opravdu proběhl: počítadlo přístupů na 60h–63h stouplo o 83 716 (boot CP/M ze ZRD-1V).
- Se sériovou konzolí CP/M na COM17 normálně odpovídá: CR → `A>`, `DIR` → `BADAPPLE.DAT  |  BADAPPLE.COM`.
- **Závěr:** nejde o zatuhnutí. ECMON v `CINIT` čte DCD (`IN MSR; ANI 20H; JZ TTY`, `SAPI-karty/ZRMD-1/SRC/ECMONM.MAC`
  kolem ř. 1440) a při aktivním DCD dá konzoli CP/M na DSM-1V. Smyčka nad 11h je `DSMIN` (čekání na znak,
  ř. 713-716). DCD je aktivní, dokud má nějaký program COM17 otevřený (DTR). (Původně tu stálo „délka pulzu /RTL nehraje roli“, ale srovnání s PicoROM neproběhlo, reset z PicoROM nefungoval.)
  Pravděpodobně byl COM17 při obou dřívějších případech otevřený některým skriptem. Nevyzkoušeno: zapnutí SAPI
  se zavřeným COM17.
- **Nalezená chyba snifferu** (`common/io_cycle.pio`): smyčka `DSMIN` jen čte, ale `stats` ukazuje na 11h asi
  57 000 čtení a 103 000 zápisů za sekundu (součet = rychlost smyčky 25 T při 4 MHz). Na 01h podobně 10 870 + 2 030.
  Příčina: v cyklu automat vezme snímek do OSR, otestuje strobe a teprve potom bere nový snímek do ISR
  (`still: mov isr, pins`). Když strobe mezi tím vystoupí, odešle se snímek s oběma strobe v H a ARM ho podle
  /IOR = 1 počítá jako zápis (`sniffer.c:36`). Data takového snímku jsou z doby po konci cyklu. Opravit: snímek
  testovat a uložit ze stejného čtení pinů (návrh v `plan_faze2.md`).

## 2026-10-15: oprava snifferu a příčina sériové konzole po nahrání firmwaru

**Oprava `common/io_cycle.pio`:** každý snímek pinů se čte jednou do Y. Test strobe se dělá na jeho invertované kopii
v OSR (x = 0 znamená oba strobe v H) a do ISR jde jen ten snímek, ve kterém je strobe v L. Přeloženy kroky 09–12.
- `stats` (11_zrd_write): port 01h **12 896 čtení/s, 0 zápisů** (dříve 10 870 + 2 030). Smyčka `DSMIN` na 11h:
  **160 012 čtení/s, 0 zápisů** (dříve 57 000 + 103 000).
- `bmtest 1000` (09_bm_io): PASSED, 1000 zápisů viděno, 0 chybných dat, DSM-1V 11h = 7Fh, max /HOLD → /HLDA
  1666 ns, max sběrnice držena 5446 ns, Z80 před i po 12 894/12 895 cyklů I/O za sekundu.

**Sériová konzole po nahrání firmwaru (COM17 zavřený):**
- Po `picotool load` + `rtl` do 3 s skončilo SAPI 4× ze 4 na konzoli CP/M na COM17. `rtl` 10 s po nahrání: AND-1V.
  Bez nahrání (12 resetů) vždy AND-1V.
- Přímé měření: `09_bm_io`, `bmin 10` (stav modemu DSM-1V kanál A) každých 0,35 s od začátku nahrávání:
  - nahrávání skončilo v 4,9 s, COM14 otevřený v 5,7 s;
  - **6,4–9,6 s: 10h / 90h**, tedy DCD = 0, DSR = 0 (aktivní), CTS střídavě. Port COM17 měl někdo otevřený
    (DTR, RTS);
  - od 10,0 s: F0h (vše neaktivní).
- **Závěr:** když se Pico znovu objeví na USB, nějaký program na PC na asi 4 s otevře COM17 (asi při procházení sériových
  portů). Reset SAPI v tu chvíli dá konzoli CP/M na COM17. Program jsem neurčil. Kandidáti z běžících procesů:
  VS Code, Roland Cloud Manager, Image Transfer Utility 2, ASUS DriverHub, vmware-usbarbitrator. Určit by šlo přes
  Process Monitor. To vysvětluje i původní případy (nahrání firmwaru, pak `rtl`). Pravděpodobně i zapnutí SAPI,
  pokud se při něm Pico znovu připojí k USB (nevyzkoušeno).
- **Pravidlo:** po nahrání firmwaru nejdřív počkat, až DCD zase zhasne, teprve pak resetovat SAPI (`tools/load.py`).
- **Původce (zjištěno později):** COM17 přitom nemá otevřený žádný proces (pokus o otevření během okna vždy prošel).
  Port MOXA (`MXUPORT\COM\7&4AA294E&0&0000`, ovladač `mxuwdrv2`) má horní filtr **`serenum`**. Ten při změně
  stromu zařízení hledá zařízení PnP na sériové lince: zapne DTR a střídá RTS. To odpovídá měření (DCD, DSR aktivní,
  CTS se mění). Vypnout jde hodnotou `SkipEnumerations = 0xFFFFFFFF` v `Device Parameters` portu. Autor to nechce,
  řešením je `tools/load.py`. Zavření VS Code ani PuTTY nepomohlo.

**Reset z PicoROM nefunguje (2026-10-15 odpoledne):** `picorom reset SAPI_P28-01 low` hlásí změnu (`get`:
`reset=z`, `default_reset=z`), ale DPI čte během `low` na /RTL stále 1 a počet přístupů na ZRD-1V se po resetu
nezmění (1,5 s low). Signál z PicoROM se na /RTL přes DKS-1 nedostane, asi je odpojený vodič (fyzicky neověřeno).
Série resetů přes PicoROM z tohoto dne jsou proto neplatné. Reset přes `rtl` z DPI funguje.

**`tools/load.py`:** nahraje firmware a volitelně resetuje SAPI s danou konzolí:
- `--reset and`: počká, až DSM-1V hlásí DCD neaktivní (`bmin 10`, třikrát po sobě bit 5 = 1), u firmwaru bez `bmin`
  nejvýš 6 s od nahrání, pak `rtl`. Změřeno: DCD neaktivní 5,0 s po nahrání, konzole AND-1V.
- `--reset serial`: během resetu drží COM17 otevřený (DTR), ECMON spustí CP/M na COM17, skript ověří výzvu `A>`.

**Reset z PicoROM opraven (2026-10-15):** vypadlý vodič /RTL na DKS-1, autor ho vrátil. Během `low` čte DPI /RTL = 0,
po resetu +41 858 přístupů na ZRD-1V (boot CP/M). Doplněné srovnání, Pico bez nového nahrání:
- 5× PicoROM (300 ms), COM17 zavřený: 5× AND-1V (01h 12 895 čtení/s);
- 3× PicoROM, COM17 otevřený: 3× konzole CP/M na COM17 (11h 160 014 čtení/s).
Stejně jako u `rtl` (100 ms): **délka pulzu /RTL na volbu konzole vliv nemá**, rozhoduje jen DCD.

## 2026-10-15: termín RDY (13a_rdy_timing)

Otázka pro rámec portů (13b): jak pozdě smí přijít RDY, aby Z80 ještě čekal. Z80 vykonává `porttest.bin` z PicoROM
(čte B0h, zapisuje B1h, smyčka), 4 MHz. PIO `rdy_delay` stáhne RDY 8 instrukcí + 4·(k+1) taktů po sestupu /IOR,
drží ho 1,73 µs a samo ho pustí. PIO `ior_len` měří délku /IOR. Data DPI nebudí.

`len 500` bez RDY: /IOR 620 ns (min = max). `sweep 0 20 500`, čas v PIO (bez padů a sběrnice):

| Krok k | RDY v L (PIO) | /IOR min / průměr / max | Čekal |
|---|---|---|---|
| 0–7 | 80–267 ns | 2367 / 2368 / 2380 ns | 100 % |
| 8 | 293 ns | 620 / 641 / 2380 ns | 1 % |
| 9–20 | 320–613 ns | 620 / 620 / 620 ns | 0 % |

Saleae (`tools/wait_timing.py work/cap_rdy6..9`), čas na sběrnici:

| k | /IOR ↓ → RDY ↓ | /IOR v L (medián) | RDY ↑ → /IOR ↑ |
|---|---|---|---|
| 6 | 280–288 ns | 2368 ns | 352–368 ns |
| 7 | 312–320 ns | 2368 ns | 320–336 ns |
| 8 | 336–344 ns | 616 ns (výjimečně 2368) | — |
| 9 | 360–368 ns | 616 ns | — |

- **Termín: RDY musí být na sběrnici v L do asi 320–330 ns po sestupu /IOR** (4 MHz). V čase PIO je to asi 270 ns,
  pady a sběrnice přidají asi 45 ns. Hrana je ostrá: k = 7 vždy, k = 8 jen výjimečně.
- Výpočet z Z80 (sestupná hrana automatického TW, asi 300 ns) sedí.
- **Pro rámec 13b:** rozhodnutí „náš port“ a stažení RDY nejpozději asi 230 ns v čase PIO (rezerva 40 ns a víc).
  Při 2 MHz je času dvakrát víc.

## 2026-10-15: rámec portů `common/devio` (13b_devio)

PIO + DMA tabulka 256 portů + jádro 1, testovací zařízení IN B0h = čítač, OUT B1h = kontrola ozvěny (`porttest.bin`).
- **CP/M, nic namapované:** `stats` 01h 12 896 čtení/s; Saleae 50 ms: 1 948 /IOR, všechny 616 ns, 0 s RDY.
- **`test 100000`:** 100 000 ozvěn za 1 296 ms (77 152/s), 0 chybných, 1 přetečení snifferu (při startu: sniffer běžel
  dřív než jádro 1).
- **Saleae, 12 263 čtení B0h:** /IOR ↓ → RDY ↓ **136–160 ns** (termín 320 ns z 13a), RDY v L 424–656 ns (medián
  544), RDY ↑ → /IOR ↑ 280–536 ns, /IOR 1 112–1 120 ns (bez WAIT 616 ns). Data stabilní nejméně 8 ns před uvolněním
  RDY (Z80 je bere až na konci cyklu, nejméně 280 ns poté).
- **Chyby nalezené testem:**
  1. watchdog `since = now | 1`: `now - since` záporně, tedy jako obří `uint32_t` → 17 877 falešných zásahů za
     1,3 s, 7 205 špatných ozvěn ze 100 000;
  2. reset PIO watchdogem nechal pozdní odpověď jádra 1 v TX FIFO a PIO ji vzalo jako položku tabulky (218 špatných
     ozvěn při `slow 200000`).
  Oprava: watchdog nic neresetuje, odpoví FFh sám. Odpověď jen pod spinlockem a jen dokud trvá příznak čtení. Zásah
  jen tehdy, když od začátku čekání nepřibylo zodpovězené čtení.
- **`slow 200000`** (obsluha čeká 200 ms): watchdog odpověděl 233× (FFh), špatných ozvěn 231 (= ty FFh), Z80 jede asi
  7 čtení/s. Po `slow 0`: `test 100000` opět 0 chyb.
- **CP/M s namapovaným B0h/B1h:** 01h 12 895 čtení/s, Saleae 1 947 /IOR po 616 ns, 0 s RDY.

## 2026-10-15: jádro Repository API (13c_repo_core)

`common/repo` na B0h/B1h nad `devio`, bez SD.
- **Konzole DPI (`repo`, `rin`, `rout`):** RESET `00 00 00 00`; REVD `02 06 04 00` + `00 01 44 01`; REV `DPI-1L v0.1`
  + 0Dh; INFO 16 B (`01 01 04 01 …`); INTCALLER `00`; SHASCII a 7Fh `80 xx 01 00` (chyba 1); RTCSETD 15. 10. 2026,
  RTCSETT 12:34:56 a čtení zpět sedí; RTCSETD 31. 2. → chyba 2; STSR jen přetočí ukazatel; 5. čtení dat po REVD
  → 00 a chyba 4.
- **Z80, `z80/repotest.bin` z PicoROM:** 78 bajtů zapsaných na BFh přesně podle tabulky, `status`: 78 čtení obslouženo
  jádrem 1, 16 zápisů (10 příkazů + 6 parametrů), watchdog 0×, přetečení snifferu 0.
- Po testu ECMON zpět, CP/M na AND-1V, 01h 12 895 čtení/s.

## 2026-10-15: Repository API se SD, 1. část: cesty a adresáře (13d_repo_files)

`common/repo` (jádro 1) předává příkazy pro SD jádru 0 (`common/repo_fs`, FatFs), jména v KOI-8čs2 (`common/koi8`).
`fixture` vytvoří `/DPITEST` (readme.txt, žába.txt, Grüße aus Köln.txt, Łódź.txt, smích 😀.txt, dlouhé jméno 57 znaků,
podadresář).
- **Konzole:** výpisy, převod (ß → ss, Ł → L, ź → z, emoji → `_`, ü/ö/ó v KOI-8čs2 zůstanou), READDIR zkrátí na
  31 znaků, FILELIST celé. Zpětné dohledání: `Lódz.txt` → Łódź.txt, `Grüsse aus Köln.txt` → Grüße…, `smích _.txt`
  → emoji, zkrácené dlouhé jméno → celé. CHDIR do `podadresář`, `..`, GETCWD v KOI-8čs2. MKDIR, MKDIR znovu (FatFs 8),
  RENAME na „nová složka“, UNLINK, NEXT, prázdný adresář (FatFs R0.15 nevrací `.` ani `..`). GETFREE.
- **Tajné soubory:** `/DPI/SECRET.INI` i dočasně `/DPI.INI` (heslo z kroku 12) se nevypíšou, STAT, UNLINK, RENAME
  vrací FatFs 4 (neexistuje), i při malých písmenech a relativní cestě. `/DPI` nejde smazat ani přejmenovat (7).
  Obsah nikdo nečetl.
- **Konzole DPI** přijímala jen 20h–7Eh, teď i bajty od 80h (UTF-8). Výstup Pythonu ve Windows potřebuje
  `PYTHONIOENCODING=utf-8`.
- **Chyba nalezená testem ze Z80:** po prvním příkazu pro SD jádro 1 přestalo odpovídat (watchdog 32× FFh).
  Diagnostika přes Debug Probe (OpenOCD, `targets rp2350.cm1`, `halt`, `reg pc`): HardFault, rámec výjimky PC = 0x10,
  LR = `blx r3` v `devio_core1_loop` (volání obsluhy čtení). Příčina: **přetečení zásobníku jádra 0**
  (`repo_fs_execute` + `resolve` + `look_up` asi 3,5 KB bufferů, zásobník 2 KB, pod ním zásobník jádra 1 ve
  SCRATCH). Oprava: statické buffery. Po zastavení jádra 1 přes OpenOCD Windows odmítal COM14 (chyba 31), pomohlo
  až přepojení USB.
- **Z80, `repotest.bin`** (13c + CHDIR, GETCWD, STAT KOI jmen, FILELIST, READDIR, STAT tajného souboru, CHDIR /):
  765 bajtů na BFh, vše správně, 821 čtení obslouženo jádrem 1, watchdog 0×.

## 2026-10-15: Repository API se SD, 2. část: soubory (13d_repo_files)

Stránka 4 KB sdílená jádry (`repo_file`): jádro 1 čte a zapisuje bajty bez čekání, mimo stránku požádá jádro 0
(zapsat změny, načíst stránku). SEEK, TELL, SIZE na jádru 1; OPEN, TRUNC, SYNC, CLOSE na jádru 0.
- **Zápisy nemají WAIT** (sniffer): při `OTIR` přes hranici stránky by fronta 64 zápisů přetekla (jádro 0 potřebuje
  2–8 ms). Řešení: když se zápis musí zařadit do fronty, jádro 1 stáhne RDY přes `pio_sm_exec(set pindirs, 1)`
  (`devio_hold`). Z80 se zastaví v dalším strojovém cyklu, po doběhnutí jádra 0 se RDY uvolní.
- **Konzole:** `rget` žába.txt (21 B), `rput`/`rget` novy.txt (36 B), `SECRET.INI` i `/DPI.INI` OPEN → FatFs 4.
  `rbig 64`: 64 KB zapsáno 89 ms, přečteno 86 ms, 0 chyb, EOF; SEEK 0/5000, 2/+100, 3/−1, 1/−10, 3/před začátek → 0
  vše správně; TRUNC na 3000, připsání 100 B na konec, po znovuotevření 3100 B, 0 chyb.
- **Z80 (`repotest.bin`):** OPEN novy.txt `08 50`, 36 B obsahu (obsah se nepřevádí: „á“ z konzole zůstalo UTF-8
  `C3 A1`), CLOSE; OPEN z80.bin (0Bh) `38 50`, zápis 8 KB smyčkou OUT (2 hranice stránek), SIZE 2000h, SEEK 0,
  čtení 8 KB s kontrolou **0 chyb**, TELL 2000h, CLOSE, UNLINK. Celkem 9 240 čtení, 8 323 zápisů, watchdog 0×,
  přetečení snifferu 0.
- **Saleae (1,5 s celého testu, 50 MS/s):** 9 259 pulzů RDY, medián 1,34 µs; 35 delších než 20 µs, nejdelší
  1,3–8,1 ms (OPEN, zápis stránky, CLOSE, UNLINK na kartě). Pro DRAM (refresh 2 ms) je proto potřeba volba `dram`.

## 2026-10-15: WAIT i v OUT (DEVIO_WRITE_WAIT), 250 MHz, lehký zámek

Martin: místo zastavení Z80 v dalším cyklu (`devio_hold`) chce WAIT přímo v OUT, jako Unicard a MZPico
(`MZPico-firmware/src/device.cpp`, `listen_loop`: `set_exwait()`, obsluha, `release_exwait()` pro zařízení s `exwait`).
- **`devio.pio` přepsáno:** dva automaty v jednom bloku PIO (`devio_read` 18 + `devio_write` 13 = 31 instrukcí),
  RDY přes side-set (pindirs), D0–D7 přes `mov pindirs` (PIO v1), kontrola /RES v 9. bitu odpovědi jádra 1.
  Tabulka portů: bit 0 čtení naše, bit 1 zápis náš a čeká. Každý automat má svůj pár DMA.
- `porttest` + testovací zařízení 13b (100 000 ozvěn vždy bez chyby), délka strobe a RDY v L (Saleae):

| | 150 MHz | 200 MHz | 250 MHz |
|---|---|---|---|
| IN B0h, /IOR medián | 1 368 ns (3 takty) | 1 120 ns (2) | **864 ns (1)** |
| OUT B1h s WAIT, /IOW medián | 1 368 ns (3) | 1 112 ns (2) | **864 ns (1)** |
| RDY v L (čtení / zápis), medián | 800 / 728 ns | 592 / 560 ns | 464 / 416 ns |
| ozvěn za sekundu | 72 100 | 74 100 | 76 100 |

  Bez WAIT v OUT (posted): /IOW 616 ns, 75 600 ozvěn/s při 150 MHz.
- **Proč ne 0 taktů:** Z80 vzorkuje WAIT asi 320 ns po strobe, RDY je dole za 140 ns. Jádro 1 by muselo odpovědět
  do asi 170 ns (40 instrukcí při 250 MHz); obsluha s tabulkou, zámkem a odpovědí to nestihne.
- **Stará verze 13b (`3029141`) přeměřená teď:** RDY v L 616–824 ns (medián 664). Proti prvnímu měření 13b (544)
  ji zpomalil spinlock v `answer()` (asi 120 ns).
- **Repository API (13d) při 250 MHz s `porttest`** (stav B0h, zápis dat B1h): s `spin_lock_blocking` RDY 720/704 ns;
  s lehkým zámkem `dpi_lock.h` (LDREXB/STREXB, bez zákazu přerušení) 664/576; bez `drain()` před odpovědí, když
  žádné zařízení nemá zápisy bez čekání, 592/520; zpracování jen 1 položky snifferu za průchod 608/512.
  **Výsledek: Repository API 2 čekací takty (IN i OUT 1 120 ns), jednoduché zařízení 1 takt (864 ns).**
- **250 MHz** (`dpi_clock_init`, VREG 1,15 V): `rbig 256` 256 KB zapsáno 242 ms, přečteno 258 ms, vše PASSED;
  `repotest` ze Z80 1 091 B na BFh správně, watchdog 0×. SD (SPI) jede, rychlost se odvozuje od clk_peri.
- **Chyba v postupu:** testovací ROM jsem nahrával do PicoROM za běhu Z80. Z80 chvíli vykonával napůl
  nahraný program a přepsal RAM: ECMON pak po resetu ukázal menu (podpis AA 55 00 na F792h zmizel), 01h
  60 600 čtení/s místo 12 900. Oprava: menu přes COM17 (DCD), volba 3, CP/M nabootovalo (hlásí „Inic PMD32-SD…
  nenalezen“, „INIT HDD YXYX…“). **Pravidlo: do PicoROM nahrávat jen při resetu SAPI, `tools/rom.py`.**
  `load.py` a `reset_series.py` teď poznají menu ECMON (01h nad 30 000/s).

## 2026-10-15: `DPI.COM` pod CP/M (13e)

- **Přenos do CP/M:** do ZRD-1V nahrán `ZRMD/SAPI_CPM_Martin_2019-10-07.bin` (`zrdload`, ověřeno, 16 s, CRC32
  A47A2F19). Obsahuje `DOCPM10.COM` a `DOPC10.COM` (XMODEM na DSM-1V 10h). Bad Apple je v záloze `ZRMD/ZRD000.BIN`.
- `tools/xmodem_send.py`: `DOCPM10` vypisuje stav na stejnou linku. Přenos se zpočátku zasekl na paketu 44 (bajty
  přicházely během výpisu). Pomohlo počkat 50 ms ticha před každým paketem a brát jen NAK jako start (text
  „Cekam“ obsahuje C). `HELLO.COM` (pasmo, 1 paket) a `T.COM` (z88dk, 57 paketů) prošly.
- `T.COM`: `outp(0xB0, 6)`, `inp(0xB0)` → **`status 02`**, první program pod CP/M, který mluví s Repository API.
- **`DPI.COM`** (z88dk `+cpm`, 11 344 B), přes `tools/cpm_run.py` na COM17:
  - INFO: `DPI-1L v0.1 (REVD 0.1 'D', board 01)`, `/`, `30405 MB free of 30424 MB`;
  - DIR / a /DPITEST se jmény v KOI-8čs2 (žába, Grüsse, Lódz, dlouhé jméno celé);
  - CD, PWD; GET novy.txt (36 B, TYPE ukáže text), GET big.bin (3100 B);
  - PUT HELLO.COM → GET jako H2.COM → spuštěný H2 vypíše „Hello from the DPI-1L“;
  - MD, REN do podadresáře, DIR, DEL souboru i adresáře; neexistující soubor → error 6 (FatFs 4).
- **Omezení:** BIOS ECMON čte DSM-1V s `ANI 7FH`, česká písmena z COM17 se změní (ž → Z). CCP převádí příkazový
  řádek na velká písmena.

## 2026-10-15: Wi-Fi spolu s Repository API při 250 MHz (14_net, část 14a)

`common/wifi` (z 12_wifi) a `common/ini`, CYW43 s `CYW43_PIO_CLOCK_DIV_INT=3` (SPI asi 42 MHz; výchozí dělič 2 by při
250 MHz dal asi 62 MHz, čip zvládne 50).
- Start: SD, `wifi_init()` (před `devio_init`), `devio`, Repository API, jádro 1, pak `wifi_auto()` (SSID a heslo
  z `/DPI/SECRET.INI` nebo starého `/DPI.INI`, heslo se nevypisuje). **Připojeno:** DomaciSit, IP 192.168.1.184,
  RSSI −64 dBm.
- Repository API: WIFISTATUS (93h) → `03` (připojeno), INFO (95h) bajt 3 = `01` (Wi-Fi).
- **Souběh:** CP/M `DPI INFO`, `DPI DIR`, `DPI GET big.bin` (3100 B) při pingu na Pico: vše v pořádku, watchdog 0×.
- **Ping z PC (kabelem k routeru, router 0 ms):**

| Úsporný režim CYW43 | ping na Pico |
|---|---|
| výchozí | 18–171 ms, průměr 71 ms, 1 ze 40 ztracen |
| `CYW43_PERFORMANCE_PM` | 17–109 ms, průměr 66 ms |
| **`CYW43_NONE_PM`** (nastavit znovu po připojení) | **1–22 ms, průměr 2 ms**, 0 ztrát |

  Nastavení před připojením nestačí, připojení vrátí výchozí úsporný režim.

## 2026-10-15: TCP a DNS pro Repository API (14_net, část 14b)

`common/net.c` (jádro 0, lwIP), příkazy 80h–89h jako Unicard. Test z konzole příkazem `tget` přes protokol, stejnými
příkazy jako program na Z80:
- `tget www.sapi.cz /`: DNSREQ/DNSRES 95.129.97.74 za 21 ms (podruhé z cache 0 ms), TCPOPEN → TCPSTATUS `01 02`
  za 20–22 ms, TCPSEND HTTP GET (délka | 8000h), TCPRECV po 253 B: **5 326 B za 57–77 ms**, HTTP 200.
- **Řízení toku:** `tget www.sapi.cz /sapi/pdf/zrmd-1.pdf`, Content-Length 51 295 B (curl to potvrzuje), přijato
  51 569 B (s hlavičkou) za 180 ms, nic ztraceno (buffer 16 KB, okno TCP otevírá až TCPRECV).
- `neexistuje.invalid` → DNSRES stav 3 (UNKNOWN_HOST) za 34 ms.
- Odmítnuté spojení (192.168.1.1:1, RST) → TCPSTATUS `00 03` (selhalo), v originálu nerozlišitelné.
- Neexistující adresa (192.168.1.254) → po 10 s TCPSTATUS `00 03`. Vlastní limit, lwIP by SYN opakovalo déle.

## 2026-10-15: NET A0h–A9h, síťová hra přes relay (14_net, část 14c)

`common/netgame.c` (jádro 0, lwIP), WebSocket na `ws://api.mzpico.com/net` (produkční relay MZPico). Pico ovládané
z konzole příkazy `repo a1 …` (stejné bajty jako program na Z80), druhý hráč na PC `tools/net_peer.py`.
- **Produkční relay spustí hru, jakmile jsou připravení všichni přítomní**, i když je v místnosti jen zakladatel
  (`start` s maskou 1). Zakladatel musí s READY počkat, až STATUS ukáže 2 členy.
- INFO (95h) bajt 3 = `09` (Wi-Fi + NET).
- **CREATE z Pico:** kód `ZGRD` za necelou sekundu (celý příkaz z konzole i s LEAVE 1,2 s). Stav IN_PROGRESS,
  výsledek `5A 47 52 44 0D 00`. PC se přidá jako slot 1.
- **READY:** první volání `FF FF FF FF`, po startu seed a start frame (`F6 E0 00 00`).
- **SEND/POLL:** snímky 0–4 z obou stran, POLL 4 → `04 00 E0 E1 14 14` (Pico slot 0, PC slot 1), POLL 0 → `A0 A1 10 10`.
  STATUS `03 00 02 03 00 05 01 00` (běží, 5 snímků, 1 zpráva).
- **RECV:** `01 04 "z PC"`, prázdná fronta → `FF 00 …`. **MSG** „AHOJ!“ na PC došla, HASH bez odezvy (relay
  odpovídá jen `desync`).
- **LEAVE:** PC dostalo `msg` a 63 ms po něm `dropped`, `leave` tedy odešel před zavřením spojení (chyba MZPico
  opravena). STATUS po LEAVE `01 FF 00 00 …`.
- **JOIN z Pico** (PC založí 3 sloty po 1 B): kód malými písmeny projde, výstup `01 03 01 02 01 02 00 …` (slot 1 ze 3,
  nastavení 01 02), POLL vrací 2 + 3 × 1 B.
- **Neexistující kód** `QQQQ` → chyba 7 (ROOM), relay pak spojení zavře. STATUS bajt 7 zůstane 7.
- **Reset SAPI (/RTL) v místnosti** → Pico místnost opustí, PC dostane `dropped`.
- **Časový limit:** relay 10.255.255.1 (SYN se ztratí) → CREATE chyba 9 po 10,6 s. Adresa v LAN bez odpovědi na ARP
  → chyba 9 za 0,5 s (lwIP to vzdá samo).
- **Lokální `relay.py`** z BomberNetu (uvicorn, `RELAY_TCP_HOST=0.0.0.0`, závislosti v dočasném venv). Firewall
  Windows nejdřív zahazoval příchozí spojení z Pico (CREATE skončil limitem 10 s, relay nic neviděla). Martin pak
  povolil Python v privátní síti.
  - **TCP s řádky JSON (port 8766, cesta Unicardu):** CREATE z Pico (kód `CVJR`), PC se přidá přes WebSocket 8765.
    SEND/POLL (`01 00 33 44 11 11`), RECV „tcp ok“, MSG „OK“ na PC došla, LEAVE → PC dostalo `dropped`. Mezery
    v JSON od relay.py (`"op": "room"`) parser zvládne.
  - **WebSocket proti uvicornu (port 8765):** JOIN z Pico do místnosti PC (`BNED`), READY → seed `AD 63`, RECV
    „ws ok“ od slotu 0, LEAVE → `dropped`.
  - SEND před příchodem `start` vrátí chybu 8 (NOROOM), stejně jako Unicard. Program má poslat první snímek až po
    READY se seedem. `start` přijde asi 60 ms po READY, proto konzole (rychlejší) dostane z druhého READY ještě FFFF.

## 2026-10-15: konfigurace na SD (15_config)

`common/config.c`, `common/ini.c` (ini_nth, ini_set). Testy z konzole (`repo 92/99`, `config`) a ze Z80.
- **Výchozí stav SD:** `/DPI/DPI.INI` (31 B) a `/DPI/SECRET.INI` byly zástupné soubory z příkazu `fixture` (13d),
  vedle nich skutečné heslo v `/DPI.INI`. První verze proto `/DPI.INI` nepřesunula a zapsala to do logu. Druhá pozná
  zástupný `SECRET.INI` podle obsahu (čte jen soubor přesné délky zástupného textu), smaže ho, přejmenuje
  `/DPI.INI` → `/DPI/SECRET.INI` a vytvoří výchozí `DPI.INI` (720 B). **Wi-Fi se pak připojila s heslem z nového
  místa.** `config`: „SECRET.INI present, old /DPI.INI gone“.
- **GETCONFIG `repo`:** stav `04 92 50` (proud, 80 B), záznamy `enable`/`1` a `port`/`B0h`, neexistující sekce →
  stav `00`, bez chyby.
- **SETCONFIG:** `[net] relay`, `transport=tcp`, `tcp_default`, `[repo] port=C0h`, nová sekce `[test]`. Chyba 2 pro
  sekci `a]` a klíč `a=b`. První verze zahodila komentář za přepsanou hodnotou (jako MZPico). Opraveno, komentář teď
  zůstane ve stejném sloupci a nová sekce dostane prázdný řádek před sebou.
- **Po restartu Pico:** `dram=maybe` → v logu „not 0/1, default kept“. `transport=tcp` a relay bez portu → 8766.
- **Ze Z80** (CP/M na COM17, `work/cfgtest/rport.c` přes XMODEM, INFO na B0h a C0h):
  - před restartem: B0h `status 02 INFO 01 01 04 09 …`, C0h `68` (volná sběrnice);
  - po restartu s `port=C0h`: B0h `68`, **C0h `status 02 INFO …`**.
- Úklid: `RPORT.COM` smazán z RAM disku, testovací `DPI.INI` smazán (firmware vytvořil výchozí), CP/M zpět na AND-1V.
- Kroky 13d a 14 se se změněným `common/` dál přeloží (slabé výchozí `repo_config_*`).

## 2026-10-15: SD karta jako USB disk (16_usb)

`common/usb.c`: vlastní popis USB (CDC + reset + MSC), sektory přímo v callbacku TinyUSB. Karta je půjčená, jen když
je FatFs odpojený. Testováno ještě s názvy `disk on/off` a `DPI DISK [OFF]`; Martin je pak přejmenoval na
`sdcard pc/sapi` a `DPI SDCARD [PC|SAPI]` (ověřeno ze Z80 i z konzole, `DPI SDCARD` vypíše stav).
- **Windows:** po nahrání „USB Composite Device“, COM14 beze změny, „Reset“ (MI_02), „USB Mass Storage Device“
  (MI_03). Nahrání přes `load.py` (reset přes vlastní popis USB) funguje.
- **`disk on`:** F: „SAPI_DPI-1L“, FAT32, 31,9 GB (62 333 952 sektorů). Windows při připojení přečtou 15 443 sektorů.
  Repository API mezitím: READDIR → chyba 6, FatFs 12.
- **Rychlost z PowerShellu:** čtení `ZRMD/ZRD000.BIN` (4 MB) 6,06 s = 676 KB/s, zápis 4 MB 5,52 s = 742 KB/s.
- **Kontrola přes DPI:** 4 MB zapsané Windows → `rget` součet 1FE246F0 = součet na PC. 1 MB zapsaný těsně před
  `disk off` → 07F63939 = PC. Soubor smazaný ve Windows na DPI není.
- **`disk off`:** F: zůstane jako prázdná čtečka (velikost 0), zařízení i COM14 v pořádku.
- **„Vysunout“ ve Windows** (Shell, sloveso Eject):
  - Windows „bezpečně odeberou“ celé složené zařízení (stav Error), tedy i COM14 a reset. Pomůže jen přepojení
    kabelu. `pnputil /restart-device` potřebuje práva správce, reset Pico přes Debug Probe nepomůže.
  - Totéž se dvěma LUNy (druhý jako prázdný slot čtečky). Hypotéza „čtečka karet vysune jen médium“ neplatí.
  - Disku přitom nepřijde START STOP UNIT a `tud_mounted()` zůstane true, takže první verze kartu nevrátila (ze SAPI
    `DPI DIR` → chyba 6, `DPI DISK OFF` ji vrátil).
  - **TEST UNIT READY:** Windows se ptají asi 1× za sekundu, i když disk nepoužívají (24 za 23 s, 94 za 94 s). Po
    vysunutí přestanou. Nové pravidlo: 5 s bez příkazu = PC kartu pustilo. Log: „SD card back from the PC (the PC
    stopped asking (Eject in Windows), FatFs 0)“. Při běžné práci a 30 s nečinnosti zůstane karta půjčená.
- **Ze Z80** (CP/M na COM17): `DPI DISK` → „The SD card is a USB disk on the PC now…“, `DPI DIR` → „error 6 (the SD
  card is a USB disk on the PC: DPI DISK OFF)“, `DPI DISK OFF` → „back with the DPI“, `DPI INFO` v pořádku.
- Pico je napájené ze sběrnice: přepojení USB ho nerestartuje (`disk` ukazuje dobu od startu 363 s po přepojení).

## 2026-10-15: DPP-1 s PMD32-SD (17_dpp1)

`common/i8255.c`, `common/pmd32.c` (převod ze SAPIemu), `common/dpp1.c`. Obrazy ze `SAPIemu/media/pmd32sd` zkopírované
přes `sdcard pc` do `/PMD32` (21 souborů, 24 MB za 33,4 s). `DPI.INI`: `[card.pmd] type=DPP-1, base=28h,
pmd_channel=2, pmd_card=/PMD32, drive_a=1614.2MB, drive_b=1618_1.8SD` (jako sestava `cpm_zrmd_dpp1` SAPIemu).
- **Boot CP/M** (ECMON z PicoROM, volba 3, `load.py --reset serial --show`): „D: PMD32-SD/2M, E: PMD32-SD/IMAGE
  8"SS,SD … **PMD32-SD OK**“. První pokus „Inic PMD32-SD…… PMD32-SD nenalezen“: v hlavní smyčce chybělo
  `dpp1_poll()`, 8255 měl CW C4 od BIOSu, ale zařízení nevysílalo AAh (IBF 0).
- **`DIR D:`** (BASCOM, MBAS, …) a **`DIR E:`** (zdrojáky .MAC) v pořádku, 126 sektorů.
- **Zápis:** `PIP D:=A:DPI.COM` (99 sektorů), `D:DPI INFO` se spustí z D:, pak `ERA`.
- **Rychlost** (PIP 32 KB `BASCOM.COM`, 253 záznamů, odečtena režie `cpm_run` asi 2 s): čtení D: → A: asi 3,0 s
  (11 KB/s), zápis A: → D: asi 6,1 s (5 KB/s), 0 chyb. Čas na SD na sektor: čtení 120 µs (max 1,2 ms), zápis
  s `f_sync` 3,0 ms (max 5,9 ms). Na protokol připadá asi 90 µs na bajt.
- **Zkouška zrychlení:** `pmd32_poll` zůstane ve smyčce protokolu, dokud se bajty hýbou (až 2 ms): 5,04 s místo
  5,06 s, bez rozdílu. Limit je smyčka BIOSu na Z80, ne DPI. Vráceno.
- **Nahrání firmwaru bez resetu SAPI:** 8255 se vrátí do módu 0 (CW 9Bh), BIOS nastavuje C4h jen při startu. Další
  PIP na D: se zasekl (chyba BDOS čeká na klávesu). Po nahrání proto vždy resetovat i SAPI.
- **Zapůjčení SD karty PC** během běhu: `pmd` ukáže „lent to the PC“, mechaniky „not open“. Po vrácení jsou obrazy
  znovu otevřené a `DIR D:` hned funguje.
- **`pmd mount B 1618_2.8SD`:** `DIR E:` ukáže obsah jiného obrazu (ROM a EPR soubory), `DPI.INI` má
  `drive_b=1618_2.8SD`. Vráceno na `1618_1.8SD`.
- **`CD.COM`** (RomBorSoft 08/2015) je na obrazu RAM disku `SAPI_CPM_Martin_2019-10-07` (v ZRD-1V), na obrazech
  PMD32-SD ani v `SAPI-karty/PMD32-SD/SW` není. Ze SAPI: `CD @` → `SD:/`, `CD #` vypíše 21 souborů, `CD *` → `D:/1614.2MB`,
  `E:/1618_1.8SD`, `CD E&` → `Trks=77 Secs=26 FSS=128`, `CD E!1618_2.8SD` (příkaz H s ochranou) → `DPI.INI`
  `drive_b=1618_2.8SD`, `wp_b=1`, `DIR E:` ukáže nový obsah, `CD E:1618_1.8SD` vrátí a `wp_b` smaže, `CD $ TEST.8SD`
  (příkaz N) → „Image created“, 256 256 B (pak smazán přes Repository API).
- **Oprava v `common/usb.c`** při kopírování obrazů: automatické vracení karty („PC se 5 s neptá“) se spouštělo
  uprostřed kopírování. Hlavní smyčka přečetla čas a pak `last_cmd_ms`, které mezitím přerušení USB posunulo
  dopředu, takže rozdíl přetekl na obrovské číslo. Teď se nejdřív čte `last_cmd_ms` a rozdíl se bere se znaménkem.
  Kopírování 24 MB pak prošlo celé.
- Windows při připojení disku čtou asi 15 400 sektorů (7,5 MB), při 680 KB/s to trvá asi 11 s. Skripty proto
  musí čekat, až je disk opravdu přístupný.

## 2026-10-15: IDE-1 s diskem IDE (18_ide1)

`common/ide_disk.c`, `common/ide1.c`, `common/cards.c`. `DPI.INI` převedené přes `sdcard pc` (PowerShell/Python):
`[card.pmd]` → `[card.dpp]` + `[pmd32]`, nová `[card.ide]` (image `/IDE/SAPI_HDD.IMG`, create_mb 128, pmd 0).
- **Nový obraz:** „IDE: created 0:/IDE/SAPI_HDD.IMG, 128 MB (856 ms)“ (`f_expand` + E5h do adresářů 16 slotů).
- **Boot** (ECMON pro DPP-1, volba 3): „PMD32-SD OK“, **„INIT HDD DPI-1L IDE disk“**, „OFFSET B: 0000H, C: 0200H“.
  BIOS při startu udělá 263 strobů (reset, IDENTIFY).
- **CP/M:** `DIR B:` → No File, `STAT B:` i `STAT C:` → 8168K. `PIP B:=A:DPI.COM`, `B:DPI INFO` se spustí z B:.
  `PIP C:=D:BASCOM.COM` (z PMD32-SD na IDE) v pořádku.
- **Rychlost** (32 KB `BASCOM.COM`, odečtena režie `cpm_run` 2,04 s): čtení C: → A: 1,24 s (26 KB/s), zápis A: → B:
  2,73 s (12 KB/s). Na SD: 528 načtení (nejvýš 2,1 ms), 163 zápisů (nejvýš 4,1 ms), 0 chyb. Asi 2× rychlejší než
  PMD32-SD (BIOS čte IDE po slovech bez handshaku po bajtech).
- **Trvalost:** po zapůjčení SD karty PC („SD card lent“, obraz zavřený) a návratu i po resetu SAPI jsou na B: a C:
  stejné soubory.
- **PMD32-SD přes IDE-1** (5Ch–5Fh): `[card.dpp] pmd_channel=0`, `[card.ide] pmd=1`, v PicoROM
  `JPR-1ZI_ECMON_2k_IDE-1_Martin.bin` ze SAPIemu (proti `ECMON_2k_Martin.bin` z PicoROM se liší 12 bajty; ten je
  shodný s DPP variantou SAPIemu). Boot „PMD32-SD OK“, `DIR D:` a `DIR E:*.COM` v pořádku (126 sektorů), DPP-1 kanál 2
  zůstal v CW 9Bh. Pak vráceno (ECMON pro DPP-1, PMD32-SD na DPP-1) a ověřeno.
- **`tools/rom.py`:** PicoROM odmítla dlouhé jméno obrazu („ParameterSet rom_name … payload too large“), data se ale
  nahrála. `rom.py` teď nahrává z kopie s krátkým jménem.

## 2026-10-15: DSM-1 / DSM-1V, sériový kanál (19_dsm1, část 19a)

`common/dsm1.c`, `common/tcpser.c`, druhý CDC v `common/usb.c`. Test pod CP/M programem `work/dsmtest/dsmt.c`
(z88dk, `DSMT [port]`: reset UART, 8N1, DTR/RTS, stav modemu, pozdrav, ozvěna do ESC). Fyzická DSM-1V je na 10h/14h,
emulace proto na 18h/1Ch.
- **Windows:** „USB Serial Device (COM18)“ jako MI_04, konzole dál COM14, disk a reset beze změny.
- **DSM-1, 18h, 9600 Bd, USB:** `DSMT` → „modem 10 (DCD active), UART 7F“ (stejně jako skutečná DSM-1V
  s otevřeným terminálem), pozdrav na COM18, 224 znaků ozvěnou beze změny za 0,42 s (asi 540 znaků/s tam i zpět).
- **DSM-1V B, 1Ch, 115200 Bd, telnet 2323:** po připojení DPI pošle `FF FB 01 FF FB 03` (WILL ECHO, WILL SGA),
  `DSMT 1C` → DCD aktivní, 416 znaků ozvěnou beze změny za 0,11 s (asi 3900 znaků/s).
- **Oba kanály DSM-1V zároveň** (A USB, B telnet): ozvěna na A v pořádku, počítadla obou kanálů odpovídají.
- Kroky 16–18 se se změněným `common/usb.c` a kartami dál přeloží (druhý COM port mají také).

## 2026-10-15: kazeta DSM-1 (19_dsm1, část 19b)

`common/tape.c` (formát `.DTP`, „bajty s mezerami“, rozhodl Martin), `tools/tape.py` (převod WAV ↔ DTP).
- **Převod nahrávek z archivu** (`H:\SAPI-1\SAPI_DOKU_2024-01-03\Kazetopáskové vybavení AUDIO WAV\`, 96 kHz):
  TOOL 80 30 bloků (mezery 210 ms, první datový blok 6 s za hlavičkou, EOT po 983 ms), TOOL 48 58 bloků, BASIC EX
  30 bloků. 0 chyb rámce, **všechny kontrolní součty MIKOS OK**. DTP → WAV → DTP dá stejné bajty (první mezera
  o 0,5 s delší kvůli úvodnímu tónu).
- **Přehrání do Z80:** DSM-1 na 18h, `/TAPE/TOOL80.DTP`, program `work/tapetest/tapet.c` (`TAPET R`: čte a ukládá,
  bloky dělí podle mezer, součty kontroluje až na konci): **30 bloků, 8250 bajtů, 30 součtů OK, 0 přetečení**, asi
  53 s pásky. První verze testu počítala součet hned při příchodu dalšího bloku a přetekla (269 bajtů v C trvá déle
  než 4,6 ms jednoho znaku). Skutečná čtečka MIKOS čte bloky bez zdržení.
- **Nahrání:** `tape new /TAPE/TEST.DTP`, `TAPET W` (3 bloky po 68 B, 8N2), `tape rewind`, `TAPET R`: 3 bloky,
  204 bajtů. Soubor na PC (`tape.py info`): mezery 143, 276, 276 ms, obsah přesně podle programu, rámec 11 bitů.
- Kazeta zůstala vložená: `/TAPE/TOOL80.DTP` s ochranou proti zápisu. MIKOS se otestuje, až bude DSM-1V z rámu
  venku a emulovaná DSM-1 může na 10h.

## 2026-10-15: RAM disk ZRD-1V / ZRMD-1 (20_ramdisk)

`common/ramdisk.c`: obraz 4 MB na SD, cache 48 × 4 KB, předčítání 3 bloků za každým blokem, do kterého Z80 vstoupí.
ZRD-1V na **68h** (fyzická je na 60h), obraz `/RAMDISK/RD68.BIN` = kopie zálohy `ZRMD/ZRD000.BIN` (Bad Apple, originál
nedotčený). Test `work/zrdtest/zrdt.c` (z88dk, stránky jako Bad Apple: 62h, 63h, 61h, pak `INIR` 256 B z 60h).
- **Součty 4 MB po 64 KB** (`ZRDT S`): všech 64 shodných s PC, 87 s.
- **Rychlost `INIR`** (Saleae během `ZRDT T`): čtení po 5,99 µs, RDY dole 0,74 µs (medián), mezi stránkami 58 µs.
  1 MB za asi 6,3 s.
- **Chyba v cache, nalezená testem:** u 1 MB chyběl skoro každý šestý blok (48 chybějících na 256, čekání 0,25 s),
  přestože se načetly dopředu. Diagnostika ukázala vyhozené bloky se stářím 4294967295: jádro 0 počítalo stáří z
  hodnoty `tick`, kterou si překladač nechal v registru, zatímco jádro 1 už `tick` posunulo. Rozdíl bez znaménka
  přetekl a nejnovější blok vypadal jako nejstarší. Oprava: `tick` `volatile`, stáří se znaménkem. Pak **1 chybějící
  blok na 1 MB** (studená cache), čekání 2 ms.
- **Dva prokládané proudy** (`ZRDT I`, 040000h a 200000h po 2048 stránkách): 3 chybějící bloky.
- **Náhodné stránky** (`ZRDT R`, 2048): 1965 chybějících (očekávaně), čekání v průměru 2,7 ms, nejvýš 4,5 ms.
  Načtení bloku ze SD 2–4,5 ms.
- **Zápis** (`ZRDT W`, 64 stránek na 3F0000h): 0 chyb, původní obsah vrácen; po zapůjčení SD karty PC je obraz
  bajtově shodný s originálem (součty). Po vrácení karty čtení dál v pořádku.
- **Hlavní smyčka** (`loop`): běžně nejvýš asi 7–8 ms (Wi-Fi, načtení bloku). 100 ms jen při příkazech konzole
  `sdcard pc/sapi`. Příkaz `stats` zastaví smyčku na 1 s: během prvního měření tak Z80 čekal na blok 0,92 s a čtení
  vypadalo 10× pomalejší (13 000 čtení/s místo 157 000).
- Test `ZRDT S` přerušený časovým limitem `cpm_run` (400 s) a pak přepsaný dalším příkazem skončil zamrznutím Z80
  a přepsanou RAM (ECMON pak ukázal menu, volba 3 přes COM17).

## 2026-10-15: hodiny RTC 72421 (ZRMD-1) a čas z NTP (21_rtc)

`common/systime` (AON timer v UTC, pásmo `CET-1CEST,M3.5.0,M10.5.0/3`), `common/ntp` (lwIP SNTP, `pool.ntp.org`),
`common/rtc72421` na 70h–7Fh.
- **NTP:** odpověď 9 s po startu DPI (Wi-Fi se připojí dřív). Konzole `time` proti hodinám PC: 18:51:08,838 proti
  18:51:08,909 (rozdíl je zpoždění konzole a Pythonu). Pásmo UTC+2, pro 1.1.2027 UTC+1.
- **`RTC421.COM`** J. Bíby (z `SAPIemu/media/pmd32sd/b_rtc_zdp_zrmd.8sd`, poslán XMODEMem): vypisuje čas shodný s PC,
  den W + 1.
- **`RTCT T`** (`work/rtctest/rtct.c`): příznak IRQ s periodou 1 s nastává každou sekundu, mezi nimi asi 13 300 čtení
  CD (asi 75 µs na čtení v C). HOLD: sekundy 50, po dvou příznacích 50, po uvolnění 52. Nastavení postupem
  `RTC421.COM` (RESET, 24 h, STOP, HOLD, 13 číslic, HOLD 0, STOP 0) na 26-12-31 23:59:58 W4, po 3 příznacích
  27-01-01 00:00:01 W5. 12 h: 12:00:01 bez PM. STOP na 2 příznaky: čas stojí. 30s ADJ z :40 na celou minutu.
- **Chyba nalezená testem:** bez NTP se do systémového času přenesla už první změna (RESET nuluje sekundy), a celé
  nastavení pak zůstalo jen jako posun karty (+6 671 214 s). Oprava: přenos až 2 s po poslední změně, bez HOLD a
  STOP. Pak se systémový čas nastavil na 1.1.2027.
- **Unicard SETTIME** (`repo 61 0C 22 00`): `systime` změnu AON timeru poznal (zdroj „SAPI“), karta RTC i GETTIME
  12:34:00; `time sync` vrátil čas z NTP do 7 s.
- AON timer přežije nahrání firmwaru (reset Pico přes SWD): po restartu čas běžel dál.
- Časy souborů na SD (FatFs): `DPI.INI` a `LOG.TXT` zapsané v 18:57 mají v adresáři 18:57.

## 2026-10-15: Wi-Fi se připojuje znovu samo (21_rtc, common/wifi.c)

- **Doba pokusu o připojení na jádru 0** (dočasné měření v `wifi_auto`/`wifi_poll`): `SECRET.INI` ze SD 2,98 ms
  (4,9 ms při výpadku), `cyw43_arch_wifi_connect_async` 14,3 ms při startu a 40,7 ms po neúspěšném pokusu,
  `cyw43_wifi_pm` po připojení 7,7–9,7 ms. To jsou i maxima části „wifi“ hlavní smyčky (`loop`: 7,8 ms po startu,
  43,7 ms po výpadku).
- **Výpadek** `wifi drop 15/20/30`: link 0 → pokusy na neexistující SSID (link −2) 3× po 2 s, pak po minutě; připojeno
  73 s po výpadku (dvakrát).
- **Odklad při provozu:** `RTC421.COM` 90 s nepřetržitě čte porty 70h; pokus se 91× odložil po 1 s, 1 s po ESC
  proběhl, připojeno o 5 s později. NTP už čas měl (z odpovědi při startu).
- **Odklad zrušen** (Martin: s DSM-1 jako konzolí CP/M čte stav pořád, sběrnice by nebyla nikdy v klidu). Odklad
  byl navíc zbytečný: watchdog `devio` měří 50 ms od chvíle, kdy čekající cyklus uvidí jádro 0, takže blokace jádra 0
  ho nespustí; Z80 čekající na jádro 0 jen jednou za minutu počká o ~45 ms déle.

## 2026-10-15: řadič disket RPD-1 (common/rpd1)

Emulace RPD-1A + RPD-1B na 20–25h a 3C–3Fh, obrazy `.8SD` z `/PMD32`: A = `uzivat_prog.8sd` (wp), B =
`b_rtc_zdp_zrmd.8sd` (wp), později A = `RPDTEST.8SD` (kopie `b_sluzebniCPM.8sd` přes USB disk, originál ověřen `cmp`).
SAPI zaveden volbou 1 ECMONu (`tools/load.py --reset serial --boot 1`).
- **Boot:** „B,C: RPD1; 8" SS,SD“, „PMD32-SD OK“, `A>`.
- **`DIR C:`** 32 souborů obrazu `b_rtc_zdp_zrmd.8sd` (stejné jako `cpm8sd.py` na PC), `DIR B:` 21 souborů.
- **`TYPE C:RTC421.MAC`:** 780 řádků shodných se souborem z obrazu (porovnání skriptem, konzole ECMONu stránkuje po
  23 řádcích a čeká na klávesu: první pokus vypadal jako zamrznutí, Z80 jen četl 11h).
- **Zápis:** `PIP B:=C:RTC421.MAC` na `RPDTEST.8SD`, `TYPE B:` shodné; po zapůjčení SD karty PC je `RTC421.MAC` v obrazu
  bajtově shodný s originálem (14 080 B), obraz chráněný proti zápisu nezměněn.
- **Rychlost:** `PIP` 14 KB z C: na B: 14,5 s, z B: na B: 13,7 s.
- **Časování:** po 1137 přečtených a 341 zapsaných sektorech 0 přeskočených bajtů, 0 pozdních zápisů (WF), Z80 nečekal
  na načtení stopy ani jednou (726 načtených stop, 26 zapsaných).
- Při stavbě: GCC přepsal smyčku kopírování 128 B na `memcpy` (ve flash, `__memcpy_veneer`); kopie přes `volatile`.

## 2026-10-15: RTC-1 a DSP-1 (common/rtc1, common/dsp1)

SAPI zaveden volbou 1 ECMONu (disky B: a C: na RPD-1, `RTCZ.COM` na C:). RTC-1 na A0h, DSP-1 na 48h, 4Ah, 4Ch,
kanály na raw TCP 2325 a 2326.
- **RTC-1 po startu:** čítač 28EB8h = čtvrtek 21:06:56, shodně s PC (dvousekundy od pondělní půlnoci podle NTP).
- **`RTCZ.COM`:** den 4, 21:07:10…21:07:18 po dvou sekundách, shodně s PC.
- **Nastavení v `RTCZ`** (BS, 2, 10, 30, 00): úterý 10:30:00 a dál běží, čítač 0F299h. První pokus nezabral: znaky
  posílané po 0,4 s se přepsaly v jednoznakovém UARTu fyzické DSM-1V, `RTCZ` se na klávesnici dívá jen po změně
  sekund (2 s). S BS samotným a pauzou funguje.
- **Systémový 8253 po `RTCZ`:** čítač 2 mód 3 ÷10000, čítače 0 a 1 mód 3 ÷5000 (BCD), PC7 = 0, watchdog nic.
- **DSP-1 `DOPCP C:RTC421.MAC`** (X2): 110 paketů za 27,0 s (asi 0,5 KB/s: XMODEM při 9600 Bd s čekáním na ACK),
  data shodná (14 009 B, originál má navíc výplň ^Z do 14 080 B). Na začátku program hlásí „15H prijmuto, neni ACK“
  (NAK přijímače během synchronizace), pak normálně.
- **`DOCPMP B:T.MAC`** z PC (`tools/xmodem_tcp.py send`) 32,9 s, pak `DOPCP B:T.MAC` zpět 26,6 s: beze změny.
- **`DOPCPX3 C:RTC421.COM`** (X3, port 2326): 1408 B za 6,1 s, shodné.
- **Chyba při testu:** `DOPCP.COM`, `DOCPMP.COM` a `DOPCPX3.COM` (a dříve `RTC421.COM`) už na Martinově disku A:
  byly. XMODEM je přepsal stejnými soubory a po testu jsem je smazal. Obnoveno: kopie ze SAPIemu a z diskety jsou
  bajt po bajtu shodné s originály v obrazu `SAPI_CPM_Martin_2019-10-07.bin` (adresář na 8000h). Příště nejdřív
  `DIR` a testy na disku B: (RPD-1, `RPDTEST.8SD`).

## 2026-10-15: bus master v hlavním firmwaru, záloha fyzické ZRD-1V (common/zrdhw)

Fyzická ZRD-1V na 60h, JP1/JP2 v BM, CP/M běží (volba 3), emulované karty zapnuté. `devio` při relaci zastaví jádro 1
a půjčí D0–D7 (`bm_bus_taken`, `bm_bus_giving_back`).
- `bmin 10` = F0h, `bmin 11` = 7Fh (DSM-1V, COM17 zavřený). Sledování registrů 60–63h z jádra 1 od startu: 41 858
  přístupů Z80, 61h 80, 62h FF, 63h 00.
- Relace 4 KB: /HOLD → /HLDA 440–1212 ns, sběrnice držená 4044–4047 µs, uvolnění 336–416 ns.
- `zrdverify` proti `ZRMD/SAPI_CPM_Martin_2019-10-07.bin`: 45 259 rozdílů, první na 81C1h (adresář; systém
  0000–7FFFh shodný), 7268 ms.
- `zrdsave /ZRMD/DPIBM.BIN` 6732 ms, `DPIBM.HEX` 11 722 ms (10 093 645 B), oba CRC32 9621B625; `zrdverify` proti
  nim 0 rozdílů (7273 ms, 13 235 ms). Na PC: HEX = BIN, 64 záznamů 04, 131 072 záznamů po 32 B, CRLF, první řádky
  stejné jako `SAPI-karty/ZRMD-1/SW/SAPI_CPM_Martin_2019-10-07.hex`.
- Zápis: 4 KB z 000000h na 3FE000h (4081 bajtů jinak), ověřeno, původní obsah vrácen, celý disk pak 0 rozdílů proti
  `DPIBM.BIN`.
- `zrdload ZRMD/DPIBM.HEX` (4 MB, stejný obsah, se zpětným čtením) 19 135 ms; CP/M potom `DIR` v pořádku.
- `tools/zrd.py dump` 64 KB do `.bin` i `.hex` 1,2 s (53 KB/s), `load` `.hex` 1,9 s (33 KB/s), 0 opakování.
- Výsledek úlohy se vypíše na konzoli, i když tam nikdo není: proto ho `zrdhw` ukáže znovu („last job“).
- Na SD zůstaly soubory testu: `/ZRMD/DPIBM.BIN`, `DPIBM.HEX` (záloha disku A: z 2026-10-15 21:41), `T64.BIN`,
  `T_A.BIN`, `T_B.BIN`.

## 2026-10-15: kontrola kolizí portů (`[bench]`)

`[bench] ports=JPR-1V:00-02,DSM-1V:10-17,ZRD-1V:60-63`, `write=RAM-1V:63`. Zkouška se dvěma schválnými kolizemi:
`[card.dsm] base=10h` (na fyzickou DSM-1V) a `[card.rtc1] base=70h` (na emulované hodiny 72421).
- Log: `ERROR: DSM-1 on 10h: reads collide with the physical DSM-1V` (10h–13h), `DSM-1 is OFF the bus`;
  `ERROR: RTC-1 on 70h: reads collide with the emulated RTC 72421` (hlášení jen prvních 8), `RTC-1 is OFF the bus`.
  `ports` pak ani jednu z nich neukazuje, ostatní karty běží, CP/M naběhl.
- První verze četla `[bench]` přes `config_num`, která bere samotné číslice desítkově: z 10-17 bylo 0Ah–11h, z 60-63
  3Ch–3Fh a vznikla falešná kolize s RPD-1 na 3Ch. Porty v `[bench]` se teď čtou vždy šestnáctkově.
- Po vrácení (DSM-1 18h, RTC-1 A0h): bez chyb, na 63h „ZRD-1V + RAM-1V“.

## 2026-10-15 večer: čeština z klávesnice AND-1V (Martin u SAPI)

- `DPI DIR /DPITEST` z klávesnice AND-1V: česká jména (žába, smích, Velmi dlouhé jméno…) zobrazená správně.
- `DPI GET žába.txt`: na příkazovém řádku se ž změní na Z. BDOS CP/M 2.2 (funkce 10) maskuje každý znak `AND 7FH`
  (`BDOS22.MAC`, `RDBUF2`), takže ž (DAh) = Z (5Ah). Stejně jako na COM17 (tam navíc `ANI 7FH` v `DSMIN`).
- `DPI GET ZABA.TXT` → `GET: error 6 (FatFs 4)` (FR_NO_FILE): DPI zatím jméno bez diakritiky nehledá.

## 2026-10-15 večer: emulovaná DSM-1 na 10h místo fyzické DSM-1V (Martin u SAPI)

Martin vyndal DSM-1V. `[card.dsm] base=10h` (backend USB = COM18), `[bench] ports=JPR-1V:00-02,ZRD-1V:60-63`.
- **Konzole ECMONu:** s otevřeným COM18 (DCD aktivní) po zapnutí SAPI nic na AND-1V, celý výpis ECMONu a BIOSu přišel
  na COM18. Po prvním zapnutí ECMON neukázal menu (podpis v RAM přežil krátké vypnutí) a zavedl variantu 2 (MFC),
  která bez MFC-1A stojí. `tools/load.py --reset serial --boot 3 --com COM18`: „CON: AND1Z + C262.3 (DSM1.1)“, `A>`.
  V tomto výpisu chyběly dva znaky („BI-3K“): `load.py` posílá během zavádění klávesu 3 opakovaně a konzole ECMONu
  na klávesu reaguje.
- **Výstup:** `DPI DIR /DPITEST` třikrát po sobě přes COM18 shodně a celý (česká jména v KOI-8čs2 → UTF-8).
- **XMODEM přes konzoli** (`DOCPM10`, `tools/xmodem_send.py --port COM18`): `TAPET.COM` 17 467 B v pořádku.
- **Kazeta na 10h** (`tests/z80/tapet.c` přeložený s `-DB=0x10`): nová páska `/TAPE/T10.DTP`, `TAPET W` 3 bloky po
  68 B, přehrání 3 bloky beze ztrát. `TOOL80.DTP`: 30 bloků po 275 B, **30 kontrolních součtů MIKOS v pořádku**,
  0 přetečení. MIKOS samotný (z PicoROM) zatím nezkoušen: potřebuje paměťovou mapu JPR-1, na JPR-1V nejisté.

## 2026-10-15 večer: CP/M z emulovaného RAM disku na 60h (fyzická ZRD-1V venku)

Martin vyndal i ZRD-1V. `[card.zrd] base=60h`, `image=/RAMDISK/RD60.BIN` = kopie zálohy `/ZRMD/DPIBM.BIN` (21:41),
`[bench] ports=JPR-1V:00-02` (`write=RAM-1V:63` zůstává: 63h jen varování).
- První zapnutí: na AND-1V jen dva řádky ECMONu, pak nic, Z80 bez I/O. Emulovaný RAM disk ukázal čtení od 8000h:
  podpis v RAM přežil krátké vypnutí, na 003Bh zůstala 4 a ECMON rozsah 0–3 po resetu nekontroluje
  (`SAPIemu docs/software/ECMON.md`), takže zavedl „variantu 4“ z 8000h (adresář). Ne chyba DPI.
- `tools/load.py --reset serial --boot 3 --com COM18`: CP/M naběhl celý z emulovaného RAM disku: 54 784 čtení,
  2 chybějící bloky, Z80 čekal 8,3 ms celkem.
- `DIR *.COM`, `DPI INFO`, `PIP X.COM=DPI.COM`, `X INFO`, `ERA X.COM`: vše v pořádku. Celkem 360 064 čtení,
  12 928 zápisů, 5 chybějících bloků (všechny poprvé čtené), Z80 čekal 22,9 ms, nejvýš 5,3 ms; 7 bloků zapsáno
  zpět na SD.

## 2026-10-15 večer: Bad Apple z emulovaného RAM disku (CGA-1V, MPH-1V)

Martin přidal do volných slotů CGA-1V a MPH-1V. V rámu JPR-1V, AND-1V, RAM-1V, CGA-1V, MPH-1V, DKS-1, DPI-1L.
Emulovaná ZRD-1V na 60h s obrazem `/RAMDISK/RD68.BIN` (kopie `/ZRMD/ZRD000.BIN` = RAM disk s Bad Apple 1.0.0),
`[bench] ports=JPR-1V:00-02,MPH-1V:50-57`, konzole emulovaná DSM-1 na 10h (COM18). ECMON volba 1 (`--boot 1`):
„B,C: RPD1“ (emulovaná RPD-1), `A>`, `BADAPPLE.COM` a `.DAT` na A:.
- **`BADAPPLE` doběhl celý** (223 s včetně startu, 3 min 40 s videa) a vrátil se do CP/M. **Martin: běželo to
  plynule, hudba sedí.**
- RAM disk během dema: 3 220 884 čtení, 854 bloků načtených dopředu, 5 chybějících bloků (3 dřív vyhozené z cache,
  2 poprvé čtené), Z80 čekal celkem 24,8 ms, nejdéle 7,0 ms. Načtení bloku ze SD nejdéle 4,7 ms.
- Hlavní smyčka DPI během dema nejdéle: Wi-Fi 7,7 ms, karty 6,7 ms.

## 2026-10-15 noc: hledání jmen bez diakritiky, texty chyb, dvě chyby (RAM disk, druhý USB port)

**Hledání bez diakritiky** (`common/koi8.c` `koi8_plain`, `common/repo_fs.c` `look_up`):
- Z konzole DPI: `rget /DPITEST/ZABA.TXT` a `/dpitest/zaba.txt` → `žába.txt`; `LODZ.TXT` → `Łódź.txt`.
- **Chyba první verze:** `rput /DPITEST/žaba.txt` přepsal `žába.txt` (jméno s diakritikou se také zjednodušilo na ZABA).
  Oprava: bez diakritiky se hledá jen jméno celé v ASCII (tak přijde z příkazového řádku CP/M). `žába.txt` obnoven
  příkazem `fixture`. Pak `žaba.txt` vznikl jako nový soubor a `ZABA.TXT` → FatFs 6 (nejednoznačné), `žaba.txt`
  smazán (`repo 31`).
- Z CP/M (COM18, nový `DPI.COM`): `DPI GET /DPITEST/ZABA.TXT` → `žába.txt` 21 B, `DPI GET /DPITEST/LODZ.TXT` →
  `Łódź.txt` 22 B, `DPI GET /DPITEST/NEXISTUJE.TXT` → „GET: file not found (FatFs 4)“, `DPI CD /NENI` →
  „CD: path not found (FatFs 5)“.

**Chyba RAM disku (zaseknutí jádra 1):** při posílání `DPI.COM` XMODEMem na emulovaný A: (RD60.BIN) se přenos zastavil
na paketu 97/99, pak watchdog `devio` odpovídal FFh. Debug Probe: jádro 1 v `slot_of` (`ramdisk.c`), čekalo na blok.
Příčina: `load()` ze SD selhalo, `ramdisk_poll` přesto zrušilo požadavek (`miss = -1`) a jádro 1 čekalo navždy.
Oprava: požadavek trvá, dokud blok není načtený, jádro 1 ho při čekání obnoví, další pokus nejdřív za 100 ms (každý
průchod by časovými limity SD zablokoval USB), počty chyb čtení a zápisu a poslední FatFs v `zrd`.
- Po zásahu Debug Probe (halt, neúspěšný resume) a i po nahrání přes OpenOCD Windows hlásil „Device Descriptor Request
  Failed“: SD karta byla v chybovém stavu a firmware na ni při startu čekal. Pomohlo úplné vypnutí (USB odpojit,
  SAPI vypnout, pak zapnout). Proč SD selhala, se nezjistilo (čítače přibyly až potom); po restartu žádné chyby.

**Chyba druhého USB portu (COM18 bez dat):** Pico naběhlo ze sběrnice a USB se připojilo až potom: DSM-1 odeslala
535 znaků, z PC nic nepřišlo, `received 0`. TinyUSB při každém resetu sběrnice smaže `_usbd_dev` (`usbd.c`
`configuration_reset`), tedy i zapnutý callback SOF, který přenáší druhý CDC. Oprava v `usb_poll`: po každém novém
připojení (`tud_mounted` z 0 na 1) `tud_sof_cb_enable(true)`. **Ověřeno:** Martin přepojil USB kabel za běhu,
  COM18 pak oběma směry (`DIR DPI.COM`, `DPI INFO` přes `cpm_run.py --port COM18`), bez chyb SD.

## 2026-10-16: referenční záznam NET pro SAPIemu

Konzole DPI (`repo …`) proti `ws://api.mzpico.com/net`, druhý hráč `tools/net_peer.py join`. Celý záznam bajtů je
v [sapiemu_dpi.md](sapiemu_dpi.md) §6.
- Bez místnosti: REVD `00 02 44 01`, INFO `01 01 04 09 …`, WIFISTATUS 03, neznámý příkaz → ERROR 1, příkazy NET mimo
  místnost → ERROR 8, chybné parametry → ERROR 10.
- Hra 2 sloty × 2 bajty: CREATE → kód, JOIN druhého hráče, READY → seed, SEND a POLL obou slotů, MSG a RECV, HASH,
  LEAVE (druhý hráč dostal `dropped`). Vše v pořádku.
- **Pozor na build:** první pokus měl DPI build 0604h a `net_peer.py` build 1 → relay JOIN odmítla
  (`error` 6 „build mismatch“), DPI pak hrála sama (produkční relay startuje i s jedním členem).
- CREATE trvalo 0,5 s, při druhém pokusu 5,0 s (odezva relay).

## 2026-10-16: opravy NET podle otázek SAPIemu

Konzole DPI (`rout`, `rin`, `repo`) proti `ws://api.mzpico.com/net`, firmware s opravami v `netgame.c`:
- JOIN `"ABCDEFGH"` → `80 A2 0A 00` (chyba 10). `"ABCDEFG"` → chyba 9: relay neexistující kód odmítne už při
  navazování WebSocketu.
- CREATE zadaný po bajtech (`rout`), stav `40 A1 00 00`, hned `repo a0` (zruší ho) → `01 FF 00…`; po 6 s znovu
  `01 FF 00…`, `ngame`: link 0, nolink. Dřív by karta po příchodu `room` zůstala v místnosti.
- CREATE, stav `40 A1 00 00`, `rtl` (reset SAPI) → po 2 s `00 A1 00 00` (dřív zůstávalo 40h), `ngame` nolink.
- SAPI pak znovu do CP/M (`load.py --reset serial --boot 3`).

## 2026-10-16 ráno: BomberNet na skutečném SAPI proti SAPIemu

- **Selhání SD karty podruhé:** po přenosu `BOMBNET.COM` (XMODEM na A:, pak `DPI PUT`) se CP/M zasekl, jádro 1
  čekalo na blok RAM disku, watchdog odpovídal FFh. `zrd`: 1960 čtení a 649 164 zápisů na SD selhalo, poslední
  FatFs 1 (FR_DISK_ERR); 5 změněných bloků RD60.BIN se nezapsalo (na A: pak `BOMBNET.COM` jen 16 KB). Pomohlo jen
  úplné vypnutí. Karta v PC bez chyb. Podezření: **CS karty na DPI-1L trvale na zemi** (`ss_gpio = -1`), takže
  ovladač kartu po chybě neumí srovnat, a SPI 25 MHz. Plán: SPI 12,5 MHz a zotavení po chybě (token, FFh, znovu
  inicializace, opakování), zápis první chyby.
- **Lobby: hostitel (SAPI) nedal READY.** Hra READY posílat měla (SEATS 2 OF 2, zpoždění změřené, protihráč
  připravený), relay ale ukazovala jen připraveného protihráče. Firmware posílal rámec WebSocketu dvěma
  `tcp_write` bez kontroly výsledku a halda lwIP měla jen 4000 B (`MEM_SIZE`). Oprava: celá zpráva jedním
  zápisem (bez místa neodejde nic), `MEM_SIZE` 16 KB, počítadla v `ngame` (odeslané a neodeslané řádky, příkazy
  A0–A9). Potom zápas začal hned. Neodeslaných řádků 0. Starý firmware počítadla neměl, příčina je pravděpodobná,
  ne dokázaná.
- **Zápas skutečné SAPI (host, klávesnice) × SAPIemu 0.6.0 (joystick) přes `ws://api.mzpico.com/net`:** běží,
  asi 76 snímků za 4,5 s (59 ms, tempo sítě), HASH bez desynchronizace. Martin: „teď to hraje“.

## 2026-10-16 dopoledne: druhý USB port (COM18) znovu bez dat

Po několika hodinách provozu (bez přepojení USB a bez restartu DPI) přestal COM18 přenášet: DSM-1 `received`
stálo (77 900), DCD neaktivní i s otevřeným portem, `sent` rostlo. SAPI v CP/M četl stav DSM-1 (port 11h,
153 tisíc čtení/s) a čekal na znak. `status`: watchdog 0, jádro 1 běží, SD bez chyb. Pomohl restart DPI (nahrání
stejného firmwaru, nová enumerace USB). Příčina neznámá. Oprava SOF z 2026-10-15 platí jen pro nové připojení
(`tud_mounted` 0 → 1). Podezření: uspání a probuzení USB ve Windows (suspend/resume) bez nového připojení.
Úkol: v `usb_poll` zapnout SOF i po `tud_resume_cb`, případně kontrolovat, že SOF chodí, a počítadlo v `status`.

## 2026-10-16: SD karta, diagnostika a zátěžové testy

Podrobně v [funkce/sd.md](funkce/sd.md). Firmware `9b70c4f` a dál (diagnostika `sd`, zotavení, `sd stress`).
- Zkouška zotavení (`sd test`, čtení RAM disku z CP/M) kartu zasekla: po prvním zotavení selhal skutečný zápis
  a karta pak na CMD0, CMD12 i datový blok se špatným CRC odpovídala jen FFh (`sd probe`). Pomohlo jen vypnutí.
  Zotavení teď kartu, která odpovídá na CMD13, neinicializuje znovu.
- `sd stress` 60 s a 300 s s pingem 1400 B na DPI, `tools/sd_soak.py` 10× XMODEM na A:: 0 chyb, 0 špatných bloků.
- 12 MHz proti 24 MHz: o 38 % méně operací, 4 MB zápis 3,5 s proti 1,8 s. Výchozí zůstává 25 MHz (`[sd] spi_mhz`).
- USB: `usb` ukazuje SOF, uspání a probuzení, DTR a bajty druhého CDC. SOF se zapne znovu po probuzení a když 100 ms
  nechodí (`restarted`), `usb reconnect` = nové vyjmenování bez restartu Pica.

## 2026-10-17: napájení SD karty analyzátorem (bod 4 plánu)

Saleae Logic Pro 16 na liště J4 DPI-1L (Martin zapojil zezadu): kanál 15 SCK (GP26), 14 MOSI (GP27), 13 MISO (GP28)
digitálně, 12 3V3 a 11 VSYS analogově. DPI bez USB napájení, jen ze sběrnice SAPI. Zapojení ověřené dekódováním
SPI (režim 0): na MOSI příkazy karty (CMD17, CMD18, CMD12), na MISO datové tokeny FEh, SCK 25 MHz (perioda 40 ns).
Analogově 1,5625 MS/s (640 ns), okna po 2 s, export binárně (skripty ve scratchpadu: `sd_check.py`,
`spi_decode.py`, `power_cap.py`).

| Zátěž | 3V3 nejníž | 3V3 průměr | VSYS nejníž | VSYS průměr |
|---|---|---|---|---|
| klid (3 okna) | 3,270 V | 3,277 V | 4,790 V | 4,820 V |
| `sd stress 90` (4 MB zápis, pak náhodné 4KB zápisy a čtení) + ping 1400 B (25 oken) | 3,239 V | 3,275 V | 4,729 V | 4,811 V |
| `tools/sd_soak.py` 5× XMODEM na A: (RAM disk, 78 336 zápisů Z80, 45 bloků na SD) + ping 1400 B (45 oken) | 3,239 V | 3,272 V | 4,744 V | 4,819 V |

- `sd stress`: 32 122 operací (16 170 zápisů, 125 MB), 0 špatných bloků, 0 chyb karty; nejdelší operace 10 ms.
- `sd_soak`: 5 z 5 kol v pořádku, SD bez chyb. Ping 400 z 400 (průměr 3 ms, nejvíc 190 ms).
- **3V3 nikdy neklesla pod 3,24 V**, karta potřebuje 2,7–3,6 V: rezerva přes 0,5 V. Napájení jako příčinu
  dvou zamrznutí karty z 2026-10-16 (za běhu přestala odpovídat, pomohlo jen vypnutí) proto vylučujeme, aspoň při
  téhle zátěži. Porucha se během měření neobjevila.
- VSYS ze sběrnice 4,73–4,86 V (ADC DPI ukazuje totéž, `dpi`).
- SAPI bylo dvakrát nalezeno v menu ECMONu (čte jen port 01): Martin ho jednou resetoval a jednou vypnul při
  přepojování analyzátoru. Bez připojeného terminálu (DCD) ECMON po resetu čeká na klávesnici, proto první pokus
  o `sd_soak.py` selhal (CP/M neběžel). Nástroje, které CP/M potřebují, spouštět po `load.py --reset serial`.
- DPI samo ukázalo VSYS nejníž 4,67 V od startu (ADC jednou za sekundu, Saleae v oknech 4,73 V): krátké poklesy
  při zátěži, stále daleko nad tím, co Pico potřebuje (regulátor RT6150 jede od 1,8 V).

## 2026-10-17 večer: SD karta potřetí přestala odpovídat (při testu RMD-1)

- **Kdy:** 439,6 s po startu DPI. Z80 běžel `RMDT W` (zápis 1 MB do emulované RMD-1 na 40h, obraz `/RMD/RMD40.BIN`
  na SD přes cache 4 KB bloků, zápis zpět 0,5 s po posledním zápisu Z80). První chyba: „RAM disk write, FatFs 1“.
  Předtím hodiny bez potíží: stažení a nahrání RAM disku (desítky MB), `RMDT S`, `RMDT F`, XMODEM.
- **Stav za živa (nevypnuto, bod 5 plánu):** `sd`: NOT ANSWERING, 87 pokusů o obnovu, 0 úspěšných, SPI 400 kHz,
  ovladač „No disk, or could not put SD card in to SPI idle state“. `sd probe`: CMD0 i CMD12 jen FFh (3×),
  1024 bajtů bez jediného jiného než FFh (karta nedrží DO ani v 0 jako busy), datový blok se špatným CRC: FFh.
  Karta na sběrnici SPI vůbec nebudí MISO.
- Halda v pořádku (6,3 KB volných), Wi-Fi a web běží, fyzická ZRMD-1 (CP/M A:) nezávislá na SD jede dál.
  Z80 čekající na RMD-1 dostává po 50 ms FFh od watchdogu devio.
- Stejný obraz jako dvakrát 16. 10.: karta po chybě zápisu úplně mlčí a probere ji jen odpojení napájení. CS je na
  DPI-1L trvale na zemi, kartu tedy nejde odpojit a znovu zvolit bez vypnutí.
- **Analyzátor na J4 za živa** (Saleae zůstal zapojený od měření napájení; 10 s, digitálně 6,25 MS/s, analogově
  781 kS/s, skript `sd_dead.py` ve scratchpadu): SCK 26 080 hran (pokusy o obnovu na 400 kHz), MOSI 3 632 hran
  (příkazy odcházejí), **MISO 0 hran, celých 10 s v 1**. 3V3 karty 3,228–3,295 V, VSYS 4,73–4,82 V.
- **Závěr:** karta má napájení, dostává takt i příkazy a nic nevysílá: zamrzlý řadič karty, ne napájení, ne
  spoje, ne firmware DPI. Všechny tři poruchy přišly při zápisech na kartu (16. 10. dvakrát, dnes zápis obrazu RMD-1).
  Další kroky: jiná karta (jiný výrobce), nižší takt SPI (`[sd] spi_mhz=12`), u další revize desky CS na GPIO
  (karta by šla odpojit a znovu zvolit bez vypnutí).
- **Výměna karty:** Martin dal místo SanDisk Ultra microSDHC class 10 32 GB kartu **Patriot VX Series V30 UHS
  class 10 16 GB** se stejnými daty. DPI s ní běží na 24 MHz (SPI). Hned potom `RMDT W` (1 MB zápisů Z80, obraz RMD-1
  přes cache na SD) a `RMDT S` bez jediné chyby karty. Sledovat, jestli se porucha s jinou kartou vrátí.

## 2026-10-17 noc: CP/M J. Bíby s RMD-1 a RPD-1 (vše emulované)

- MON271111 (`rom.py jb-rpd`) z PicoROM, bootovací disketa `r1_rmd1m_271111` v A: emulovaného RPD-1, Z6 v B:,
  RMD-1 1 MB na 40h jako C:. Boot, `IRMD40`, PIP 41 souborů na C:, programy z C:; podrobně `karty/rmd1.md`.
- `rom.py` nastartoval napoprvé starý ECMON (CP/M ze ZRMD-1 místo monitoru J. Bíby). Příčina: dával reset „low“,
  pak nahrával a pak „z“. /RTL ale CPU v resetu nedrží, sestupná hrana udělá jediný pulz /RES asi po 20 ms (viz
  2026-10-14), takže Z80 nastartoval ze staré ROM ještě během nahrávání. Můj závěr „reset z PicoROM k SAPI nedošel“
  byl chybný (Martin to opravil). `rom.py` teď nejdřív nahraje a pak resetuje (low 150 ms, z).

## 2026-10-17 noc: znak z PC nedošel do DSM-1 po 36 minutách klidu (opraveno)

- **Projev:** CP/M J. Bíby na COM18 vypisoval, ale na klávesy nereagoval. USB bajty přijalo (`usb`: „from the PC“
  rostlo), DSM-1 je nepřevzala („received“ stálo, DR 0), Z80 čekal na portu 11h.
- **Příčina:** `common/dsm1.c` (a stejně `dsp1.c`) začíná příjem dalšího znaku v čase `rx_ready` (konec minulého
  znaku), porovnaném se znaménkem: `(int32_t)(now - rx_ready) > 0 ? now : rx_ready`. Když linka nepřijala nic
  déle než 2^31 µs (35,8 min), starý `rx_ready` vypadal jako budoucnost, konec příjmu se posunul do minulosti, která
  se tvářila jako budoucnost, a znak čekal, až `time_us_32` přeteče (až dalších 36 min). DPI běželo 1 h 19 min,
  poslední znak z PC přišel před víc než 36 min.
- **Oprava:** `rx_ready` smí být v budoucnosti nejvýš o dobu jednoho znaku, jinak platí teď. Stejná past jako
  v CLAUDE.md (časy jen rozdílem od uloženého začátku), tady v kombinaci s dlouhým klidem.
- Nejspíš i vysvětlení „druhý USB port (COM18) po hodinách bez dat“ ze 16. 10.: výpis ze SAPI chodil, klávesy ne.
- **Ověřeno po opravě:** DPI 38 min od startu, poslední znak z PC hned po startu, pak 37 min klid na COM18.
  Enter došel do CP/M J. Bíby a výzva `A>` se vrátila za 0,31 s.

## 2026-10-17 noc: první oživení DPI-1, kontrola desky (mimo SAPI, jen USB)

- **Sestava:** nová DPI-1, osazená, **mimo rám SAPI**, napájená jen z USB (+5 V sběrnice chybí, takže obvody na 5 V
  U7–U12 jsou bez napětí, LVC245 na 3V3 z Pico běží). Pico 2 W nové a prázdné (RP2350 **A2**, BOOTSEL), na USB
  jako COM8 (konzole) a COM19. Debug Probe zapojený (COM15). Bez SD karty.
- **Firmware:** sestavení pro DPI-1L (`a0d4857`) s kontrolou desky (`docs/dpi1.md`, bod 8). Nahráno picotoolem.
- **Výsledek:** `dpi` → `board WRONG BOARD`, přečtené piny **`400F00`**: GP8–11 = 1, GP22 = 1 (pull-upy 10k proti
  vnitřnímu pull-downu), GP18–21 = 0 (pull-down 1k a 4k7 proti vnitřnímu pull-upu). Přesně podpis DPI-1.
  `status`: „SAPI unknown: wrong board, bus off“, `config`: problém s přečtenými piny. devio, karty ani hlídání
  /RES se nespustily.
- `pins` (bez vnitřních pull): `400F00` i tady. GP12–17 (stroby, /M1, /INTA za LVC245 s plovoucími vstupy na
  straně sběrnice) čtou 0, GP0–7 (PB, všechny buffery vypnuté) 0.
- VSYS 4,70 V (z USB přes diodu Pico).
- **Zbývá:** totéž na DPI-1L (zapnuté SAPI, vypnuté SAPI, mimo rám): kontrola musí projít.

## 2026-10-17 noc: DPI-1L s firmwarem po kroku 1 pro DPI-1 (regrese)

- Nahráno `load.py firmware` za běhu SAPI. `dpi`: **board check OK**. Přečtené piny při zapnutém SAPI `7C0C00`
  a po dalším nahrání `7C0F00`: GP18–22 = 1 (pull-upy 1k na JPR-1V u RDY a /HOLD, /HLDA a /RES buzené, /RTL přes
  10k), GP8–11 jsou adresa A0–A3 v daném okamžiku. Od DPI-1 (`400F00`) se liší hlavně v GP18–21.
- `status`: SAPI running, Wi-Fi, SD, NTP a karty (DSM-1, RPD-1, RMD-1, DSP-1, IDE-1, Repository) jako dřív.
- **/RTL přes `dpi_bus_rtl()`:** `load.py --reset and` resetoval SAPI, ECMON v menu (01h asi 60 600 čtení/s).
- `load.py --reset serial --com COM18 --boot 1 --show`: ECMON volba 1, **CP/M se zavedl, `A>` na COM18**
  (emulovaná DSM-1), „PMD32-SD OK“ (emulovaná IDE-1), RPD-1 načetla stopy. (`--boot` jde jen se sériovou konzolí,
  s `--reset and` zůstane ECMON v menu.)
- Web: `/api/v1/status` má `"board":"DPI-1L","board_ok":true`, stránka v headless Chrome ukazuje „DPI-1L · Overview“
  a panel „DPI-1L · this card“.
- **SAPI vypnuté, DPI-1L v rámu, jen z USB** (`dpi restart`): **board check OK**, piny `300000`: GP22 (/RTL přes
  330 R + 100 R na vybitých 20 µF) = 0, GP8–11 (A0–A3) = 0, GP18–19 = 0 (pull-upy 1k bez napájení), GP20–21
  (/HLDA, /RES plavou) = 1 s vnitřním pull-upem. Od podpisu DPI-1 (`400F00`) se liší v GP8–11, GP20, GP21 a GP22.
- **DPI-1L mimo rám, jen z USB** (`dpi restart`): **board check OK**, piny `3C0000`: GP18–21 = 1 (plavou, vnitřní
  pull-up), GP22 a GP8–11 = 0 (vnitřní pull-down, E9 se tu neprojevilo). Od DPI-1 se liší v GP8–11, GP18–21 a GP22.
  `pins` po kontrole (bez pull) ukazuje GP18–21 pořád 1: plovoucí vstup si drží náboj.
- Pro srovnání: DPI-1 byla při svém měření taky mimo rám (jen USB), DPI-1L v rámu měřena při zapnutém i vypnutém SAPI.

## 2026-10-18 noc: DPI-1 s vlastním firmwarem (krok 2), mimo SAPI, jen USB

- Sestavení `-DDPI_BOARD=DPI1` (`build-dpi1/`), nahráno picotoolem (`--ser DA5F6BF6147BD3F7`). Na kartě je SD karta
  „DPI-PAT16GB“ a Wi-Fi se připojila.
- `dpi`: board check OK (`400F00`). `pins`: brány ~OE_AL, ~OE_AH, ~OE_D, ~OE_ST = 1, DIR_D = 1, CLK_AL/AH/CTL = 0,
  WAIT = 0 (výstupy na úrovni svých odporů), stroby, /M1 a /INTA = 0 (sběrnice bez napájení). Latch U9 zapsán 00
  (bez +5 V bez účinku). SAPI „not running“.
- **Stavový registr U6 čte `FF`** a **opravdu budí PB**: PB nabitá na 00 a uvolněná, pak ~OE_ST = 0 → `FF`; nabitá
  na FF → `FF` (`pins`, řádek „U6 drives PB“). Bez U6 by plovoucí PB držela nabitou hodnotu.
  ~BTN, CFG1, CFG2 = 1 drží pull-upy 10k (RN1), /RES, /HLDA, /AEN, MAP1, MAP2 mimo SAPI plavou a čtou 1.
- Plovoucí PB drží poslední úroveň (po čtení U6 čte `pins` PB = FF), proto ten test s nabitím.
- **Propojky JP1 a JP2 nasazené:** U6 = `3F`, CFG1 = 0, CFG2 = 0.
- **Tlačítko SW2:** sledování `pins` 2× za s (scratchpad `u6_watch.py`): při každém stisku U6 `1F` (~BTN = 0), po
  puštění zase `3F`. 12 stisků za 27 s, podržení 3 s vidět celé.
- **Stavový registr U6 je tím ověřený celý,** kromě vstupů ze sběrnice (/RES, /HLDA, /AEN, MAP1, MAP2), ty až v SAPI.
- **Zbývá (potřebuje +5 V, tedy SAPI):** LED D3 (`bus led on`), latch U9, adresní latche U7/U8, /RES a /HLDA v U6.

## 2026-10-18 noc: DPI-1 poprvé v SAPI (krok 2), DPI-1L v rámu není

- Sestava: DSM-1V zpět v rámu (COM17), SAPI naběhlo samo (ECMON volba 3, CP/M ze ZRMD-1). DPI-1 bez USB, ovládaná
  přes Wi-Fi (`http://dpi1.local/api/v1/cmd?expert=1`, POST příkazu).
- `status`: **`"sapi":true`**, rozpoznání běžícího SAPI funguje (/RES z U6, stroby nejsou všechny v L).
- `pins` (3×): /MR, /MW, /M1 se mezi výpisy mění (U4, U5 vidí sběrnici). **U6 = `23`:** /RES = 1, /HLDA = 1,
  **/AEN = 0** (adresní buffery povolené, Z80 má sběrnici), **MAP1 = 0, MAP2 = 0**, ~BTN = 1, CFG1 = CFG2 = 0
  (propojky). Test s nabitím PB: U6 budí.
- Kontrola desky v SAPI pořád `400F00` (GP18–21 jsou na DPI-1 jen na straně Pico).
- **Latch U9 poprvé:** `bus led on` → U9 = `80`, SAPI běží dál.
- **Reset přes /RTL (bit RTL v U9, 74LS05):** COM17 otevřený (DCD), `rtl` (100 ms): **SAPI resetováno, za 2,3 s
  ECMON a CP/M ze ZRMD-1 na COM17, `A>`** („PMD32-SD nenalezen“, INIT HDD: emulace disků je na DPI-1L, ta v rámu
  není). DPI-1 potom zase „SAPI running“. Scratchpad `rtl_watch.py`.
- **LED D3:** `bus led on` (U9 = `80`) → svítí, `bus led off` (U9 = `00`) → zhasla. D4 (3,3 V) svítí trvale.
  Latch U9 (HCT273, CLK_CTL) a jeho výstup Q7 jsou tím ověřené, /RTL (Q2 přes 74LS05) resetem výše.
- USB odpojené a znovu připojené: Pico se nerestartovalo (napájí ho sběrnice), konzole zase COM8. VSYS ze sběrnice
  4,87 V (jen z USB 4,65 V).
- **Krok 2 je hotový, kromě pasivního snifferu.** Neověřené zůstává: /HLDA = 0 (bez /HOLD), MAP1/MAP2 zápisem
  z U11, /INT0, /INT1, /HOLD (přijdou s kroky 3 a 4) a zachycení krátkého pulzu /RES (monitor čte U6 jen 1× za ms).

## 2026-10-18 noc: sniffer DPI-1 (`common/sniff1.pio`, `sniffer_dpi1.c`)

- Jeden automat PIO, cykly v pořadí, dvě slova na cyklus (adresa s příznaky ze začátku cyklu, poslední snímek dat).
  Režim „jen I/O“ (výchozí) nebo „vše“ přepisem dvou instrukcí. ARM si PB půjčuje (`sniffer_pb_take`) pro U6 a U9.
- **První verze: brána otevřená 16 ns před čtením PB byla málo.** `bus stats` ukazoval jen liché porty (01, 03, 05,
  21 … A1), trace měl v adresách špatné bity (F2AD jako 12AD, 32B0, 56B8; E437 jako 0437), M1 a MR prohozené
  (/M1 se bral z posledního snímku a zvedá se spolu s /MREQ). Data byla správně.
- **Oprava:** side-set jen ~OE_AL, ~OE_AH, ~OE_D (3 bity, DIR_D drží SIO v 1), tedy 2 bity zpoždění: brána otevřená
  **48 ns**; /MR /MW /IOR /IOW /M1 ze snímku, který cyklus našel.
- **Ověřeno (CP/M a ECMON ze ZRMD-1, DPI-1L v rámu není):**
  - trace 256 cyklů souvislý: `LD BC,(E436)`, `LD A,B`, `OR C`, `JR Z,+7` (skok F2B0 → F2B8), `CALL E433` uloží
    F2E8 (MW D934 F2, D933 E8) a `RET` ji přečte zpět, `LD A,(F78F)` 06 → `INC A` → MW F78F 07, `IN A,(01h)`;
    instrukce s prefixem ED mají dva M1;
  - **62 bajtů kódu z F268–F305 se shoduje s `ECMON_2k_Martin.bin`** (ECMON běží z kopie ROM v RAM od EFEAh,
    jinak jen proměnná F78F);
  - `bus cycles all`: asi 451 000 M1, 555 000 čtení, 64 500 zápisů paměti, 12 900 IN za s (ECMON v menu),
    **0 ztracených** (jádro 1 stíhá ~1,1 milionu cyklů/s), asi 130 rozbitých za s (0,01 %; nejspíš cykly, do
    kterých padne půjčka PB pro čtení U6 1× za ms);
  - po resetu `bus stats`: zkoušení PMD32-SD (2C–2Fh), HDD (58–5Bh), zavádění ze ZRMD-1 (60–63h).
- **Fetch po resetu na 0000h na sběrnici není** (trace na 0000h se nespustil ani dvakrát, reset přitom proběhl).
  **Martin potvrdil:** boot ROM na JPR-1V je lokální, ze sběrnice ji nezměníš (ani nevidíš).

## 2026-10-18 noc: emulace portů na DPI-1 (krok 3, `common/devio1.pio`)

- Jeden automat drží WAIT na **každém** cyklu I/O (asi 25 ns po strobu), přečte A0–A7 (a u zápisu D0–D7) a pošle
  slovo jádru 1. To odpoví: cizí port jen uvolní WAIT, náš IN dostane bajt (U3, DIR_D = 0), náš OUT nejdřív obsluhu.
  Pořadí I/O cyklů zachované (jeden FIFO). Program má 32 instrukcí, trace/`bus cycles all` dočasně vymění program.
- **Chyby nalezené cestou (opravené):**
  1. Automat běžel už od `devio_init`, jádro 1 až od `devio_start`: při startu DPI každý I/O cyklus čekal, hlídání ho
     po 32 µs přerušilo (321 přerušení na PC 15 a 30). Teď `sniffer_start()` až s jádrem 1.
  2. Zákmit nebo pozdě nalezený cyklus: cesta „zápis“ bez kontroly /IOW → falešné zápisy. Teď se /IOW kontroluje
     ~60 ns po začátku. Pak ale v ISR zůstal port přerušeného cyklu a další `IN 11h` se z něj stal „`OUT 46h, 11h`“
     (`0x84611`, 5–14× za s, ověřeno: trace v režimu „vše“ žádný OUT na 46h neviděl). Teď `mov isr, x` na začátku.
  3. Vzájemné zablokování zámku odpovědí s časovačem hlídání: watchdog drží zámek jen s vypnutými přerušeními.
  4. **Půjčka PB pro ARM (čtení U6 1× za ms) přerušovala cykly čekající na jádro 1** (Repository API čeká na SD):
     `DPI.COM` dostal nebuzenou sběrnici, SAPI spadlo. Takový cyklus se teď nepřerušuje, čtení U6 vrátí poslední hodnotu.
  5. **Během půjčky PB automat stál a cyklus I/O, který přišel, proběhl bez WAIT:** OUTy se ztrácely, IN našich
     portů četl nebuzenou sběrnici (soubory přes `DPI PUT` kratší a jiné, `B:DPI.COM` se nenačetl, pády). Teď ARM
     během půjčky drží WAIT sám (Z80 stojí ~1 µs v dalším cyklu) a pustí ho, jen když žádný I/O cyklus nečeká.
- **Ověřeno ze Z80 (CP/M ze ZRMD-1, konzole COM17):** „INIT HDD DPI-1 IDE disk“ (emulovaná IDE-1 na DPI-1), `DIR B:`
  opakovaně stejně; `A:DPI INFO` a `B:DPI INFO` → `Card: DPI-1 v0.2 (REVD 0.2 'D', board 00)`, adresář, volné
  místo SD; `DPI PUT A:DPI.COM` → na SD **bajt po bajtu shodné s `cpm/dpi.com`** (12 672 B); dvakrát
  `DPI PUT B:DPI.COM` → obě kopie shodné (12 160 B). Watchdog 0, přerušení 0, ztráty 0.
- **Cena WAIT na každém I/O:** CP/M čeká na klávesu (smyčka `IN 11h`, 25 T): 153 100 IN/s s devio1 proti
  159 550 IN/s v režimu „vše“ (bez WAIT), tedy +0,26 µs = **jeden čekací takt na každý I/O cyklus**. Jádro 1
  u cizího portu odpoví až po vzorkování WAIT (~320 ns). Zrychlit: rozhodnutí v PIO/DMA (jako DPI-1L), viz dpi1.md.
- Po nahrání firmwaru picotoolem bez `dpi keep` emulovaný 8255 IDE-1 ztratí mód (CW 9B) a ovladač HDD v CP/M visí
  ve čtení stavu (FFh). Nahrávat s `dpi keep` předem, nebo resetovat SAPI (známá past).

## 2026-10-18 noc: DPI-1, rozhodnutí náš/cizí v PIO a DMA (bez čekacího taktu)

- `devio1.pio` nově: U1 (A0–A7) otevřený v klidu (port je na PB dřív než strobe), slovo `základ | x<<8 | port`
  (x 1 čtení, 2 zápis) do RX; DMA A ho zkopíruje do kruhu (256 slov, jádro 1 čte cykly odtud v pořadí), B z kruhu do
  adresy čtení C, C bajt tabulky (1 KB, adresy programu) do TX; `out pc, 5`: cizí IN rovnou uvolní WAIT, náš IN čeká
  na bajt jádra 1, zápis na jádro 1 (to si D0–D7 přečte z PB, U3 otevřený). Program 32 instrukcí.
- Souběh: jádro 1 bylo u našeho IN rychlejší než DMA a odpověď by zahodilo (automat ještě nebyl v `read_wait`):
  `dpi1_bus_answer` teď na automat počká (nejvýš 20 µs).
- **Výsledek:** CP/M `IN 11h` 159 551/s = stejně jako bez WAIT (159 530/s), dřív 153 100/s (jeden čekací takt).
- **Ze Z80 znovu ověřeno:** `DIR B:`, `A:DPI INFO`, `B:DPI INFO`, `PUT A:DPI.COM` = `cpm/dpi.com` (MD5 53a3c5…),
  `PUT B:DPI.COM` dvakrát (jednou spuštěné z B:) = kopie z předchozí verze (c7f87a…). Watchdog, přerušení,
  rozbité 0.
- Režim „vše“ přes kruh DMA: 0 ztrát, ale asi 240 rozbitých cyklů za 100 ms (0,2 %, s RX FIFO dřív < 0,01 %).
  Jen ladicí nástroj; příčina zatím neznámá.

## 2026-10-18 ráno: kontrola pracoviště, RDY u DPI-1 na analyzátoru

- USB: DPI-1 COM8 + COM19, Debug Probe COM15, MOXA COM17, FTDI COM4. Logic 2 běží (10430, 10530).
- DPI-1 (po zapnutí 7 min): board check OK (`400F00`), Wi-Fi, NTP, SD OK, SAPI běží, U6 `23` (/RES 1, /HLDA 1,
  /AEN 0, MAP1/2 0, JP1/JP2 nasazené). ECMON v menu (IN 01h každých 77,5 µs = 12 900/s), watchdog/ztráty 0.
  Halda 3,8 KB volná z 12,3 KB (ring a tabulka DPI-1 ji zmenšily; hlídat).
- Saleae (kanály viz `pracoviste.md`, 11–15 teď nezapojené), 125 ms: /RES stále 1, všechny zapojené kanály žijí.
- **RDY při cizím IN (devio1, rozhodnutí z DMA tabulky):** RDY do L **48–64 ns** po sestupu /IOR, zpět do H
  **128–136 ns** (medián 136 ns, 1 616 cyklů). Z80 vzorkuje ~320 ns → bez čekacího taktu.
- **Půjčka PB pro čtení U6 (monitor 1× za ms) drží RDY v L 3,85 µs** (123 pulzů za 125 ms), Z80 tolik stojí
  (0,4 %). Delší než odhad 1 µs (`pio_sm_set_pins_with_mask`, přepínání funkce PB, `SETTLE_CYCLES`). Další důvod
  pro čtení U6 v PIO.

## 2026-10-18 dopoledne: U6 otevřený v klidu, pády SAPI a jejich příčina

- **devio1 nově:** sada SET GP18–22 (WAIT, CLK_AL/AH/CTL, ~OE_ST). V klidu je otevřený **U6**, na PB je stavový
  registr; strobe → jedním `set` WAIT zap + U6 zavřít, pak U1 40 ns. Autopush po 10 bitech, u zápisu se bajt
  tabulky jen vybere. Monitor i jádro 1 čtou U6 z pinů (`dpi1_status_sample`: PC v klidové smyčce, dvě čtení
  50 ns od sebe shodná, ~OE_ST v L).
- **Saleae po změně:** RDY v L na každém IN jen 104 ns (8 873 cyklů za 100 ms), **žádný pulz delší než 300 ns**
  (dřív 3,85 µs každou ms).
- **/RES při resetu přes /RTL (Saleae, kanál 0):** jeden pulz **6 µs**, asi 36 ms po příkazu `rtl`. Jádro 1 ho
  zachytí. Napřed se počítal 3× (při zápisu latche stál automat v klidové smyčce s U6 zavřeným a PB budil ARM:
  falešná 0) → vzorek platí jen s ~OE_ST v L. Martin připomněl: /RTL nesmí jít rychle po sobě, sestupná hrana vybije
  kondenzátor a dá pulz, pak se musí nabít (zapsané v CLAUDE.md).
- **Pády SAPI (ECMON v menu „Zadej 0-3“ rozpadlé, smetí na obrazovce, Z80 v HALT na 10FFh nebo běží přes paměť):**
  1. **`pio_sm_init()` končí instrukcí `jmp` s polem side-set 0000** = ~OE_AL, ~OE_AH, ~OE_D otevřené a DIR_D = 0:
     U3 budil adresu z PB na **datovou sběrnici SAPI**, dokud automat neprovedl první vlastní instrukci (µs).
     Stávalo se při každém startu DPI (pád hned po nahrání) a při návratu z režimu „vše“ (WAIT se tam nedrží).
     Oprava: vlastní inicializace (`pio_sm_set_config`, `restart`, `jmp` se zavřenými bránami) v `devio1.pio`
     i `sniff1.pio`. `pio_sm_set_pins_with_mask` je bezpečné (side-set při něm vypíná).
  2. **`dma_channel_abort` zasekl jádro 0** (A a B se navzájem řetězí) uprostřed přepínání režimu, s podrženým
     WAIT: Z80 stál, dokud se DPI nerestartovalo (a tím pádem 1 shodilo SAPI). Paměti to samo neublížilo: **v sestavě
     není DRAM, RAM-1V je statická** (Martin; moje první úvaha o ztrátě refreshe byla mylná). Oprava: EN vypnout,
     pak abort všech tří naráz s limitem 1 ms. Přepnutí teď drží WAIT 46 µs (Saleae).
- **Ověřeno po opravě:** 5 min jen v normálním režimu ECMON stabilní (IN 01h 60 610/s); nahrání firmwaru za běhu
  ECMON a pak 31× přepnutí do režimu „vše“ a zpět: ECMON pořád v menu, resetů 0. **Martin:** menu „0-3“ celé
  (kurzor v něm nebliká, asi je to tak normálně), po stisku 3 CP/M naběhl správně.
- RAM: cache RAM disku 48 → 44 bloků (Martin povolil), volná halda DPI-1 3,8 KB → 20 KB z 28,7 KB.

## 2026-10-18 dopoledne: PMD32-SD na DPI-1 (D:, E:)

- Martin: D: a E: hlásí BDOS Error. Při startu CP/M (ECMON volba 3, BIOS „BI-3K V050815JB“ ze ZRMD-1) bylo
  „Inic PMD32-SD……… PMD32-SD nenalezen“. Při `DIR D:` BIOS na porty nesahá (zkouší jen při startu).
- `bus stats` během startu (přes web, COM8 držel `load.py`): BIOS zkouší PMD32 na **2Ch–2Fh** (DPP-1, 8255 č. 2),
  ne na 5Ch (IDE-1). Tenhle BIOS je varianta DPP; `DPI.INI` na SD DPI-1 měl DPP-1 vypnutou a PMD32 na IDE-1
  (`pmd=1`, „ECMON IDE-1 variant“). Žádná chyba DPI-1: s DPI-1L předtím šel start přes volbu 1 a jiné nastavení.
- `DPI.INI` DPI-1: `[card.dpp] enable=1` (PMD32 na kanálu 2, 2Ch), `[card.ide] pmd=0`. Po `dpi restart` a resetu:
  **„PMD32-SD OK“, „INIT HDD DPI-1 IDE disk“**, `DIR D:` (BASIC…) a `DIR E:` (zdrojáky .MAC) vypíšou obsah.
- Data: `PUT D:BASCOM.COM` dvakrát (jednou z `B:DPI`) shodné (32 384 B), `B:DPI.COM` = předchozí kopie, `A:DPI.COM`
  = `cpm/dpi.com`. PMD32 705 sektorů, ztráty/přerušení/watchdog 0, reset SAPI se počítá jednou.

## 2026-10-18 dopoledne: bus master DPI-1 (krok 4, `common/bm_dpi1.c`)

- Postup: /HOLD bitem HOLD latche U9 (devio1 dál běží, Z80 dokončí cykly), čekat /HLDA = 0 v U6, pak s vypnutými
  přerušeními `dpi1_bus_lend` (automat stojí, všechny piny desky SIO), kontrola /HLDA = 0 a /AEN = 1, stroby výstup
  v H, adresa do U7/U8, MASTER = 1. Cykly bit-bangem (adresa jen při změně, 100 ns, strobe 600 ns, 60 ns), data
  přes U3. Konec: MASTER = 0, stroby vstup, piny zpět (U6 otevřít), /HOLD = 0, čekat /HLDA = 1.
- **`bus peek 0000 16`** (CP/M běží): `C3 03 E4 97 00 C3 06 D6 …` = `JP E403` (BIOS 62K), IOBYTE 97, disk 0,
  `JP D606` (BDOS). Sběrnice držena 40–46 µs, /HOLD → /HLDA 9–12 µs. `bus in 11` (DSM-1V) = 7F.
- **`bus poke 9000 …`** (TPA): chodící 1 a 0 (`00 FF 55 AA 01 … 80 FE FD FB F7`) zpět shodně, původní obsah vrácen,
  CP/M dál běží (`DIR B:`, `B:DPI INFO`). Konzole bere jen 13 bajtů na řádek (omezení shellu).
- **Fyzická ZRMD-1 přes bus master** (`ramdisk save /ZRMD/BM1.BIN 0 10000`, I/O na 60h–63h): 64 KB za 116 ms,
  dvakrát stejný CRC32 347AA7A7, `ramdisk verify` 0 rozdílů; jedna dávka (4 KB) drží sběrnici 4,5 ms, /HOLD → /HLDA
  8,4–9,4 µs. CP/M potom čte A: normálně (registry ZRMD-1 vrácené).

## 2026-10-18: obsah ZRMD-1 proti záloze (žádné ztráty dat)

- Martin stáhl ZRMD-1 přes web DPI-1 (`Downloads/ZRMD-20261018-0959.HEX`) a porovnal se zálohou
  `ZRD-20261017-1703.HEX` (stažena přes DPI-1L hned po nahrání `RD60.HEX`).
- Liší se 9 033 bajtů ve **dvou místech**: záznam 008880h–0088FFh (adresář) a 0A3000h–0A557Fh (75 záznamů). Jinde
  nic.
- Adresář (začíná na 8000h, bloky 4 KB): na 0088C0h byla smazaná položka (`E5`) po `SOAK.COM`, nově `RMDT.COM`,
  uživatel 0, 75 záznamů, bloky 9Bh–9Dh (= 0A3000h). Data **bajt po bajtu = `tests/z80/rmdt.com`** (9 534 B
  z 17. 10. 18:56, doplněno `1Ah` na celý záznam z XMODEMu). Úmyslná změna (test RMD-1 17. 10. večer), žádný výpadek;
  dnešní pády SAPI ani zálohy přes bus master disk nepoškodily.
- Nejnovější úplná záloha je tedy `ZRMD-20261018-0959.HEX` (u Martina v Downloads, na SD DPI-1 v `/ZRMD`).
- Otevřené: v režimu „vše“ dál asi 220 rozbitých cyklů za 100 ms (0,2 %), příčina neznámá.

## 2026-10-18: NMI a spuštění programu přes bus master (`bus nmi`, `bus run`)

- **`bus nmi`**: na 9000h kód `F5 3E 48 D3 BF 3E 69 D3 BF F1 ED 45` (OUT „Hi“ na BFh, `RETN`), na 0066h `JP 9000h`,
  `bus log port BF`, `bus nmi` → log „2 bytes written to BFh: 48 69 |Hi|“. Původní obsah vrácen, CP/M běží dál.
  (Pozor: bajt 0067h jsem omylem vrátil jako 00 místo 20, je to FCB 1, CCP ho při dalším příkazu přepíše.)
- **`bus run /DPITEST/HELLO.COM`** (konzole CP/M na COM17, CCP čeká na `A>`): na konzoli „Hello from the DPI-1L
  (XMODEM)“, pak `A>`, `DIR B:` dál normálně. Můstek na 012Ah.
- **`bus run /DPITEST/DPI.COM INFO`**: 12 672 B, můstek na 3280h, výpis `Card: DPI-1 v0.2 (REVD 0.2 'D', board
  00)`, adresář, volné místo SD; pak `A>` a `DIR B:`.
- **FCB a ocas** (`bus run /DPITEST/HELLO.COM b:foo*.t x.y`, pak `bus peek 0050 64`): 005Ch `02 FOO????? T␣␣ 00…`,
  006Ch `00 X␣␣␣␣␣␣␣ Y␣␣ 00…`, 0080h `0D " B:FOO*.T X.Y" 00` = jako CCP; bajty 0066h–0068h po návratu můstku
  správně (`20 20 00`).

## 2026-10-18 odpoledne: `tools/sapimem.py` a zprávy na AND-1V

- **VRAM AND-1V přes bus master:** `bus peek F800 128` dvakrát stejně (text z bootu CP/M: „B,C: HDD 8MB 8AB,VOLBA
  DISKU“, řádek 1 „D: PMD32-SD/2M“), tedy čtení se strobem 600 ns jde. Zápisy od F800h jsou přesto se strobem
  1,5 µs (`bm_mem_slow`): AND-1V zapíše až ve svém okně, v nejhorším asi 650 ns po začátku žádosti.
- **`bus say Claude: …`:** řádek 0 = `BF BF BF 20 43 6C 61 75 64 65 3A …` (š = D3, í = C9, á = C1, ř = D2), zpět
  přečteno shodně; `bus say` bez textu vrátil původní řádek bajt po bajtu.
- **`sapimem.py run cpm/hello.com`** (USB): 42 B za 0,1 s, na COM17 „Hello from the DPI-1L (XMODEM)“, `A>`, `DIR B:`.
- **`sapimem.py --web 192.168.1.173 run cpm/dpi.com INFO`**: soubor do `/DPI/LOAD/DPI.COM`, `bus run`, výpis karty
  na COM17, `A>`, `DIR B:`.
- **`sapimem.py load tests/z80/nmihi.hex --go`**: 9000h–900Bh, `bus log port BF` → „Hi“, program se `RETN` vrátil
  do CCP, 0060h–006Fh po `go` stejné jako předtím.
- **`dump` 0000h–FFFFh** 3,5 s; tentýž obraz zpět `load --addr 0` (celých 64 KB za běžícího CCP, každý kus
  přečten zpět shodně, i VRAM) 16,2 s; CP/M potom dál normálně (`DIR B:`). Zpětný zápis celé paměti za běhu byl
  zbytečný risk (zastaralý obraz zásobníku a proměnných BIOSu), příště jen část.

## 2026-10-18 odpoledne: „rozbité“ cykly v režimu „vše“ vyřešeny

- Rozdělení podle druhu (`bus cycles all` v režimu DPI#): dvě adresy 0, **data bez adresy ~250 na každé spuštění**,
  strobe už nahoře 1, ztracený zápis 0. Asi 250 = skoro celý kruh DMA (256 slov), nezávisle na délce měření.
- Příčina: `dma_start` zvýšil `ring_gen` dřív, než DMA začal psát znovu od `ring[0]`. Jádro 1 nastavilo `rd = 0`, ale
  `wr` četlo ze staré adresy zápisu a zpracovalo až 255 starých slov druhého režimu. Při návratu do I/O režimu stejně
  (slova sniff1 jako cykly IN/OUT: falešné „write lost“ a čtení).
- Oprava: `ring_gen` jako seqlock (`sniffer_mode_all`: liché = přepíná se, sudé = nový režim, DMA od `ring[0]`,
  `all` nastavené), jádro 1 při lichém nic nečte a po přečtení `wr` hodnotu zkontroluje znovu.
- Potom: 3× `bus cycles all` po 0 rozbitých (M1 480 000/s, čtení 480 000/s, IN 160 000/s, CCP čeká na klávesu),
  od startu jediný (operační kód na 3F7Ah se strobem už nahoře).

## 2026-10-18 odpoledne: /INT0 na DPI-1 (`bus int0`, `tests/z80/int0t.asm`)

- `INT0T.COM` přes `sapimem.py run`: IM 1, obsluha na 0038h (původní 3 bajty se na konci vrátí), I = 0, počítá
  přerušení a počet píše na BFh. `bus log port BF`, **`bus int0 100`: 100 ze 100 potvrzeno /INTA, /INT0 → /INTA
  v průměru 3 µs, nejvýš 4 µs**, log BFh 01 02 … 64 bez mezer a navíc. Program vypsal „INT0T: interrupts 64h“ a skončil
  (DI). Potom `bus int0 3`: 0 ze 3 (DI), jak má být. CP/M dál čeká na příkaz.
- Výstup šel na AND-1V: SAPI se mezi předchozím testem a tímto někdy resetovalo (na obrazovce čerstvý boot, čítač
  resetů se nahráním firmwaru nuluje), ECMON pak bez otevřeného COM17 zvolil konzoli AND-1V (IOBYTE 95h místo 97h).
  Obrazovku jsem přečetl z VRAM (`sapimem.py dump … --addr F800 --len 500`).
- MAP1 = MAP2 = 0 v U6 (budí je RAM-1V a ZRMD-1), DPI je nezapisuje.
- Reset před testem udělal Martin (vypnul a zapnul SAPI kvůli CGA-1V, která chyběla proti `[bench]`).

## 2026-10-18 odpoledne: mapování CGA-1V přes port 63h (`bus map`)

- CGA-1V zpět v rámu (C000h při MAP1 = MAP2 = H). `bus map <63h> peek C000 …`, jedno držení sběrnice:

  | 63h b7–b6 | U6 MAP1, MAP2 | C000h |
  |---|---|---|
  | (bez přepnutí) | 0, 0 | RAM-1V `F4 57 61 7A …` |
  | C0 | 1, 1 | jiný obsah = VRAM CGA-1V |
  | 40 | 1, 0 | díra RAM-1V, CGA nevybraná: `40 41 01 CB C3 FF … FF FF` (plovoucí sběrnice) |
  | 80 | 0, 1 | RAM-1V (MAP2 RAM-1V ignoruje) |

  Potom zase RAM-1V a MAP1 = MAP2 = 0, CP/M běží. **DPI tedy MAP1/MAP2 buzené jinými kartami čte správně.**
- `bus map C0 fill C000 1F40 1B` a `fill DF40 1F40 E4` (16 000 B celé stránky A, po 1 KB, zpět přečteno shodně):
  obojí za necelou sekundu. Na monitoru CGA-1V pruhy vidět (Martin).

## 2026-10-18 odpoledne: okno paměti DPI-1 na C000h (`mem1.pio`, `bus win`, `tests/z80/wint.asm`)

- První pokus: přepnutí na `mem1` při `OUT 63h,40h` prošlo, ale jádro 1 nedostávalo slova. Autopush byl na 28 bitech,
  jenže `mov isr, x` se do čítače posunu nepočítá (3 × 8 = 24). Odpovídal jen 50ms watchdog, Z80 jel asi 20 cyklů
  za s. Práh 24.
- Druhý: text z okna přečten, všech 16 384 zápisů v okně správně, ale 16 233 čtení „odmítnuto“. Log slov s PC
  automatu ukázal, že jádro 1 zpracovávalo čtení, když už automat stál v klidu. Odpovědi se posunuly o cyklus:
  záchranná odpověď na zápis (/MW už nahoře) mohla trefit další čekající cyklus a `dpi1_bus_answer` čekal až
  20 µs na jakýkoli čekající cyklus. Oprava `waiting_this`: odpověď jen když v RX FIFO ani v kruhu není novější
  slovo.
- **Potom `WINT.COM 00`: „C000h said: Ahoj z DPI-1, tohle cte Z80 z okna C000h.“, „16 KB written and read back,
  differences 0000h“.** `bus win`: přepnutí 2, čtení 16 448 (64 + 16 384), zápisy 16 384, odmítnuto 0, U6 2Bh
  (MAP1 = 1, MAP2 = 0, /RES = 1). V okně `bus win peek C000` = `C0 C1 C2 …`, FFF0h = `0F 0E … 00` (H xor L).
- **Rychlost:** `WINLOOP.COM` (`LD A,(C000h)`, `LD A,(FFFFh)`, `JR`): 456 000 čtení za s místo asi 1,05 milionu,
  tedy asi 5 čekacích taktů na čtení (každé čeká na jádro 1).
- **Reset uprostřed okna** (`WINLOOP` běží, `sapi reset`): přepnutí 2, ztráta mapy podle U6 1, odmítnuto 1 (první
  čtení z C000h+ po resetu, U6 23h = MAP1 0), zpět `devio1`. CP/M normálně naběhlo ze ZRMD-1, `A>`. Mezitím uloženo
  1 936 zápisů z bootu do okna (šly i do RAM-1V), neškodí.
- Cache RAM disku na DPI-1 40 bloků (okno 16 KB), halda 11,3 KB volných.

## 2026-10-18 odpoledne: časová rezerva čtení na RAM-1V (Saleae, ch 12 CLK, 13 /M1, 14 D0, 15 D7, 11 ~OE_D)

- Zapojení ověřeno: hodiny 248 ns (4 MHz), /M1 dole asi 500 ns s /MR. D0, D7 (s D1–D3) na náběžné /MR přesně
  podle trasy snifferu: M1 47h, E6h, 28h, DBh, čtení 80h, F9h, 0Ch. ~OE_D (GP10 na J3) dole při každém z 1024 čtení
  bus masterem (880–940 ns); poprvé byl drát na GND (pin vedle).
- Smyčka CCP, 16 000 čtení: /MR 40–48 ns po sestupné hraně T1 (168 ns po náběžné). **RAM-1V má data do 48–56 ns
  po /MR. Z80 je bere 328 ns po /MR** (náběžná T3; M1 i čtení), běžné čtení až na sestupné T3 (456 ns).

## 2026-10-18 odpoledne: rychlé okno (`mem1.pio` druhá verze: čtení z PIO a DMA, bez čekání)

- Do 32 instrukcí se nevejde rychlé čtení, zápis i I/O jako v devio1. Proto PIO dělá jen paměť, I/O cyklus jen
  podrží WAIT a jádro 1 ho obslouží samo přes `exec` (brány) a SIO (data). Okno půjčené z cache RAM disku na adrese
  ≡ C000h mod 64 KB, aby PIO poskládalo adresu jako `Y << 16 | A15–A0` (`ramdisk_borrow`).
- Chyby při oživení:
  1. 4 náhodné zápisy z 16 384 nedošly (C71Bh, CDF4h, CFDBh, DBA6h). Příčina: kontrola U6 1× za ms zastavila
     automat v libovolnou chvíli a zápis, který právě začal, nečekal (/MW padá při vzorkování WAIT). S kontrolou
     1× za 100 ms 0 chyb. Oprava: kontrola až po sestupné hraně /M1. Potom 3 × 16 384 zápisů, 1158 kontrol, 0 chyb.
  2. První 2–5 čtení LDIR po `OUT 63h` dostala B0h (operační kód LDIR, plovoucí sběrnice). Kruh při zavření okna
     začínal až slovem pro C004h, automat je vůbec neposlal. `mem1_program_init` pouštěl WAIT (`set pins, 16`)
     uprostřed přepínání. Z80 tak jel asi 35 µs s vypnutým automatem (RDY se pustil po 49,8 µs, přepnutí trvá
     84 µs). Oprava: WAIT pustí jen `release_cycle` na konci a hned automat zapne.
- **Výsledek:** `WINT.COM` 3× po sobě: text z okna celý, 16 KB zapsáno a přečteno, 0 rozdílů, čtení 3 × 16 448
  (všechna obslouží PIO). **WINLOOP 210 274 čtení z okna za s = 0 čekacích taktů** (teoreticky 210 526: 2 čtení
  na 38 T; rozdíl jsou kontroly U6). Přepnutí okna: Z80 čeká v OUT asi 85 µs.
- **Časování za WINLOOP** (32 230 čtení, okno A5h): /MR → ~OE_D 244–272 ns, data nejpozději 280 ns, T3 náběžná
  328 ns, sestupná 456 ns; D0, D7 správně na sestupné T3 ve 100 %, RDY nikdy dole.
- **`WINX.COM`** (podprogram v okně volaný 10 000×): „calls into the window 2710h“. M1 z okna (39 791):
  /MR → ~OE_D 228–280 ns, data nejpozději 288 ns, T3 náběžná 328 ns, **rezerva pro M1 asi 40 ns** (katalogová
  přípravná doba Z80A 35 ns a k tomu buffer na JPR-1V).
- **Reset uprostřed WINLOOP:** kontrola U6 našla MAP1 = 0, zpět na `devio1`, CP/M naběhlo.
- Mezi testy se SAPI jednou samo resetovalo a ECMON vzal z 003Bh hodnotu 2 (varianta „BIOS-3K, B,C: MFC1“ visí
  na řadiči disket, 117 000 IN/s). Kdy přesně, nevím (čítač resetů se nahráním firmwaru nuluje). Opraveno `bus poke
  003B 03` a `sapi reset`.

## 2026-10-18 odpoledne: mapa paměti sestavy podle MAP1/MAP2 (`bus map`, jen čtení)

Každý blok 2 KB (vzorek 16 B uprostřed, dvakrát) pro všechny čtyři hodnoty 63h, porovnáno se stavem 00. Plovoucí
sběrnice = dvě čtení se liší. CGA-1V poznaná podle pruhů 1Bh / E4h, které jsem do ní předtím nakreslil.

| 63h b7–b6 | MAP1, MAP2 | 0000h–BFFFh | C000h–F7FFh | F800h–FFFFh |
|---|---|---|---|---|
| 00 | L, L | RAM-1V | RAM-1V | AND-1V |
| 40 | H, L | RAM-1V | nic (díra RAM-1V) | nic (AND-1V jen při MAP1 = L) |
| 80 | L, H | RAM-1V | RAM-1V | AND-1V (MAP2 se nikde nepoužívá) |
| C0 | H, H | RAM-1V | CGA-1V | CGA-1V |

- RAM-1V tedy na F800h–FFFFh nikdy není: při MAP1 = L má díru 2 KB (AND-1V), při MAP1 = H díru 16 KB C000h–FFFFh.
  Díra 16 KB jen podle MAP1, MAP2 RAM-1V ignoruje (jak říká SAPIemu `RAM-1V.md`, rev 1.2). CGA-1V jen při MAP1 =
  MAP2 = H, AND-1V jen při MAP1 = L.
- Okno DPI (`funkce/okno.md`) je proto na 40h: jediný stav, kdy na C000h–FFFFh nikdo neodpovídá.


## 2026-10-18 odpoledne: zrychlení M1 z okna a regresní testy

- **M1 z okna** (WINX, Saleae, `measure_win.py`): řetěz DMA RX → adresa čtení C → bajt → TX, kruh až potom (B):
  data M1 nejpozději 264 ns po /MR (z 288). PB na výstup už před `pull`, U3 otevřít s `out`: **248 ns**, Z80 bere
  data ve 328 ns, **rezerva 80 ns** (čtení: data nejpozději 244 ns, Z80 ve 456 ns). Kratší otevření bran (pod 40 ns)
  ne: 16 ns nestačilo a jiné sestavy mohou mít časování posunuté.
- **Regrese po všech dnešních změnách** (konzole CP/M na COM17):
  - IDE-1 `DIR B:`, Repository `B:DPI INFO`, `B:DPI DIR /DPITEST` (česká jména), PMD32-SD `DIR D:`, `DIR E:`: v pořádku.
  - `B:DPI PUT A:RMDT.COM /DPITEST/RMDT.COM` = `tests/z80/rmdt.com` doplněný 1Ah bajt po bajtu (9600 B).
  - **`ramdisk save` na ZRMD-1 zamrazil Pico**: gdb přes Debug Probe ukázal jádro 0 v `dpi_lock` ←
    `sniffer_pb_take` ← `sniffer_flush` ← `zrd_session`. Nový zámek `pio_lock` drží `dpi1_bus_lend` a `sniffer_flush`
    uvnitř zapůjčené sběrnice ho chtěl znovu na stejném jádře. Oprava: při zapůjčené sběrnici `sniffer_flush` nic
    nedělá (automat stojí, nic nezachytil). Potom 64 KB za 117 ms, **CRC32 347AA7A7 jako ráno**, ověření 0 rozdílů.
  - Bus master `bus peek/poke` 9000h, sniffer `bus cycles all` 0 rozbitých, `bus trace`, `bus map C0` čtení i zápis,
    `bus int0 100` s INT0T (100 ze 100, log 01–64h), NMI (`bus run`, `sapimem load nmihi.hex --go` → „Hi“),
    `bus say`, okno WINT (0 rozdílů) a WINX (2710h), vše i přes Wi-Fi (`--web`).
  - **Cizí IN** (devio1, nový řetěz DMA): /IOR → RDY dole 64–72 ns, nahoře 156–172 ns (pulz 92 ns, dopoledne 104 ns),
    termín 320 ns, bez čekacího taktu.
  - Překlad DPI-1L beze změny chování (jen `ramdisk_borrow`, který DPI-1L nevolá).
- **VRAM CGA-1V ztratila pruhy** 1Bh/E4h zapsané po Martinově vypnutí a zapnutí (potom náhodný obsah jako po
  zapnutí, zápis i čtení fungují). SAPI se navíc mezi testy jednou samo resetovalo (ECMON pak s 003Bh = 2).
  **Výpadek napájení to nebyl** (Martin): SRAM 62256 drží obsah i při krátkém výpadku, náhodný obsah znamená delší
  vypnutí. Martin dělá u toho spoustu jiných věcí a vypnutí na delší dobu si nemusí pamatovat.

## 2026-10-18 večer: emulace RAM-1V bez karty (`[card.ram1v]`, `funkce/ram1v.md`)

Karta RAM-1V vytažená (Martin), `DPI.INI [card.ram1v] enable=1`, DPI budí MAP1/MAP2 z latche (U6 ukazuje 0/0 při
mapě 00). ECMON i CP/M naběhly hned, ale programy v C (`DPI INFO`, `RMDT A`) psaly nesmysly, CCP hlásilo
`Bdos Err On O: Select`, výpis `DIR` byl rozházený a výzva byla `E1>`. Tři samostatné chyby:

1. **Zápis `INIR` hned po IN se občas ztratil** (`tests/z80/iordt.asm`: 4–12 chybných bajtů na 4096 kol po 256 B,
   v bufferu zůstala hodnota z minulého kola). Saleae 100 MS/s (ch 1 RDY, 2 /IOR, 6 /MR, 7 /MW, 11 ~OE_D, 13 /M1):
   jádro 1 po IN zavřelo U3 a pustilo `mem1` 0,5–1,3 µs po vzestupu /IOR místo 0,1 µs a `mem1` pak zápis 500 ns po
   /IOR neviděl. Měření čítačem cyklů jádra 1 (DWT): smyčka čekání na stroby s `time_us_32()` měla mezery až
   259 taktů (~1 µs při 250 MHz), s čítačem cyklů nejvýš 23 taktů. `time_us_32()` čte TIMER na APB a čeká, když
   jádro 0 právě čte pomalý registr (AON časovač v POWMAN: systémový čas, FatFs). Oprava `common/dpi_cyc.h`
   (DWT CYCCNT, každé jádro má svůj) ve všech smyčkách na cestě Z80. Potom IORDT 0 chyb.
   - Pozor na měření: při 25 MS/s Saleae občas nezachytí 40ns impuls ~OE_D (zápis vypadá ztracený a není).
     Zápisy měřit nejméně 100 MS/s.
   - Testy `ioout.asm` (port a data OUT, data IN latchů 8255, 262 144 cyklů) i předtím 0 chyb.
2. **`mem1` zastavený v `skip`**: `sniffer_pb_take` (zápis do latche, třeba NMI z `bus go`) bral PB i po skončení
   M1, kdy už mohl začínat zápis, a zastavil `mem1` i v `skip` (`wait 1` na /MR a /MW). Po rozběhu `mem1` čekal na
   konec zápisu, který mezitím začal, a přeskočil ho. Saleae: RDY dole 200 ns před /MW, /MW natažené na 750 ns,
   ~OE_D vůbec. Oprava: `mem1` zastavit jen v klidové smyčce (`mem1_idle`) a jen jedním pokusem hned po sestupu
   /M1 (`m1_falls`), jinak počkat na další M1.
3. **Čtení dřív než uložený zápis**: `tests/z80/memst.asm` se pokaždé zastavil v rekurzi CALL. Záznam zápisů,
   které jádro 1 uložilo, ukázal, že zápisy přišly správně, ale POP hned po CALL přečetl starou hodnotu (návratová
   adresa 803Fh místo 80E0h, níž bajt z předchozího PUSH). DMA čte obraz bez jádra 1, takže zápis musí být uložený
   do ~1 µs. Jádro 1 bralo jedno slovo kruhu na průchod smyčkou devio a nově v ní volalo `dpi1_win_active()`
   z flash: zaostávalo až o 5 slov. Oprava: `win_ring` zpracuje celý kruh najednou a zapisuje přímo na adresu ze
   slova (`base | A`), `dpi1_win_active` v RAM, hook I/O cyklu při `mem1` ještě před puštěním Z80, `win_check`
   po zastavení na M1 uloží čekající zápisy (`win_drain`). Potom zaostání nejvýš 3 slova, průchod smyčkou devio
   nejvýš 67 taktů (268 ns), MEMST 600+ průchodů bez chyby (LDIR, PUSH/POP, rekurze CALL, INIR).

**Výsledky po opravách** (RAM-1V venku, vše z emulované RAM):

- Boot CP/M z HDD (IDE-1 v DPI) čistě, `DIR` (celý adresář A:), `B:DPI INFO` („DPI-1 v0.2“, 14193 MB volných),
  `B:DPI DIR /DPITEST` (česká jména), `RMDT A` (OK), PMD32-SD `DIR D:`, `DIR E:`.
- `RAMT`: 4 vzory přes celou TPA 0 rozdílů, díra CGA-1V (`OUT 63h,0C0h`) 0 rozdílů. `MEMIO` 3× 0 rozdílů.
- `INT0T` s `bus int0 100`: Z80 napočítal 100 přerušení, log BFh 01–64h; DPI u jednoho nezachytil /INTA do 10 ms.
- ZRMD-1 přes bus master: `ramdisk save` 64 KB za 116 ms, **CRC32 347AA7A7 jako ráno**, `verify` 0 rozdílů; CP/M
  potom dál. `bus say` na AND-1V (díra F800h) v pořádku.
- **Časování čtení** (Saleae 250 MS/s, ch 6 /MR, 11 ~OE_D, 13 /M1, CP/M v klidu, 400 000 čtení každého druhu):
  /MR → U3 budí: M1 196–240 ns (medián 216), čtení 204–236 ns (medián 220). Data asi o 8 ns později, Z80 bere M1
  ve 328 ns: **rezerva ~80 ns jako u okna**.
- I/O: každý IN a OUT drží WAIT 1,2–2 µs (cyklus /IOR 1,6–2,4 µs), protože ho obsluhuje jádro 1.
- 3× `dpi restart` a boot: vždy v pořádku. Předtím se dvakrát po nahrání firmwaru SAPI zaseklo v M1 s RDY dole
  (výstup WAIT z DPI byl dole, `sapi reset` nepomohl, `dpi restart` ano). Neopakovalo se; otevřené.
- Překlad DPI-1L v pořádku.

## 2026-10-18 večer: regrese s kartou RAM-1V zpět v rámu (`devio1`, okno)

Martin vrátil RAM-1V do rámu (`bus ram1v off`, `dpi restart`, SAPI vypnout, zasunout). Firmware 3f95852 (emulace
RAM-1V). Stav: `bus ram1v` off, latch U9 00, U6 23h (MAP1 = MAP2 = 0 čte karta), SAPI běží.

- **Boot CP/M** z HDD (ECMON 3) i s RPD-1 (ECMON 1) čistě.
- **Data přes všechny disky** (náhodný soubor 40 KB z PC přes web na SD, pak řetězem, kopie zpět na SD přes
  `DPI PUT` a porovnání na PC): SD → A: (ZRMD-1) → B:, C: (IDE-1) → E: (PMD32-SD, prázdný testovací obraz
  `PMDTEST.8SD`) → B: (RPD-1, `RPDTEST.8SD`): **všechny kopie 0 rozdílů**. RPD-1: Z80 nikdy nezaostal.
- **RMD-1:** `RMDT S` = součty 16 řad spočítané na PC z obrazu (shodné), `RMDT A` OK, `RMDT W` 1 MB 0 chyb. Obraz
  před testem zálohovaný (`/RMD/RMD40_20261018.BAK`) a vrácený, `RMDT S` potom jako původně.
- **DSP-1:** `DOPCP` (X2) a `DOPCPX3` (X3) SAPI → PC, `DOCPMP` PC → SAPI, textový soubor 9 KB: shodné.
- **Tiskárna LST** (`PIP LST:=`): úloha `/PRINT/LST-…TXT` bajt po bajtu shodná s originálem.
- **ZRMD-1 přes bus master:** `ramdisk save` celé 4 MB za 7,3 s, `verify` 0 rozdílů; proti ranní záloze
  `ZRMD-20261018-0959.HEX` rozdíl jen adresář (8000h) a data testovacího `RND.BIN` (0A6000h–0AFFFFh, shodná
  s originálem).
- **Bus master:** `bus peek/poke`, `bus map C0 peek/poke` (VRAM CGA-1V), `bus in`, NMI (`nmihi` → „Hi“, CP/M dál),
  `bus run /DPITEST/HELLO.COM`, `sapimem.py --web run`, `bus say` (USB i web).
- **/INT0:** INT0T a `bus int0 100`: 100 ze 100, /INTA za 3–4 µs, log 01–64h.
- **Okno s kartou:** WINX 2710h (80 000 čtení z okna), WINT text z okna a 16 KB 0 rozdílů, WINLOOP + reset SAPI →
  okno samo zpět do `devio1` (U6), boot CP/M. **Rezerva M1** (Saleae 250 MS/s, WINX): ~OE_D 196–240 ns, data
  nejpozději 252 ns, Z80 bere ve 328 ns (jako odpoledne).
- **Sniffer:** `bus cycles` IN 11h 160 018/s (jako bez WAIT), `bus cycles all` 0 rozbitých, `bus trace any` správně.
- **Časování `devio1`** (Saleae 250 MS/s, 200 ms při `PIP C:=A:`): cizí IN (ZRMD-1) RDY dole za 52–72 ns na
  88–104 ns (nahoře nejpozději ~176 ns), /IOR 612–616 ns = bez čekacího taktu; náš IN RDY 1,1–2,2 µs, OUT 1,0–6,7 µs
  (IDE-1). 229 628 paměťových cyklů bez RDY, žádný RDY mimo strobe.
- **Web, telnet, Wi-Fi, Repository** (`repo big` 256 KB, SEEK/TELL/TRUNC), `dpi restart` 4× bez resetu SAPI
  (CP/M běží dál), DPI-1L se přeloží.
- **Souběh** (401 s, 8 kol `PIP C:=A:` 40 KB + `DPI PUT`, mezitím DPI každých ~0,7 s: bus master poke/peek na
  0050h, `bus map C0`, `ramdisk save` 64 KB ZRMD-1, NMI s „Hi“ na 0050h): 8 kopií 0 rozdílů, 56/56 poke, 56× „Hi“
  (CP/M vždy dál), 55 záloh se stejným CRC 96BC4E44. `bus map C0` 2× správně odmítnuto („the Z80 is using the RAM
  disk now“). Watchdog, ztráty, rozbité 0.
- **Nahrání firmwaru** picotoolem 3× po sobě s `dpi keep`: CP/M pokaždé běží dál (HDD, PMD32-SD), žádné zaseknutí
  s RDY dole. Bez `dpi keep` (moje chyba) známá past: 8255 IDE-1 ztratí mód, CP/M visí ve smyčce `IN 58h`, pomůže
  reset SAPI. **10× reset SAPI** (střídavě boot HDD a RPD-1): 10/10 `A>`, DPI vidělo 10 resetů.
- **Nalezeno a opraveno (ne regrese, bylo už dřív):**
  - `bus poke` vzal nejvýš 13 bajtů a zbytek tiše zahodil (shell dělil řádek na nejvýš 16 slov). Teď 72 slov
    (64 bajtů) a delší řádek shell odmítne („too many words“). Ověřeno 32 bajty.
  - **`ramdisk save` 1× z 56 skončil „no /HLDA within 2 ms“.** Saleae (20 s, 25 MS/s, `PIP` + `DPI PUT`): WAIT
    10,1 ms, 4,5 ms a 2,5 ms, když Repository otvírá nebo zavírá soubor na SD. Z80 ve WAIT nedá /HLDA a Repository
    obsluhuje jádro 0, které zrovna čeká v `bm_begin`: delší limit by nepomohl. Úloha teď „no /HLDA“ bere jako „Z80
    právě používá RAM disk“ a zkusí to za 10 ms znovu (`zrdhw.c busy_error`). Potom 11/11 záloh při `DPI PUT`.
- **Nalezeno, neopraveno (rozhodne Martin):**
- **Bus master držel Z80 až 4,6 ms** (`ramdisk` po 4 KB). UART DSM-1V má jeden znak, při 9600 Bd ~1 ms: znaky
  psané do konzole CP/M během zálohy se ztrácely (`B:DPI PUT A:RND.BIN /DPITEST/PUT3.BIN` dorazil jako
  `/DPITEPUT3`). **Opraveno (Martin souhlasil):** `zrd_read`/`zrd_write` (`common/zrd.c`) jdou po relacích 512 B
  a mezi nimi nechají Z80 běžet 300 µs, soubor na SD dál po 4 KB. Test `typetest.py` (scratchpad: celý řádek
  `DIR B:DPI.COM` naráz do COM17, mezitím pořád `ramdisk save` celé ZRMD-1):

  | | relace 4 KB | relace 512 B |
  |---|---|---|
  | řádky s přesnou ozvěnou | 12 ze 40 | 40 ze 40, 150 ze 150 |
  | Z80 stojí v kuse | 4,5 ms | 579 µs |
  | `ramdisk save` 4 MB | 7,3 s | 9,7 s, stejný CRC32 697B3C83 |
  | `ramdisk verify` 4 MB | 8,0 s | 10,4 s, 0 rozdílů |

  `ramdisk load` 64 KB stejných dat na 200000h (zápis a kontrola čtením po 4 KB) 281 ms, potom `verify` celé karty
  0 rozdílů. Souběh 3 kola (CP/M čte A: a kopíruje, DPI poke, `bus map`, zálohy, NMI): kopie shodné, CRC zálohy stálé.
  Přerušení jádra 0 jsou při relaci vypnutá (`bm_begin`), teď tedy nejvýš ~0,6 ms místo 4,6 ms.
- **Hodiny 72421 na fyzické ZRMD-1 (70h–7Fh) stály:** `bus in` četl rok 14, měsíc 02, den 0Dh, sekundy stály,
  CF = Eh (TEST, 24 h, STOP), CE = 6, CD = 2. DPI tam v režimu s kartou nic nepíše (porty jsou fyzické, `[card.rtc]`
  vypnutá). Martin: baterie se od nastavení několikrát vybila, teď je na kartě superkapacitor (drží asi 2 dny).
  **Nastaveno bus masterem** (scratchpad `rtcset.py`): CF = 7 (RESET, STOP, 24 h, TEST 0), CD = 0, CE = 1 (MASK:
  výstup STD.P vypnutý, přes JP3 může vést na INT0/NMI), číslice místního času, CF = 4 v celou sekundu
  (2026-10-18 19:36:55, uvolněno o 63 ms později). Za 10 s o 11 s dál, `RTC421.COM` ukazuje 18. 10. 26 19:37 a běží.
  **Zítra zkontrolovat** (`bus in 70`–`7C`, nebo `RTC421`): posun a jestli superkapacitor čip udržel.

## 2026-10-18 noc: DPI-1L s firmwarem 0.3.0 (regrese)

DPI-1L zpět v rámu místo DPI-1 (Martin upravil `[bench]`), firmware 0.2 → 0.3.0 přes `load.py` s `dpi keep`. Kontrola
desky OK, `DPI INFO`: „DPI-1L v0.3.0 (REVD 0.3 'D', board 01)“, web `"fw":"0.3.0"`, telnet.
- **`DPI.INI` DPI-1L** měl PMD32-SD na IDE-1 (5Ch, `pmd=1`, DPP-1 vypnutá) pro ECMON varianty IDE-1. V rámu je ECMON
  varianty DPP, BIOS hlásil „PMD32-SD nenalezen“ (stejně jako ráno na DPI-1). Přepnuto jako na DPI-1: `[card.dpp]
  enable=1` (PMD32 na 2Ch), `[card.ide] pmd=0`. Původní soubor je na SD jako `/DPI/DPI_IDE-PMD.INI`.
- Data 40 KB z PC: SD → A: (ZRMD-1) → B:, C: (IDE-1) → E: (PMD32-SD, testovací obraz) → zpět na SD, i přes B: na
  RPD-1 (ECMON 1): **0 rozdílů**. RPD-1: Z80 nikdy nezaostal.
- RMD-1: `RMDT S` = součty z PC, `A` OK, `W` 1 MB 0 chyb; obraz zálohovaný (`/RMD/RMD40_20261018.BAK`) a vrácený.
- DSP-1 X2 a X3 (`DOPCP`, `DOPCPX3`, `DOCPMP`), tiskárna LST: shodné.
- **Bus master ZRMD-1 po 512 B:** `typetest.py` 100 ze 100 řádků bez ztráty znaku, Z80 stojí nejvýš 514 µs, 4 MB
  za 9,1 s (CRC 65C41E80 jako večer na DPI-1 se stejným obsahem A:), `verify` 0 rozdílů, `load` 64 KB stejných dat
  254 ms, potom `verify` 0. Zálohy během `DPI PUT` 5/5, soubory celé.
- Saleae (kanály 0–10 na DKS-1): náš IN RDY dolů 92–104 ns po /IOR, dole 0,7–0,9 µs; 237 953 paměťových cyklů bez
  RDY, žádný RDY mimo strobe. CP/M `IN 11h` 160 017/s.
- `bus in` (hodiny ZRMD-1 běží), `bus poke` s 80 bajty → „too many words, at most 72“.
- „sniffer overflows 1“ je hned po startu, ještě před prvním cyklem Z80 (známé: sniffer běží dřív než jádro 1), za
  provozu nepřibývá.
- 10× reset SAPI (střídavě ECMON 3 a 1) 10/10, 2× nahrání s `dpi keep`: CP/M pokaždé běží dál (B:, D:).

## 2026-10-18 noc: kontrola `[bench]` proti rámu (`bench check`, DPI-1L)

- **Čtení s nabitou sběrnicí** (`bus in <port> <nabití>`, `bm_in_charged`: D0–D7 100 ns buzené bez strobe, pak
  pustit a číst): prázdné porty 90h, A0h, F0h, FEh, 61h, 63h vrátí přesně nabití 00, FF, 55, AA. Sběrnice podrží
  hodnotu nejméně 700 ns (setup 100 ns + strobe 600 ns).
- Karty: DSM-1V 10h/14h F0, **11h/15h 7F** (stav 6402, b5–b0 = 1), 13h FF; ZRMD-1 hodiny **70h–7Fh F_h** (horní
  4 bity 1, 7Fh = F4: 24 h, běží); vše nezávisle na nabití. **JPR-1V 01h–03h vrátí nabití**: porty procesorové karty
  bus masteru neodpovídají. **MPH-1V 50h–57h vrátí nabití: v rámu není** (je v `[bench]`; Martin dřív: volný slot).
- `bench check` (sám 2 s po běhu SAPI): JPR-1V ok (SAPI běží), MPH-1V missing (53h), ZRMD-1 ok (hodiny 22:12:54
  = PC), DSM-1V ok (oba kanály), RAM-1V, CGA-1V, AND-1V nejde ověřit (DPI-1L nevidí paměť). Na webu fajfky pod
  kartami v rámu a sloupec na stránce Rack. CP/M dál běží.
- Martin: MPH-1V odebrat. `bench remove MPH-1V` (kontrola proběhne hned), `dpi restart`: porty 50h–57h volné,
  `bench check` jen ✓ a ?. Opraveno cestou: čas kontroly `now | 1` mohl být o 1 ms před hodinami („71582 min ago“,
  a hned po startu bez 2s čekání); po `bench add`/`remove` se kontroluje hned, ne až v hlavní smyčce.

## 2026-10-18 noc: `bench check` na DPI-1, paměťové karty

DPI-1 zpět v rámu (DPI-1L venku), MPH-1V v `[bench]` schválně nechaná (Martin). Nabité čtení přes U3 (`charge()` v
`bm_dpi1.c`): prázdné porty 90h, A0h, F0h, FEh, 01h, 03h, 50h–57h, 61h, 63h vrátí nabití 00/FF/55/AA, DSM-1V a hodiny
ZRMD-1 odpovídají jako na DPI-1L. **Paměť** (`bus map … probe`, nabití 00h/FFh, normální strobe 600 ns i pomalý 1,5 µs):
- prázdné C000h (mapa 40) a F800h (mapa 40): 00/FF na každém bajtu, i s pomalým strobe (od uvolnění do vzorku 1,6 µs);
- RAM-1V 8000h, AND-1V F800h (mapa 00, text ECMONu), CGA-1V C000h (mapa C0): každý bajt stejný s oběma nabitími.
`bench check`: JPR-1V, ZRMD-1, DSM-1V ✓, MPH-1V ✗, **RAM-1V 12/12, AND-1V 16/16, CGA-1V 16/16 ✓**. CP/M po všech
přepnutích mapy běží (63h se vrací). Větev „Z80 používá RAM disk, znovu za 1 s“ se během `PIP` z A: nepodařilo
trefit (15 kontrol, PIP čte A: krátce); stejnou kontrolu má `bus map`, ta v souběhu správně odmítla (výše).

## 2026-10-19 noc: vektor IM 2 v cyklu INTA (DPI-1, `bus int0 <n> <vektor>`, `tests/z80/im2t.asm`)

- `im2t.com`: I = 04h, tabulka 0400h–0500h samé 05h (špatný vektor → 0505h „wrong“: EEh na BFh), jen vektor 40h →
  0600h „good“. První verze: `bus int0 3 42` → 3× EE (Z80 opravdu čte bajt od DPI), `bus int0 100 40` → 99 dobrých a
  **první z dávky EE**: `dpi_bus_int0_vector` byla ve flash, po `sniffer_pb_give` (Z80 jede dál) první volání čekalo na
  XIP cache a /INTA přišel dřív, než ho DPI hlídalo. Funkce do RAM, odpověď o dva zápisy kratší (bez WAIT a kontroly
  FIFO), čítač „pozdě“. Potom 10× `bus int0 1 40` + `bus int0 90 40`: **„good interrupts 64h, wrong vectors 00h“**,
  log BFh 01–64h, žádné pozdní.
- **Saleae** (250 MS/s, ch 1 RDY, 12 CLK, 13 /M1, 14 D0, 15 D7; vektor C1h, ať jsou D0 a D7 vidět): /M1 cyklu INTA
  996 ns (náběžné hrany CLK 224, 472, 724, 972 ns), D0/D7 = vektor od **772–796 ns**, Z80 bere při 972 ns: **rezerva
  ~175 ns**. První verze se WAIT: vektor až od 848–888 ns a cyklus delší o takt (1248 ns): RDY přes JPR-1V (synchronizace
  se sběrnicí 2 MHz) zabral jen někdy, proto bez něj. /INT0 → /INTA 1–3 µs.

## 2026-10-19 noc: halda DPI-1 došla (Wi-Fi vypnutá po startu)

- Před nočním testem web neodpovídal: `status` „Wi-Fi off (no [wifi] ssid)“, `config` „SECRET.INI missing“, `repo dir`
  FatFs 17 (FR_NOT_ENOUGH_CORE). Halda **984 B volných z 9 460 B** (ráno 3,8 KB z 12,3 KB): statická pole `bench check`
  (výsledky, čtení všech karet, kopie `[bench]`, ~4 KB) ubrala haldu a FatFs nedostal buffer pro dlouhá jména.
- Oprava: `bench check` čte každou kartu ve vlastní krátké relaci, pracovní pole na zásobníku jádra 0, trvale jen
  zkrácené výsledky (~1,3 KB); výpis `bench` má svou kopii `[bench]` taky na zásobníku. Potom **halda 5 016 B volných
  z 13 492 B**, Wi-Fi, SECRET.INI, `bench check` stejně. `config` teď u chyby jiné než „soubor není“ píše „not
  readable (FatFs n)“ místo „missing“. Release v0.3.0 to netýká (přeložený z tagu, bez `bench check`).

## 2026-10-18/19: noční zátěžový test DPI-1 (23:53–7:31) a „R/W err!“ u PMD32-SD

- **Test** (skript `nightsoak.py` ve scratchpadu session): CP/M dokola `PIP C:NS.COM=A:MBASIC.COM[V]`,
  `B:DPI PUT C:NS.COM /DPITEST/NSOAK.COM`, `ERA C:NS.COM`, `DIR D:`; PC každou kopii stáhne webem a porovná
  s originálem. Souběžně DPI každých ~20 s `bus poke/peek` 0050h, `ramdisk save` 64 KB ZRMD-1, `bench check`, NMI
  („Hi“ na BFh); každých 10 min zdraví DPI a hodiny ZRMD-1 proti PC.
- **Výsledek:** 684 kol, **kopie 655× bez rozdílu, 0 špatných**, `DIR D:` 655× shodný; poke 315/315, save 315/315
  (CRC 38928284), NMI 314/315, bench 314/315 (obě chyby 03:30 a 03:36: „no /HLDA within 2 ms“, Z80 byl zrovna ve WAIT
  Repository API). DPI bez restartu (up 7,5 h), halda stále 5016 B, watchdog, ztracené, rozbité a uříznuté cykly 0,
  SD bez chyb, Wi-Fi celou noc. **Hodiny 72421 na ZRMD-1 proti PC −1 až 0 s celou noc**, ráno 9:10:05 přesně.
- **Ale 30× se CP/M zaseklo v `DIR D:`** (D: = PMD32-SD, emuluje DPI na DPP-1 2Ch), výpis vždy uťatý na hranici
  řádku (4 jména = jeden 128B záznam adresáře, tedy po čtení z disku); Z80 ve smyčce `IN 11h / RLA / JP NC`
  (F33Fh, DSMIN v ECMON = CONIN, čeká na klávesu). Pak reset a pokračování.
- **Hledání:** status DSM-1V 11h čtený 2,6 milionu× (sám, při `bench check`, `ramdisk save`, `bus poke`, NMI) ani
  2100× po čtení adresáře D: nikdy falešně nehlásí DR. `DIR D:` 300× bez zásahů DPI: 0 zaseknutí, s 248 NMI také 0.
  **Se `ramdisk save` nebo `bench check` se zasekne skoro každé kolo** a BIOS vypíše **„R/W err!“**: ECBIHDC
  `READ` → `MREAD` (ECMON, ovladač PMD32 R. Bořík) čeká na každý bajt jen ~5 ms (`IsIntra`, 205 smyček), 4 pokusy,
  pak „R/W err!“ a `MCONIN` (čeká na klávesu, ESC = chyba, jiná = znovu). PMD32-SD na DPI běží v hlavní smyčce
  jádra 0 (`pmd32_poll`) a dlouhá práce jádra 0 ji zdrží: `bench check` čte DPI.INI pro každý klíč řádek po řádku
  (desítky ms), `ramdisk save` 7 ms na 4 KB + zápis na SD. (Noční výpisy hlášku „R/W err!“ neobsahují, mechanismus
  a místo uťnutí jsou ale stejné; ověří další noční test.)
- **Měření** (nový řádek `poll gap` v `pmd` v režimu expert: nejdelší mezera mezi průchody PMD32 od minulého
  výpisu): v klidu 0,9 ms, `bench check` po opravě 2,9–3,1 ms, `ramdisk save` 14 ms. Jednotlivá volání FatFs se
  zápisem: `f_open` se zkrácením 8,4 ms, `f_close` 5,5 ms, řádek do LOG.TXT 7,9 ms, `f_mkdir` 1,6 ms, `f_write`
  512 B občas 3,4 ms.
- **Oprava:** `cards_rt_poll()` (PMD32-SD) z dlouhé práce jádra 0: po každé relaci bus mastera (`bm_z80_runs()` na
  konci `bm_end`, i v 300µs mezerách mezi 512B relacemi ZRMD), při každém řádku INI (`ini_get`, `ini_nth`), mezi
  512B zápisy `ramdisk save` a mezi voláními FatFs v `finish`/`start` a `config_log`. `pmd32_poll` se nevnoří (změna
  disku sama loguje).
- **Po opravě:** `DIR D:` se `bench` (čtení DPI.INI) 50× / 0, s plným `bench check` 100× + 75× / **0 zaseknutí**
  (předtím 100× / 20 kol z 20); se `ramdisk save` 50× `DIR D:` při 24 uloženích **1 zaseknutí** (předtím každé).
  Zbytek: jedno volání FatFs se zápisem trvá 5–9 ms a uvnitř něj PMD32 obsloužit nejde. Úplná oprava by chtěla
  bajty PMD32 posílat mimo hlavní smyčku (SD jen v ní), nebo delší čekání v ovladači BIOS.
- Vedlejší: při `ramdisk save` jednou ztracený napsaný znak (`DR D:` místo `DIR D:`), relace 512 B ho omezují,
  ale nevylučují (UART DSM-1V drží jeden znak).

## 2026-10-19 dopoledne: PMD32-SD v přerušení časovače (oprava „R/W err!“ úplně)

- **Změna** (`common/pmd32.c`, `docs/karty/dpp1.md`): protokol PMD32-SD (`run()`) běží v přerušení časovače na
  jádru 0 každých 20 µs, jeden průchod drží zámek 8255 (jen ho zkusí, jinak další tik). Práci se SD (čtení a
  zápis sektoru, adresář, M, H, N) předá hlavní smyčce a čeká; vždy až po ACK příkazu, kde BIOS čeká na výsledek
  ~15 s (ECMON `WaitErrT15`). Ranní záplaty (obsluha PMD32 z `bm_end`, `ini_get`, `config_log`, mezi zápisy
  `ramdisk save`) jsou zase pryč, nejsou potřeba. Martin: zpomalení a čekání při kolizi jsou v pořádku, chyby ne.
- **Rychlost:** `DIR D:` 1,03 s jako dřív. Nejdelší průchod přerušení 9–16 µs. Halda 4968 B (−40 B).
- **`DIR D:` se zátěží DPI:** s `bench check` 125× (98 kontrol) **0 zaseknutí**; s `ramdisk save` 200× (44 uložení)
  **0** (Z80 čekal na hlavní smyčku nejvýš 24,7 ms). Předtím se zaseklo skoro každé kolo.
- **Zápis na D:** (vlastní prázdný obraz `NSTEST.2MB` místo `1614.2MB`, pak vráceno a smazáno):
  25× `PIP D:NSW.COM=A:MBASIC.COM[V]`, `DIR D:`, `ERA` se střídavým `ramdisk save` a `bench check` (140 zásahů):
  **0 chyb**, 5382 zapsaných a 19193 přečtených sektorů. Zápis sektoru na SD průměrně 3 ms, **nejvýš 54 ms**, Z80
  čekal nejvýš 55 ms (dovolí ~15 s). Tak dlouho by dřív hlavní smyčka nesměla trvat ani mezi bajty.
- **Zátěžový test jako v noci, 50 min:** 85 kol, **0 zaseknutí CP/M** (noční tempo by dalo 3–4), kopie 84/84
  shodné, poke, save, NMI, bench po 34/34. Jedno stažení webem se nespojilo (timeout spojení, kolo 38).
- **Síť a časovač:** ping 200× se 20µs časovačem 1–1,5 % ztracených (9 % hned po startu), s časovačem 1 ms
  0,5–1 %: v šumu sítě, časovač Wi-Fi nevadí. 40 stažení `MBASIC.COM` 25 KB: 40/40, průměr 0,14 s.
- DPI-1L má stejný kód (přeložený), na desce zatím nezkoušený.

## 2026-10-19 poledne: bus master při WAIT Z80 a tichá sériová linka

- **„no /HLDA within 2 ms“** (v noci 1× `bench check`, 1× NMI): Z80 čekal ve WAIT na jádro 0 (příkaz Repository API
  z `B:DPI PUT`) a jádro 0 bylo zrovna v příkazu konzole, takže WAIT neskončil. Nově `bm_begin_retry(2000)`
  (`common/bm_wait.c`): mezi pokusy obslouží `repo_service`, `ramdisk_poll`, `rpd1_poll`. `zrdhw` opakování na DPI-1L
  nepoznal (delší text chyby), opraveno (`bm_no_hlda`).
  - Zkouška 8 min: CP/M dokola `B:DPI PUT A:MBASIC.COM`, DPI dokola `bench check`, NMI (`sapimem load … --go`),
    `bus poke/peek`: **551 zásahů, 0 chyb**, 1× Z80 sběrnici napoprvé nepustil a opakování pomohlo. PUT 24/24 (pomalejší,
    hlavní smyčka je často v příkazech konzole).
- **Ztracený napsaný znak** při bus masteru (ráno 1× `DR D:` za ~250 řádků): relace teď čeká, až Z80 aspoň 3 ms
  nečetl znak z UART DSM-1V (12h, 16h z `[bench]`), nejvýš 50 ms. Psaní rukou nic nezdrží, vložený řádek ano.
  - `ramdisk save` 64 KB dokola + 150× `DIR D:` (30 kol po 5 vložených řádcích): 0 zaseknutí, 0 chyb; `typetest.py`
    60 řádků během ukládání celé ZRMD-1: 60/60. Pojistka čekala 47×, nejdéle 16,6 ms.
  - Výchozí stav bez pojistky (týž den): `typetest.py` 100/100, ztráta je tedy vzácná a pojistka ji má vyloučit.
- Halda DPI-1 4928 B (−40 B).

## 2026-10-19 odpoledne: DSM-1V na 115200 Bd (Martin přepnul kanál A, COM17 = MOXA)

- **Konzole CP/M bez DPI:** vložený řádek (celý najednou) CP/M při 115200 nestíhá ani bez zásahu DPI:
  `DIR B:DPI.COM` → `DR:.M`, 100 ze 100. RTS/CTS na PC nepomůže, CCP RTS neovládá. Psaní rukou stíhá (Martin), nástroje
  proto mají `--pace` (znak, čekat na echo).
- **RTS po DOCPM10:** program při skončení nechá RTS vypnuté (`OUT MCR,0`), na PC je pak CTS neaktivní a terminál
  s hardwarovým řízením toku nemůže psát (možná to, co Martina občas zlobí). `xmodem_send.py --rtscts` proto zapne
  řízení toku jen na pakety.
- **XMODEM PC → SAPI (`DOCPM10 C:XT.BIN`, náhodná data, zpět přes `B:DPI PUT` a web):**

  | Zátěž DPI | RTS/CTS na PC | Paketů znovu (ze 128 / 64) | Data |
  |---|---|---|---|
  | žádná, 8 KB | ne / ano | 0 / 0 | shodná |
  | žádná, 16 KB; jen `status`; jen web PUT 64 KB; jen `bus peek`; jen čtení DPI.INI; `ramdisk save` 4 KB | ano | 0 | shodná |
  | `ramdisk save` 64 KB + `bench check` dokola, pojistka jen na čtení znaků (3 ms) | ne / ano | 10 / 3–4 | shodná |
  | jen `ramdisk save` 64 KB | ano | 8, 14 (všechny po NAK) | shodná |
  | pojistka i na RTS, ticho 3 ms / 20 ms | ano | 14 / 32 | shodná |
  | **pojistka: RTS 1 s ticha**, save + bench | ano | 1, 0, 0 | shodná |
  | totéž, úloha `ramdisk` neblokuje (zkusí později) | ano / ne | **0, 0 / 0** | shodná |

  Ztráty dělaly husté relace (64 KB ZRMD po 512 B, plný `bench check`), krátké relace ne. RTS přepíná DOCPM10 jen
  na pár µs při každém dotazu na bajt; adaptér na PC po CTS nejspíš pošle víc znaků najednou a relace, která začne
  těsně předtím, je ztratí. Řešení: dokud Z80 v poslední sekundě zapnul RTS, DPI relace nespouští (úloha RAM disku
  počká, až přenos skončí; přenos 16 KB pak 33 s jako bez zátěže, s blokující verzí 47–50 s).
- **ZRMD-1, bajt 000000h:** při kontrole CRC (`38928284` → `89F0613C`) se ukázalo, že bajt 0 ZRMD-1 (první bajt
  zavaděče varianty 0, FDC8) je `00` místo `D5`. V 737. s běhu DPI byl ještě správně (`TT.BIN` celé ZRMD-1), v 3473. s
  už ne; mezi tím DPI do ZRMD nic nezapisovalo, ale Martin SAPI vypnul a zapnul (přepnutí DSM-1V). Typický zápis
  `00` na adresu 0 při výpadku napájení SRAM. Záloha celé ZRMD-1 před změnou: `/ZRMD/TT.BIN` (11:19). Varianta 3
  (HDD), kterou SAPI bootuje, to nepoužívá.
  - **Vráceno 2026-10-19 14:20 (Martin souhlasil):** `ramdisk save /ZRMD/PRED.BIN 0 10000` (CRC `89F0613C`, proti
    `TT.BIN` se liší jen bajt 0), jednobajtový `/ZRMD/B0.BIN` (D5) přes web a `ramdisk load /ZRMD/B0.BIN 0`
    (přečteno zpět). Kontrola `ramdisk save /ZRMD/PO.BIN 0 10000`: CRC `38928284` jako v 11:19.

## 2026-10-19 odpoledne: RAM podle karet (pool), přidání a odebrání karty (DPI-1)

- **Rozložení:** statická RAM DPI-1 277 KB (dřív 497 KB), halda 34,6 KB (dřív 13 KB), pool 200 KB = 50 stránek.
  DPI-1L: statická 261 KB, pool 216 KB.
- **`mem` po startu (Martinova konfigurace):** okno 16 KB, RPD-1 8 KB, linky TCP 4 × 2,1 KB (DSP-1 X2 a X3,
  tiskárna, telnet), cache RAM disku 41 stránek = 164 KB (dřív 160 KB). Halda nejvýš 2,7 KB po startu, 10,9 KB po
  nové složce přes web (FatFs chtěl 3× víc než 4 KB a vzal menší buffer).
- **Půjčené stránky:** `ramdisk save /ZRMD/NSOAK.BIN 0 10000` (CRC `38928284`), `ramdisk save .HEX` a `verify`
  (0 rozdílů), `zrd.py dump` 8 KB (shodné s `TT.BIN`), `sd stress 5` (0 chyb); stránky se pokaždé vrátily (41).
- **`DPI.INI` po řádcích:** `card off dsp` a `card on dsp` dají soubor bajt po bajtu stejný. `card remove rtc1`
  odebere jen sekci, `DPI.BAK` = soubor předtím. `card add RTC-1 28` odmítne (port 28h má DPP-1), `card add RTC-1
  2x` odmítne, `card add RTC-1 C0h` zapíše `type`, `base`; karta, která je v souboru vypnutá, se jen zapne. Původní
  `DPI.INI` vrácen přes web (shodný).
- **CP/M při 115200:** `DIR D:`, `PIP C:NS.COM=A:MBASIC.COM[V]`, `B:DPI PUT` (shodné s A:), `ERA`.
- **RMD-1 přes cache v poolu:** `RMDT A` OK, `RMDT S` 16 součtů řad (1 MB přes 164 KB cache) shodných s obrazem
  `/RMD/RMD40.BIN` staženým po vypnutí karty.
- **Web:** stránka Cards s Add a card (dialog, RPD-1: „takes 8 KB, the cache keeps about 156 KB“), Remove, sbalené
  vypnuté karty. Rack na Overview nejdřív jen s běžícími kartami; Martin chce vypnuté vidět zašedlé (zmizí až
  odebrané), vráceno.
- **Otevřené:** po prvním nahrání nového firmwaru (picotool, `dpi keep`) CP/M visel v `DIR D:` (Z80 četl 2Ch a 2Eh
  27 000×/s, PMD32-SD „commands 0“). Po resetu SAPI v pořádku; `dpi restart` a další nahrání firmwaru s CP/M na
  promptu to už nezopakovaly. Nevím, jestli souvisí s novým firmwarem; hlídá noční test.

## 2026-10-19 odpoledne: dva kusy karet (DPI-1)

- **Martinova konfigurace (po jednom kusu)** po nahrání beze změny: boot karet, `DIR D:`, `RMDT A`. Stavy karet
  se berou z poolu: statická RAM 273 KB, cache 168 KB.
- **`card add` bez báze** dal druhým kusům volné porty: DPP-1 30h, ZRD-1V 64h, RMD-1 68h, DSM-1V 18h (10h–17h je
  fyzická DSM-1V v `[bench]`), IDE-1 80h (60h–7Fh zabírá rám a vypnuté karty). Po `dpi restart` vytvořené obrazy
  `RD2.BIN` 4 MB (1,8 s), `RMD68.BIN` 1 MB, `SAPI_HDD2.IMG` 128 MB (1,1 s); cache 160 KB.
- **Ze Z80 (MBASIC, COM17 115200):**

  | Kus | Zkouška | Výsledek |
  |---|---|---|
  | DPP-1 #2 30h | CW 80h, A5h na 30h, 5Ah na 31h, čtení zpět | 165, 90 |
  | ZRD-1V #2 64h | adresa 0, zápis 123 a 45, adresa 0, dvě čtení | 123, 45 |
  | RMD-1 #2 68h | řada 0, adresa 0, zápis 77 a 88, adresa 0, 6Bh, dvě čtení | 77, 88 |
  | DSM-1V #2 18h | stav, znak na 1Ah | TBRE 1, „2 B sent“ |
  | IDE-1 #2 80h | stav disku přes 8255 (PC = CS1 + reg 7, DIOR) | 50h |
  | první kusy | `DIR D:` (PMD32-SD na DPP-1), `RMDT A` (RMD-1 40h) | v pořádku |

- **Rack na webu** ukazuje druhé kusy se svými porty, vypnuté zašedle. `card remove dpp #2`, `DSM-1V #2`,
  `card.zrd.2`, `rmd#2`, `IDE-1 #2` vrátí `DPI.INI` do původní podoby (prázdné řádky před odebranou sekcí se
  nově nechají na to, co následuje). Martinův `DPI.INI` vrácen.
- Na SD zůstaly testovací obrazy `/RAMDISK/RD2.BIN`, `/RMD/RMD68.BIN`, `/IDE/SAPI_HDD2.IMG` (smazané 2026-10-19
  v noci, Martin).

## 2026-10-19 odpoledne: studený start (DPI zapnutá spolu se SAPI)

Problém (jako u Unicardu): po zapnutí SAPI běží ECMON dřív, než DPI naběhne (SD, konfigurace, karty asi 1,2 s).
BIOS nastaví 8255 PMD32-SD do prázdna a `DIR D:` pak visí (Z80 čte 2Ch a 2Eh, 8255 v CW 9Bh). /RTL reset nedrží
(jen krátký /RES asi 20 ms po hraně), takže nestačí ani čekat na /RES.

Řešení (Martin souhlasil): při zapnutí DPI drží RDY (WAIT) od začátku `main()`, dokud karty neběží, pak jednou
resetuje SAPI. Zapnutí se pozná podle značky v POWMAN scratch 0 (bity CHIP_RESET hlásí POR i po nahrání firmwaru
picotoolem; první verze to tak brala a SAPI zastavila a resetovala při každém nahrání).

- **`dpi restart cold` pod Saleae** (`/RES` 0, RDY 1, /M1 13, 2 MS/s): RDY v L 1,242 s od začátku startu DPI,
  během něj jediná sestupná hrana /M1 (fetch, ve kterém WAIT Z80 zastavil); po uvolnění první /M1 do 1 µs; /RES
  6 ms po uvolnění, 6 µs dlouhý. ECMON potom sám nabootoval CP/M, `DIR D:` v pořádku. Log: „cold start: SAPI held
  in WAIT 1242 ms until the cards ran, then reset“.
- **Nahrání firmwaru** (`dpi keep`, picotool) dvakrát: první ještě studený (značka chyběla), druhý teplý, bez WAIT
  a bez resetu SAPI.
- **Skutečné zapnutí (večer, Martin, DPI bez kabelu USB, napájená jen ze SAPI;** `python tools/power_on_capture.py`,
  časy od náběhu napájení = vzestupná hrana RDY):
  - 0–1,07 ms /RES plave a kmitá, Z80 přitom stihne 123 /M1 (náhodný kód před power-on resetem, jako 15. 10.,
    na DPI nezávisí);
  - **power-on reset 1,1–289,1 ms** (MCP100);
  - **DPI stáhne RDY (WAIT) už za 70,2 ms**, tedy 219 ms před koncem power-on resetu. Z80 po resetu udělá jediný
    fetch (289,1 ms) a stojí;
  - WAIT 1303 ms (do 1372,9 ms), první /M1 po uvolnění za 2,5 µs, **/RES od DPI 6,0 ms po uvolnění**;
  - log: „cold start: SAPI held in WAIT 1302 ms until the cards ran, then reset“.
  - Na AND-1V: ECMON po resetu od DPI sám zavedl naposledy zvolenou variantu (FDC-1, Martin ji předtím zkoušel),
    menu nebylo. Podpis ECMONu v RAM nejspíš přežil vypnutí jako 15. 10., Z80 před resetem od DPI nic nezapsal. Pak volba
    3, /RTL a `DIR D:` v pořádku.
  - Z80 tedy mezi power-on resetem a resetem od DPI nevykoná nic. Vyhodnocení ve skriptu opraveno (dřív bralo
    za WAIT i dobu, kdy bylo SAPI vypnuté).
- **Zbývá:** S kabelem USB zůstává Pico napájené a studený start nenastane; tehdy je otázka, jestli DPI stihne
  zachytit nastavení 8255 od ECMON (dnes ráno CW 9Bh po vypnutí a zapnutí SAPI).

## 2026-10-19 večer: FDC-1 a MFC-1A s DMA (DPI-1)

Podrobně v `docs/karty/fdc1.md`. ECMON z ZRMD-1, COM17 115200, obrazy 8" SS SD v `/FDC`:
- **FDC-1, varianta 0 (FDC8):** `DIR C:` (Peřina), `DIR B:`, `PIP B:NS.COM=A:MBASIC.COM[V]` a FORM6.COM: bez
  chyby, NS.COM vytažený z obrazu shodný s MBASIC. 346 sektorů přečteno, 226 zapsáno, sběrnice nejvýš 473 µs.
- **FORM6** se nejdřív zastavil: SENSE INTERRUPT STATUS vrátil zbylé hlášení „jednotka 1 připravena“ (z resetu při
  startu DPI) a program čekal na zhasnutí bitu D3 v MSR po RECALIBRATE jednotky 3. Opraveno: hlášení jen po resetu
  8272 od programu. Pak „O.K.“, celý obraz E5h.
- **MFC-1A, varianta 2 (MFC8):** po opravě RET v ZRMD-1 (583Dh `0E` → `C9`, záloha `/ZRMD/V2PRED.BIN`) boot, `DIR`,
  `ERA`, `PIP ...[V]` v pořádku, registr 0Fh = 40h.
- `card add MFC-1A` k běžící (vypnuté) FDC-1 nejdřív odmítl port 04h; teď porty karty, která je v `DPI.INI` vypnutá
  nebo odebraná, přidání nezablokují (jen upozornění).

## 2026-10-19 večer: zapnutí SAPI s DPI na USB, menu ECMONu

- **Co se dělo:** po vypnutí a zapnutí SAPI ECMON zavedl jinou variantu, než byla naposledy zvolená (3 → 1, 3 → 2),
  nebo se zasekl. Příčina je v ECMONu (`ECMONM.MAC`, `COLD`): když najde podpis AA 55 00 na F792h (`CHECK`), zavede
  bez kontroly variantu z 003Bh. Po krátkém vypnutí podpis v RAM přežije, bajt volby se ale rozpadne. Varianta bez
  svého řadiče (RPD-1, MFC-1A) pak visí. Reset bez vypnutí vždy zavedl správně 3.
- **Řešení (Martin navrhl smazat paměť bus masterem):** `[bus] ecmon_menu=1` (výchozí, jen DPI-1).
  - **DPI na USB:** monitor sběrnice pozná zapnutí SAPI (strobe po nejméně 100 ms „všechny v L“ ožijí), hned stáhne
    RDY přepnutím výstupu GP18 (pad override, PIO pin dál vlastní). Až SAPI 200 ms běží, pustí WAIT a bus masterem
    zapíše 00 00 00 na F792h. ECMON se mezitím kopíruje na F000h (asi 20 ms), podpis čte až potom a ukáže menu.
    Reset navíc není potřeba, karty běží.
  - **Studený start** (DPI bez USB): po uvolnění WAIT stejné smazání podpisu, pak reset jako dosud.
  - V režimu RAM-1V (`[card.ram1v]`) zapíše do své paměti (`bm_mem_write`). DPI-1L to neumí (bez bus masteru do paměti).
- **Ověření (USB zapojené, Saleae, `power_on_capture.py`, vypnuto 7,3 s):** RDY v L **0,4 ms** po náběhu napájení,
  power-on reset 0,9–288,6 ms, Z80 pak jediný fetch a stojí, WAIT uvolněn v 489,9 ms. Log dvakrát: „SAPI switched
  on: held in WAIT 490 ms; ECMON menu: signature cleared“. Pak volba 3 a `DIR D:` v pořádku.
- **Bez USB (studený start, vypnuto 4,7 s):** RDY v L 70,6 ms po náběhu, power-on reset 0,9–288,9 ms, WAIT 1287 ms,
  reset od DPI 6,1 ms po uvolnění. Log: „cold start: SAPI held in WAIT 1287 ms until the cards ran, then reset; ECMON
  menu: signature cleared“. Na AND-1V menu „Zadej 0-3:“ (Martin potvrdil i po obou zapnutích s USB), F792h–F794h =
  00 00 00.
- `power_on_capture.py` teď najde zapnutí i v záznamu, který začal se zapnutým SAPI (poslední L na RDY delší než 1 s).
- Pozor: kratší vypnutí než asi 1,5 s DPI nepozná (/IOR a /IOW drží pull-upy 1,2–1,7 s), pak se nic nemaže.

## 2026-10-19 večer: monitory J. Bíby z PicoROM, boot z diskety FDC-1 a MFC-1A

Podrobně v `docs/karty/fdc1.md`. C: = emulovaná RMD-1 (nový obraz `/RMD/RMDJB.BIN`, ZRMD-1 autora nedotčená).
- **MON130711 + FDC-1** (`rom.py jb-fdc`, A: `F1RMD.IMG`): boot do `A>`, DIR A:, B:, D:, STAT C: (1020K), PIPU [V] na
  C: a na A:, ERA. Prvních 145 pokusů o DMA po resetu odmítl bus master („SAPI off or in reset“: „běží“ až 200 ms po
  /RES), monitor je zopakoval. Opraveno: `take_bus` na „SAPI běží“ počká nejvýš 300 ms; pak 0 chyb. Doba držení
  sběrnice se teď měří až od `bm_begin` (dřív v ní bylo i čekání).
- **MON281211 + MFC-1A** (`rom.py jb-mfc`, A: `Z6PROGR.IMG`, B: `Z5ZDROJ.IMG`): boot, DIR A:, B:, C:, PIPU [V] z C: na
  A: a zpět, ERA, STAT: 0 chyb, sběrnice nejvýš 401 µs.
- Zpět ECMON (`rom.py ecmon`), původní `DPI.INI`, volba 3, `DIR D:` v pořádku, konzole AND-1V.

## 2026-10-19 v noci: ZRMD-1 venku (superkapacitor), Prince of Persia z emulovaného RAM disku

- **Před vytažením ZRMD-1:** hodiny 72421 (bus master, `bus in 70`–`7C`) 22:47:02 proti NTP 22:47:03,9 (rozdíl do
  1 s, čtení 13 registrů trvá asi sekundu). Celá karta 4 MB dvakrát `ramdisk save`: `/ZRMD/NOC1019.BIN` (vzor pro
  ráno) a `/RAMDISK/RD60N.BIN` (obraz emulace), obě CRC32 `7B7C5578`, 10,1 s.
- Martin ZRMD-1 vytáhl (test superkapacitoru: data i hodiny přes noc bez napájení). `DPI.INI`: `[card.zrd]
  type=ZRMD-1 image=/RAMDISK/RD60N.BIN enable=1`, `[card.rtc] enable=1`, ZRMD-1 pryč z `[bench]`. Zapnutí: menu
  ECMONu, volba 3, `DIR A:` a `DIR D:` v pořádku.
- **Ráno 20. 10. (ZRMD-1 asi 9,7 h bez napájení, vrácena ~08:35):** `ramdisk verify /ZRMD/NOC1019.BIN`: 4 194 304 B,
  **0 rozdílů** (10,7 s). Hodiny 72421 (`bench check`) 08:40:52 = NTP 08:40:52. **Superkapacitor drží data i hodiny.**
  Předtím vrácený původní `DPI.INI` (emulovaná ZRD-1V a RTC vypnuté, ZRMD-1 zpět v `[bench]`), Z80 mezitím porty
  60h–7Fh nečetl.
- **MPH-1V** do volného slotu. Po něm SAPI stálo (Z80 ve WAIT: `no /HLDA`, `bench check` vše ✗, Z80 bez cyklů).
  Nejspíš zasunutí za chodu; po vypnutí a zapnutí `bench check` vše ✓ (MPH-1V STATUS 53h: E0).
- **Prince of Persia** (`SAPI-Prince-of-Persia/build/ramdisk.bin` ze 14:28 = `ramdisk.hex` bajt po bajtu, CRC32
  `B6A6D02F`) jako obraz emulované **ZRD-1V** (`/RAMDISK/POP1019.BIN`), Martin hrál (TURBO 4 MHz, CGA-1V, MPH-1V):
  - 2 720 135 čtení a 403 957 zápisů Z80, cache plná (44 bloků), 4884 bloků načteno, z toho 4250 dopředu (87 %);
  - Z80 čekal 676×, celkem 1,99 s, nejdéle 8,3 ms; 83 bloků zapsáno zpět; halda nejvýš 1480 B;
  - **SD karta 4× odmítla zápis bloku** (545–664 s, „Block Write not accepted. Response token: 0xeb, status bits:
    101“ = chyba CRC dat na SPI 24 MHz). Pokaždé obnova karty (27 µs), soubory opravené, zápis zopakovaný, nic
    neztraceno. Při CP/M ani testech RAM disku dosud nebylo. Podezření: rušení při zátěži hrou (4 MHz, CGA-1V,
    MPH-1V). Noční test to porovná: POP v úvodní smyčce při 24 a 12 MHz. **Nebylo to rušení:** zápis Z80 do bloku
    během jeho odesílání na SD (2026-10-20 ráno níže).

## 2026-10-20 po půlnoci: noční test se po 35 min zasekl (livelock zámku), oprava, MCP na DPI

- **Příznak (23:50):** konzole na COM8 vracela prázdno, `DIR D:` nedoběhl, web neodpovídal, DPI odpovídalo jen na ping.
  COM8 zmizel z Windows a po resetu DPI se už nevrátil („Device Descriptor Request Failed“, chce asi přepojit
  kabel; bez práv správce to nejde obnovit).
- **Debug Probe (SWD, `openocd` + `arm-none-eabi-gdb`, ELF běžící verze 62a9fdc přeložený vedle):** obě jádra
  opakovaně na stejném místě. Jádro 0 v přerušení časovače PMD32 (`pmd32.c tick`) uvnitř `__atomic_test_and_set`
  (smyčka LDREXB/STREXB) nad hlavní smyčkou, která držela zámek DPP-1 (`warm.c` ukládal 8255, `i8255_save`).
  Jádro 1 v `dpp_read` čekalo na tentýž zámek, `ticks_locked` 2773.
- **Příčina:** `dpi_lock` se točil přímo na test-and-set, takže čekající jádro 1 do bajtu zámku pořád zapisovalo
  (STREXB) a každým zápisem zrušilo výhradní rezervaci jádra 0. Jeho STREXB pak nikdy neprošel, ač tick zámek jen
  zkoušel. Přerušení tak neskončilo a hlavní smyčka pod ním zámek nepustila. Stačí, aby tick přišel, zatímco hlavní
  smyčka drží zámek DPP-1, a Z80 právě četl port DPP-1. Chyba od 2026-10-19 ráno (PMD32 v přerušení).
- **Oprava (`6a4bd20`):** zámek test and test-and-set (čekající jen čte, zápis zkusí, až vidí 0), tick přes
  `dpi_trylock`. Nahráno přes SWD (`openocd program ... verify reset`), protože COM8 chybí.
- **MCP na DPI** (firmware s opravou): `initialize`, notifikace 202, `tools/list` 18 nástrojů, `show dpi`,
  `screen` (text AND-1V i s lištou `sapimem say`), `log`, GET 405. Funguje.
- **Noční test znovu od 00:04** bez COM8: konzole DPI přes web (`POST /api/v1/cmd`, skript `webcon.py`), reset SAPI
  `rtl` přes web a volba ECMONu přes COM17. Místo uložení 64 KB fyzické ZRMD-1 (emulovaný disk se ukládá jen celý)
  `ramdisk flush`; NMI z `/DPITEST/NMI50.BIN` (`bus load`, `bus go`).

## 2026-10-20 v noci: fáze A nočního testu (00:04–03:00) a dvě zaseknutí na IDE-1

- **Výsledek:** 220 kol: kopie s porovnáním 219/0, `DIR D:` 219/0, XMODEM 54 dobře / 1 špatně, `bus poke` 130/0,
  `ramdisk flush` 131/0, NMI 131/0, `bench check` 131/0. DPI bez restartu, watchdog, přetečení a ztracené cykly 0,
  chyby SD 0, halda nejvýš 5284 B. Livelock zámku už nepřišel.
- **Dvě zaseknutí CP/M** (01:16 kolo 94 `PIP C:NS.COM=A:MBASIC.COM[V]`; 02:3x kolo 188 XMODEM do C:, stál na paketu 76
  ze 128). Obě při zápisu na C: (emulovaná IDE-1, ECBIHD). Z80 jen četl status (`OUT 5Ah 0F/4F/00`, `IN 58h`,
  29 000× za s). Podle listingu `SAPI-karty/ZRMD-1/SRC/build/ECBIHDC.PRN` (adresy sedí) je to `I_WT_NO_BUSY`
  na E7B1h, tedy čekání na konec BSY bez časového limitu. V druhém případě o 2 s později (záznam `bus trace`) už BIOS
  pokračoval ve `WR_HDD` se statusem 58h (DRQ zbylé z předchozího přenosu), BSY tedy nakonec skončilo samo nebo
  po příkazech diagnostiky. Stav IDE (`cards` v režimu expert) se nezapsal a restartem DPI ve fázi B se ztratil.
  Noc 18./19. 10. se zasekávala jinde (čekání na konzoli DSM-1V, F33Fh), tohle je nové.
- **Diagnostika (jen přeloženo):** `ide_disk.c` měří, jak dlouho úloha sektoru čekala na hlavní smyčku
  (`a job waited up to … us`), `cards` v režimu expert ukáže čekající úlohu, `xfer`, bajt a zbývající sektory,
  a když je BSY bez úlohy (nic by ho neshodilo), zapíše to jednou do LOG.TXT. Noční skript při zaseknutí napřed
  uloží `cards` (expert).

## 2026-10-20 ráno: fáze B a C (Prince of Persia 03:01–07:31) a příčina chyb CRC při zápisu na SD

- **Prince of Persia** z emulované ZRD-1V (`/RAMDISK/POP1019.BIN`, kopie obrazu), hra sama v úvodní smyčce, SAPI
  4 MHz, CGA-1V. Každých 5 minut stav přes web.

| Fáze | SPI | Čtení Z80 | Zápisy Z80 | Chyby SD | Obnovy | Nepovedené čtení / zápis bloku | Z80 čekal |
|---|---|---|---|---|---|---|---|
| B 03:01–05:16 | 24 MHz | 95,3 mil. | 15,6 mil. | 136 | 356 | 15 / 121 | 30 255×, 93 s |
| C 05:16–07:31 | 12 MHz | 94,7 mil. | 15,6 mil. | 141 | 290 | 34 / 107 | 28 600×, 163 s |

- Všechny chyby „RAM disk write“, ovladač: „Block Write not accepted. Response token: 0xeb, status bits: 101“
  (karta odmítla datový blok kvůli CRC). **Na 12 MHz stejně jako na 24 MHz**, rychlost SPI ani rušení to tedy nejsou.
  Nejdelší čekání Z80 na 12 MHz 1,1 s (obnovy karty), halda nejvýš 5284 B.
- **Příčina (kód):** `ramdisk.c write_back` posílal blok na SD přímo ze stránky cache, která zůstává v mapě, a jádro 1
  do ní dál zapisuje zápisy Z80. Ovladač (`lib/no-OS-FatFS/src/sd_driver/SPI/sd_card_spi.c`, kolem ř. 990) spouští
  DMA bloku a **během něj počítá CRC16 z téhož bufferu**. Zápis Z80 do bloku v tom okně (stovky µs) dá jiné CRC, než
  jaká data odešla. Hra zapisuje stále do týchž bloků, CP/M a testy RAM disku skoro ne, proto se to ukázalo až u ní.
  Opakovaný zápis pak prošel, data se neztratila. Ztratit se ale mohla při vyhození bloku z cache (`load`): když
  zápis selhal, blok se zahodil.
- **Oprava (`cda0017`):**
  - `ramdisk.c`: změněný blok se zapisuje z kopie (`bounce`, 4 KB z poolu, jen když je zapisovatelný RAM disk; cache
    o 1 blok menší). Číslo generace se čte před kopií, zápis Z80 během kopírování se zapíše znovu později.
  - `ramdisk.c load`: když zápis vyhazovaného bloku selže, blok zůstane v cache a nový se načte později.
  - `rpd1.c`: stopa (3328 B) se zapisuje z kopie z poolu (jen se zapnutou RPD-1), stejné riziko.
  - IDE-1 už zapisovalo z kopie (`tmp` pod zámkem). FDC-1/MFC-1A, PMD32 a Repository mají buffery jádra 0.
- **SPI zůstává na 24 MHz** (25 MHz nastaveno).
- **Ověřeno 2026-10-20 8:50–9:50:** ZRMD-1 venku, MPH-1V zpět v rámu, PoP z emulované ZRD-1V (nová kopie obrazu
  `/RAMDISK/POP1020.BIN`), SPI 24 MHz, 60 min. Z80 41,9 mil. čtení a 6,8 mil. zápisů, 1570 bloků zapsaných na SD,
  **chyby SD 0, obnovy 0, nepovedené čtení / zápis 0 / 0** (fáze B dala při stejném provozu asi 60 chyb za hodinu,
  první už v 5. minutě). Nejdelší čekání Z80 na blok 16 ms (fáze C 1,1 s), nejdelší průchod hlavní smyčkou 101 ms.
  Halda nejvýš 3864 B z 36 632 B, cache 42 stránek (o 1 méně kvůli kopii).

## 2026-10-20 dopoledne: zápis RAM disku na SD 4 s od první změny, počítadlo zápisů na kartu

- Martin: RAM disk zapisuje pořád do týchž bloků, neopotřebuje SD kartu? Ztráta do 5 s při vypnutí je v pořádku.
- **Změna:**
  - Blok jde na SD `write_delay_ms` (výchozí 4000, `DPI.INI`) po **první** změně. Dřív 0,5 s po **posledním** zápisu,
    takže blok, do kterého Z80 psal pořád, šel na SD až při vyhození.
  - `f_sync` (položka adresáře) nejvýš jednou za `write_delay_ms`, dřív po každém bloku.
  - Počítadla: `ramdisk` řádek `written` (zápisy podle důvodu), `sd` řádek `written` (sektory od startu a celkem
    pro kartu, `/DPI/SDWEAR.TXT`; `docs/funkce/sd.md`).
- **PoP stejně jako ráno** (čerstvý obraz `/RAMDISK/POP1020B.BIN`, ZRD-1V 60h, SPI 24 MHz), 14 min (10:15–10:29,
  zkráceno, Martin chtěl pokračovat):

| | ráno, 0,5 s od posledního zápisu (14 min) | 4 s od první změny (14 min) |
|---|---|---|
| Zápisy Z80 | 1,62 mil. | 1,60 mil. |
| Bloky na SD | 366 | 392: 138 po prodlevě, 254 vyhozením |
| `f_sync` | po každém bloku po prodlevě | 125 |
| Chyby SD | 0 | 0 |
| Na SD celkem (`sd`) | – | 1655 KB, asi 7 MB/h |

- **Výsledek:** ztráta při vypnutí je teď omezená (nejvýš ~4 s), množství zápisů se ale nezměnilo. U PoP je většina
  zápisů vyhození změněného bloku: pracovní záběr hry je větší než cache (42 bloků). Další krok v `docs/plan.md`
  bod 8 (při vyhazování přednost nezměněným blokům).
- Odhad opotřebení (`docs/funkce/sd.md`): 7 MB/h je i s velkým zesílením zápisu levné karty na roky nepřetržité hry.

## 2026-10-20 odpoledne: cache RAM disku, přednost nezměněným blokům (plán bod 8)

- PoP má port 60h napevno a tam je fyzická ZRMD-1, proto zátěž podobná PoP: `tests/z80/zrdload.asm` na druhé emulované
  ZRD-1V na 64h (`[card.zrd.2]`, jen na test). Proud čtení 1 MB po stránkách a po každých 4 stránkách 192 B do jednoho
  z 32 „horkých“ bloků (4 KB čteno na 768 B zapsaných). Cache 42 bloků jako při PoP, prodleva zápisu 4 s.
- Přepínač `ramdisk evict lru | clean N` (expert): `clean N` vyhodí nezměněný blok místo staršího změněného, když je
  mezi nejstaršími 1/N cache. Fáze po 3 min, za běhu přepínáno (rozdíly počítadel):

| Strategie | Bloky na SD | Načtení ze SD | Z80 čekal | Čekání na 1 mil. čtení |
|---|---|---|---|---|
| LRU (3×) | 20 310–20 330 | 27 350–27 380 | 679–682×, 5,2 s | 33 |
| nezměněné napřed, 1/4 (2×) | 13 900–14 000 (−32 %) | 20 800 | 1 280–1 330×, 8,8–9,5 s | 63–66 |
| nezměněné napřed, 1/8 | 18 640 | 25 310 | 1 876×, 14,2 s | 95 |
| nezměněné napřed, 1/16 | 20 040 | 26 980 | 684×, 7,6 s | 33 |
| nezměněné napřed, 1/32 | 20 030 | 26 970 | 682×, 7,6 s | 33 |

- Tahle zátěž ale PoP neodpovídá (Martin): PoP zapisuje jen buffery pozadí (`DAT_PEEL`, 2 × 4 KB, každý snímek,
  SAPI-Prince-of-Persia `docs/port.md`), CP/M hlavně adresář. Tady bylo změněných 32 ze 42 bloků a strategie
  vyhazovala horké bloky, které se právě zapsaly po prodlevě (tedy „nezměněné“).
- **Zátěž jako PoP** (`zrdload.asm` přepsaný na „snímky“: přečíst F celých bloků proudu přes 1 MB, pak přepsat
  2 celé bloky; `--equ FR=… --equ HOT=2`), fáze po 2 min, každá 2×, výsledky obou opakování skoro shodné:

| Snímek | LRU: bloky na SD (vyhozením) | LRU: Z80 čekal | Nezměněné napřed 1/4: bloky na SD | Čekal |
|---|---|---|---|---|
| 12 bloků čtení | 56 (0) | 14×, 38 ms | 55 (0) | 14×, 39 ms |
| 30 bloků | 52 (0) | 16×, 44 ms | 54 (0) | 15×, 42 ms |
| 48 bloků (víc než cache) | 170 (170) | 101×, 244 ms | **56 (0)** | **44×, 111 ms** |

- **Výsledek:** když se snímek do cache vejde, jsou obě strategie stejné (na SD jen zápisy po prodlevě 4 s). Když ne,
  LRU vyhazuje horké buffery a zase je načítá; „nezměněné napřed“ je udrží: o 67 % méně zápisů a o 55 % méně čekání,
  propustnost stejná. **Výchozí je od teď „nezměněné napřed“ (nejstarší čtvrtina)**, `ramdisk evict lru` vrátí LRU.
  Ověřit na skutečném PoP, až bude ZRMD-1 venku.

## 2026-10-20 večer: lehký debugger (plán bod 7, `docs/funkce/debug.md`)

- **Etapa 1** (zastavení NMI, registry, pokračování): CP/M na `A>` stojí na F33Fh (`IN A,(11h)` BIOSu), IFF2 = 0
  (CP/M SAPI přerušení nepoužívá, Martin). Obsluha 72 B na 0066h, proměnné a registry 00B6h–00D1h. Čítač na
  9000h: `set HL 0`, po `go` jede od nuly. MCP `debug` v novém sezení Claude Code: `set IY 1234` a zpět.
- **Etapa 2** (body přerušení RST 30h, kroky) na `tests/z80/dbgstep.asm` přes MCP: zastavení na bodu 901Fh se
  zásobníkem 9008h, kroky přes `RET NZ` nesplněný, `RET`, `DJNZ` (B 2 → 1), `JP (HL)`, `JR Z` přes HALT, `over`
  přes CALL (s bodem v podprogramu zastaví na bodu, bez něj za CALL), pokračování z bodu. Po `clear all`
  0030h–0037h nuly, program beze změny.
- Hlídání bodu: 2 bajty 0036h bus masterem každých 10 ms, `bus peek` 4 bajty drží sběrnici asi 30 µs, tedy
  asi 0,3 % času Z80, jen když jsou body nastavené.
- **Chyba a oprava:** při resetu SAPI s nastaveným bodem DPI body zapomněla, ale bajty (smyčka na 0030h, F7h na
  bodu) v paměti zůstaly: zápis v okamžiku resetu neprošel. Teď je vrací až 300 ms poté, co SAPI zase běží
  (a jen kde ještě jsou). Ověřeno resetem s bodem na 9012h a bootem CP/M.
- Web s CP/M: klik na řádek F33Fh nastavil bod, tři kroky (`IN`, `RLA`, `JP NC` zpět na bod), Clear all, Go on.
- Pozor při zkouškách: `DIR` poslaný do COM17 najednou (bez mezer mezi znaky) CP/M přijal jako `DR`, se 50 ms
  mezi znaky v pořádku. Konzole CP/M na DSM-1V potřebuje pomalé psaní (`cpm_run.py --pace`), s debuggerem to
  nesouvisí.
- Host test kroků: `tests/host/z80next_test.c` (MSVC): 1782 délek proti `z80dis` webu a 32 případů skoků, 0 chyb.

## 2026-10-20 večer: systémy ZPS-4 s emulovanou RMD-1 (s Martinem u klávesnice)

- Peřina CP/M 2.2/P 62K (MOR62Z, RPD-1), ELIS v7.01 61K (RPD-1) a Peřina pro FDC-1 (MOR62ZF) na JPR-1V
  s PicoROM: všechny se zavedly a RAM disk RMD-1 256 KB (40h) inicializovaly a používaly bez chyby. Podrobně
  `docs/karty/rmd1.md`, „Systémy ZPS-4“.
- RPD-1: 2 a 3 přeskočené bajty (Z80 četl pozdě) při zavádění monitorem; kopie ELIS z A: na C: přesto shodná
  (974 záznamů). FDC-1: 176 sektorů přes DMA, sběrnice nejvýš 343 µs.
- Na konci zpět ECMON (`rom.py ecmon`), Martinův `DPI.INI` (`/DPI/ZPS/DPI_ORIG.INI`), CP/M ze ZRMD-1.

## 2026-10-20 večer: regrese DPI-1L s firmwarem po 0.3.0

DPI-1L zpět v rámu místo DPI-1 (Martin), firmware z 20. 10. (web česky, debugger jen DPI-1) přes `load.py`
s `dpi keep`. Na DPI-1L poprvé naostro: PMD32-SD v přerušení časovače, RAM podle karet, zápis RAM disku z kopie,
cache „nezměněné napřed“, studený start, MCP. Konzole CP/M na COM17 (**115200 Bd**: výchozích 9600 v `load.py`
dalo nesmyslné znaky; výchozí hodnota nástrojů teď 115200).

| Zkouška | Výsledek |
|---|---|
| `mem` po nahrání | halda nejvýš 2432 B z 35 200 B, cache 48 stránek (192 KB), karty jen svoje (RPD-1 11,5 KB, TCP linky 8,4 KB) |
| bus master ZRMD-1: `ramdisk save` 4 MB, `verify` | 9261 ms (18. 10. 9,1 s), držení nejvýš 500 µs; 0 rozdílů |
| 40 KB náhodných dat: SD → A: (ZRMD-1) → B:, C: (IDE-1) → E: (PMD32-SD, prázdný zkušební obraz) → SD | kopie z B:, C:, E: shodné |
| souběh: `ramdisk save` (4 MB) a `bench check` během tří `PIP E:…[V]` | 3 kopie shodné, žádné „R/W err!“, záloha 12,4 s, Z80 čekal na hlavní smyčku nejvýš 61 ms |
| RPD-1 (ECMON 1): `PIP B:` 40 KB a `DPI PUT` zpět | shodné; 332 sektorů zapsáno, 0 přeskočených bajtů, 0 pozdních zápisů |
| RMD-1 1 MB (zkušební obraz `/RMD/RMDREG.BIN`): `RMDT A`, `W`, `S` | přenosy OK; 0 vadných bajtů; součty 16× 8000h = výpočet z obrazu na PC |
| DSP-1 X2: `DOPCP` a `DOCPMP` (XMODEM, TCP 2325), 20 KB textu | shodné, 25,7 s a 32,7 s (17. 10. 27 s a 33 s) |
| tiskárna: `PIP LST:=T20.TXT`, TCP 9100 | 20 032 B shodných, úloha v `/PRINT` stejně dlouhá |
| 10× reset (ECMON 3 a 1 střídavě) | 10/10 `A>`, `DIR D:` čte |
| 2× nahrání firmwaru za běhu CP/M (`dpi keep`) | CP/M běží dál (RPD-1 B:, PMD32-SD D:, IDE-1 B:, E:) |
| web, `/api/v1/mem`, `/api/v1/debug`, MCP | nová stránka (gzip 55 843 B), mem 501 a debug „jen DPI-1“, MCP „DPI-1L for SAPI-1“, 12 nástrojů |
| studený start (DPI-1L bez USB, SAPI vypnuto a zapnuto) | log: „SAPI held in WAIT 1234 ms until the cards ran, then reset; ECMON menu: no bus master into the memory (DPI-1L)“ |

- Po zapnutí ECMON napoprvé zavedl nefunkční BIOS (rozpadlá volba z 003Bh, podpis F792h přežil): na DPI-1L
  očekávané, mazání podpisu umí jen DPI-1 (`[bus] ecmon_menu`). Volba 3 a reset: CP/M z IDE BIOSu běží.
- Zápis na Martinův E: (`1618_1.8SD`) se nevešel (27K volno, CP/M „DISK WRITE ERROR“); rozpracovaný `T40.$$$`
  smazán, obsah logicky beze změny. Test pak na prázdném `REGTEST.8SD` (`disk mount pmd B`, potom zpět).
- `PIP C:` na RPD-1 B (obraz chráněný proti zápisu) skončil „Bdos Err On C: Bad Sector“, obraz netknutý (datum).
- Záloha ZRMD-1 před testy `/ZRMD/REG1020.BIN` (CRC32 7B7C5578) na SD DPI-1L zůstala, testovací soubory smazané,
  `DPI.INI` DPI-1L vrácený.

## 2026-10-20 21:06: verze 0.4.0

- Číslo verze 0.3.0 → **0.4.0** (`firmware/CMakeLists.txt`, `common/repo.h`; změn od 0.3.0 hodně, README tabulka
  verzí). Kód stejný jako při regresi DPI-1L výše, jen číslo.
- DPI-1L: `load.py firmware` s `dpi keep`, `dpi` „DPI-1L firmware v0.4.0“, Repository `repo 05` „DPI-1L v0.4.0“
  + 0Dh (14 B), `repo 06` `00 04 44 01`. DPI-1 je venku (není na USB), 0.4.0 dostane po návratu do rámu.

## 2026-10-20 21:16: vydání 0.4.0, jméno DPI-1L, SAPIemu

- Tag `v0.4.0` (anotovaný, na commitu 6460872) a vydání na GitHubu „DPI firmware 0.4.0“ s `dpi-0.4.0-DPI-1L.uf2`
  (1 598 464 B), `dpi-0.4.0-DPI-1.uf2` (1 751 040 B) a `SHA256SUMS.txt`; v binárkách text REV `DPI-1L v0.4.0`
  a `DPI-1 v0.4.0`. Přeloženo z čistého stromu (ninja: nic k překladu).
- DPI-1L: `DPI.INI` dostal `[web] name=dpi1l` (Martin), `dpi restart`: `dpi1l.local` → 192.168.1.184, status host
  `dpi1l`. Předchozí soubor `/DPI/DPI.BAK`.
- SAPIemu (`src/cards/dpi1l.cpp`): emulovaná DPI-1L odpovídá jako 0.4.0 (REV „DPI-1L v0.4.0“ + 0Dh, REVD
  `00 04 44 01`), `test_dpi1l` upravený, celá debug sada 58/58; lokální commit 99af996, push na pokyn Martina.

## 2026-10-20 21:30: dva kusy karet a `card add/remove` na DPI-1L

- `card add DPP-1|ZRD-1V|RMD-1|IDE-1` přes `POST /api/v1/cmd` (jako tlačítko na webu), bez báze: DPP-1 #2 30h,
  ZRD-1V #2 64h, RMD-1 #2 50h, IDE-1 #2 68h (PMD32 8255 6Ch). Po `dpi restart` vytvořené `SAPI_HDD2.IMG` 128 MB
  (1,1 s), `RD2.BIN` 4 MB (1,8 s), `RMD50.BIN` 1 MB (0,45 s); `mem`: cache 47 stránek (188 KB), halda beze změny.
- Ze Z80 (MBASIC, COM17 115200): DPP-1 #2 165, 90; ZRD-1V #2 123, 45; RMD-1 #2 77, 88; IDE-1 #2 stav disku 50h.
  První kusy: `DIR D:` (PMD32-SD na DPP-1), `RMDT A` (RMD-1 40h) v pořádku.
- Web: stránka Karty s druhými kusy (Vypnout, Odebrat), rám na přehledu se štítky „#2“.
- `card remove card.dpp.2|card.zrd.2|card.rmd.2|card.ide.2`: `DPI.INI` **bajt po bajtu jako před zkouškou**,
  `dpi restart`, CP/M dál běží; testovací obrazy smazané.

## 2026-10-20 21:50: studený start DPI-1L na Saleae

`tools/power_on_capture.py 90` (kanály 0 /RES, 1 RDY, 13 /M1 na DKS-1), DPI-1L bez USB, SAPI zapnuto Martinem:

- /RES plave 1,03 ms po zapnutí (106 náhodných /M1, náběh napájení), pak power-on reset 1,0–290,5 ms.
- **RDY dole (WAIT) 66,5–1320,7 ms = 1254 ms**, DPI-1L ho stáhne dřív, než skončí power-on reset (DPI-1 19. 10.:
  70 ms). Po power-on resetu Z80 stihl 1 fetch (/M1), pak stál ve WAIT.
- Reset od DPI: /RES 20,6 ms po uvolnění WAITu (/RTL). Log DPI-1L: „cold start: SAPI held in WAIT 1254 ms until
  the cards ran, then reset“ = měření. RDY přímo z Pico (open-drain) se chová jako na DPI-1 přes hradlo.

## 2026-10-20 22:00: Prince of Persia na DPI-1L (firmware 0.4.0, plán bod 8)

ZRMD-1 venku, MPH-1V v rámu (`[bench]`), DPI-1L emuluje ZRD-1V na 60h s obrazem `/RAMDISK/POP1020.BIN`
(`SAPI-Prince-of-Persia/build/ramdisk.bin`, CRC32 B6A6D02F) a hodiny na 70h; ECMON 3, `POP`, Martin hrál, pak úvodní
smyčka. Cache 47 bloků (188 KB), prodleva zápisu 4 s, výchozí „nezměněné napřed“ (nejstarší čtvrtina). Po 17 min:

| | DPI-1L 0.4.0 (17 min) | DPI-1 20. 10. ráno, před opravami (fáze B, 2 h 15 min) |
|---|---|---|
| čtení / zápisy Z80 | 20,5 mil. / 2,95 mil. | 95,3 mil. / 15,6 mil. |
| bloky na SD | 432, všechny po prodlevě, 0 vyhozením změněného | (DPI-1 20. 10. 10 min: 253, 154 vyhozením) |
| vyhozeno | 21 642 nezměněných (1085× místo staršího změněného), 0 změněných | LRU |
| chyby SD | 0 | 136 |
| Z80 čekal | 2270×, 6,3 s (0,6 %), nejdéle 5,5 ms | 30 255×, 93 s, nejdéle až 1,1 s |

- **Bod 8 ověřený na skutečné hře:** změněný blok se nevyhodil ani jednou, na SD jdou jen herní buffery jednou
  za 4 s (asi 6,5 MB za hodinu hraní, `sd`: 1858 KB za 17 min). Zápis z kopie: 0 chyb SD. Halda nejvýš 2432 B.
- `DPI.INI` DPI-1L potom vrácený (ZRMD-1 v `[bench]`, emulace ZRD-1V a RTC vypnutá); platí po dalším startu.

## 2026-10-20 22:30: ZRDBENCH na emulované ZRD-1V (DPI-1, firmware 0.4.0, plán bod 10)

DPI-1 v rámu (0.4.0 nahraná, REV `DPI-1 v0.4.0`, REVD `00 04 44 00`), ZRMD-1 venku, emulovaná ZRD-1V na 60h s obrazem
PoP (`/RAMDISK/POPN1020.BIN`), MPH-1V v rámu (stopky). ECMON 3, `ZRDBENCH` přes COM17. Program změřil takt 3,85 MHz,
`LDIR` paměť → paměť 20,43 T místo 21,18, proto přepočteno faktorem 21,18 / 20,43 = 1,037 (paměť nečeká):

| T na bajt | naměřeno | přepočteno | fyzická ZRD-1V 8. 10. | rozdíl |
|---|---|---|---|---|
| `INIR` RAM disk → paměť | 26,69 | 27,7 | 21,14 | +6,5 T (+31 %) |
| `OTIR` paměť → RAM disk | 27,70 | 28,7 | 21,22 | +7,5 T (+35 %) |
| smyčka `IN A,(C)` z 60h | 30,78 | 31,9 | 25,08 | +6,8 T (+27 %) |
| smyčka `LD A,(HL)` / `INC HL` | 25,21 | 26,1 | 26,12 | 0 |
| `LDIR` paměť → CGA-1V / zpět | 22,78 / 21,96 | 23,6 / 22,8 | 23,61 / 22,44 | 0 |

- Emulovaný RAM disk na DPI-1 stojí asi **6,5–7,5 T na bajt** (~1,7 µs při 4 MHz, WAIT, než jádro 1 najde bajt
  v cache). Víc než DPI-1L 15. 10. (~+3 T, 5,99 µs/bajt) a než odhad `docs/casovani.md` (asi 1 čekací takt).
  Příčina a zrychlení viz další dva oddíly (délka kódu jádra 1, ne sběrnice). PoP přesto hraje normálně.

## 2026-10-20 23:45: proč emulovaný RAM disk na DPI-1 čeká déle než na DPI-1L (Saleae, ZRDBENCH)

Saleae 100 MS/s: RDY (1), /IOR (2), /IOW (3), CLK (12) během `ZRDBENCH` (skript `rdy_bench.py`, rozdělení po 50 ms
`rdy_phases.py`). CLK přesně 4,000 MHz.

| | RDY dole (medián) | p90 | strobe | T na bajt |
|---|---|---|---|---|
| `INIR` z 60h | 1820 ns | 1830 ns | 2370 ns | 27,9 |
| `OTIR` do 60h | 2110 ns | 2160 ns | 2620 ns | 29,0 |
| cizí `IN 11h` (DSM-1V) | 90 ns (Z80 nečeká) | | 620 ns | |
| DPI-1L 15. 10., `INIR` | 740 ns | | | 24,0 |

- Čekání je **stálé** (p90 jen o 10 ns nad mediánem) a stejné u `INIR` i u pomalejší smyčky `IN A,(C)`: pevná
  latence od strobu k odpovědi, ne propustnost a ne zámek s jádrem 0 (ten by rozptyloval).
- DMA cesta je rychlá: cizí čtení uvolní tabulka bez jádra 1 za 90 ns.
- `time_us_32()` (APB) v `dpi1_bus_answer` a v zápisové větvi `bus_poll` nahrazen `dpi_cyc()`: medián beze
  změny (zdržení APB jen občas; oprava zůstává kvůli ocasu).
- **Dočasné měření v jádře 1** (čítač cyklů, 250 MHz, průměr přes ZRDBENCH, 175 000 čtení, 66 000 zápisů):

  | úsek | IN | OUT |
  |---|---|---|
  | `dpi1_bus_poll`, které cyklus našlo (kruh, generace, tabulka, statistika) | 132 | 163 |
  | obsluha `rd_read` / `rd_write` (zámek, `slot_of`, blok, `note_block`) | 180 | 196 |
  | `dpi1_bus_answer` (kontroly `win`/`all`, zámek, `waiting()`, `pio_sm_put`) | 125 | 115 |
  | **součet** | **437 = 1,75 µs** | **474 = 1,9 µs** |

  Součet sedí na RDY ze Saleae.
- **Přístupy nejsou drahé:** jádro 0 i jádro 1 (64 opakování, přerušení vypnutá): prázdná smyčka 4,0–4,4 taktu,
  SRAM +0,7, SIO +0, PIO PC +1, PIO FSTAT +0, DMA +0, TIMER +2, zámek `dpi_lock`/`dpi_unlock` +10 taktů.
  Sběrnice tedy nebrzdí, překlad je `-O3`. Je to prostě **délka kódu**: kolem 200 instrukcí na cyklus (každá
  globální proměnná je literal + load, `dpi1_bus_poll` a `dpi1_bus_answer` ukládají 9 registrů, kontroly režimů
  `win`, `all`, `ring_gen`, statistiky).
- Obsluha samotná (180 taktů ≈ 0,72 µs) je zhruba celé čekání DPI-1L. Navíc má DPI-1 zachycení v kruhu a odpověď
  přes jeden stavový automat (~260 taktů ≈ 1 µs, asi 4 čekací takty). DPI-1L má pro to přímé příznaky PIO.
- Zrychlení hned potom viz další oddíl.

## 2026-10-21 00:45: rychlejší cesta jádra 1 na DPI-1 (emulovaný RAM disk)

Jen C na jádře 1, PIO beze změny (`docs/devio.md`, oddíl DPI-1):

1. `dpi1_bus_poll` a `dpi1_bus_answer` (`sniffer_dpi1.c`): **rychlá cesta** pro běžný případ (devio1 v I/O
   režimu, ne okno, ne `all`, generace kruhu beze změny), krátká, bez ukládání 9 registrů. Vzácné větve
   (`poll_slow` se statistikami `bus win`, `poll_idle`, `poll_write`, `answer_slow`) zvlášť.
2. `rd_read` / `rd_write` / RMD-1 (`ramdisk.c`): blok v cache bez volání `slot_of` (`slot_lock`, inline).
3. **`DEVIO_WRITE_ORDER`** (nový příznak, `devio.h`): zápis na RAM disk (ZRD-1V, ZRMD-1, RMD-1) jen potřebuje
   pořadí vůči dalším našim cyklům. Na DPI-1 jádro 1 přečte bajt z PB, **pustí Z80 a teprve pak** spustí obsluhu.
   Další náš cyklus čeká v kruhu za ním. Na DPI-1L se chová jako `DEVIO_WRITE_WAIT`. Ostatní karty beze změny.

Měření (dočasné čítače v jádře 1, průměr přes ZRDBENCH, takty 250 MHz; pak odstraněné):

| úsek | před | po 1 | po 1–3 |
|---|---|---|---|
| IN: zachycení / obsluha / odpověď | 132 / 180 / 125 | 79 / 179 / 93 | 79 / 140 / 93 |
| OUT: zachycení / obsluha / odpověď | 163 / 196 / 115 | 119 / 196 / 84 | 118 / (po odpovědi) / 81 |

**Saleae, CLK 4,000 MHz, čistý firmware:**

| T na bajt | před | teď | DPI-1L 15. 10. | fyzická ZRD-1V |
|---|---|---|---|---|
| `INIR` (RDY dole) | 27,9 (1820 ns) | **25,6** (1260 ns) | 24,0 (740 ns) | 21,1 |
| `OTIR` (RDY dole) | 29,0 (2110 ns) | **24,9** (1080 ns) | | 21,2 |
| smyčka `IN A,(C)` | 31,9 | **29,6** | | 25,1 |

ZRDBENCH dává totéž po přepočtu podle `LDIR` paměť → paměť (jeho měření taktu tentokrát ukázalo 2,59 MHz, jindy
3,85: na takt programu nespoléhat, přepočítávat podle `LDIR` nebo smyčky `LD A,(HL)`, které nečekají).

**Správnost dat:**
- `ZRDT W` (přeloženo pro 60h–63h, zápis vzoru do 64 stránek na 3F0000h, kontrola, vrácení): 0 chybných bajtů,
  dvakrát.
- `ZRDT S 64` (součty všech 4 MB po 64 KB) se **shodují s PC** (obraz `POPN1020.BIN` zkopírovaný přes `sd pc`),
  všech 64. Výchozí firmware dal totéž (28 bloků do pádu, viz níže).
- CP/M z emulované ZRD-1V (A:), IDE-1 (C:), PMD32-SD (D:) bez chyby. Okno a emulace RAM-1V jdou pomalou
  cestou (kód beze změny kromě rozdělení na funkce), tentokrát neověřené.

**Vedlejší nález: `ZRDT S` padá na 049Bh** (s výchozím i novým firmwarem, 3×): program skončí v `DI; HALT`
na 0040h (zbytek po `bench test`), zásobník `049D 0563`. Na 049Bh je `DJNZ` (10 F7) smyčky `sumpage`; Z80
místo `DJNZ` vykonal jednobajtovou instrukci a F7h na 049Ch jako `RST 30h`. Pak prošel nulami 0030h–003Fh.
HL a B ukazují pokaždé jinou iteraci (8., 24. bajt stránky). Stejný program posunutý o 257 B (`sumpage` na
058Ch) prošel všech 64 bloků bez pádu. **Podezření: občas vadné čtení buňky 049Bh v RAM-1V** (bit 4?). Neověřeno,
March C- v `bench test` 20. 10. prošel. Na DPI-1L 15. 10. týž program doběhl (jiná sestava?).

## Noc 2026-10-21: Prince of Persia na DPI-1 s rychlou cestou jádra 1 (6 h 20 min)

DPI-1 s firmwarem z 21. 10. 00:45 (`96283f6`), ZRMD-1 venku, emulovaná ZRD-1V na 60h (`/RAMDISK/POPN1020.BIN`) a hodiny
na 70h, MPH-1V v rámu. CP/M z A:, `POP` v 1:54, úvodní smyčka bez hráče. Skript na PC každých 5 min `ramdisk`, `sd`,
`mem` přes web (77 vzorků 1:54–8:15):

| | noc 21. 10. (DPI-1, 380 min) | DPI-1L 20. 10. 22:00 (17 min, Martin hrál) |
|---|---|---|
| čtení / zápisy Z80 | 269,8 mil. / 44,4 mil. (rovnoměrně ~42,6 mil. čtení za hodinu) | 20,5 mil. / 2,95 mil. |
| cache | 39 bloků (156 KB) | 47 bloků (188 KB) |
| bloky ze SD | 859 727 (86 % dopředu), nejdéle 42,6 ms | |
| bloky na SD | 5939, všechny po prodlevě 4 s, 0 vyhozením změněného; 24,8 MB (~3,9 MB/h) | 432 |
| chyby SD | **0** | 0 |
| Z80 čekal | 128 065×, 387 s (1,7 %), nejdéle 220 ms | 2270×, 6,3 s (0,6 %), nejdéle 5,5 ms |
| halda | nejvýš 3000 B z 35 768 B | nejvýš 2432 B |

- **DPI bez chyby:** web odpověděl na všech 77 vzorků, v `/DPI/LOG.TXT` od večerního nahrání žádný start ani chyba
  SD, Z80 četl celou noc stejným tempem (žádné zaseknutí). Rychlá cesta jádra 1 a `DEVIO_WRITE_ORDER` přes noc
  v pořádku.
- **Čekání na bloky je delší než na DPI-1L:** menší cache (39 bloků místo 47, DPI-1 má víc statických dat) a úvodní
  smyčka jezdí celý obraz dokola (4106 chybějících bloků ve frontě). Nejdelší čekání 220 ms = nejdelší průchod
  hlavní smyčkou (220 840 µs; 1. vzorek 114 ms, po 1 h 216 ms). Co jádru 0 trvá přes 200 ms, zatím nezkoumáno
  (kandidát: `f_sync` nebo zápis bloku, když karta dlouho drží busy). Hře to nevadí, ale Z80 tu stojí ve WAIT.
- Ráno vrátit Martinovo `DPI.INI` (`/DPI/DPI_NIGHT_ORIG.INI`), až bude ZRMD-1 zpět.

## 2026-10-21 ráno: snímky PoP, ZRMD-1 po noci venku, cizí `OUT` na DPI-1 čeká ~1 µs

**Snímky za sekundu PoP (emulovaná ZRD-1V, úvodní smyčka):** DPI-1 čte bus masterem proměnnou hry `cfg` (0F17h,
stín CONFIG CGA-1V), ~55× za s; změna D0 (zobrazená stránka) = snímek. 2 min: 3,1 snímku/s v průměru, v ukázce hry
5–11, u obrázků skoro 0; bus master občas až 0,8 s nedostal sběrnici (Z80 ve WAIT na blok). Rozdíl emulované proti
fyzické kartě je pod rozlišením. **Spočteno z nočních počítadel** (11 800 čtení a 1950 zápisů RAM disku za s, Z80
4 MHz): čekání na bajty 2,4 % času před zrychlením, 1,5 % po něm; čekání na bloky ze SD 1,7 %. Proti fyzické kartě
bez DPI tedy úvodní smyčka asi o 3 % pomalejší (před zrychlením 4 %). S DPI-1 v rámu je ale fyzický `OTIR` stejně
pomalý jako emulovaný (níže).

**ZRMD-1 po noci venku (vytažená ~21:57, zpět ~08:35):**
- `ramdisk verify /ZRMD/BTEST.BIN` (záloha z `bench test` 20. 10. 19:12): 77 684 rozdílů, všechny v adresáři CP/M
  (smazané `T40.BIN`, `T20.TXT`, `T20P.TXT`) a v souvislých 80 KB textu (bloky 4 KB 166–185): soubory regrese DPI-1L
  z večera („data přes všechny disky“), ne ztráta dat. Stav uložen do `/ZRMD/RANO1021.BIN` (CRC32 D95B2600).
- **Hodiny 72421 stojí:** `bench check` ukazuje 2026-10-20 21:56:56, STOP, TEST, tedy zhruba okamžik vytažení.
  SRAM data udržela, hodiny ne (19./20. 10. 9,7 h přesně). Zatím nenastavené.
- Martinovo `DPI.INI` zpět (`/DPI/DPI_NIGHT_ORIG.INI`), `dpi restart`, `bench check`: vše ok, MPH-1V missing
  (vytažená). CP/M ze ZRMD-1 (`load.py --reset serial --boot 3`).

**ZRDBENCH na fyzické ZRMD-1 s DPI-1 v rámu** (MPH-1V venku, takže časy programu nesmyslné; měřeno na Saleae: /IOR,
/IOW, RDY, CLK, 100 MS/s, 3,999 MHz; `bus run /ZRDBENCH.COM`; emulovaná ZRD-1V vypnutá, 60h–63h cizí porty):

| T na bajt | DPI-1 v rámu | bez DPI 8. 10. | RDY dole na cyklus |
|---|---|---|---|
| `INIR` | 21,0 | 21,14 | 90 ns (pod 1 takt, bez čekání) |
| smyčka `IN A,(C)` | 25,0 | 25,09 | 90 ns |
| `OTIR` | **25,0** | 21,22 | **1070 ns** (max 1480), od začátku /IOW 60 ns |

- **Každý cizí `OUT` čeká na jádro 1 asi 1 µs** (+4 T u `OTIR`, +19 %). Je to vlastnost `devio1.pio`: zápis čeká,
  až jádro 1 přečte D0–D7 z PB (pro sledování cizích portů: MAP 63h, ZRD, log BFh, tiskárna 03h) a odpoví. Cizí čtení
  pouští DMA (90 ns). Náš zápis s `DEVIO_WRITE_ORDER` trvá totéž (1080 ns), proto je emulovaný `OTIR` (24,9 T) teď
  stejně rychlý jako fyzický s DPI-1 v rámu.
- Týká se zápisů na každou fyzickou I/O kartu (ZRMD-1, DSM-1V, MPH-1V, MAP 63h). Zápisy do paměti ne.

## 2026-10-21 dopoledne: virtuální DSM-1V přes telnet, emulace RAM-1V s novým kódem, souběh s kartou RAM-1V

Rám: JPR-1V, CGA-1V, AND-1V, ZRMD-1, MPH-1V, DPI-1 (DSM-1V a RAM-1V venku). Hodiny ZRMD-1 předtím nastavené podle PC
(`rtcset.py`, 08:54:35, za 10 s přesně). `DPI.INI`: emulovaná **DSM-1V** na 10h (kanál A `usb,telnet:2323` UTF-8)
a 14h (kanál B `raw:2324`), `[card.ram1v] enable=1`; Martinovo ranní `DPI.INI` v `/DPI/DPI_1021_ORIG.INI`.

- **Virtuální COM přes Wi-Fi:** klient telnet na PC (`dpi1.local:2323`, připojený před resetem SAPI, DCD aktivní):
  menu ECMONu, volba 3, boot CP/M ze ZRMD-1, `DIR A:` až `D:`, výpisy programů, vše přes telnet. Kanál B zatím
  nezkoušený.
- **Souběh s kartou RAM-1V (karta omylem zůstala v rámu, ~1 h):** CP/M běželo normálně (zápisy Z80 jdou do obou
  pamětí stejně), ale vše, co DPI zapsalo bus masterem jen do obrazu, Z80 četl jako **AND staré a nové hodnoty**
  (znak výzvy CCP 3Eh přepsaný na 23h/58h/3Fh/41h → Z80 četl 22h/18h/3Eh/00h): skok NMI na 0066h, `bus run`,
  `bus go`, `debug stop` nefungovaly („the Z80 did not stop“), po pokusu PMD32-SD „R/W err!“. Původní 0.4.0
  (`dpi1_base.uf2`) se chovala stejně. Po `bus ram1v off` četl bus master přes sběrnici CP/M z karty. **Návrh:**
  před zapnutím emulace zkusit bus masterem, jestli v 0000h–F7FFh odpovídá paměť (jako `bench check`), a když ano,
  emulaci nezapnout.
- **Po vytažení karty:** první `dpi restart` s emulací za běhu Z80 (bez paměti, běžel po prázdné sběrnici): Z80
  stál ve WAIT, RDY trvale dole (Saleae), `/MR` 0, `/M1` 1, výstup WAIT DPI 0, `sapi reset` nepomohl, `bus win`
  bez jediného přístupu. Pomohl další `dpi restart` (emulace off, pak znovu on) a `sapi reset`. Odpovídá otevřenému
  bodu z 18. 10. (`funkce/ram1v.md`: zaseknutí po nahrání firmwaru, pomohl až `dpi restart`). Zatím neřešeno.
- **Testy emulace s firmwarem z 21. 10.** (rychlá cesta jádra 1, emulace jde pomalou cestou): boot CP/M, `debug
  stop` (PC F341h), `bus run` ZRDBENCH, `RAMT` (TPA 4 vzory a díra CGA-1V) **0 rozdílů**, `MEMIO` 3× po 3 průchodech
  **0 rozdílů**. ZRDBENCH: paměť bez čekání (`LDIR` 21,17 T, `LD A,(HL)` 26,12 T, CGA-1V 23,60 / 22,75 jako s kartou),
  I/O obsluhuje jádro 1 (`INIR` z fyzické ZRMD-1 29,1 T, `OTIR` 30,2, `IN A,(C)` 32,3; s kartou RAM-1V 21,0 / 25,0 /
  25,0).
- **Pojistka proti kartě RAM-1V v rámu** (`e4fd4dc`, `funkce/ram1v.md`): bez karty planý poplach nespustila; bus master
  s emulací zapnutou čte v 0000h a 8000h prázdnou sběrnici (00/FF), na F800h AND-1V (`bus map 00 probe`).
- **Rezerva M1** (Martin zapojil kanál 11 zpět na J3 pin 14 = ~OE_D; Saleae 250 MS/s, kanály 6 /MR, 11 ~OE_D, 13 /M1,
  12 CLK 4,000 MHz, CP/M na `A>`, 0,4 s, 322 213 čtení): /MR → U3 budí **M1 196–232 ns (medián 216), čtení 208–228 ns
  (medián 220)**. 18. 10.: M1 196–240 (216), čtení 204–236 (220). Z80 bere M1 ve 328 ns: rezerva **asi 90 ns**
  (s daty o ~8 ns později), beze změny proti 18. 10.

## 2026-10-21 10:10: pojistka RAM-1V naostro, ZRDBENCH na fyzické ZRMD-1 s DPI-1 v rámu

**Pojistka** (firmware `1020b63`, emulace RAM-1V zapnutá, Martin vypnul SAPI, zasunul kartu RAM-1V, zapnul): log DPI
1396 s „SAPI switched on: held in WAIT 488 ms; ECMON menu: signature cleared“, **1397 s** „RAM-1V emulation off: a
memory answers in 0000h-BFFFh too (12 of 12 bytes …)“, `[card.ram1v] enable=0`, `stopped=12`, restart DPI. Po něm
emulace vypnutá, SAPI běží z karty, hlášení na webu a v `status`. Karta a DPI budily sběrnici zároveň ~1 s.
`bus ram1v off` hlášení smazal, `dpi restart`, `bench check` vše ok (MPH-1V ok, ZRMD-1 hodiny 10:14:50).

**ZRDBENCH na fyzické ZRMD-1** (RAM-1V, MPH-1V, DPI-1 v rámu, emulovaná ZRD-1V vypnutá; `bus run`, výpis přes
telnet; zároveň Saleae RDY, /IOR, /IOW, CLK):

| T na bajt | ZRDBENCH | Saleae | bez DPI 8. 10. |
|---|---|---|---|
| `LDIR` paměť → paměť | 21,17 | | 21,18 |
| `INIR` | 21,13 | 21,0 | 21,14 |
| `OTIR` | **25,20** | 25,0 | 21,22 |
| smyčka `LD A,(HL)` | 26,12 | | 26,13 |
| smyčka `IN A,(C)` | 25,08 | 25,0 | 25,09 |
| `LDIR` → CGA-1V / zpět | 23,61 / 22,75 | | 23,61 / 22,44 |

Vše jako bez DPI kromě `OTIR`: **cizí `OUT` čeká na jádro 1 ~1 µs** (+4 T), jak ukázalo ráno Saleae. Ostatní `IN`
v záznamu (29 T) je konzole CP/M (stav emulované DSM-1V, náš port).

## 2026-10-21 11:00: XMODEM přes virtuální DSM-1V (telnet a USB, kanály A a B, 1200–115200 Bd)

Rám: JPR-1V, RAM-1V, CGA-1V, AND-1V, ZRMD-1, MPH-1V, DPI-1; DSM-1V venku, DPI ji emuluje (10h, 14h). Programy J. Bíby
z A: ZRMD-1: **DOCPM10** (PC → CP/M) a **DOPC10** (CP/M → PC) na 10h, **DOCPM** a **DOPC** na 14h. Každý případ:
4 KB náhodných dat DOCPMx na D: (PMD32-SD), zpět DOPCx, porovnání (scratchpad `vcom/xm_matrix.py`; telnet klient
CR jako CR NUL, FFh dvakrát; konzole CP/M na kanálu A). Rychlost = `baud`/`baud_b` v `DPI.INI` (programy píšou
„9600 Bd“, rychlost dávají propojky karty).

| konfigurace | cesty | 115200 | 38400 | 9600 | 1200 |
|---|---|---|---|---|---|
| c1: A `usb,telnet:2323`, B `telnet:2324`, `charset=none` | A přes USB, A přes telnet, B přes telnet | ok ×3 | ok ×3 | ok ×3 | |
| c2: A `telnet:2323`, B `usb,raw:2324` | B přes USB, A přes telnet | ok ×2 | ok ×2 | ok ×2 | ok ×2 |

- **17 z 17 v pořádku**, 0 opakovaných paketů, 0 NAK. Do CP/M 32 paketů za 14 s (115200) až 53 s (1200; DOCPM píše
  průběh mezi pakety), ven 4,6 s až 46 s.
- Telnet s `charset=utf-8`: DOCPM10 nepřijal ani první paket (očekávaně, převod mění bajty ≥ 80h).
- Dřív téhož dne: 8 KB DOCPM10 + DOPC10 přes USB beze změny; kanál B přes raw TCP programem `CHB.COM` (4096 B
  ven a zpět ozvěnou z PC) 0 rozdílů. **Nálezy na straně PC:** (1) přijímač, který posílá NAK po každém cizím bajtu
  (`tools/xmodem_tcp.py recv` během úvodního textu DOPC10), zahltí bezztrátovou emulovanou linku starými NAKy a DOPC10
  to po 10 pokusech vzdá; (2) „C“ z textu „Cekam paket“ nebrat jako start CRC (`xmodem_send.py` to už ví);
  (3) `TYPE` v tomto CP/M stránkuje po 22 řádcích (čeká na klávesu), nejde o zaseknutí. `karty/dsm1.md`.
- Pak celodenní test (od 11:06, 9 h, kolo každých 5 min, telnet a USB střídavě: `DIR`, `TYPE` 4 KB, XMODEM A,
  XMODEM B), nastavení A `usb,telnet:2323` 115200 `charset=none`, B `telnet:2324` 38400; výsledek níže.

## 2026-10-21 13:00: rozbory bez změny kódu (zaseklé kolo celodenního testu, jádro 0 přes 200 ms)

**Kolo 14 celodenního testu (12:17, XMODEM 14h přes telnet 2324): telnet za to nemůže.** DOCPM se spustil a vypsal
úvod, PC na 2324 za 60 s nedostalo nic, další kolo našlo CP/M bez výzvy a test SAPI resetoval. Rozbor DOCPM.COM
(disassembler z88dk): po úvodu `OUT 17h` (reset UART), dvakrát vyprázdní linku (~1 s s časovým limitem), pak BDOS 17
(hledá `D:XM.BIN`), když ho najde, vypíše „Stary soubor byl vymazan“ a smaže ho (BDOS 19), založí nový (BDOS 22),
vypíše „Cekam paket #1“ a **první NAK pošle až po ~2 s ticha**. Na konzoli nepřišlo ani „Stary soubor…“ (soubor
z minulých kol existoval), ani „Cekam paket“. CP/M tedy uvízla v přístupu na D: (PMD32-SD na DPP-1) nebo těsně před
ním, linka B se ještě nepoužila. DPI nic neviděla: `disk` od startu 11:00 bez chyb, Z80 na úlohu SD čekal nejvýš
4,9 ms, SD karta bez chyb, watchdog jádra 1 odpověděl 0× (Z80 tedy nezůstal ve WAIT), `LOG.TXT` bez záznamu,
`lines`: 2324 volný. Kola předtím i potom (i 14h přes telnet ve 12:56) ok. **Příště nezresetovat hned:** napřed
`debug stop` (kde Z80 stojí, registry, zásobník), `disk` a `bus pins`, pak teprve reset (úprava skriptu testu).

**Jádro 0 přes 200 ms (noc 21. 10., Z80 čekal na blok až 220 ms):**
- `bus loop` (nejdelší kus každé části hlavní smyčky, od startu v 11:00 do 13:00): `console` 101 ms, `wifi` 68 ms,
  `other` 15 ms, `cards` 9,5 ms, `usb` 7 ms. Od 13:03 každou minutu (celodenní test běží): do 4 ms ve všech částech.
- Webové dotazy nočního skriptu a další, jeden po druhém s `bus loop` po každém: `sd`, `mem`, `ramdisk`, `dpi`,
  `/api/v1/status`, `LOG.TXT` (34 KB), `index.html` (57 KB): nejvýš 4 ms. **Web to není.**
- `warm_poll` jen kopíruje v RAM (každých 100 ms), `vsys_poll` 10 čtení ADC pod zámkem CYW43, `ntp_poll` jen
  spouští SNTP. Nic z toho dlouho netrvá (pokud nečeká na zámek CYW43, tj. na obsluhu Wi-Fi v přerušení).
- **Nejpravděpodobnější příčina: SD karta drží busy při zápisu.** Noc měla 5939 zápisů bloků RAM disku (4 KB,
  `write_back`, jeden za průchod) a `f_sync`. Specifikace SD dovoluje kartě při zápisu busy až 250 ms (úklid
  uvnitř karty), 220 ms do toho sedí. `write_back` jako jediná práce se SD v `ramdisk_poll` čas nemá změřený (čtení
  bloku ano: nejvýš 42,6 ms). `bus loop` neříká kdy, ani co uvnitř `cards`.
- **Ověřit (malá změna kódu, později):** nejdelší `write_back` a `f_sync` v `ramdisk`, u `bus loop` i čas, kdy maximum
  padlo. Opravovat asi není co: dlouhý busy karty zdrží i následující čtení, hře to nevadí (1× za ~6 h).

## 2026-10-21 odpoledne: CP/M se zasekávala v přístupu na D:, příčina reset karet po jednom vzorku monitoru

**Celodenní test linek (11:05–15:16, 49 kol, kolo každých 5 min):** `DIR` 14/14, `TYPE D:` 12/12, XMODEM 21/24.
Každý přenos, který se rozběhl, prošel celý bez opakování (4 KB tam 14–16 s, zpět ~5 s). Tři kola (12:17, 13:37,
14:57, po 80 min) skončila zaseknutím CP/M hned po spuštění DOCPM/DOCPM10, ještě před linkou: dvakrát USB 10h,
jednou telnet 14h. Virtuální COM za to nemohl.

**Kde Z80 stál** (skript po zaseknutí napřed `debug stop`): pokaždé F484h–F4DDh = `IsPresent`/`IsIntraD` ECMONu
(`SAPI-karty/ZRMD-1/SRC/ECMONM.MAC`): před příkazem pro PMD32-SD čte port A a čeká na prezentační AAh, dostává FFh
a INTRA (port C 2Eh bit 3) je pořád 1. Smyčka nemá konec ani „R/W err!“.

**Hledání:** 100× DOCPM10 přes USB po 10 s: 0 zaseknutí (program sám to není). Celodenní pořadí kol zrychlené na
40 s: zaseknutí po 55 min v kole `TYPE D:` přes telnet, stav: **oba 8255 na DPP-1 CW 9B** (mód 0 po resetu), INTE2
0. V módu 0 čte BIOS port A FFh a port C s bitem 3 v jedničce, přesně jako v zachyceném stavu. Skutečný /RES jádro 1
nevidělo (počítadlo resetů jen ty od testu). 8255 resetuje jen `cards_reset()` z hlavní smyčky, když
`dpi_bus_sapi_running()` přejde z ano na ne, a to stačil **jeden vzorek monitoru** (1 ms) s „strobe signály všechny
v nule“ nebo „/RES v nule v U6“. Stejný vzorek nastavoval i `dpi1_alive`, bez něhož jádro 1 na 1 ms nepouštělo
odpovědi našich portů (Z80 by četl FFh).

**Oprava (commit `f96a5fb`):** monitor věří stavu „neběží“ až po 3 vzorcích (3 ms) v řadě; krátký /RES po /RTL hlásí
jádro 1 dál hned. Jednotlivé chybné vzorky se počítají podle důvodu (`bus pins`, řádek `monitor:`), reset karet
z hlavní smyčky jde do `LOG.TXT`. Ověřuje se zvlášť: firmware z DPI (`ea55be8`) jen s touto změnou (větev
`diag-monitor`, nahráno 16:43), zrychlený test 1,5 h a počítadla každé 2 min.

## 2026-10-21 večer: ověření opravy monitoru, Wi-Fi ve špatném stavu, nový firmware, terminál a tlačítko

**Firmware z DPI s opravou monitoru (větev `diag-monitor`, 16:43–19:56), zrychlený test (kolo po 40 s):**
- 16:44–17:27: 63 kol v pořádku. 17:29–18:21: 66 kol v pořádku, ale **v 17:58 zase zaseknutí** (8255 v módu 0,
  Z80 v `IsPresent`). `LOG.TXT` (nový zápis z hlavní smyčky): reset karet asi v 17:56, přitom 0 jednotlivých
  chybných vzorků a 0 pulsů /RES z jádra 1. Monitor tedy viděl „neběží“ aspoň 3 ms v kuse: oprava pokryla jednotlivé
  vzorky, ne tuhle událost. Od 18:23 firmware se záznamem každé uvěřené události (čas, délka, důvod, U6, strobe
  signály, čerstvost vzorku; `bus monitor`): **do 19:56 (93 min) žádná událost**, žádné zaseknutí. Sleduje se dál.
- **Wi-Fi večer:** ztráty paketů na DPI 40–50 % (router 0 %), odezva až 300 ms, signál −50 dBm. Gateway UniFi:
  kanál 1 přeplněný (tři zařízení Espressif `INK_…` −43 až −53 dBm a 40 MHz, KM2, O2, ilona, PACAL, VW), kanál 6
  skoro volný. Velké pakety (odpověď webu ~1,5 KB) se ztrácely víc než ping, web chvílemi „Network error“, stav webu
  v DPI přitom v pořádku (přečten sondou SWD za běhu: 4 sloty volné, buffer volný). Martin kanály nemění, router je
  ladí sám v noci.
- **Telnet 18:52–19:08:** DPI odmítala každé nové spojení (RST za 0,5 s): na lince pořád „připojený“ mrtvý klient
  (test ukončený v 18:50, jeho zavírací paket se ztratil). Opraveno (`86dbf53`): nové spojení převezme linku, TCP
  keepalive (20 s, 4× po 5 s). Ověřeno: druhý klient na 2323 i 23 dostane linku, první skončí.

**Firmware z `main` (19:56, vše dnešní):** večerní kontrola `evening_check.py` všech 20 bodů v pořádku: LED (svítí
s Wi-Fi), webový terminál (`DIR` 2268 znaků, klávesy), MCP `cpm` (`DIR` za 1,2 s končí výzvou, dočtení, druhé volání
odmítnuto, ostatní nástroje mezitím), terminál si půjčil 1 stránku, `bus btn short` (IP v konzoli, na AND-1V, v logu,
po 10 s pryč), `bus loop` s časem. Martin: tlačítko BTN (krátký i dlouhý stisk se SD kartou do PC a zpět) a LED D3
v pořádku, terminál s písmem AND-1V a historií kolečkem v pořádku.

**RMDT z C: shodil CP/M:** ZRMD-1 se nepoškodila. Obsah uložen do `/ZRMD/PO_RMDT_1021.BIN`: CRC32 `D95B2600`, stejný jako
ranní `/ZRMD/RANO1021.BIN`; ta pak nahrána (beze změny), SAPI reset. **BIOS BI-3K J. Bíby bere klávesy z DSM-1V jen
tehdy, když je při startu CP/M na lince terminál (DCD)**; výstup tam posílá vždy. Po resetu bez připojeného terminálu
CP/M linku neposlouchala (DR 1 visí), s telnetem připojeným před resetem ano. Otevřená stránka Terminal se počítá
jako terminál.

**Neověřeno:** tlačítko K4 joysticku MPH-1V v `bench test` (joystick není).

## 2026-10-21 22:00: regrese DPI-1L s firmwarem z 21. 10. (terminál, telnet, monitor)

DPI-1L v rámu místo DPI-1 (Martin), firmware `2e56490` přes `tools/load.py firmware`. Rám: JPR-1V, RAM-1V,
CGA-1V, AND-1V, ZRMD-1, MPH-1V; **DSM-1V venku**.

**Po zapnutí binec na AND-1V:** v `DPI.INI` DPI-1L byla DSM vypnutá (`[card.dsm] enable=0`, typ DSM-1) a fyzická
DSM-1V je od rána venku: na 10h–13h nikdo, port čte FFh (DR = „znak čeká“), ECMON pořád bral FFh jako znaky
(`load.py` po resetu: nejvytíženější port 11h). Navíc starý firmware DPI-1L po startu SAPI neresetoval („cold start:
SAPI does not run, no reset“). **Oprava konfigurace:** `[card.dsm]` jako na DPI-1 (DSM-1V, 10h `usb,telnet:2323`
115200, 14h `telnet:2324` 38400, `charset=none`, `enable=1`), `[bench]` MPH-1V:50-57 místo DSM-1V:10-17; původní
`DPI.INI` v `/DPI/DPI_1L_1021_ORIG.INI`.

| Zkouška | Výsledek |
|---|---|
| `mem` | halda nejvýš 1996 B z 34 764 B, cache 47 stránek (188 KB); terminál si při použití půjčí 1 stránku |
| bus master ZRMD-1: `ramdisk save` 4 MB | 9440 ms, CRC32 `D95B2600` (stejný jako na DPI-1 týž den) |
| 40 KB náhodných dat: SD → A: (ZRMD-1) → B:, C: (IDE-1) → E: (PMD32-SD, prázdný `REGT1021.8SD`) → SD (`DPI PUT`) | kopie z B:, C:, E: shodné |
| totéž, při zápisu na E: souběžně `ramdisk save` a `bench check` | shodné, Z80 čekal na úlohu PMD32-SD nejvýš 11,7 ms |
| XMODEM přes emulovanou DSM-1V (telnet): DOCPM10/DOPC10 10h 115200, DOCPM/DOPC 14h 38400 | 4 KB tam 14 s a zpět 5,5 s, 0 opakování |
| tiskárna `PIP LST:` 20 400 B | úloha `/PRINT/LST-20261021-220518.TXT` shodná bajt po bajtu |
| webový terminál (`/api/v1/term`), MCP `cpm` (13 nástrojů) | `DIR` 2285 znaků; `cpm DIR` 1,2 s, konec výzvou |
| telnet: druhý klient na 2323 a 23 | linku převezme, první skončí RST; konzole pozdraví nového |
| 10× reset (ECMON 3 a 1 střídavě, telnet připojený) | 10/10 `A>`, `DIR D:` |
| nahrání firmwaru za běhu CP/M (`dpi keep`) | CP/M běží dál, `DIR B:`, `C:`, `D:`, `E:` |
| zapnutí SAPI s DPI-1L na USB | ECMON zavedl starou volbu (podpis na F792h přežil, DPI-1L ho nesmaže, známé), reset a volba 3: v pořádku |
| RMD-1 1 MB (emulovaná, 40h, zkušební obraz `/RMD/RMDT1021.BIN` z `RMD40_20261018.BAK`): `RMDT S`, `A`, `W`, `S` | součty 16 řad = výpočet z obrazu na PC; čítač A7→A8 přenáší, A15 do řady ne; `W` 1 MB 0 vadných bajtů (přes 10 min); součty po `W` (8000 v každé řadě) = obraz stažený na PC. `RMD40.BIN` zpět |
| studený start bez USB (DPI-1L jen ze SAPI, SAPI 10 s vypnuté) | log: „SAPI held in WAIT 1305 ms until the cards ran, then reset“; ECMON zavedl starou volbu (podpis smaže jen DPI-1), reset s volbou 3: CP/M, `DIR` v pořádku |
| DSP-1 X2 (48h, 9600 Bd, raw TCP 2325): DOCPMP a DOPCP, 20 KB náhodných dat | 160 paketů, 0 opakování, 48 s tam, 30 s zpět (0 NAK), shodné |

**RMDT na DPI-1 shodil CP/M (21. 10. večer), protože DPI-1 RMD-1 neemuluje:** RMDT pak čte a píše prázdné porty
40h–45h. Na DPI-1L (RMD-1 zapnutá) prošel celý.

E: zpět na `1618_1.8SD`. Zkušební soubory na SD DPI-1L: `/R40*.BIN`, `/R41*.BIN`, `/T20L.TXT`, `/ZZTEST.BIN`,
`/PMD32/REGT1021.8SD`, zálohy `/ZRMD/L1021.BIN`, `/ZRMD/LBUSY.BIN`.



V rámu JPR-1V, RAM-1V, AND-1V, CGA-1V, MPH-1V, DSM-1V; ZRMD-1 venku (emulovaná ZRD-1V na 60h), karta po kartě:

| Karta | Výsledek |
|---|---|
| RAM-1V | ok: 0000h–F7FFh, 4 průchody a March C- 2×, bus masterem i na Z80 v plné rychlosti |
| AND-1V | ok: paměť bus masterem i na Z80, obrazec s čísly po obvodu celý (Martin) |
| CGA-1V | ok: stránky A i B, monoskop sedí, kruhy kulaté (Martin) |
| MPH-1V | ok: 82C54 55 851 Hz, YM3812 časovač 1 a IRQ, melodie zní (Martin); tlačítko K4 neotestované (joystick není) |
| JPR-1V | ok: klávesa 70h („p“) |
| DSM-1V | ok: A 86 µs na znak (~116 kBd), smyčka přes PC (COM17 vracel) ok; B 1043 µs (~9600 Bd), smyčka přeskočená (propojka TX–RX venku) |

## 2026-10-22 ráno: noční test linek, reset karet přesně 2^32 µs po resetu SAPI (oprava)

DPI-1 v rámu, firmware z `main` (`0301370`), `DPI.INI` s emulovanou DSM-1V (10h `usb,telnet:2323` 115200, 14h
`telnet:2324` 38400). Skripty `vcom_day.py 8.5 300` (kolo každých 5 min, střídavě telnet a USB: `DIR`, `TYPE D:`,
XMODEM A na 10h a B na 14h) a `mon_sample.py` (každé 2 min `bus monitor` a počítadla USB), 23:13–7:43.

| Zkouška | Výsledek |
|---|---|
| `DIR`, `TYPE D:` (telnet i USB) | 52/52 |
| XMODEM A (10h, 115200) | USB 13/13, telnet 12/13 (23:33 jednou „no prompt“, další kolo bez zásahu v pořádku) |
| XMODEM B (14h, 38400) | USB 10/12, telnet 7/12 |
| monitor (`bus monitor`) | za celou noc jen 2 události při zapnutí SAPI (4238 ms „no power“, 239 ms „/RES low“), 0 krátkých chyb |
| USB | 0 uspání (suspend) za noc |

**Selhání přišla v pravidelném rytmu:** 00:24, 01:44, 03:04, 04:24, 05:43, 07:09 (po 80 min, stejně jako ve dne
12:17 a 13:37). DOCPM na D: nedostal od CP/M NAK/C, CP/M pak visela, skript zapsal stav a resetoval SAPI. Ve všech
šesti záznamech totéž: **8255 DPP-1 kanál 2 v CW 9B** (mód 0 místo C4), Z80 v ECMONu na F487h–F4D6h a čte port
(56 500 IN/s), tedy smyčka `IsPresent` z 21. 10. odpoledne. Monitor přitom žádnou novou událost neviděl
a počítadlo /RES rostlo jen o reset ze skriptu.

**Příčina v `LOG.TXT`:** řádek „SAPI stopped (reset or switched off): the emulated cards reset“ přišel v 4330 s,
9152 s, 13 952 s, 18 760 s, 23 554 s a 28 664 s, vždy **přesně 4295 s po předchozím resetu SAPI** (35 s, 4857 s,
9657 s, …). 4295 s = 2^32 µs. `dpi_bus_sapi_running()` počítalo `time_us_32() - ok_since_us >= 200 ms`: po 71,6 min
od posledního resetu rozdíl přeteče na malé číslo, funkce na 200 ms vrátí „neběží“, hlavní smyčka zavolá
`cards_reset()` a 8255 PMD32-SD spadne do módu 0. Při další práci s D: CP/M uvízne. 80 min = 71,6 min a čekání
na další kolo testu s přenosem na D:. Stejně se dne 21. 10. chovaly i `bench check` (SAPI „zapnuto“) a NET.
Chyba je i ve vydání 0.4.0 a na DPI-1L (`dpi_bus_dpi1l.c` má tentýž výpočet).

**Oprava (`common/dpi_bus_dpi1.c`, `dpi_bus_dpi1l.c`):** příznak `stable` se nastaví v obsluze monitoru, jakmile
podmínka trvá 200 ms, a drží se, dokud podmínka neselže (na DPI-1L i hrana /RES). `dpi_bus_sapi_running()` už rozdíl
času nepočítá. Ostatní 32bitové rozdíly µs ve firmwaru jsou časové limity rozběhnuté akce nebo „před chvílí“
(nejhůř jednou za 71 min krátce „zaneprázdněno“), nic neresetují.

**Ověření:** firmware s opravou nahrán na DPI-1 v 7:49 (`dpi keep`, CP/M běží dál, 8255 zůstal v C4). Přetečení by
starý kód udělal v 8:59 (4295 s po nahrání); `wrap_check.py` (scratchpad) do 9:04 každých 10 min `DIR D:`, pak
`LOG.TXT`, `cards`, `bus monitor`. **Výsledek: oprava platí.** `DIR D:` 9/9, v `LOG.TXT` po nahrání žádné „SAPI
stopped“ (4475 s běhu), 8255 PMD32-SD dál v C4, `bus monitor` 0 událostí. Vydáno jako **0.4.1** (DPI-1 v rámu zůstává
na binárce ze 7:49: tentýž kód, hlásí se 0.4.0).

## 2026-10-22 9:05: regrese okna C000h na DPI-1 po rychlé cestě jádra 1

Firmware s opravou přetečení času (kód 0.4.1), karta RAM-1V v rámu, CP/M ze ZRMD-1, `win_regr.py` (scratchpad,
konzole CP/M přes telnet 2323, `bus win on`, programy `tests/z80/` přes `DPI GET`).

| Zkouška | Výsledek |
|---|---|
| `WINT 00` | „C000h said: Ahoj z DPI-1, tohle cte Z80 z okna C000h.“, 16 KB zapsáno a přečteno, rozdílů 0000h; `bus win`: přepnutí 2, čtení 16 448, zápisy 16 384; `peek` C000h = C0 C1 …, FFF0h = 0F 0E … 00 |
| `WINX` (kód v okně, `bus win load /WINXC.BIN`) | 2710h volání (10 000), čtení z okna celkem 96 448 |
| `WINLOOP` | 210 247 čtení z okna za s = 0 čekacích taktů (18. 10.: 210 274) |
| `sapi reset` uprostřed `WINLOOP` | U6 ztrátu mapy poznal (1×), zpět `devio1`, CP/M naběhlo, `DIR D:` a znovu `WINT 00` (0 rozdílů) |

Rychlá cesta jádra 1 (21. 10.) okno nerozbila, jádro 1 nejvýš 81 taktů ve smyčce devio. `bus win off` na konci.

## 2026-10-22 9:10–17:00: denní test linek s opravou přetečení času

DPI-1, kód 0.4.1 (nahráno 7:49), `vcom_day.py 7.8 300` a `mon_sample.py` (navíc jednou za hodinu `mem`). Bez Martina
(syn doma pro případ nouze, nebylo potřeba).

| Zkouška | Výsledek |
|---|---|
| `DIR`, `TYPE D:` (telnet i USB) | 48/48 |
| XMODEM A (10h, 115200) | USB 12/12, telnet 11/12 (11:30 jednou „no prompt“ po 7,5 s, další kolo bez zásahu v pořádku, jako v noci 23:33) |
| **XMODEM B (14h, 38400)** | **USB 11/11, telnet 11/11** (v noci se starým kódem 17/24, selhání po 80 min) |
| reset SAPI ze skriptu | žádný nebyl potřeba, CP/M se ani jednou nezasekla; v `LOG.TXT` žádný reset karet |
| monitor (`bus monitor`) | 235 vzorků, 0 událostí, 0 krátkých chyb |
| USB | 0 uspání |
| `mem` (9–17 h, každou hodinu) | halda teď 88 B, nejvýš 2160 B z 34 928 B, beze změny celý den; cache 39 stránek (okno C000h zůstalo zapnuté po regresi, 16 KB; v 17:00 `bus win off`) |

Po testu `sapi reset` (bez okna): konzole vypíše „SAPI stopped … the emulated cards reset“, oprava tedy skutečný reset
poznává dál. **Okrajový případ (není nový):** reset SAPI ve chvíli, kdy je namapované okno C000h (`WINLOOP` v regresi
9:07), reset karet nespustí; okno samo mapu ztratí (U6) a vrátí `devio1`, CP/M naběhla (ECMON si 8255 nastaví sám).
Zapsáno v `plan.md`.

## 2026-10-22 17:23: web s opakováním GET a uvolňováním slotů na DPI-1 (větev `web-retry`)

Nahráno přes `dpi keep` (CP/M běží dál, `DIR D:` v pořádku). `web_slots.py` (scratchpad) z PC:

| Zkouška | Výsledek |
|---|---|
| GET sám | 0,03 s |
| 4 mlčící spojení (všechny sloty), po 1,5 s GET | GET 0,01 s, nejstarší mlčící zavřeno, ostatní dál otevřená |
| 4 mlčící spojení, GET hned | RST (žádné nemlčí 1 s, podle návrhu; stránka zkusí znovu po 0,3 a 1 s) |
| půl požadavku / mlčící spojení samo | slot uvolněn po 5,0 s / 5,0 s |
| stažení 4 MB, mezitím pořád 3 mlčící spojení a GET | 4 194 304 B za 5,5 s, GET mezitím v pořádku |
| 20 GET po 4 souběžně | 20/20 |

Prohlížeč (Chrome) na stránkách Přehled, Soubory, Paměť, Terminál; z PC 90 s po dávkách 4 mlčících spojení
(2,5 s drží, 0,5 s pauza): na Přehledu 12 dotazů, 3 selhání uvnitř opakování, **žádné hlášení chyby**. Terminál:
`DIR B:`, `DIR D:` v pořádku, v konzoli prohlížeče žádné chyby. **Na Terminálu při stejném zahlcení (40 s)** se
pruh „DPI neodpovídá“ šestkrát na chvíli ukázal (stránka se ptá často a každá dávka první 1 s sloty nepouští), po
konci zahlcení zmizel a terminál fungoval. Takové zahlcení prohlížeč sám nedělá (je to umělý nejhorší případ);
dřív by nové spojení dostalo RST hned a bez opakování. Sloučeno do `main`.

## 2026-10-22 17:31: reset SAPI s namapovaným oknem C000h resetuje karty

Ráno (9:07, `WINLOOP` a `sapi reset`) po resetu s namapovaným oknem v `LOG.TXT` chyběl reset karet: jádro 1 je
ve smyčce okna a krátký pulz /RES po /RTL nehlídá (`poll_idle` neběží), monitor U6 za okna nečte čerstvé. Okno samo
ztrátu mapy pozná (`lost by U6`). **Oprava (`common/sniffer_dpi1.c`):** v obou místech, kde okno ztratí mapu bez
našeho `OUT 63h` (kontrola v M1 a cyklus I/O), jádro 1 nastaví `res_low` jako po /RES (`res_seen_now`), monitor pak
jde stejnou cestou jako po resetu přes /RTL. `win_status` má ochranu proti zákmitu (dvě čtení U6 shodná).

`win_reset.py` (scratchpad): `WINT 00` a `WINX` (program okno sám mapuje a ruší) 0 resetů karet; 3× `WINLOOP`
a `sapi reset` vždy 1 reset karet, `lost by U6` +1, CP/M naběhla, `DIR D:`, 8255 PMD32-SD C4; obyčejný reset 1 reset
karet. Monitor 0 událostí.

## 2026-10-22 večer: demo disk `DEMO.2MB` jako D: na DPI-1

`tools/make_demo_sd.py` (vzorová karta, `sd/README.md`), `DEMO.2MB` nahraný do `/PMD32` DPI-1, `disk mount pmd A
DEMO.2MB`, CP/M přes telnet 2323 (`demo_test.py` ve scratchpadu): `DIR D:` 61 položek, `TYPE D:CTIMNE.TXT`,
`D:DPI INFO` („Card: DPI-1 v0.4.1“), `D:HELLO`; `D:DPI PUT D:FLAPPY.COM` (48 128 B, 3 extenty) a `BKP.COM` (38 144 B)
zpět na SD shodné s originálem, `TYRIAN.VGM` 45 824 B. Česká písmena v KOI-8 přišla přes telnet bez 8. bitu
(„podrobnE“): BIOS posílá konzoli na DSM se 7 bity, proto je `CTIMNE.TXT` bez diakritiky. D: zpět `1614.2MB`.

## 2026-10-22 večer: vzorová SD karta naostro na DPI-1

Původní obsah SD DPI-1 přesunutý do `/_PUVODNI` (`sd pc`, nic nesmazáno; v `/DPI` zůstaly `SECRET.INI`, logy,
`SDWEAR.TXT`, `WARM.BIN`), na kartu obsah `sd/out/card` (`tools/make_demo_sd.py`). Výsledky v `sd/README.md`:
výchozí `DPI.INI` funguje, D: `DEMO.2MB`, B: nové IDE, programy z `/HRY`, CASTLE a FLAPPY na CGA-1V. **E: musí být
8" disk** (`SLUZEB_A.8SD`). `HRY.HEX` nahraný do fyzické ZRMD-1 po ověřené záloze `/ZRMD/MARTIN_1022.HEX`, Bad Apple
se rozběhl; záloha vrácená, `verify` 0 rozdílů. **Pasti:** `sd sapi` hned po kopírování ve Windows jednou neprošel
(karta zůstala v PC, CP/M „R/W err!“ na E:, FatFs 12): po `sd sapi` vždy zkontrolovat `sd`. `ramdisk load` za běhu
Bad Apple DPI zastaví („the Z80 has been using the RAM disk for a minute“): napřed reset SAPI. Paměť přes web
(`/api/v1/mem`) za běhu Bad Apple jednou skončila RST.

## 2026-10-22 večer: vzorová karta s Martinem, varianta D

Martin u rámu: hry z D: (CGA-1V, MPH-1V, klávesnice), Bad Apple z `HRY.HEX` nahraného do fyzické ZRMD-1, PoP
(`SAPI-Prince-of-Persia/build/ramdisk.hex`, na SD `/RAMDISK/POP1022.HEX`, CRC32 souboru `6DC3837D`, RAM disku
`DC95B1AE`): vše v pořádku. Mezi tím vždy `ramdisk verify` zálohy `/ZRMD/MARTIN_1022.HEX` (0 rozdílů) před nahráním
a `load` + `verify` po návratu (0 rozdílů). Varianta D (RPD-1 volba 1, MFC-1A volba 2) v `sd/README.md`; volba
ECMONu z PC: `bus poke F792 00 00 00` (podpis pryč, ECMON ukáže menu), reset přes web a číslice telnetem.

Varianty C (ECMON pro IDE-1 v PicoROM, PMD32-SD na 5Ch) a E (ZPS-4 Peřina, MOR62Z v PicoROM, RPD-1 + RMD-1
256 KB) vzorové karty prošly (`sd/README.md`), PicoROM zpět `ECMON_2k_Martin.bin`, `DPI.INI` varianta A.

Varianta B (emulovaný RAM disk s `HRY.HEX`, ZRMD-1 venku, Bad Apple naživo v pořádku) a F (emulace RAM-1V,
karta RAM-1V venku, `RAMT` 0 rozdílů) s Martinem; pořadí kvůli kolizím: SAPI vypnout, INI přepnout, karty vyměnit,
zapnout. Všechny varianty vzorové karty A–F prošly na DPI-1 (`sd/README.md`).

## 2026-10-22 21:28: DPI-1L s firmwarem z `main` (0.4.1 + web + oprava resetu s oknem), vzorová karta

DPI-1L v rámu místo DPI-1 (Martin), firmware z `main` (`build/dpi.elf` 17:30) přes `dpi keep` a `picotool`, CP/M
běžela dál. Dosud měla DPI-1L 0.4.0 bez opravy přetečení času.

| Zkouška | Výsledek |
|---|---|
| `dpi` | „DPI-1L firmware v0.4.1“ |
| CP/M (reset s telnetem, ECMON volba 3) | `DIR A:`, `B:`, `D:`, `E:`, `DPI INFO` „DPI-1L v0.4.1 (board 01)“ |
| 40 KB SD → A: → B: (`PIP [V]`) → SD | shodné |
| 5× reset SAPI | 5/5 `A>` |
| `mem` | halda nejvýš 1996 B z 34 764 B, cache 46 stránek |
| web: sloty (`web_slots.py` proti 192.168.1.184) | mlčící spojení ustoupí po 1 s, nedokončený požadavek 5,0 s, 4 MB za 13,4 s při obsazených slotech, 20/20 GET |

**Vzorová karta na DPI-1L** (původní obsah SD DPI-1L v `/_PUVODNI`, `SECRET.INI` a logy na místě): výchozí
`DPI.INI` beze změny platí (web `dpi.local`, D: `DEMO.2MB`, E: `SLUZEB_A.8SD`, IDE nové), varianta A (`DIR`, `DPI GET
/HRY/BKP.COM B:`, `TYPE D:CTIMNE.TXT`, `D:HELLO`), C (ECMON pro IDE-1) a E (Peřina) prošly. Na DPI-1L se ECMON volí
bez smazání podpisu (bus master do paměti nemá): po resetu zavede poslední volbu. **Past:** `sd sapi` hned po
kopírování souborů z Windows podruhé neprošel (karta zůstala v PC), na druhý pokus ano; po `sd sapi` vždy `sd`.
**Kontrola přetečení času na DPI-1L** (`wrap_l.py`, 21:39–22:55, poslední reset SAPI 21:39): v `LOG.TXT` žádné nové
„SAPI stopped“ (29 před i po), 8255 PMD32-SD dál C4, `DIR D:` 7/7. Oprava z 0.4.1 tedy platí i na DPI-1L.
**Vydáno 0.4.2** (`v0.4.2`: `.uf2` pro obě desky, `DPI_SD_DEMO-0.4.2.zip`), DPI-1L pak nahraná na 0.4.2.

## 2026-10-23 0:00: pád `ZRDT S` je vada karty RAM-1V; WAIT po `dpi restart` s emulací RAM-1V se neopakuje

DPI-1 s 0.4.2, Martinův `DPI.INI`, fyzická ZRMD-1 na 60h, CP/M (ECMON 3) přes telnet, `zrdt_s.py` (scratchpad).
`ZRDT S 64` jen čte RAM disk (16 384× stránka 256 B přes `INIR`, součet smyčkou `sumpage`, 64 součtů po 64 KB).

| Paměť | `ZRDT60.COM` (`sumpage` na 049Bh) | `ZRDT60P.COM` (posunutý o 257 B) |
|---|---|---|
| karta RAM-1V | **5× z 5 pád** ještě v prvním bloku; Z80 pokaždé jinde (PC 836Ah, 00E7h, 0028h, 0009h, …), zásobník rozbitý | 2× z 2 v pořádku, 64 shodných součtů, 74 s |
| RAM-1V emulovaná v DPI (karta venku) | **2× z 2 v pořádku**, součty shodné s `ZRDTP` | – |

Závěr: **vada je v kartě RAM-1V**, závisí na místě kódu (21. 10. vykonán `DJNZ` na 049Bh jako jiná instrukce). DPI
ani RAM disk to nejsou. March C- v `bench test` (20. 10., bus master) prošel, takže spíš čtení instrukcí (M1) nebo
časování než trvale vadná buňka; dál hledat bus masterem kolem 049Bh a programem na Z80.

**Z80 ve WAIT po `dpi restart` s emulací RAM-1V** (2× 18. 10., bod 10): `ram1v_restart.py` 10× `dpi restart` a 5× nahrání
firmwaru (`dpi keep` + `picotool`), po každém reset SAPI, ECMON 3 a `DIR D:`: **15 z 15 v pořádku**, WAIT nikdy
nedržený. S pokusy z 18. 10. 18 čistých od tehdejších oprav: uzavřeno jako neopakující se.

## Noc 22./23. 10.: vada karty RAM-1V chycená snifferem: čtení 049Ch občas vrátí D3 = 1 (FF místo F7)

Martin před spaním vyndal RAM-1V, promačkal čipy a vrátil ji. **Nepomohlo:** `B:ZRDT S 64` (z IDE, ne z Martinovy A:)
padl 20× z 20.

**Nástroj:** `bus trace` umí nově čekat déle (`bus trace <addr|any|low> [n] [s]`, s = 1–120 s; dřív jen 1 s)
a spouštěč `low` = první čtení instrukce (M1) z 0008h–00FFh, kam uletěný program skončí (0000h–0007h vynechané:
warm boot a volání BDOS). Záznam má i 32 cyklů před spouštěčem. Po dobu záznamu emulované porty neodpovídají,
proto `ZRDT` z A: (fyzická ZRMD-1) a sniffer zapnutý 0,3 s po spuštění (`zrdt_trace.py` ve scratchpadu).

**Zachyceno 3×** (u čtvrtého pádu sniffer vynechal cykly a záznam nic neříká):

```
 -5 M1  049B 10    DJNZ, operační kód správně
 -4 MR  049C FF    posun: karta vrátila FF, v paměti je F7 (bit D3 = 1 místo 0)
 -3 M1  049C FF    DJNZ s posunem FF skočí na 049Ch, FF = RST 38h
 -2 MW  D5AA 04    návratová adresa 049Dh na zásobník
  0 M1  0038 F9    program uletěl
```

Předchozí průchody smyčkou četly z 049Ch správně F7. Posunutý `ZRDTP` (stejné `10 F7` na 058Ch) chodí, takže jde
o **adresu 049Ch**, ne o datový vzor; 21. 10. totéž (`DJNZ` vykonaný jako jiná instrukce).

- **Bus master** (pomalý cyklus ~900 ns): F7 v 0400h–05FFh přečteno 3 591× (1,8 milionu čtení), **0 chyb**.
- **Saleae** (8 kanálů, 250 MS/s, 151 ms za běhu `ZRDT`): 8 884 čtení F7 po fetchi 10h; data platná 48–52 ns po
  /MR, **D3 se po /MR už nehne**, Z80 bere data 452–460 ns po /MR (sestupná hrana CLK v T3). Žádné z nich D3 = 1.
  Časová rezerva je tedy obrovská; chyba je vzácný zákmit (zhruba 1 z milionu čtení 049Ch), ne pomalá karta.
- **S RAM-1V emulovanou v DPI** (karta venku) `ZRDT` chodí (2/2).
- Uletěné programy Martinovu ZRMD-1 nepoškodily (rozdíl proti `/ZRMD/MARTIN_1022.HEX` jen soubory `R42.BIN`,
  `ZRDT.COM`, `ZRDTP.COM`, které jsem na A: dal já); ráno ZRMD-1 vrácená ze zálohy, `verify` 0 rozdílů.

**Další kroky (Martin, karta v ruce):** vyměnit SRAM na RAM-1V (nebo prohodit čipy a sledovat, jestli chyba
půjde s čipem na jinou adresu), zkusit kartu v jiném slotu, vyndat postupně ostatní karty (CGA-1V, AND-1V, MPH-1V)
a `ZRDT` znovu; Saleae analogově na D3 se spouštěčem by chtěl adresu (na DKS-1 nejsou adresní vodiče).

## 2026-10-23 dopoledne: chyba RAM-1V jde s čipem v patici A a potřebuje I/O na sběrnici

**Kdy se chyba projeví (Martinova otázka):** zapsané je správně, buňka 049Ch má i hned po pádu F7 (přečteno bus
masterem po `debug stop`); chyba je čtení za běhu programu. Saleae (8 kanálů, 125 MS/s, posledních 3 s před
zastavením, pád poznaný podle toho, že `ZRDT` přestal vypisovat součty, **bez snifferu**): vadné čtení 11 µs po
posledním správném průchodu smyčkou; **D3 jde na 1 za 56 ns po /MR spolu s D0 a D7 (48 ns) a drží celý cyklus**,
~OE_D DPI-1 nahoře (U3 zavřený, DPI nebudí), RDY nahoře. Karta tedy čistě vydala jiný bajt. Na adresách lišících
se od 049Ch jedním bitem FF není, ROM JPR-1V to není (vidí ji jen JPR-1V, při čtení 049Ch v ní je 2Eh).

V normálním režimu DPI otevírá U3 jen při čtení vlastních I/O portů (21 637 z 21 637 pulsů ~OE_D při IN), v režimu
„vše“ snifferu při každém čtení paměti (jako vstup).

**Čipy 62256 prohozené (A ↔ B):** `ZRDT` **24× z 24 v pořádku** (správné součty); zpět: **5× z 5 pád** (i chybné
součty, „Bdos Err“). Testy po krocích (`tests/z80/chipt*.asm`):

| Program | Kód smyčky | Buffer | Výsledek (čipy v původních paticích) |
|---|---|---|---|
| `CHIPT 04` / `84` (jen smyčka, bez I/O) | A / B | 2000h | 0 chyb, nikdy pád |
| `CHIPT2 04` (stránka ze ZRMD-1 `INIR`, pak smyčka) | A | 2000h (A) | součty pokaždé jiné (30FB, 514C, C510, 3FB0), bez pádu |
| `CHIPT3 04` | A | A000h (B) | pokaždé jiné (7C18, 6B52, FBB8) |
| `CHIPT3 84` | B | A000h (B) | **3× stejný B3F6**, `N` (bez `OUT 63h`) 2× 17C0 |

**Výklad:** čip, který byl a je v patici A, občas při čtení vrátí D3 = 1 místo 0; v kódu smyčky to většinou jen
změní výsledek (83h `ADD A,E` → 8Bh `ADC A,E`, 23h `INC HL` → 2Bh `DEC HL`, 30h `JR NC` → 38h `JR C`), občas pošle
program pryč (posun F7 → FF). ~~Projeví se jen s I/O provozem~~ **Oprava (`CHIPT4`, níže): I/O potřeba není**;
`CHIPT` součet nevypisoval, tiché chyby tedy neviděl. Druhý čip v patici A netrpí (24 běhů), patice A je tedy
v pořádku a citlivý je čip.
DPI to není. **Mechanismus zatím neznámý** (Martin: když je někde něco na hraně, projeví se to příště jinde):
dál měřit přímo signály čipu na kartě (/CE, /OE, /WE, dekodér, budič dat) se Saleae.

**`CHIPT4` (bez jakéhokoli I/O, `tests/z80/chipt4.asm`):** smyčka sčítá stránky paměti 0000h–CFFFh, které se pořád
mění (S), nebo je napřed zkopíruje `LDIR` do bufferu (C). Součet má být pokaždé stejný.

| Program | Kód smyčky | Součty |
|---|---|---|
| `CHIPT4 84 S` | čip v patici B | 7800 (první běh po startu, jiný obsah paměti), 9123, 9123 |
| `CHIPT4 04 S` | čip v patici A | 9FCE, 31CA, 200F, FA46, 07BF, 325B (pokaždé jiný) |
| `CHIPT4 04 C` | čip v patici A | 7ACE, 5AF9, A60E, A0B0 |

**I/O k chybě potřeba není:** čip v patici A při čtení (kód smyčky) občas vrátí D3 = 1 místo 0, s I/O i bez něj.
Výměna ZRMD-1 za ZRD-1V proto méně zajímavá; večer Saleae na signály čipu IC10 (/CS 20, /OE 22, /WE 27, I/O3 15)
a IC15 DIR (/READ). Podle schématu RAM-1V je datový budič IC15 (74LS245) trvale povolený (G na zemi), směr dává
/READ: když čip nebudí, vstupy LS plavou na 1 a na sběrnici jde FF (přesně hodnota zachyceného vadného čtení).

**Refresh to není (`CHIPT4 04 S ii`):** registr I dává při obnovovacím cyklu po každém M1 horní bajt adresy (CP/M
00h, refresh tedy do čipu A). S I = 80h (refresh do čipu B) součty pořád pokaždé jiné (3F7D, 7507, 946D, 5491, 6641),
s 00h také (0F90, 7C23, 8A54).

**Mapa čipu A (`CHIPT5`):** smyčka `sumpage` na pevném bufferu (A000h, čip B), referenční součet z kopie v čipu B,
pak kopie na hh94h pro hh = 05h, 09h … 7Dh, na každém místě 4096 běhů:

| Místo smyčky | Chybných součtů ze 4096 (běh 1 / 2) |
|---|---|
| **1194h–119Dh** | **16 / 10** |
| **6594h–659Dh** | **2 / 2** |
| ostatních 29 míst | 0 / 0 |

Spolu s **049Ch** (`ZRDT`) chybuje čip jen na několika konkrétních adresách a tam opakovaně: **slabé buňky** (uložená
0 v D3 se při rychlém čtení Z80 občas přečte jako 1, pomalé čtení bus masterem 1,8 milionu bez chyby). Dekódování nebo
rušení na sběrnici by chyby rozložilo po celém čipu. **Kontrola k důkazu:** `CHIPT6` (totéž pro čip v patici B,
místa 8494h, 9194h …) s dobrým čipem v patici B: 20 míst, samé 0. Večer: tento čip do patice B a `CHIPT6`; chyby na
9194h (a 8494h) = vadný čip s jistotou.

## 2026-10-23 odpoledne: debugger etapa 3 na DPI-1, dvojité NMI

- Etapa 3 (podmíněné body, `every`, `over` přes smyčku, `debug to`) ověřená na `DBGCOND.COM` pod CP/M, na webu
  i přes MCP; výsledky v [funkce/debug.md](funkce/debug.md) („Ověřeno 2026-10-23“).
- **Jednou se NMI vzalo dvakrát:** po `go` s bodem `010A if (0135)=07 every 3` se Z80 zastavil s PC 006Ah v obsluze
  (zásobník 006Ah, 0034h, 010Bh): druhé NMI přišlo hned po první instrukci obsluhy `LD (SSP),SP`. Puls byl 2 µs přes
  latch U9; do latche za tohoto stavu píše jen jádro 0 s vypnutým přerušením. Nejspíš zákmit při náběžné hraně
  /INT1, neměřeno (sonda na /INT1 nebyla).
- Pokus s druhým pulsem z DPI za 5–40 µs (dočasný firmware) okno 0066h/006Ah netrefil: druhé NMI přišlo vždy až po
  `LD SP,STK` a obsluha se rozbila úplně (PC 0000h, SP v obsluze). Proto oprava v obsluze, ne zahazováním rámce.
- **Oprava:** /INT1 dole až do STATE = 1, RETN na 0066h, pak /INT1 nahoru; proměnné o 2 B níž; EI před RETN podle
  IFF2. 30 NMI během zastavení: v půjčené RAM se změnil jen bajt 00BAh (návratová adresa 008Ah smyčky `wait`),
  program pokračoval správně, přerušení s `DBGCOND E` zůstala zapnutá.
- Kdyby se zákmit /INT1 měl zkoumat: Saleae na /INT1 (JPR-1V nebo sběrnice) a `debug stop` ve smyčce. Otevřený bod
  v `docs/plan.md` 10a a v repu DPI-1 `docs/navrh.md` (Martin: později).

## 2026-10-23 odpoledne: `bus run` odolný proti dvojitému NMI

- Můstek `bus run` pod CCP vracel FCB 1 na 0066h asi 12 µs po NMI; druhé NMI od náběžné hrany /INT1 (jako u
  debuggeru) by po té chvíli skočilo do dat FCB. Teď můstek čeká (HERE/GO), DPI mezitím drží /INT1 dole, pak RETN na
  0066h a /INT1 nahoru; přerušení CCP z `LD A,I`.
- Dočasný firmware se 3 NMI navíc v čekání můstku: `DBGCOND` s `A:X.Y`, `FOO.TXT B:BAR`, `D` a bez parametru:
  FCB 1, FCB 2, ocas i 0066h–0068h správně (přes `/api/v1/mem`; `bus peek` při zastavení ukazuje obsluhu debuggeru),
  IFF2 programu = IFF2 CCP (0 i 1). Čistý firmware: `HELLO.COM` (BDOS 9, `RET`) 10× text a návrat do CCP.
- `bus go` zůstává s pulsem (druhé NMI jen skočí znovu na začátek), viz [funkce/sapimem.md](funkce/sapimem.md).

## 2026-10-23 večer: podezřelý čip v patici B nechybuje; chyba = tento čip **a** patice A

Martin prohodil čipy 62256 (podezřelý z patice A do B, dobrý do A). `CHIPT6` (smyčka na 8494h, 9194h … CDh94h, tedy
tytéž buňky čipu jako 0494h, 1194h v patici A) a `CHIPT5` (patice A, teď dobrý čip), každý dvakrát po 4096 bězích
na místo:

| Test | Patice | Čip | Chybných součtů |
|---|---|---|---|
| `CHIPT6` 2× | B | podezřelý | **0 na všech 20 místech** (i 9194h a 8494h) |
| `CHIPT5` 2× | A | dobrý | 0 na všech 31 místech |

Odpoledne s podezřelým čipem v patici A: 1194h 16/10, 6594h 2/2, 049Ch v `ZRDT`. S dobrým čipem v A nic, s
podezřelým v B nic. **Chyba tedy není jen v čipu: potřebuje tento čip v patici A.** Nejspíš časová rezerva: čtení
instrukce (M1, nejtěsnější čtení Z80) z patice A má menší rezervu než z B (pozdější /CS nebo /OE, delší cesta dat
k IC15, napájení u IC10) a tento čip je na několika buňkách pomalejší, dobrý čip se do rezervy vejde. Přesně to, čeho
se Martin bál („tolerance na hraně“). **Další krok:** Saleae na /CS a /OE obou čipů (IC10 a IC6, piny 20 a 22) proti
/MR, /M1 a CLK na sběrnici, čtení instrukcí z obou patic (`CHIPT5`, `CHIPT6`), porovnat zpoždění /MR → /CS, /OE
a vůči okamžiku, kdy Z80 data bere.

## 2026-10-23 ~22 h: časování čtení instrukcí z patic A a B (podezřelý čip v B)

Ze schématu (`SAPI-karty/RAM-1V/RAM-1V.pdf`, list 2): /CS IC10 (A) = IC7 74LS138 Y0, /CS IC6 (B) = IC7 Y2, /CS IC2
(C) = Y1, bez dalších hradel. **/OE je společné všem čipům** = /READ z IC3B (74LS10, pin 6), totéž jde na DIR IC15.
Datové vývody všech čipů jsou jedna sběrnice DI0–DI7. Logicky jsou patice rovnocenné. Pozor: refresh (I = 0, adresy
00xxh) vybírá /CS patice A, /MR přitom neběží.

Saleae 250 MS/s (0 /CS A, 1 /CS B, 4 /OE, 6 /MR, 8 D3 na IC10, 10 D3 na sběrnici, 12 CLK, 13 /M1; analogově VCC
IC10). `bus run` CHIPT5 (smyčka v A) a CHIPT6 (smyčka v B), MPH-1V kvůli sondám venku:

| Čtení instrukce | /OE po /MR | D3 ustálená, čip | D3 ustálená, sběrnice | Z80 bere (CLK T3) |
|---|---|---|---|---|
| z patice A (105 tisíc) | 20–24 ns | 36–40 ns | 48–56 ns | 328–332 ns |
| z patice B (94 tisíc) | 20–24 ns | 36–40 ns | 44–56 ns | 328–332 ns |

- Rezerva dat je asi 280 ns v obou paticích. **O čas přístupu nejde.**
- /CS bez zákmitů: nejkratší puls 484 ns a v žádném ze 140 tisíc čtení se /CS během /MR nepohnulo.
- VCC u IC10: 5,055–5,115 V (vzorkováno 50 MS/s, rychlé špičky by tím ušly).
- Rozdíl v provozu: se smyčkou v A je /CS A dole souvisle ~10 µs (čtení i refresh), /CS B při smyčce v B
  přepíná každých ~1,8 µs. Při I = 80h (refresh do B) ale čip v A chyboval taky.
- Chybné čtení dává FF místo F7. Totéž by dal čip, který nebudí D3 (vstupy LS „visí“ v 1). **Další krok:** podezřelý
  čip zpět do A a D3 na IC10 pin 15 analogově: buzená 1 (~4 V) = čip čte buňku špatně, ~1,5 V = čip D3 nebudí.

## 2026-10-24 ráno: chyba zpět s čipem v patici A, i bez MPH-1V

Martin večer při sundávání sond nevěděl, který čip je kde, ráno vrátil podezřelý čip „do A“ a MPH-1V do rámu:
- `CHIPT5` (A): **pád** bez jediného vypsaného místa (Z80 na PC 2659h, kopie smyčky u 2594h, SP mimo program);
  `CHIPT6` (B): 0 na všech 20 místech. Podezřelý čip je tedy v A a chyba je zpět.
- Bez MPH-1V (kvůli sondám musí ven): `CHIPT5` 1. běh po místech 05h, 09h, 0Dh **odešel** s „Full ?“ do CCP
  (na místě 11h, tedy 1194h, kde čip chyboval i 23. 10.), 2. běh 31× 0. MPH-1V s chybou nesouvisí; chyba je
  přerušovaná (jeden běh spadne, další projde).
- Sondy přímo na IC10/IC6 ověřené (/CS A, /CS B, /OE, /WE, D3 na čipu analogově = D3 na sběrnici ve 168 797 čteních,
  VCC 5,06–5,11 V). `CHIPT7` (nový, `tests/z80/chipt7.asm`: smyčka pořád na 1194h, zásobník a proměnné v B, chybný
  součet zapíše 7F00h v A = spouštěč Saleae na /WE při /CS A dole): **143 tisíc běhů bez chyby**. `CHIPT8` (totéž se
  zásobníkem v A jako `CHIPT5`) 57 tisíc běhů bez chyby. `CHIPT5` znovu (ráno dvakrát padal): **31× 0**.
- **Chyba se projevuje hlavně za studena:** oba ranní pády `CHIPT5` přišly do minuty až dvou po zapnutí SAPI, na
  zahřáté sestavě (asi 30 min a déle) běží všechno čistě. Další krok: SAPI 10–15 min vypnuté, po zapnutí hned
  `CHIPT7` se Saleae čekající na první chybný součet.

## 2026-10-24 dopoledne: háčky Saleae na IC10 chybu maskují; RAM disk A: poškozený pádem a obnovený

- **Poškození A: (ZRMD-1):** po ranních pádech `CHIPT5` chyběla na A: polovina adresáře (`DPI?`). Proti záloze
  `MARTIN_1022.HEX` 8 556 B jinak: adresář 008000h–008FFFh (v něm text `hh94h (of` z `CHIPT5`), blok 028000h, šest
  záznamů po 128 B s kódem BDOS a ovladače ZRMD (`0E 63 ED 79`) a 1 B na 002F00h. Ujetý program prošel BIOSem a zapsal
  paměť na RAM disk. Stav uložen (`/ZRMD/NOW_1024.BIN`, CRC32 A7DA40A0), Martin svolil obnovu: `sapi reset`,
  `ramdisk load /ZRMD/MARTIN_1022.HEX`, `verify` 0 differ. **Po každém pádu testu porovnat ZRMD-1 se zálohou.**
- S háčky Saleae přímo na IC10 (piny 14 zem, 15, 20, 22, 27, 28) a IC6: `CHIPT7` 143 tisíc + 200 tisíc běhů (konzole
  AND-1V i telnet), `CHIPT8` 57 tisíc, `CHIPT5` celý, studený start po 15 min (10 min) – **nic**. Konzole ani studený
  start rozhodující nejsou.
- **Bez háčků na IC10/IC6** (sondy na sběrnici zůstaly): `CHIPT5` 3×: 1. běh spadl hned na místě 05h, 2. a 3. běh se
  po místě 11h (1194h) restartoval od začátku (ujetí na 0100h). **Háčky chybu maskují.** Podezření: zem (háček na
  IC10 pin 14 přidává čipu A cestu země) nebo kapacita sondy (~10 pF) na D3 / /CS. Další krok: jen zem na IC10 pin 14.
- **Který háček maskuje:** jen zem na IC10 pin 14: `CHIPT5` 1. běh po místě 0Dh ujel až do zavaděče (SAPI samo
  nastartovalo znovu, „B,C: FDC1“), 2. běh zaseknutý v BDOS/BIOS (E6D5h); RAM disk tentokrát beze změny. **Zem a háček
  na IC10 pin 20 (/CS):** 3× `CHIPT5` celý, 31× 0. Sonda (~10 pF, 1 MΩ) na /CS čipu A chybu odstraní.
- **Mechanismus (hypotéza):** krátký zákmit /CS A (výstup Y0 dekodéru IC7, kratší než jednotky ns, sonda ho utlumí,
  proto ho Saleae 23. 10. neukázala) čip na okamžik odpojí, D3 visí v 1 (F7 → FF). Jen na některých adresách: zákmit
  nejspíš z povolovacích vstupů IC7 (G1 pin 6 z IC18 P=Q, G2A pin 4 z IC8 A=B, komparátory děr podle A11–A15) při
  určitém přechodu adresy. Dobrý čip má vstup /CS méně citlivý; Y2 (/CS B) takový zákmit nemá.
- Další krok: Saleae na vstupy IC7 (G1, G2A, A, B), na IC10 nic, spouštěč /MW při A15 = 0 (`CHIPT7`); ověření opravy
  kondenzátorem 22–47 pF z IC10 pin 20 na zem.

## 2026-10-24 poledne: vstupy dekodéru IC7, zvonění A15

Saleae 250 MS/s na IC7 (74LS138): 0 G1 (pin 6), 1 G2A (pin 4), 2 A (pin 1, z IC4), 3 B = AI15 (pin 2), zem pin 8; na
IC10 nic. CP/M čeká na klávesu:
- G1 = 1, G2A = 0, A = 0 za celých 185 ms beze změny (komparátory děr IC8, IC18 a multiplexer IC4 v klidu).
- **AI15 zvoní:** na sestupné hraně (1 → 0) po 20 ns vyskočí na ~4 ns zpět přes práh.

| Práh Saleae | A15 sestupně se zákmitem | A15 náběžně se zákmitem | G1, G2A, A |
|---|---|---|---|
| 3,3 V | 0 | 0 | bez hran |
| 1,8 V | 4 670 z 73 tisíc (6 %) | 0 | bez hran |
| 1,2 V | velmi mnoho | velmi mnoho | bez hran |

Vstup LS138 překlápí asi 1,3–1,5 V. **Hypotéza mechanismu:** při přechodu z horní půlky paměti do dolní (A15 1 → 0)
dekodér přepne Y2 → Y0 a zákmit AI15 udělá na /CS A krátký puls zpět do 1: čip A se na začátku přístupu vybere,
na okamžik odpojí a vybere znovu. Podezřelý čip to na několika slabých buňkách nevydrží (D3 přečtena jako 1), dobrý
čip ano. Náběžná hrana A15 (přechod do patice B) je čistá, proto /CS B takový puls nemá. Sonda na /CS (~10 pF) puls
utlumí, proto s háčkem na IC10 pin 20 chyba mizí. Ověření: záchyt chybného čtení s háčky na IC7, kondenzátor na AI15
(IC7 pin 2) nebo na /CS A proti zemi.

## 2026-10-24 13:20: chybné čtení chycené s háčky na IC7 (na IC10 nic)

`CHIPT7`, Saleae spouštěná zápisem do dolní půlky (/MW při A15 = 0): spustila se po 1,8 s zápisem ujetého programu
(PUSH se zničeným SP), 8 ms před ním je chybné čtení:
- Smyčka na 1194h: `7E 83 5F 30 01 14 23 10 F7`. Na 5,6908 ms se **posun DJNZ na 119Ch (F7) přečetl s D3 = 1**
  (FF), DJNZ skočil o −1 a program ujel. **Je to tentýž bajt jako 049Ch v ZRDT** (smyčka `sumpage` na 0494h) a 659Ch
  v `CHIPT5`: všechna chybová místa jsou posun F7 té smyčky; slabé jsou jen buňky D3 na 049Ch, 119Ch, 659Ch.
- Čtení operandu hned po M1 instrukce DJNZ a jejím refreshi. A15 v 0 už několik cyklů, **G1, G2A a A v klidu**:
  zvonění A15 (sestupná hrana) toto čtení nespustilo. I = 00h (refresh vybírá /CS A), ale 23. 10. chyboval čip i s
  I = 80h, takže trvale vybraný čip podmínkou není.
- Platí: sonda (~10 pF) na /CS A chybu odstraní, zem sama ne. **Hypotéza:** rušení / skákání země na /CS A při přepnutí
  mnoha adresních vodičů (00xxh → 119Ch); dobrý čip ho snese, slabé buňky podezřelého čipu ne. Změřit by to chtělo
  osciloskop (≥ 200 MHz, krátká zem) na IC10 pin 20 proti pinu 14. Ověření opravy: 22–47 pF z IC10 pin 20 na pin 14.
- Program se po ujetí sám vrátil do smyčky (PC 1194h, počítadlo chyb 0); RAM disk 0 differ.

## 2026-10-24 13:54: D3 analogově přímo na čipu při chybném čtení: čip aktivně vydá 1

Saleae: analog 50 MS/s (šířka pásma 5 MHz) 2 VCC IC10 pin 28, 4 /OE IC10 pin 22, 8 D3 IC10 pin 15; digitál 500 MS/s
3 A15 (IC7 pin 2), 7 /MW; zem IC10 pin 14; **na /CS nic**. `CHIPT7` ujel po 3,7 s, spouštěč na PUSH do dolní půlky.
Průchod smyčky před ujetím (z /OE: M1 ~340 ns, operand ~470 ns):

| Čtení | Bajt | D3 na čipu |
|---|---|---|
| M1 1194h | 7E | 2,6 → 4,1 → 5,2 → 5,5 → 5,0 V |
| data A0xxh | – | 5,0 V |
| M1 83, 5F, 30 | | 0 / 5 / 0 V |
| operand 01 | | 0 V |
| M1 14, 23, 10 | | 0 V |
| **operand 119Ch** | **F7** | **2,6 → 4,0 → 5,2 → 5,5 → 5,0 V** |

- Při chybném čtení čip D3 **aktivně budí do 1** stejným průběhem jako správnou jedničku (nevisí kolem 1,5 V). Čip
  uvnitř přečte buňku špatně, výstup není odpojený.
- Háček na D3 (pin 15) chybu nemaskuje, VCC 5,04–5,09 V klidné (v pásmu 5 MHz). Masku dělá jen sonda na /CS A.
- **Shrnutí mechanismu, jak ho teď známe:** podezřelý čip 62256 má slabé buňky D3 na 049Ch, 119Ch, 659Ch (posun DJNZ F7
  ve smyčce `sumpage`). V patici A je čte občas jako 1 (aktivně), v patici B nikdy. Sonda ~10 pF na /CS A chybu
  odstraní; vstupy dekodéru IC7 jsou při chybě v klidu. Nejpravděpodobněji rušení na /CS A (výstup Y0) rozhodí vnitřní
  čtení slabé buňky. Přímé změření by chtělo osciloskop na IC10 pin 20 proti pinu 14.

## 2026-10-24 odpoledne: kondenzátor 22 pF na /CS A chybu odstraní

Martin připájel 22 pF mezi IC10 pin 20 (/CS) a pin 14 (GND), **všechny háčky z karty sundané**, MPH-1V venku,
podezřelý čip v patici A:

| Podmínky | `CHIPT5` (31 míst × 4096 běhů) | `CHIPT7` (smyčka na 1194h) |
|---|---|---|
| bez háčků, bez kondenzátoru | 3 ze 3 spadly / restart | ujel do několika sekund |
| 22 pF na /CS A | **3 ze 3 čisté** (0 chyb, žádný restart) | **405 504 běhů za 20 min, 0 chyb** |

RAM disk po testech 0 differ. **Závěr:** chybu dělá kombinace podezřelého čipu (slabé buňky D3 na 049Ch, 119Ch, 659Ch,
při chybě je čip uvnitř přečte jako 1 a aktivně vydá) a rušení na /CS patice A (výstup Y0 dekodéru IC7). Kapacita
22 pF (nebo sonda ~10 pF) rušení utlumí a čip pak čte správně; dobrý čip ho snese i bez ní. Přesný tvar rušení by
ukázal osciloskop (Martin má Siglent SDS2354X Plus a PicoScope 3206D, zatím ve skladu). Kondenzátor zpozdí /CS o pár
ns, rezerva čtení je ~280 ns. Doporučení: podezřelý čip vyměnit (Martin objedná), kondenzátor lze nechat; pro RAM-1V
zvážit malou kapacitu nebo sériový odpor ~33–47 Ω na výstupech Y0–Y2 dekodéru IC7.

## 2026-10-24 odpoledne: důkladné testy RAM-1V (`RAMX`, `bench test`) s 22 pF na /CS A, podezřelý čip v A

- Normální sestava (MPH-1V zpět v rámu): `CHIPT5` 31× 0.
- **`RAMX`** (nový: `tests/z80/ramx.asm`, `tools/ramx.py`; samostatný program na Z80 v plné rychlosti, výsledky čte
  DPI přes web): obě poloviny (0000h–7FFFh s programem na 8000h, 8000h–F7FFh s programem na 0100h), registr I = 00h,
  80h, C0h (refresh do patice A / B), na každé kombinaci March C- na 4 pozadích (00, 55, 33, 0F), vzor podle adresy
  (2 klíče, i s inverzí), LFSR data (2 semínka), putující bit (8× jednička, 8× nula), střídání b / /b (2 bajty: všech
  8 datových vodičů přepíná při každém čtení), „kladivo“ (X, zrcadlo lo + hi − X, X, zrcadlo) a **běh kódu**: celá
  polovina náhodnými instrukcemi ADD, SUB, XOR, CP s registry i konstantami a RLCA, RRCA, CPL, INC, DEC, CCF, NOP
  (každý bajt čtený jako operační kód nebo operand hned po M1, jako u vady), výsledek A porovnaný s výpočtem v Pythonu
  (generátor ověřený nezávislým emulátorem, D3 0 → 1 v operandu změní výsledek 60/60; se špatnou očekávanou hodnotou
  test hlásí 20/20). 6 variant kódu × 200 průchodů na kombinaci, 2 kola: **228 testů, 0 chyb** (19 min).
- **`bench test RAM-1V`**: 0000h–F7FFh, 4 průchody a March C- ×2 bus masterem i na Z80: ok. RAM disk 0 differ.
- Pozor při psaní testů: program zastavený v HALT má zásobník ve své polovině; nahrát kód do té poloviny a pak
  `bus go` = NMI uloží návratovou adresu doprostřed kódu (`ramx.py` napřed spustí prázdný běh v druhé polovině).

## 2026-10-24 večer: RAMTEST.COM (bez DPI) a jeho ověření na vadném čipu

`tests/z80/RAMTEST.COM` ([funkce/ramtest.md](funkce/ramtest.md)): test celé TPA pod CP/M bez DPI pro kohokoli.
Režimy: běžný (každý bajt jako operand po M1 + datové testy), `H` (řetězy operandů), `L` (smyčka ZRDT posouvaná
po bajtu, FFh kolem, past `RST 38h`), rozsah `lo hi`, tečky jako známka běhu. Vadný čip v A **bez 22 pF**
(`CHIPT5` 2× ujel): běžný 3 kola a `H` 2 kola + 41 kol na 1100h–11FFh **0 chyb**; `L 1100 11FF` **380 chyb** za
2 kola (skoky mimo z poloh 1104h–1142h; první verze bez pasti zamrzla, ujetý program přepsal paměť vzorkem 00 2E,
RAM disk 0 differ); `L 6500 657F` **25 chyb**; kontrola `L 9100 913F` na dobrém čipu v B **0**. Slabina se tedy
projeví jen ve smyčce s DJNZ a čtením dat z druhé patice, a dnes na mnoha polohách (23. 10. mapa `CHIPT5` jen
1194h a 6594h).
- Martin vyzkoušel `RAMTEST` sám, i **bez karty DPI-1 v rámu**: bez kondenzátoru 22 pF na /CS A najde chyby,
  s ním žádné. Hlášky upravené na 64 sloupců AND-1V, klávesa ukončí test do 1–3 s (BIOS SAPI během výpisu
  nekontroluje Ctrl-S / Ctrl-C). Novou verzi na B: jsem nahrál bez psaní na klávesnici SAPI: `bus run
  /DPITEST/DPI.COM GET /DPITEST/RAMTEST.COM B:RAMTEST.COM` (DPI.COM ze SD karty s příkazovým řádkem).

## 2026-10-24 20:52: hodiny 72421 na ZRMD-1 znovu nastavené

`bench check` ukazoval hodiny ZRMD-1 ve stavu STOP, TEST s časem 20.10.2026 20:27:00. Registry (70h–7Fh, horní nibble
čte F): CD 2, CE 1 (výstup zamaskovaný), **CF E = TEST, 24 h, STOP**: obvod se po vybití superkapacitoru (karta
byla venku z rámu) probudil v nedefinovaném stavu. Nastaveno bus masterem (`bus out`) podle místního času PC (NTP):
CF 7 (TEST 0, 24 h, STOP, RESET), číslice S1…Y10, W (0 = neděle, sobota 6), CD 0, uvolnění CF 4 přesně na začátku
sekundy. 5 s poté karta ukazovala 24.10.2026 20:52:35, PC totéž; CF 4 (běží, 24 h).

## 2026-10-24 21:10: kontrola fyzických karet na portech emulovaných karet (DPI-1)

Martin dal na chvíli do rámu fyzickou DSM-1V, emulovaná DSM-1 běžela na 10h–17h dál a DPI nic nehlásilo (zná jen
`[bench]`). Nově `bench check` (2 s po rozběhnutí SAPI) čte registry emulovaných karet bus masterem s nabitou
sběrnicí ([konfigurace.md](konfigurace.md)). Ověřeno:
- Bez fyzických karet na jejich portech (MFC-1A 04h, DSM-1 11h/15h, DPP-1 2Ah/2Eh, IDE-1 5Ah/5Eh) se vrací přesně
  náboj 00h / FFh: **DPI-1 si při bus masteru sám neodpovídá**, falešný poplach nehrozí.
- Zkouška s kolizí bez zásahu do rámu: ZRMD-1:70-7F dočasně z `[bench]`, emulovaná RTC 72421 zapnutá na 70h, kde
  jsou fyzické hodiny ZRMD-1. Nejdřív jen hlášení: „RTC 72421: a physical card answers on 70h too (F1 / F1)“. Pak
  ostře: karta vypnutá (`enable=0`, `clash=70`), DPI se restartovalo, po startu problém s radou `card on rtc`;
  `card on rtc` zapsal `enable=1`, `clash=0`. Původní `DPI.INI` vrácené (shodné se zálohou), start bez problémů.
- **Změna téhož večera:** vypnutí v `DPI.INI` se neosvědčilo (Martin: DSM-1V vytažená, emulovaná DSM pořád vypnutá,
  web hlásil kolizi a BIOS dal konzoli na neexistující seriák, protože plovoucí sběrnice na 10h vypadá jako
  připojený terminál). Teď se emulovaná karta jen **ztlumí** (neodpovídá na čtení) a kontrola proběhne při každém
  startu SAPI hned po rozběhnutí; bez fyzické karty se emulace vrátí a problém zmizí (`config_problem_drop`). Ve vaně
  na webu je ztlumená karta šedá s červeným rámečkem „KARTA V RÁMU“. Ověřeno: emulované hodiny na 70h proti
  fyzickým (ztlumené, `muted` v `/api/v1/status`), Martin naostro s DSM-1V (zasunutá: DSM-1 ztlumená, obojí červeně
  ve vaně); po vrácení `DPI.INI` a vytažení DSM-1V start bez problémů, `bench check` „no physical card on the ports
  of the emulated cards“.

## 2026-10-24 22:00: regrese DPI-1L s 0.4.3 před vydáním

DPI-1L (COM14, 192.168.1.184) v rámu místo DPI-1, firmware 0.4.3 (z `main`), na SD vzorová karta (původní obsah
v `/_PUVODNI`). DPI-1L nemá bus master do paměti, ECMON proto bootuje poslední volbu; po testech pamětí to byla MFC,
takže start přes vypnutí a zapnutí SAPI (menu ECMONu) a `3` telnetem na 2323.

- CP/M z ZRMD-1 (A:), `DIR` A:, B:, D:, E: v pořádku, `DPI INFO`: „DPI-1L v0.4.3 (REVD 0.4 'D', board 01)“.
- 40 KB náhodných dat SD → B: (`DPI GET`) → D: (`PIP … [V]`) → SD (`DPI PUT`): shodné.
- 5× `sapi reset`, pokaždé `A>`; `/api/v1/status`: fw 0.4.3, karty DSM-1, DPP-1, IDE-1, Repository, `emu` prázdné,
  žádné problémy.
- `bench check` bez řádku `emulated` (kontrola fyzických karet na portech emulovaných jen na DPI-1, správně);
  `bus run` a `debug` hlásí neznámý příkaz (jen DPI-1, správně). Halda nejvýš 4972 B z 33644 B.
- ZRMD-1 proti `MARTIN_1022.HEX`: 6873 rozdílů, oprávněné (Martin mezitím nahrál na A: `RAMTEST.COM`, adresář
  89A0h). Nový stav uložený jako `/ZRMD/NOW_1024B.BIN` (CRC32 `96E704AD`) na SD DPI-1L.

Regrese prošla, **vydáno 0.4.3**.

## 2026-10-24 23:00–00:30: /INT1 (NMI) analyzátorem, možný zákmit (bod 10a plánu)

Saleae Logic Pro 16, zapojení ověřené po každé změně (CLK 250 ns, /M1 na Z80 shodné se sběrnicí, D0/D3/D7 podle
`bus peek` známých bajtů, FI2 500 ns, /HLDA při `bus peek`, /INT1 u DPI shodné s /NMI u Z80):

| Kanál | Signál | Kanál | Signál |
|---|---|---|---|
| 0 | FI2 (sběrnice pin 60) | 7 | /MW |
| 1 | RDY (pin 3) | 10 | D3 |
| 2 | /HLDA (pin 5) | 11 | Z80 pin 17 /NMI (zem pin 29) |
| 3 | Z80 pin 27 /M1 (zem pin 29) | 12 | CLK CPU (zem Z80 pin 29) |
| 4 | DPI-1 U10 pin 10 /INT1 (zem U10 pin 7) | 13 | /M1 sběrnice |
| 6 | /MR | 14, 15 | D0, D7 |

- Bez zemních drátků u Z80 měl kanál 3 (/M1 na Z80) špičky 10 ns při hranách CLK, sběrnice ne. Se zemí zmizely
  (přeslech v sondě). Zemi u sond na čipech vždy připojit.
- **Pull-up na /INT1 je:** v klidu 5,05 V na DPI i na Z80.
- **Sestupná hrana** (analogově 50 MS/s): z 5 V na 0,3 V za ~60 ns, podkmit −0,16 V, pak 0,3 V. **Náběžná hrana**
  (uvolnění po zastavení): RC, z 0,8 V na 4 V asi za 100 ns, monotónní.
- **Špičky:** digitálně (250–500 MS/s, práh 1,8 V) jsou na /INT1 i se zemí krátké špičky 4–6 ns nahoru, na DPI
  i na Z80 současně, většinou 8 ns po hraně CLK (FI2 má hrany 0–10 ns po CLK). Analogově je Saleae nezachytí
  (vzorek 20 ns, šířka pásma), výška neznámá, přes 1,8 V. **Jsou jen tehdy, když DPI drží RDY dole** (16 ze 17;
  `debug stop` dává WAIT asi 3,2 µs před stažením /INT1 a 3,2 µs po něm). Po uvolnění RDY přestanou, i když /INT1
  zůstane dole ještě 5 ms. Samo RDY (týž 74LS05 U10) je v té době čisté. Mechanismus neznámý (přeslech na DPI-1
  mezi WAIT/RDY a /INT1, zem U10, nebo JPR-1V ve WAIT).
- **Z80 na ně nereaguje:** 100× `debug stop` / `go` v CP/M (skript `la/nmi_count.py` ve scratchpadu): PC nikdy
  v obsluze (0066h–00D1h), SP podle adresy v CP/M (D935h, u F26Bh D937h, u E433h a E82Ch D933h), žádné dvojité
  NMI. Dřív (23. 10.) 1 ze ~40, tehdy ještě s pulsem 2 µs; 0 ze 100 by náhodou při 1/40 vyšlo asi v 8 %.
- Závěr zatím: hrany v pořádku, dvojité NMI se nepotvrdilo. Pro rev 1.1 případně zvážit (`SAPI_DPI-1/docs/navrh.md`).

## Noc 2026-10-24/25: `RAMTEST L` přes celou TPA s 22 pF na /CS A

Vadný čip 62256 dál v patici A karty RAM-1V, kondenzátor 22 pF na /CS A (IC10 pin 20 → 14). Martin pustil
`RAMTEST L` (bez rozsahu: 1BC4h–D5FFh, každá poloha smyčky 64×) asi v 0:30, DPI-1 v rámu s 0.4.3, sondy Saleae na
JPR-1V a DPI-1 zapojené. Ráno tečky dál přibývaly (dva snímky obrazovky po několika sekundách), Martin klávesou
ukončil: **2 kola, 0 chyb.** S kondenzátorem tedy vadný čip v režimu smyčky přes celou paměť nezlobí; bez něj našel
týž režim na 1100h–11FFh 380 chyb (`docs/funkce/ramtest.md`). Čip se stejně vymění, až dorazí nový.

## 2026-10-25 dopoledne: rozbor schémat RAM-1V a JPR-1V, zemní drát IC10 pin 14 – IC7 pin 8 místo 22 pF

**Rozbor schémat** (RAM-1V.pdf list 2, JPR-1V.pdf a PNG, ARB-1C; více nezávislých rozborů s ověřením proti
schématu, měřením a časování Z80/62256):
- /CS A = IC7 74LS138 Y0 (pin 15) → IC10 pin 20 a vstup IC3C (74LS10, /READ). Bez R a C, /MR se do dekódování
  nedostává (při prázdné S4 je /CS A = NOT AI15 přes IC16A LS244 a IC7). Vodič vede přes celou kartu
  (IC3 → IC7 → IC10), zem IC7 je pin 8, zem IC10 pin 14. Patice se liší jen v /CS (/OE = /READ z IC3B, /WE, data
  a IC15 jsou společné). Adresy budí IC14/IC16 (LS244) trvale, 8282 na ARB-1C jsou průchozí: čip vidí i refresh
  adresu I:R a PC+1 ve vnitřních taktech. JPR-1V: /MR z /MREQ a /RD (IC14 LS32, IC21 LS125), při refreshi /MR
  není. STSTB na RAM-1V nevede.
- Logický zákmit: při zachycených chybách (24. 10.) byly vstupy IC7 v klidu, logika ho tedy nedělá. Vyvráceno:
  zvonění AI15 jako hlavní příčina, souboj LS245, přeslech z /READ či STSTB, zbytek na bitových vodičích po
  prodlouženém M1, zákmit /WE. Zbyla hypotéza: rušení vodiče /CS A vůči zemi IC10 (rozdíl zemí IC7/IC10 nebo
  zvonění) a slabý čip. Proč jen smyčka ZRDT, zůstalo otevřené (režim H zkouší každý její rys zvlášť a nenajde nic).
- Smyčka: 46 T, 6–7 cyklů M1 s refreshem, 3 čtení, žádný zápis; při I = 00h v každém M1 dvě změny adresy bez hrany
  /CE (PC → I:R na T3↑, I:R → další adresa na T1↑); INC HL má M1 6 T, DJNZ 5 T. Chybné čtení je operand DJNZ
  s největší rezervou (data 36–40 ns po /MR, Z80 je bere 452–460 ns po /MR): o čas přístupu nejde.

**Pokus:** Martin odpojil kondenzátor 22 pF a dal měděný drát asi 1 mm² z IC10 pin 14 na IC7 pin 8. SAPI čerstvě
zapnuté (chyba se dřív projevovala hlavně za studena), podezřelý čip v A, sondy jen na JPR-1V a DPI-1 (na RAM-1V
nic), MPH-1V v rámu:

| Test | Bez drátu a bez 22 pF (24. 10.) | S drátem, bez 22 pF (25. 10.) |
|---|---|---|
| `CHIPT7` (smyčka na 1194h) | ujel do několika sekund | **~106 000 běhů za 9 min, 0 chyb** |
| `CHIPT5` (31 míst × 4096) | 3 ze 3 spadly / restart | **3× 31× 0** |

ZRMD-1 proti záloze `/ZRMD/PRED1025.BIN` (CRC32 96E704AD, uložena před testy): 0 differ.

**Kontrola nejcitlivějším testem: drát chybu NEodstranil.** Martin pustil `RAMTEST L 1100 11FF` (s drátem, bez
22 pF): hned v první poloze 12 hlášení `skok mimo z 1100` (smyčka ujela do FFh, past `RST 38h`, součty náhodné
proti 80h), pak dál jen počítal (nejvýš 12 výpisů za kolo). Po klávese tabulka slabých míst (poloha smyčky, vadné
bity součtu, počet; souhrnný řádek odrolal): mimo jiné 1103h FF 14×, 1104h 12×, 1105h 8×, 1106h–1108h, 110Ah, 1110h,
1118h–111Ch 9–13×, 111Dh–1121h. 24. 10. bez opravy začínaly chyby až od 1104h; teď (hned po zapnutí) už od 1100h.
ZRMD-1 po testu 0 differ. `CHIPT7` a `CHIPT5` zkoušejí jen polohy hh94h, proto s drátem nic nenašly.

**Závěr:** rozdíl zemí IC7–IC10 hlavní cesta rušení není (drát nepomohl), kondenzátor 22 pF na /CS A ano (noc
24./25. 10. celá TPA 0 chyb). Další krok: drát + 22 pF stejným `RAMTEST L 1100 11FF` (očekávání 0), případně 22 pF
přesunout na IC7 (pin 15 → pin 8): léčí-li i tam, je to rušení celého vodiče /CS A, léčí-li jen u IC10, místní
vstup čipu.
- **Drát + 22 pF zpět na IC10 pin 20 → 14:** týž `RAMTEST L 1100 11FF` krátce po předchozím: **kolo 1 (I = 00h),
  0 chyb** (247 poloh × 1024 běhů, i 1100h–1121h, které bez kondenzátoru chybovaly), běží dál. Rozhoduje tedy
  kondenzátor na /CS A, ne zem mezi IC7 a IC10.
- **Drát + 22 pF přesunutý k IC7 (pin 15 → pin 8), u IC10 nic:** `RAMTEST L 1100 11FF` **kolo 1 (I = 00h), 0 chyb**,
  běží dál. Kondenzátor tedy pomáhá kdekoli na vodiči /CS A, i u výstupu dekodéru. Rušení je na celém vodiči
  /CS A (nebo v hraně výstupu Y0 IC7), ne jen místně na vstupu čipu; slabý čip je na ně citlivější než dobrý.
  Pro RAM-1V doporučení: malá kapacita (22–47 pF) nebo sériový odpor 33–47 Ω na výstupech Y0–Y2 dekodéru IC7.
- **Dál (až dorazí díly):** osciloskop Siglent SDS2354X Plus s vlastní odporovou sondou (1 kΩ + koax 50 Ω,
  pod 1 pF) na IC10 pin 20 proti pinu 14 bez kondenzátoru, za běhu `RAMTEST L 1100 11FF`; plán, nákup a zapojení
  v [osciloskop.md](osciloskop.md). Stav karty teď: drát IC10 pin 14 – IC7 pin 8 a 22 pF u IC7 (pin 15 → 8).

## 2026-10-25 odpoledne: zásobník jádra 0 v hlavní SRAM, měření kolizí v bankách, regrese DPI-1

**Proč:** při plné zátěži šel zásobník jádra 0 (6 KB ve scratch Y a X) na 5176 B, statický nejhorší případ ~7,5 KB
(`docs/funkce/pamet.md`, „Zásobníky“). **Co:** zásobník jádra 0 horních 16 KB hlavní SRAM (0x2007C000–0x20080000,
`firmware/ld/section_end.incl`, `HEAP_LIMIT`), MSPLIM na obou jádrech (`PICO_USE_STACK_GUARDS`), `stackmon` na nové
místo, nový příkaz **`bus perf lo|hi|loa|hia|scr [s]`** (čítače BUSCTRL: přístupy a kolize v bankách SRAM, timer
po 10 ms sčítá, hlavní smyčka běží dál). Nezávislá kontrola (3 pohledy + ověření nálezů): bez vady; doplněn ASSERT
linkeru pro 64 KB RAM-1V, `tools/memmap.py`, komentáře k chování při přetečení.

**Kolize v bankách (`bus perf`, za s), před (0.4.3 + `bus perf`) a po:**

| Stav | SRAM0–3 kolize | SRAM4–7 kolize | SRAM8 přístupy | SRAM9 přístupy | čtení z okna/s |
|---|---|---|---|---|---|
| CP/M v klidu, před | 12,8 M | 42 000 | 12,9 M | 20,6 M | – |
| CP/M + web, před | 12,8 M | 27 000 | 12,9 M | 13,9 M | – |
| WINLOOP, před | 12,7 M | 41 000 | 31,3 M | 20,6 M | 210 131 |
| WINLOOP + web, před | 12,5 M | 24 000 | 31,2 M | 14,2 M | 209 665 |
| WINLOOP, po | 12,6 M | 331 000 | 31,3 M | 0 | 210 151 |
| WINLOOP + web, po | 12,3 M | 200 000 | 31,2 M | 0 | 209 760 |

Okno zůstává na 0 čekacích taktech (teoreticky 210 526/s). Dolní polovina je vytížená kódem rychlé cesty jádra 1
a DMA snifferu, horní je i se zásobníkem o dva řády klidnější.

**Na stole (DPI-1 mimo rám, USB + Debug Probe):** naběhne, `mem` zásobník 16 384 B, pool 0x20051000–0x2007BFFF
(43 stránek). Přes SWD: jádro 0 MSPLIM 0x2007C000 (MSP 0x2007FF60), jádro 1 MSPLIM 0x20080000 (MSP 0x200807C0).
Pozor: zastavení jader přes OpenOCD a nepovedený `resume` shodí USB (COM8 zmizí, nepomůže ani `reset run` přes SWD,
jen přepojit kabel); firmware přitom běží. 5 min zátěže bez SAPI: jádro 0 nejvýš 4560 B.

**Regrese v rámu (SAPI zapnuté, studený start WAIT 499 ms, podpis ECMONu smazán):**

| Zkouška | Výsledek |
|---|---|
| `bench check`, stav, problémy | všechny karty ok, emulované bez kolize, žádné problémy |
| ZRMD-1 proti `/ZRMD/PRED1025.BIN` | 0 rozdílů (na začátku, během zátěže 12×, na konci) |
| CP/M (telnet 2323, reset s připojeným telnetem kvůli DCD) | DIR A:, B:, D:, E:, `DPI INFO` (DPI-1 v0.4.3), `STAT D:`; 40 KB SD → B: → D: (PIP [V]) → SD shodné; 5× reset `A>` |
| `DPI GET` / `PUT` 40 KB | B: 40,9 / 37,3 s, D: 47,1 / 39,4 s, shodné; **stejné časy se starým firmwarem** (A/B: 0.4.3 bez změny přeložený z HEAD) |
| okno C000h | WINT 00 (text, 16 KB, 0 rozdílů), WINX 2710h, WINLOOP 210 151/s, reset uprostřed WINLOOP → U6 poznal, CP/M naběhlo |
| debugger etapa 3 (`dbg3_test.py`, DBGCOND) | podmíněný bod, `every 3` (1C98, 1CA8, 1CB8 → +35), Over přes DJNZ (`loop`) i CALL, `debug to`, chybné podmínky odmítnuty, návrat do CP/M |
| XMODEM přes DSM-1 (telnet) | linka A i B: 32 paketů tam, 4096 B zpět, 0 opakování |
| MFC-1A (ECMON volba 2) | DIR B:, C:, `STAT`, PIP B:X25.COM=B:NS2.COM[V], ERA; 542 sektorů čteno, 209 zapsáno, DMA 96 KB, sběrnice nejvýš 671 µs; zpět volba 3 |
| 5 min plné zátěže se SAPI (web, MCP, čtení paměti SAPI, soubory, telnet B, `bench check`, ověření RAM disku) | jádro 0 nejvýš 4248 B z 16 384 B, jádro 1 192 B, halda 4648 B; `bus monitor` 0, watchdog 0, přetečení snifferu 0 |

Vedlejší: hodiny 72421 na ZRMD-1 zase stojí (STOP, čas 24. 10. 21:44:32, kolem výměny DPI-1 za DPI-1L); s firmwarem
nesouvisí. Pozn.: konzole CP/M na DSM-1V je jen tehdy, když je při startu (reset) aktivní DCD (připojený telnet).

## 2026-10-25 večer: hodiny ZRMD-1, test A:, proč `DPI GET` jen ~1 KB/s

- **Hodiny 72421 ZRMD-1** stály (STOP, 24. 10. 21:44:32). Martin má podezření na vypnutí napájení (superkapacitor,
  jumpery prověří). Znovu nastavené bus masterem (`set_rtc.py` ve scratchpadu, jako 24. 10.): 17:31:52 = PC.
- **A: (Martin svolil zápis, pak vrátit):** `DPI GET` 40 KB na A:, PIP A: → A: a A: → D: [V], `DPI PUT` zpět na SD
  shodné, ERA; pak `ramdisk load /ZRMD/PRED1025.BIN` + `verify` 0 differ + reset. (Jednou jsem po měření s cílem A:
  zapomněl A: vrátit: 40 843 rozdílů, stav uložen jako `/ZRMD/PO_PROBE1025.BIN`, A: obnovena, 0 differ.)
- **`DPI GET` 40 KB trval ~40 s na A:, B: i D:** (i se starým firmwarem bez změny zásobníku: A/B pokus). `bus stats`
  během GET: B1h jen ~1100 čtení/s (na B: ~470/s a IDE naplno), `repo busy 0`. **`RDBENCH.COM`**
  (`tests/z80/rdbench.asm`: OPEN, 160× `INIR` 256 B, součet): 40 KB za 1,32 s včetně `bus run` a teplého startu,
  součet sedí: DPI dá přes 30 KB/s. Brzda byla smyčka `DPI.COM` `fputc(get(), f)` po bajtu (~4000 T na bajt).
- **Nový `DPI.COM`** (`cpm/dpi.c`, bloky 128 B přes `INIR`/`OTIR`, `fwrite`/`fread`; z88dk-nightly, 13 309 B):

| 40 KB | starý GET / PUT | nový GET / PUT |
|---|---|---|
| A: (ZRMD-1) | 38,8 / 35,4 s | 4,9 / 4,1 s |
| B: (IDE-1) | 40,9 / 37,3 s | 5,8 / 5,1 s |
| D: (PMD32-SD) | 47,1 / 39,4 s | 11,4 / 8,1 s |

  Z toho ~2 s je nahrání 13 KB `DPI.COM` z B: (`INFO` trvá 2,1 s). Data shodná na všech třech discích; `INFO`,
  `PWD`, `DIR`, `CD`; soubor 1000 B → 1024 B s 1Ah a PUT celé záznamy (jako dřív); chybějící soubor „file not found
  (FatFs 4)“. A: po testu vrácená ze zálohy, 0 differ.

## 2026-10-25 večer: snímky za sekundu Bad Apple; zaseknutí SAPI ve WAIT (otevřený bod z 18. a 21. 10.)

- **Bad Apple!! ze vzorové karty** (`/_DEMO/RAMDISK/HRY.HEX` do fyzické ZRMD-1, ECMON 3, `BADAPPLE` přes telnet):
  celé video **223,0 s** od příkazu po výzvu (jmenovitě 213,3 s = 6393 snímků při 29,97/s; opožděný snímek video
  zpomalí a nedohání), tedy **28,7 snímku/s, 95,7 %** včetně nahrání programu a návratu do CP/M. Během přehrávání
  jen sniffer (`bus stats`): 60h 12–26 tisíc čtení/s (RAM disk), MPH-1V 55h ~1300 zápisů/s, 56h/57h.
- **Aktuální build Bad Apple** (`SAPI-Bad-Apple/build/ramdisk.bin` → `/RAMDISK/BA_BUILD.BIN`): `ramdisk load` trval
  80 s (jinak 19–25 s), CP/M naběhlo, `BADAPPLE` se spustil a **do 30 s se SAPI zaseklo**: `bus stats` bez jediného
  portu, `bus cycles` 0, bus master „no /HLDA within 2 ms“. `bus pins`: **/M1 = 0, /INTA = 0** (Z80 v potvrzení
  přerušení), WAIT z DPI 0, latch U9 80h; Saleae **RDY trvale 0,18 V**. `sapi reset` (/RTL 100 ms) nic: **reset
  JPR-1V je synchronní s /M1, při WAIT nejde resetovat** (`docs/casovani.md`). Přepsání latche U9 (`bus led on`)
  nic. Pomohlo až vypnutí SAPI (Martin). **Tentokrát jsem nezkusil `dpi restart`, který 18. a 21. 10. pomohl:
  příště napřed `bus pins`, Saleae RDY, pak `dpi restart`, a teprve pak vypnout.**
  - Pozor na měření: sondy Saleae na Z80 (pin 17, 27) Martin mezitím odpojil, kanály 3, 4?, 11 ukazovaly 0 V
    nezapojeného vstupu, ne /NMI. Před každým měřením zapojení ověřit (`docs/pracoviste.md`).
  - Podle schématu JPR-1V jde RDY přímo na /WAIT Z80 (pull-up 1k, bez synchronizace), deska sama čekání negeneruje:
    RDY drží některá karta. DPI-1 ukazuje WAIT 0, ale `dpi restart` to dřív uvolnil: podezřelá zůstává DPI-1.
  - Shoda s 18. a 21. 10.: RDY dole, WAIT z DPI 0, `sapi reset` nepomůže. Nové: Z80 v /INTA (21. 10. v čtení paměti).
- Po vypnutí a zapnutí: A: vrácená z `/ZRMD/A_1025.BIN` (0 differ), CP/M běží. (Omylem jsem při importu skriptu
  spustil nahrání `BA_BUILD.BIN` znovu; A: pak podruhé vrácená, 0 differ, `DPI.COM` na A: v pořádku.)

## 2026-10-25 večer: snímky za sekundu Bad Apple a PoP (aktuální buildy), zapojení Saleae, druhý pokus o zaseknutí

- **Saleae po přepojení (Martin; SAPI vypnuté, mezi sloty jinak nejde):** 0 FI2 (500 ns), 1 RDY, 2 /HLDA, 3 /INTA
  (sběrnice 61), 4 DPI-1 U10 pin 13 (WAIT z Pico, H = RDY dole), 6 /MR, 7 /MW, **8 /HOLD (sběrnice 2)**, 11 /INT0
  (sběrnice 62), 12 CLK (Z80 pin 6), 13 /M1 (sběrnice). Ověřeno: všech 296 658 krátkých poklesů RDY při `DIR B:`
  (IDE) se kryje s WAIT z DPI; `bus int0 5` pod `DBGCOND E`: /INTA 0,36 µs, /INT0 dole 4–6 µs před ním (se špičkami);
  `bus peek`: /HOLD dole 3,3 µs před /HLDA, /HLDA 87 µs. Na Z80 už jen CLK (pin 6).
- **Bad Apple!! aktuální build** (`SAPI-Bad-Apple/build/ramdisk.bin` = `/RAMDISK/BA_BUILD.BIN`): celé přehrání
  **222,9 s = 28,7 snímku/s (95,7 % z 29,97)**, stejně jako verze ze vzorové karty (223,0 s). Tentokrát bez zaseknutí:
  zaseknutí ve WAIT tedy s buildem spolehlivě nesouvisí (tehdy i `ramdisk load` trval 80 s místo 19 s).
- **Prince of Persia aktuální build** (`SAPI-Prince-of-Persia/build/ramdisk.bin` z 25. 10. 14:20 = `/RAMDISK/POP_1025.BIN`,
  stín CONFIG CGA-1V `cfg` na 1669h podle `pop.sym`, D0 = zobrazená stránka, `bus peek` ~56× za s): **úvod 3,08 snímku/s**
  průměrně za 180 s; po 10 s: 0,2 0,2 0,3 1,4 3,8 3,4 5,7 0,1 0,0 0,2 4,9 9,7 8,6 10,0 6,4 0,4 0,2 (obrázky skoro 0,
  ukázky hry 5–10). Shodné s 21. 10. (3,1). `bus stats`: RAM disk 61h–63h ~1050 zápisů/s (stránky), 60h jen 14 čtení/s.
- **Poučení: před `ramdisk load` napřed reset SAPI.** Obnova A: za běhu PoP (hra zapisuje buffery pozadí do RAM disku)
  trvala 76 s a `verify` našel 1468 rozdílů od 019000h; po resetu (CP/M v klidu) znovu `load` + `verify` 0 differ.

## 2026-10-25 21:30–22:10: regrese DPI-1L s 0.5.0

DPI-1L (COM14, 192.168.1.184, vzorová karta, původní obsah v `/_PUVODNI`) v rámu místo DPI-1; Martin zvolil v ECMONu 3
(DPI-1L podpis v RAM nesmaže). 0.5.0 nahraná přes `dpi keep` (CP/M běželo dál).

| Zkouška | Výsledek |
|---|---|
| `mem` | zásobník jádra 0 **16 384 B**, jádro 1 2048 B; pool 0x20049000–0x2007BFFF (51 stránek, cache 48) |
| `DPI.COM` | na SD DPI-1L žádný samostatný; starý na D: (`/PMD32/DEMO.2MB`) nahrazen z A: (PIP [V]); B:, C:, E: ho nemají |
| CP/M (`l_regr050.py`) | `DPI INFO` „DPI-1L v0.5.0 (REVD 0.5 'D', board 01)“; DIR A:, B:, D:, E:, `STAT`; 40 KB SD → B: (5,3 s) → D: (PIP [V]) → SD (6,0 s) shodné; 5× reset `A>` |
| XMODEM | linka B přes telnet a linka A přes USB (COM18): 32 paketů tam, 4096 B zpět, 0 opakování. Linka A přes telnet ve vzorovém `DPI.INI` má `charset=utf-8`, XMODEM tam nejde (podle komentáře v INI, ne chyba) |
| `bench check`, `bus perf` | v pořádku; SRAM0–3 ~15,5 M kolizí/s, SRAM4–7 ~114 000/s |
| úplný test funkcí (`l_full050.py`, 75 zkoušek) | **72 PASS**; 3 „FAIL“ jsou záměr: pohled `ports` (tabulka, data dává `/api/v1/ports`), pohled `tape` (bez kazetové DSM-1), MCP 13 nástrojů (bus master jen na DPI-1) |
| — z toho web | stránka, `status`, 17 pohledů, `ports`, `catalog`, soubory s českými/polskými/emoji/dlouhými jmény (výpis i stažení), nahrání 256 KB tam a zpět, odmítnutí bez `overwrite` (409), přejmenování a přesun, `mkdir`, mazání (neprázdná složka 409), `SECRET.INI` nevypsán ani nestažen (404), `mem` 501 na DPI-1L, `ramdisk` 404 bez emulace, `term` |
| — MCP | `initialize`, `tools/list`, `show`, `bench_check`, `log`, `ini`, `files`, `read_file`, `card`, `console`; `screen` a `peek` odmítnuté |
| — konzole | telnet 23 i USB (COM14) |
| — `DPI.COM` z CP/M | `MD`, `CD`, `PWD`, `GET`, `PUT`, `REN`, `DIR`, `DEL` (soubor i složka), `DIR` s českými jmény; `SDCARD PC` (SD v PC, stav `on_pc`), `SDCARD SAPI`, pak `DPI INFO` a `DIR D:` |
| — tiskárna | `PIP LST:` 768 B: na TCP 9100 754 B (bez CR/LF navíc), úloha `/PRINT/LST-20261025-215743.TXT` |
| — `dpi restart` za běhu CP/M | DPI zpět, CP/M běží dál (`DIR B:`, `DPI INFO`) |
| zátěž (web 2× souběžně, soubory 256 KB, MCP, telnet B, příkazy), 5 + 3 min | zásobník jádra 0 nejvýš **4728 B z 16 384 B**, jádro 1 nejvýš 164 B, halda 4908 B |

Regrese DPI-1L prošla. Testovací `/DPITEST` byl pro test dočasně v kořeni, je zase v `/_PUVODNI`.

## 2026-10-25 22:10–22:30: karty vypnuté v `DPI.INI`, na DPI-1L s 0.5.0

Dočasně zapnuté na volných adresách (fyzická ZRMD-1 je na 60h, její hodiny na 70h; DPI-1L kolizi nepozná, nemá bus
master), nové prázdné obrazy, testy na B: (`scratchpad vcom/emu_test.py`, `emu_test2.py`); pak původní `DPI.INI`
(shodné bajt po bajtu), obrazy a programy smazané.

| Karta | Zkouška | Výsledek |
|---|---|---|
| ZRD-1V (emulovaný RAM disk) na 68h | `ZRDT W` (64 stránek zapsat, přečíst, vrátit), `S 4`, `T` (1 MB `INIR`), `R` (2048 náhodných stránek) | 0 vadných bajtů, vše doběhlo |
| RMD-1 na 40h | `RMDT A` (přenos A7 → A8, A15 ne do řady), `W` (vzor do 1 MB a zpět), `S` (1 MB za 67 s), `E` (vyplnit E5h) | vše 0 vadných bajtů |
| RTC 72421 na 80h | `RTCT` (`tests/z80/rtct.c` přeložený s 80h): 26-10-25 W0 22:29:00 = PC; `RTCT T` (IRQ, HOLD, přelom roku, 12 h, STOP, 30s ADJ) | v pořádku |
| RTC-1 na A0h | `RTC1T` (nový `tests/z80/rtc1t.c`: čítač dvousekund z 8255): 299 671 = Su 22:29:02, PC 22:29:05 | v pořádku |
| DSP-1 (X2 na 48h, raw TCP 2325) | `dsp_xm.py`: XMODEM 8 KB DOCPMP tam (64 paketů) a DOPCP zpět | shodné, 0 NAK |
| RPD-1 (diskety `uzivat_prog.8sd`, `b_rtc_zdp_zrmd.8sd`) | ECMON volba 1, DIR B:, DIR C:, STAT C:; zpět volba 3 | v pořádku |

Neověřeno v 0.5.0: FDC-1 a emulace RAM-1V (jen DPI-1; FDC-1 jako MFC-1A s DMA bus masterem, MFC-1A ověřena dopoledne).

## Noc 25./26. 10.: PoP z emulované ZRD-1V na DPI-1 (0.5.0), zaseknutí ve WAIT a chyba `bus stats`

PoP (aktuální build) z emulované ZRD-1V na 60h (`/RAMDISK/POPNIGHT.BIN`), fyzická ZRMD-1 venku, monitor
`scratchpad vcom/night_mon.py` (každou minutu `ramdisk`, `bus loop`, `bus monitor`, `bus pins`, `bus stats`).

- **Zápisy na SD (bod 12.2):** blok nejvýš 4,3 ms, `f_sync` 9,5 ms, žádný za 50 ms a víc. Zásobník jádra 0 nejvýš
  3112 B z 16 384 B, jádro 1 72 B.
- **Zaseknutí ve 2:47:** `/M1=0`, `/INTA=0`, `/INT0=0`, RDY 0, WAIT z DPI 0, MAP1 = MAP2 = H (okno CGA-1V na C000h);
  Saleae beze změny, `dpi restart` nepomohl, ráno pomohlo jen vypnutí. To je zdokumentovaný mechanismus (SAPIemu
  `docs/desky/JPR-1V.md`, SAPI-FXS4 `docs/SOUHRN.md`): JPR-1V dává STSTB i při INTA, grafická karta s PC v okně
  stáhne RDY a nepustí ho (nepřijde /MR ani /MW), reset JPR-1V se vzorkuje jen v /M1. DPI v tom není.
- **Chyba firmwaru (moje, monitorem vyvolaná):** `bus stats` držel hlavní smyčku 1 s a volal jen `repo_service()`
  a `devio_watchdog()`, ne `cards_poll()`. Blok RAM disku, který nebyl v cache, pak po 50 ms dostal od hlídače FFh:
  za noc **1375 odpovědí hlídače**, tedy vadných bajtů pro PoP. Mohly PoP poslat do nesmyslného kódu, kde ho
  přerušení zastihlo s PC v okně karty (pravděpodobný spouštěč zaseknutí, neověřeno). `bus cycles` měl totéž
  (`sleep_ms`, bez obsluhy).
- **Oprava 26. 10. dopoledne** (`commands.c`, `serve_for_ms()`: `repo_service`, `cards_poll`, `devio_watchdog` jako
  hlavní smyčka, i pro `bus cycles`), nahraná na DPI-1: PoP z emulované ZRD-1V, 30× `bus stats` a 10× `bus cycles`
  za běhu, **hlídač 0×**, disky čekaly 46× (nejdéle 4,7 ms). Skript `scratchpad vcom/stats_fix.py`.

## 2026-10-26 9:22–17:22: den s PoP z emulované ZRD-1V po opravě `bus stats`

Totéž jako noc 25./26. 10. (PoP z emulované ZRD-1V na 60h, ZRMD-1 venku), monitor `scratchpad vcom/day_mon.py`
(každou minutu i `bus stats` a `bus counters`), firmware s opravou `serve_for_ms()`.

- **8 h bez zaseknutí**, **hlídač 0×** (343 milionů čtení a 215 milionů zápisů přes devio, RAM disk 340 milionů čtení
  a 48 milionů zápisů), žádné „POSSIBLE HANG“ (v noci jich bylo mnoho, ty patřily k chybě `bus stats`).
- Zápis bloku na SD nejvýš 10,3 ms, `f_sync` 46 ms (~10:42), nic za 50 ms a víc; 6734 bloků zapsaných zpět, načtení
  bloku nejvýš 42,7 ms. Z80 čekal na disky 402 180× (celkem 1319 s za 8 h, ~4,6 %).
- Zásobník jádra 0 nejvýš 3392 B z 16 384 B, jádro 1 136 B, halda nejvýš 4648 B.
- Nejdelší čekání 204 ms a průchod smyčky 206 ms byly už před startem monitoru (asi `sapimem say` bus masterem v 9:21,
  hlídač 0×); za den monitoru nic delšího.

Závěr: noční zaseknutí 25./26. 10. nejspíš spustily vadné bajty od hlídače (chyba `bus stats`), mechanismus je
známý STSTB při INTA (bod 10c).

## 2026-10-26 večer: fyzický RAM disk na portech emulovaného (256 čtení 60h), DPI-1

Po vrácení ZRMD-1 (SAPI zapnuté ještě s nočním `DPI.INI`: emulovaná ZRD-1V na 60h, ZRMD-1 ne v `[bench]`) DPI
ztlumila emulované hodiny na 70h, ale RAM disk ne: kontrola emulovaných karet RAM disk nečetla (každé čtení 60h
posune adresu). Teď čte 60h 256krát (adresa se zalamuje po 256 B, skončí, kde byla), ztlumený RAM disk navíc zahodí
zápisy dat. Nezávislá kontrola kódu (2 čtenáři) našla, že emulovaný RAM disk se v devio jmenuje „RAM disk“, ne
ZRD-1V (opraveno před nahráním), a že ztlumená karta by jinak zapisovala disk fyzické karty do svého obrazu.

Test (`scratchpad vcom/rdmute1.py`–`rdmute4.py`), emulovaná ZRD-1V na 60h s kopií `A_1025.BIN` vedle fyzické ZRMD-1:

| Zkouška | Výsledek |
|---|---|
| ZRMD-1 v `[bench]` na 60h–63h (běžné `DPI.INI`) | emulovaný RAM disk vypnutý už při startu (kolize portů), jako dřív |
| ZRMD-1 mimo `[bench]` (jako v noci), `dpi restart` | „RAM disk muted: a physical card answers on 60h too (read 44 / 54 …)“, `bench check` totéž |
| CP/M z A: (fyzická karta), `DPI PUT A:ZZRMD.PRN` 2× (99 456 B), podruhé za 188× `bench check` (188 × 256 čtení 60h) | obě kopie shodné: adresa se kontrolou nehne |
| 5× reset, boot CP/M z A: (kontrola ~0,2 s po rozběhu) | 5× `A>`, `DIR`, karta zůstala ztlumená |
| `PIP` 100 KB na A: a `ERA` se ztlumeným RAM diskem | emulace 0 zápisů, obraz po testu CRC32 A7223D86 = beze změny |
| emulace na 68h (tam žádná karta) | neztlumená: „no physical card on the ports of the emulated cards“ |

Potom původní `DPI.INI`, A: ze zálohy `A_1025.BIN` (po resetu SAPI; verify 0 differ), dočasné soubory smazané.

## 2026-10-26 večer: jak dlouho kontroly karet drží Z80 (Saleae, DPI-1)

Saleae /HLDA (kanál 2, Z80 stojí), /HOLD (8), /M1 (13); zapojení napřed ověřené během `bench check` (/HOLD a /HLDA
pulzují, /M1 běží). Skript `scratchpad vcom/hold_cost.py`: `sapi reset` a 4 s záznamu, pak ruční `bench check`.

| Kdy | Bez emulovaného RAM disku (běžné `DPI.INI`) | S emulovanou ZRD-1V (dočasně na volném 68h) |
|---|---|---|
| kontrola emulovaných karet (~0,2 s po rozběhu SAPI) | 4 relace, celkem 107 µs, nejdelší 39 µs | 5 relací, 521 µs, nejdelší 407 µs (256 čtení 60h) |
| `bench check` (2 s po rozběhu, i ručně) | 9 relací, 540 µs, nejdelší 151 µs, vše za 1,3 ms | 10 relací, 907 µs, nejdelší 399 µs, za 1,7 ms |
| za jeden start SAPI | ~0,65 ms | ~1,4 ms |

256 čtení 60h trvá ~400 µs (~1,6 µs na čtení s nabitím sběrnice), pod 514 µs, se kterými relace bus masteru
s DSM-1V prošly bez ztráty znaků. Kontroly běží jen po rozběhu SAPI, při ručním `bench check` (konzole, web, MCP)
a po `card add/remove`, nikdy pravidelně. Mezi relacemi Z80 běží. `DPI.INI` po měření zase původní.

## 2026-10-26 ~19:45–19:55: regrese DPI-1L s 0.5.1

DPI-1L v rámu (DPI-1 venku, obě 0.5.1), skripty jako u 0.5.0 (`scratchpad vcom/l_full051.py`, `l_regr051.py`,
`xm_l.py` = `xm_matrix.py` s HOST a USB DPI-1L).

| Část | Výsledek |
|---|---|
| úplný test funkcí (75 zkoušek) | **72 PASS**, 3 „FAIL“ záměrně jako u 0.5.0 (pohled `ports`, `tape`, MCP 13 nástrojů) |
| CP/M | `DPI INFO` 0.5.1; DIR A:–E:, 40 KB SD → B: → D: → SD shodné, 5× reset `A>` |
| XMODEM | linka B přes telnet a linka A přes USB (COM18): 32 paketů tam, 4096 B zpět, 0 opakování |
| `bench check`, `bus perf`, `mem`, `dpi restart` za běhu CP/M | v pořádku, hlídač 0× |

Poprvé spadl test funkcí na výpisu „ř“ do konzole Windows (cp1252; `PYTHONIOENCODING=utf-8`) a XMODEM v `l_regr`
šel na IP DPI-1 (podproces `xm_matrix.py`); obojí skript, ne firmware. Při nahrávání přepnul `picotool info -f`
DPI-1L na pár sekund do BOOTSEL bez `dpi keep` (SAPI běželo dál).

## 2026-10-26 večer: start SAPI s DPI-1L, brána (plán 9f, etapa 1)

Saleae na DPI-1L (v rámu, ZRMD-1 v rámu): 1 RDY, 2 /HLDA, 3 /INTA, 4 **/RES (nově, lišta J3/J4 DPI-1L)**, 6 /MR,
8 /HOLD, 11 /INT0, 13 /M1; ověřeno `bench check` (/HOLD a /HLDA 27 µs) a `sapi reset` (/RES **6,2 µs**). Skripty
`scratchpad vcom/wire_l.py`, `pon_l.py` (záznam 25–60 s, Martin vypne a zapne SAPI), `holdtest_l.py`.

**Bez brány (firmware 0.5.1):**

| Scénář | Průběh |
|---|---|
| DPI-1L a SAPI zapnuté zároveň (bez USB) | /RES ~1,2 ms v H a Z80 ~0,6 ms běží nesmysly (náběh napětí), pak power-on reset **289 ms**; DPI-1L stáhne RDY **za 67 ms**, Z80 po resetu stojí v prvním M1 1041 ms, po puštění ~20 ms ECMON, pak `cold_reset` (/RES 6 µs) |
| Zapnutí SAPI, DPI-1L z USB | ~0,7 ms nesmysly, reset 288,7 ms, **DPI-1L nic nedrží**, ECMON hned |

**`bus holdtest` (DPI-1L, zkušební příkaz):** RDY stažené override padu, /HOLD dolů, RDY puštěno: **/HLDA za
0,62–0,87 µs** (průměr ~0,74 µs), 290 z 290, WAIT 20 µs až 10 ms; během WAIT ani jedna hrana /M1. Z80 tedy z WAIT
dokončí cyklus a dá sběrnici, nevykoná instrukci.

**S bránou (DPI-1L, etapa 1):**

| Scénář | Průběh |
|---|---|
| Zapnutí SAPI, DPI-1L z USB | RDY dolů 0,6 ms po začátku power-on resetu (čeká na /RES v L do 10 ms), reset 289 ms, Z80 **201,7 ms bez /M1**, **brána za 490 ms, relace 117–120 µs**; log „start gate: the emulated cards checked before the Z80 ran“ (2×) |
| Studený start (bez USB) | RDY za 67 ms, Z80 po resetu stojí **1052 ms bez /M1**, brána (120 µs), za 26 ms `cold_reset`, pak automatická kontrola a `bench check`; log „cold start: start gate: …“, WAIT 1279 ms |
| Emulované hodiny 72421 na 70h vedle fyzické ZRMD-1 (ZRMD-1 mimo `[bench]`), zapnutí s USB | brána 236 µs, **„RTC 72421 muted: a physical card answers on 70h too (F5 / F5)“ ve stejné sekundě jako brána**, tedy před první instrukcí; za běhu ruční `bench check` totéž (F6 / F6) |
| Bez fyzické karty | nic ztlumené; kontrola náboje na volném portu (D8h…) prošla |

Nezávislá kontrola kódu (3 čtenáři) před měřením: falešné „zapnutí“ při dlouhém WAIT s /INT0 v L (teď jen
s power-on resetem do 10 ms; /RES sám vypnutí neukáže, 4,5 ms po vypnutí plave v H), automatická kontrola s
propojkami v INT (teď až po bráně, která propojky ukáže), seznam volných portů (teď D8–DF podle `docs/porty.md`),
závod s 5s pojistkou studeného startu (RDY vždy do PIO). `DPI.INI` DPI-1L po testu zase původní.

## 2026-10-26 ~22:20–23:00: brána na DPI-1, kratší čekání, start firmwaru

DPI-1 v rámu (DPI-1L venku), Saleae kanál 4 na **/RES lišty J5 DPI-1** (ostatní na sběrnici); kanály ověřené ze
záznamu (power-on reset na /RES, /HOLD a /HLDA při `bench check`).

| Zkouška | Výsledek |
|---|---|
| `bus holdtest` (DPI-1: /HOLD přes U9, /HLDA z U6 dotazováním) | 80 z 80 (WAIT 20 µs, 1 ms, 10 ms), /HLDA 0,56–3,6 µs po puštění WAIT |
| zapnutí SAPI, DPI-1 z USB | RDY od náběhu napětí 494,7 ms, reset 292 ms, Z80 202 ms bez /M1, brána 148 µs; menu ECMONu (Martin) |
| studený start | RDY za 72 ms, 1329 ms, Z80 1110 ms bez /M1, brána 146 µs, `cold_reset`; log: podpis zapsaný 00 00 00 a přečtený zpět 00 00 00, „ECMON menu: signature cleared“, menu (Martin) |
| **kratší čekání brány** (10 ms /RES v H místo 200 ms „SAPI běží“) | zapnutí s USB: **WAIT 300 ms místo 494 ms**, brána 12 ms po konci resetu (172 µs); ECMON skoro jako bez brány (289 ms) |

Moje chyba při první zkoušce: z obrazovky (CP/M už běželo, Martin zvolil 3) jsem usoudil, že menu nebylo, a přidal
diagnostiku zápisu podpisu; menu bylo. Diagnostika (zpětné čtení podpisu do logu) zůstala, čtení 0000h ne (ROM ECMONu
je uvnitř JPR-1V, bus master ji nevidí: FFh).

**Start firmwaru** (nový příkaz `dpi boot`, DPI-1, po picotool i po `dpi restart` stejně):

| Krok | Trvání |
|---|---|
| deska, hodiny, monitor, stdio | 8 ms |
| SD karta | 7 ms |
| `DPI.INI` | 33 ms |
| čas, síť | 10 ms |
| **Wi-Fi (CYW43)** | **788 ms** |
| devio, `[bench]`, Repository | 26 ms |
| **karty** | **383 ms** (DPP-1 74, MFC-1A 64, DSM-1 58, IDE-1 44 ms; i vypnuté RAM disk, RMD-1, RTC, RPD-1, RTC-1, DSP-1, FDC-1 po 15–25 ms) |
| tiskárna, stav karet | 46–57 ms |
| `devio_start` (emulace běží) | v **1,31 s** |

Karty i vypnuté berou 15–25 ms kvůli `config_log`: každý řádek logu = `f_stat`, `f_open`, `f_write`, `f_close`
na SD. Bloky PIO: DPI-1 má jeden blok pro `devio1` (32 slov), `mem1` (32) a `sniff1` (29), DPI-1L `devio` 18 + 13 a
sniffer `io_cycle` 15 slov, CYW43 SPI 5–7 slov a bere první blok s místem (pico-sdk 2.3.1, bez přednostního bloku).
Možnosti zkrácení v plánu 9f (Martin: zatím nechat).

## 2026-10-26 ~23:30: kontrola kratšího čekání brány a opravy (DPI-1)

Otázka Martina: nezhoršilo kratší čekání (10 ms po resetu) detekci zapnutí, vypnutí nebo resetu? Nezávislá kontrola
(2 čtenáři, DPI-1 a DPI-1L): **detekce vypnutí a resetu beze změny** (monitor a 200 ms „SAPI běží“ se nezměnily,
10 ms používá jen brána). Na DPI-1L nic. Na DPI-1 a v bráně:

| Nález | Oprava |
|---|---|
| chyba: brána při odmítnutí pustila WAIT i tehdy, když odmítla před ním (okno C000h, RAM-1V), záložní cesta (podpis ECMONu po „SAPI běží“) se nespustila | WAIT pouští jen `bm_begin_from_wait`; odmítnutí před ním = WAIT dál držen, záložní cesta |
| DPI-1 brala zapnutí jen podle strobů, bez power-on resetu (DPI-1L ho vyžaduje) | brána až po zachyceném /RES v L (`dpi_bus_power_on_reset_seen`) |
| selhání brány po puštění WAIT (i dlouhé přerušení ve 50 µs čekání na /HLDA): podpis se nesmazal | DPI-1 čeká na /HLDA bez přerušení a na konci limitu čte ještě jednou; po selhání podpis hned (`bm_begin_soon`, 10 ms po resetu) |
| `gated` i bez kontroly, přežil vypnutí; s `ecmon_menu=0` a mem1 zbytečné čekání; přetečení času po 71 min; zavádějící log na DPI-1L | `gated` jen po kontrole, 500 ms od brány; WAIT pustit hned; `stable` napřed; log jen na DPI-1 |

Ověřeno na DPI-1: `bus holdtest` 30/30 (s vypnutými přerušeními /HLDA 0,9–3,6 µs), zapnutí SAPI 2× (WAIT 301 ms,
brána 12 ms po resetu, menu ECMONu, podpis zpět 00 00 00); po druhé opravě `gated` už bez druhé kontroly karet
~190 ms po bráně, jen `bench check` po 2 s. Regrese DPI-1 znovu (`scratchpad vcom/regr_gate_d1b.log`).

## 2026-10-27 ~00:00–00:45: etapa 2 (reset) a 3 (`dpi restart`), krátké vypnutí, DPI-1

**Krátké vypnutí** (Martin vypnul a hned zapnul, ~0,58 s): power-on reset **288,9 ms**, stejně jako po dlouhém
vypnutí (MCP100 má pevnou dobu); DPI-1 vypnutí poznala (stroby v L dost dlouho), brána, podpis zpět 00 00 00, menu.
Poznámka „pod 1,5 s nepozná“ se při 0,58 s nepotvrdila. Pro ještě kratší výpadky nové pravidlo: **/RES v L ≥ 150 ms
při napájené sběrnici = zapnutí** (obě desky; tlačítko a /RTL dávají 6 µs).

**Rozbor etapy 2** (2 návrhy a 2 kritici, jen čtení): **po resetu Z80 nedržet.** Ztlumení přežije reset a do běžícího
rámu kartu zasunout nejde, kontrola po resetu by našla totéž co brána; držení by přidalo riziko zamrznutí (tlačítko ve
WAIT nezabere) a zásah do horké smyčky jádra 1. Skutečná díra: **`dpi restart` ztlumení ztratil** (a DPI-1L pak
automaticky nekontrolovala). Bod plánu „/HOLD před /RTL“ neplatí (pod /HOLD nepřijde /M1, reset nenastane).

Změny: ztlumení a `gate_ok` přes teplý stav (záznam podle karty a prvního portu, ne při studeném startu, prázdný,
když SAPI > 500 ms neběží; `warm` 768 B, 16 záznamů), `gate_ok` se maže při každé bráně a po vypnutí, `bench check`
na DPI-1L automaticky až po bráně, pravidlo 150 ms, na DPI-1 uvolnění takového držení, když přijde vypnutí (po 3
vzorcích), tvrdý limit 4 s každého držení v časovači monitoru, hláška `dpi restart` „Do it while SAPI is idle“.
Nezávislá kontrola změny: záznam původně podle portů (po změně `DPI.INI` by ztlumil jinou kartu) a ukládaný i při
vypnutém SAPI: opraveno.

| Zkouška (DPI-1) | Výsledek |
|---|---|
| hodiny 72421 emulované na 70h vedle ZRMD-1, `dpi restart` 2× | po restartu „still muted“ z teplého stavu před startem emulace, kontrola potvrdila; po vrácení `DPI.INI` nic ztlumené |
| 10× `sapi reset` | 10× „SAPI stopped“, žádné falešné zapnutí ani brána, monitor bez falešných vzorků |
| 3× tlačítko RESET (Saleae) | /RES 6,0–6,5 µs, **žádné držení** (RDY nikde > 20 µs, /M1 bez mezery > 50 ms), kontrola ~0,2 s po resetu, CP/M pokaždé |
| zapnutí s USB | WAIT 301 ms, brána 12 ms po resetu (162 µs), podpis 00 00 00, menu |

**Regrese DPI-1 s etapou 2** (27. 10. v noci a ráno): všechny etapy v pořádku (okno ~210 000 čtení/s, debugger, XMODEM
obě linky, zátěž 5 min se zásobníkem jádra 0 nejvýš 4432 B, A: 0 rozdílů). V noci etapa CP/M „NO PROMPT“: ECMON stál
v menu (podpis smazaný branou, ECMON ho zapíše až po volbě), ráno po „3“ a resetu (Martin) prošla. **Hlídač odpověděl
FFh 2× ve dvou nočních regresích** (23:46 a 01:23), dřív 0 (0.5.0, noc, den s PoP, první regrese s bránou), 22. 10.
za celý den 1×; ráno regrese po etapách s počítadlem: všude +0. Příčina neznámá; nově se každá odpověď hlídače zapíše
do `LOG.TXT` s nejdelšími úseky hlavní smyčky (co drželo jádro 0).

## 2026-10-27 dopoledne: kde stojí jádro 0, odpovědi hlídače (DPI-1, Martin remote)

**3 regrese DPI-1 po etapách s počitadlem hlídače:** všude +0 (odpovědi z noci se nepodařilo vyvolat).

**Kontrola kódu (8 agentů: 4 čtenáři a ověřovatelé):** samotné zablokování jádra 0 FFh nedá. Hlídač měří 50 ms od
první chvíle, kdy čekající cyklus uvidí v hlavní smyčce, a v každém průchodu se před ním obslouží karty. FFh vznikne,
jen když cyklus zůstane neobsloužený přes celý průchod (obsluha ve dvou krocích, např. Repository API: požadavek a
další stránka) a ten průchod je delší než 50 ms. Nejpravděpodobnější příčina na DPI-1: **vzájemné čekání při zápisu
do latche U9** (`dpi1_latch_write`): když Z80 čeká na jádro 0, PB nejde vzít a zápis se točil až 100 ms; `bm_begin`
tak stál ~202 ms (sedí na naměřené „nejdelší čekání 204 ms“), LED při blikání (problémy, chyby SD) prodlužovala
průchod smyčky.

Opravy (ověřeno na DPI-1, regrese po etapách +0, příkazy zkoušené):
- `bm_begin` (DPI-1): /HOLD jedním pokusem, při obsazené PB hned „no /HLDA“ a `bm_begin_retry` Z80 obslouží; LED
  jedním pokusem, hlavní smyčka zopakuje (i ruční `bus led`); `ecmon_menu` opakuje až 50 ms s obsluhou;
- čekání příkazů a webu obsluhují karty (`dpi_serve_ms` = `serve_for_ms`: Repository API, karty, tiskárna, hlídač):
  NET CREATE/JOIN (až 15 s), `net get` DNS/TCPOPEN/TCPRECV (až 10 s), `bus int0`, `wifi scan` (až 10 s), čtení a
  zápis paměti z webu při práci Z80 s RAM diskem, čekání debuggeru, `usb reconnect`;
- `zrddump`/`zrdput`: mezi pokusy jen `bm_hold_refused` (kontrola změny: celá obsluha by pustila úlohu fyzického RAM
  disku, která sdílí vyrovnávací paměť, a `zrdput` by zapsal špatná data);
- odpověď hlídače se zapíše do `LOG.TXT` i z `serve_for_ms`.

Další nálezy kontroly jen zapsané (plán 12.2): `ramdisk flush`/`dpi keep` najednou (až ~0,5 s), obnova SD karty (až
0,5 s), čekání `bm_uart_quiet` (až 2 s s RTS), výpis velkého logu na telnet, zápis `DPI.INI` (25–40 ms na `ini_set`),
`config_log` za běhu (8–20 ms na řádek), RPD-1 a FDC celá stopa / příkaz v jednom průchodu.

## 2026-10-27 večer: zkoušky DPI-1L před vydáním 0.5.2 (plán 9f, Martin u SAPI)

DPI-1L v rámu, ZRMD-1 v rámu, DPI-1 venku. Firmware z `main` (27. 10. 11:55), pak s opravou níže. Saleae kanál 4 na
/RES lišty J3/J4; kanály ověřené `wire_l.py` (`bench check`: /HOLD a /HLDA 7 pulzů, `sapi reset`: /RES 6,2 µs, /M1,
/MR, RDY živé). Skripty `tools/hwtest/` (`pon_l.py`, `wire_l.py`), regrese ze scratchpadu `vcom/`.

| Zkouška | Výsledek |
|---|---|
| zapnutí SAPI s DPI na USB | /RES 294 ms, RDY 304,7 ms, brána /HOLD 119 µs; log „held in WAIT 304 ms; start gate“ |
| studený start bez USB | /RES 289,8 ms, WAIT 1301 ms (start firmwaru), brána 121 µs, za 26 ms `cold_reset` (6 µs) |
| „3“ + reset, 3× RESET | /RES 6 µs, Z80 se po resetu nedrží, CP/M pokaždé (podpis ECMONu DPI-1L nesmaže) |
| 10× `sapi reset` | jen „SAPI stopped“, žádné falešné zapnutí |
| ztlumení přes `dpi restart` | RTC 72421 na 70h (vedle hodin ZRMD-1) ztlumená, po restartu „still muted“; `DPI.INI` zpět |
| test funkcí (`l_full051.py`) | 72 PASS, 3 FAIL záměrně jako u 0.5.1 |
| regrese CP/M (`l_regr051.py`) | DPI.COM, DIR, 40 KB SD → B: → D: → SD shodné, 5× reset `A>`, `bench check` |
| XMODEM (`xm_l.py c2 115200`) | linka B telnet, linka A USB: 32 paketů, 4096 B zpět, 0 opakování |
| zapnutí s USB po opravě | /RES 290 ms, WAIT 300,9 ms, brána 118 µs; po resetu kontrola za 200 ms, `bench check` za 2 s |

**Chyba nalezená při zkouškách:** po studeném startu (a v polovině resetů) hlásil stav „not checked: no start gate
since the DPI started“: `gate_ok` zmizel a DPI-1L po resetech nekontrolovala emulované karty, přes `dpi restart` se
nepřenesl. Dočasný zápis do logu ukázal `now 11030, off_since 11031`: `off_since = now | 1u` je při sudé ms o 1 ms
napřed, `now - off_since` přeteče na 0xFFFFFFFF > 500 a `gate_ok` i `gated` se smažou hned. Po zapnutí s USB jsme
měli lichou ms. Oprava `now ? now : 1u` (jako `checked_ms`), totéž v bráně, u `ok_since_us` DPI-1L (µs,
`dpi_bus_out_of_reset` mohl hned vrátit „10 ms po resetu“) a `busy_since` v `zrdhw.c`. Ověřeno: `dpi restart cold`
+ 10× `sapi reset`, kontrola pokaždé; ztlumení i `gate_ok` přes `dpi restart` (po 1. restartu kontrola hned v 1. s).
Kontrola kódu agenty na tutéž třídu chyb: plán 12.3.

Pasti skriptů (ne firmware): výpis „ř“ do konzole Windows (`PYTHONIOENCODING=utf-8`); XMODEM v `l_regr051.py` jde
podprocesem na IP DPI-1 (`xm_matrix.py`), pro DPI-1L `xm_l.py` zvlášť; linka A přes telnet je UTF-8 (terminál),
XMODEM přes ni nejde (A-tel nechal DOCPM10 čekat, pomohl `sapi reset` s připojeným telnetem).

## 2026-10-27 ~20:40: DPI-1 s 0.5.2 zpět v rámu, hlídač při zapnutí

DPI-1 v rámu (ZRMD-1 v rámu, DPI-1L venku s 0.5.2), nahrána 0.5.2, zapnutí SAPI s USB, Saleae (kanál 4 na J5): /RES
291 ms, WAIT 303,4 ms, brána /HOLD 164 µs, podpis ECMONu „written 00 00 00, read back 00 00 00“, menu, CP/M (volba
3), `bench check` zelený na všech kartách v rámu, emulované bez kolize. **V logu navíc 1 odpověď hlídače** ve
vteřině zapnutí, před řádkem brány („a cycle waited 50 ms for core 1“; `bus counters`: answered by the watchdog 1).
Zápis hlídače do logu je od 27. 10. dopoledne, dřívější zapnutí ho neukázala.

Rozbor 6 agenty (3 rozbory, 3 kontroly proti kódu): při náběhu napájení (6,274 s, zákmity /HLDA 40 µs a /INTA) PIO
`devio1` vezme typ cyklu z prvního vzorku (`in x,2`) a rozhodne podle /IOR až `jmp pin` o ~50 ns později; s /IOR
nahoře a /IOW dole jde zápisovou cestou do `write_wait` se slovem x = 3 („bez napájení“, `DPI1_EV_NONE`) nebo x = 1 na
cizím portu (`EV_READ_SEEN`). Jádro 1 na ně neodpoví, `sniffer_pb_take` ve `write_wait` odmítne, pustí ho jen
hlídač (`dpi1_bus_answer(0)`, bez buzení D0–D7, takže „FFh“ je na DPI-1 nepřesné). Z80 byl v resetu (/RES od 6,2750),
RDY drží přepis padu: k Z80 nic. Bez odpovědi by brána nedostala sběrnici (a `pon_res` by se nenastavilo ze starých
vzorků stavu). Oprava na 0.5.3 v plánu 12.4: odpověď ponechat, při držení po zapnutí ji nepočítat jako chybu a
zapisovat k ní stav PIO a poslední slovo z kruhu.

## 2026-10-27 večer: rychlost Prince of Persia (DOS build) na skutečné a emulované sestavě (DPI-1)

Martin: „zmapovat realitu“, bez změn kódu. Build `dos-graphics` z 25. 10. (`build/ramdisk_dos.bin`, CRC 11E6B5B3).
Počítání snímků: v kopii obrazu (`/RAMDISK/POPFPS.BIN`, CRC 2E529A07) dostal `POP.COM` 9 bajtů do výplně svého
posledního záznamu (BFF3h, za `code_end`; CCP nahrává celé záznamy): `flip_wr` + `OUT (0BFh),A`, a skok z `flip_wr`
(BB57h). Jeden zápis na BFh = jedno přepnutí stránky = jeden snímek; počítá souhrnný čítač `bus log` čtený každých
0,5 s (bez mezer; `bus stats` po 1 s ztrácí mezi dotazy ~3 %). Omezovač hry (12 snímků/s, souboj 10, scény podle
časů Apple) vypnut za běhu `pace_on` = 0 (BB6Eh). Spuštění přes telnet 2323 (reset s DCD, `POP`), v úsporné sestavě
ručně. Rozbor čekání: Saleae 5 s v ukázce (RDY, /MR, /M1, 25 MHz), čekání podle druhu cyklu. Skripty v `tools/hwtest/pop/`
(`mkpopfps.py`, `fps2.py`, `runpop.py`, `attr2.py`, `man.py`, `ramsum.py`). Ukázka má náhodu v souboji (399, 358, 393,
426 snímků), stálé srovnání dává scéna s princeznou (29 + 38 + 79 snímků pokaždé). Fyzická ZRMD-1 napřed ověřená
proti `/ZRMD/A_1025.BIN` (0 rozdílů), po měření zpět (load + verify 0 rozdílů); `DPI.INI` původní.

Snímky za sekundu (bez omezovače / s omezovačem):

| Sestava | Cache RAM disku | Scéna 29 / 38 / 79 snímků | Ukázka | /M1 za s | Z80 ve WAIT |
|---|---|---|---|---|---|
| skutečná (RAM-1V, ZRMD-1) | – | 8,10 / 13,04 / 9,59 | 10,80 / 9,64 | 536 000 | 2,1 % |
| RAM-1V fyzicky, ZRD-1V emulovaná | 128 KB | 8,00 / 12,32 / 9,01 | 8,38 / 7,78 | 490 000 | 10,9 % |
| RAM-1V a ZRD-1V emulované | 80 KB | 7,04 / 9,17 / 7,54 | 7,64 / 7,28 | 361 000 | 28,6 % |
| totéž úsporně (jen RAM-1V, ZRD-1V, Repository) | 92 KB | – / 5,86, 8,11, 6,42 s omezovačem | – / 6,89 | 350 000 | 26,8 % |

Kde se čeká (emulovaná RAM-1V a ZRD-1V, cache 80 KB): **bloky RAM disku mimo cache** (≥ 1 ms, průměr 3,2 ms, 60
za s, ~19 % času; `ramdisk`: 105 935 načtení ze SD, 105 915 vyhozených, nejdelší čekání 9,3 ms), přístup na emulovaný
RAM disk z cache ~2,6 µs (IN/OUT 60h ~27 700 za s, ~7 %), čtení emulované RAM-1V 0,34 µs (0,4 %). S fyzickou RAM-1V
a cache 128 KB: výpadky 14 za s (~7 %), přístup ~1–1,5 µs, nejdelší čekání 37,7 ms (zápis SD). Na skutečné sestavě
jen krátká čekání ~0,35 µs (čekací takty CGA-1V a cizí cykly). Pracovní množina PoP na RAM disku je větší než
128 KB (hra čte z RAM disku i během hry, IN 60h 17–33 tisíc za s). Emulovaná RAM-1V sama stojí málo, ale vezme 64 KB
z poolu, a tím cache. Statická data 293 KB (lwIP 59 KB, web 50 KB, NET 16 KB…): nápad v `docs/plan.md` 12.5.

## 2026-10-28 dopoledne: XMODEM s Tera Termem přes telnet (DPI-1, Martin u PC)

Martin přenášel `TD.MAC` z SAPI do PC (`DOPC10`, Tera Term XMODEM Receive přes telnet 2323, konzole CP/M na téže
lince) a nešlo to: poprvé „vysekané“, podruhé 40 B/s, pak pád po 3 paketech. Na skutečném SAPI se skutečnou DSM-1
(9600 Bd) mu to chodí. Rozbor TCP prostředníkem (`tools/hwtest/tproxy.py`, Tera Term na `localhost:2323`, každý bajt
obou směrů s časem) a podle zdrojáku Tera Termu (`ttpfile/xmodem.c`):

- DOPC10 píše **před každým paketem** „ Vysilam paket NN“ + CR (ne jen při chybě) a DOCPM10 „Cekam paket #NN“.
  Konzole je na téže lince, text jde do Tera Termu.
- Tera Term při čekání na hlavičku paketu bere každý jiný bajt jako smetí a **zahodí celý přijímací buffer**
  (`FlashReceiveBuf`), bez NAK a bez nového časovače (u TCP dlouhý `TOutVLong`). Při 115200 Bd přijde text i paket
  v jednom kuse TCP: paket zahozen, Tera Term 29 s čeká, DOPC10 sedmkrát opakuje (všechny pakety se správným
  součtem). Při 9600 Bd jde CR textu ~1 ms před SOH: ztratil se asi každý 8.–9. paket (zátuhy po 4 s timeoutu).
- Při odesílání (DOCPM10) bere Tera Term „C“ před prvním paketem jako žádost o CRC; NAK a „C“ v jednom čtení
  (NAK + „ Cekam…“) navíc postaví paket s CRC, ale opakuje ho s délkou pro součet (132 B s prvním bajtem CRC:
  „Spatny kontrolni soucet“ pořád dokola). Telnet sám v pořádku: Tera Term posílá CR NUL LF, FFh nebylo.
- Skutečná DSM-1 nemá dělitel, rychlost je z propojek (u Martina 9600 Bd); emulovaná linka A 115200 Bd.

Oprava ve firmwaru (`common/serline.c`, `docs/karty/dsm1.md`): přenos se pozná (hlavička paketu v kterémkoli směru,
NAK od SAPI), na jeho dobu je převod vypnutý a do PC jde jen protokol (SAPI posílá: pakety, EOT, CAN; SAPI přijímá:
ACK, NAK, CAN), text programu mezi tím se zahodí; konec po ACK na EOT, CAN, 6 s ticha, nebo bez paketu do 10 s po
NAK. Platí pro binary i UTF-8, telnet i USB. Výchozí (Martin): bez klíčů jako skutečná karta (bez převodu i
rozpoznávání); vzorová karta a konfigurace autora mají na 10h `charset=utf-8` a `xmodem=1`.
Výjimku na text „Cekam paket #“ Martin nechce (může být v návodu): u DOCPM10 spustit Send až po té hlášce.

Ověřeno s Martinem (Tera Term přes prostředníka): DOPC10 a DOCPM10 tam a zpět na 9600 i 115200 Bd, binary i UTF-8,
plynule bez zátuh. Regrese `tools/hwtest/xm_reg.py` (matice A-tel, B-tel): UTF-8, binary i bez rozpoznávání vše
32 paketů tam, 4096 B zpět, 0 opakování. `DPI.INI` po zkouškách původní. Přitom zjištěno: `bus log port 10 in`
u čtení emulovaného portu ukazuje 10h místo dat (sniffer nebere data, která posílá DPI), pro ladění nepoužitelné.

## 2026-10-28 poledne: vyšší rychlosti emulované DSM-1V (DPI-1)

Martin: šly by 230400, 460800, 921600 (Liborova karta umí 230400 a 460800)? Strop zvednut z 230400 na 921600
(`DPI.INI`), `lines set` a web do 460800 jako skutečná karta. Měřeno skriptem `tools/hwtest/type_stats.py` (a
`baud_speed.py` ve scratchpadu): `TYPE` 40 KB textu z B: (řádky jen s CR, jinak CP/M po 22 řádcích stránkuje a čeká na klávesu),
konzole CP/M na lince A přes telnet, a matice XMODEM.

| Rychlost | `TYPE` 40 KB | zápisy dat 12h za s | čtení stavu 11h za s | XMODEM 4 KB do SAPI / z SAPI |
|---|---|---|---|---|
| 115200 | 23,5 s, 1830 B/s | 1829 | 5495 | 14,9 s / 5,6 s |
| 230400, 460800 | 22,6 s, ~1815 B/s | | | |
| 921600 | 22,6 s, 1829 B/s | 1833 | 5505 | 14,2 s / 5,5 s |

Brzdí Z80 (BDOS a BIOS ~550 µs, ~2200 T na znak: `TYPE`, kontrola Ctrl-S, výstup), ne DPI ani linka: stav čte jen
3× na znak a pokaždé je připravený. Vyšší rychlost tedy funguje (bez chyb, XMODEM bez opakování), ale CP/M konzoli
ani XMODEM nezrychlí. Linka zpracuje znak na průchod hlavní smyčkou jádra 0; kde by brzdila ona, CP/M nedosáhne
(neměřeno). Přitom zjištěno: CP/M na sestavě autora stránkuje výpis po 22 řádcích.

## 2026-10-28 odpoledne: opravy plánu 12.3 a 12.4, verze 0.5.3 (DPI-1)

**12.4 hlídač při zapnutí a vypnutí SAPI** (`common/devio.c`, `sniffer_dpi1.c`): odpověď hlídače na fantomový cyklus
z rampy napájení zůstává (bez ní by brána nedostala sběrnici), ale když je SAPI drženo po zapnutí
(`dpi_bus_power_on_held`) nebo vypnuté (`!dpi1_alive`), počítá se zvlášť (`devio_stats.recoveries_off`, `bus counters`
„the watchdog while SAPI was off or held at power-on“) a do `LOG.TXT` se nezapíše. Ke skutečné odpovědi se zapíše
nejnovější slovo kruhu a stav PIO (`dpi1_watchdog_last`). DPI-1L totéž pro držení po zapnutí. Ověřeno s Martinem:
vypnutí a zapnutí SAPI = 2 odpovědi (vypnutí, zapnutí) jen v novém počítadle, „answered by the watchdog“ 0, v logu
nic, brána WAIT 300 ms.

**12.3 časová razítka** (nálezy agentů z 27. 10.):
- RTC-1 `clocks()`: Phi2 od nahrání čítače 2 v 64 bitech a dělení 64/16 po 16 bitech (32bitové dělení M33, žádná
  knihovna ve flash); dřív se `at` a `before` ořezaly na 32 bitů zvlášť a po 35,8 min (2 MHz) vyšlo ~4,29e9 hran,
  hlídač čítače 0 resetoval SAPI. Ověřeno na PC proti přesnému dělení (n 2–65536, x do 2^50: 0 rozdílů; případ
  z nálezu: dřív 4 294 752 548 hran, teď 0). RTC-1 v `DPI.INI` autora vypnutá, na kartě nezkoušeno.
- `bench check` po startu SAPI: zpoždění opakování jen při `retry_armed` (zastaralý `retry_at` 2^31 ms zpět se četl
  jako budoucnost a kontrola se ~25 dní nespouštěla). Ověřeno: po `sapi reset` kontrola za ~2 s.
- `usb_disk_write_ago_ms`, `rpd1_poll`: čas posledního zápisu se čte před hodinami (přerušení / jádro 1 mohlo zapsat
  novější a rozdíl přetekl); RPD-1 `track_ready` bez `t0 | 1`; RAM disk po `ramdisk_sd_back` maže `load_failed`.

## 2026-10-28 odpoledne: 0.5.3 na DPI-1L, zkoušky (Martin u SAPI)

DPI-1L v rámu (DPI-1 venku s 0.5.3 bez opravy níže), nahrána 0.5.3, v `DPI.INI` na lince 10h doplněno `xmodem=1`
(`charset=utf-8` už měla; jinak beze změny). Test funkcí (`l_full053.py`): 72 PASS, 3 FAIL záměrně jako dřív.
Regrese CP/M (`l_regr053.py`): `DPI INFO` v0.5.3, 40 KB SD → B: → D: → SD shodné, 5× reset `A>`, `bench check`.
XMODEM (`xm_l.py c2 115200`): linka A přes telnet s UTF-8 a rozpoznáváním (při 0.5.2 selhala), linka B přes telnet,
linka A přes USB, vše 32 paketů tam, 4096 B zpět, 0 opakování. Hlídač 0.

Tera Term napřímo (Martin): DOCPM10 prošel, DOPC10 po 2 paketech spadl; přes prostředníka (`tools/hwtest/tproxy.py`)
prošel (DOPC10 poslal paket 1 4× před startem Receive, pak NAK a 40 paketů bez textu mezi nimi). Slabé místo
v kódu: délku paketu (součet 1 B nebo CRC 2 B) filtr bral z posledního C/NAK od PC; zastaralý údaj (C z dřívějška,
Receive s volbou CRC, přenos začatý před NAK) = o bajt delší paket, první bajt textu za paketem šel do PC a Tera Term
zahodil buffer. Oprava (`serline_pkt_t`, `pkt_byte`): za daty se počítá součet i CRC-16 a konec paketu určí bajt, který
sedí; žádost přijímače rozhodne jen při shodě obou (model na PC: 20 000 náhodných paketů bez chyby, 64 nejednoznačných
= 1/256). Pak Tera Term napřímo několikrát tam i zpět v pořádku (Martin), `xm_l.py` dál vše v pořádku.

## 2026-11-04 večer: pull-down 4k7 na /RES (zkouška pro desky rev 1.2, DPI-1L)

Na DPI-1L rev 1.1 (v rámu, 0.5.3) Martin připájel 4k7 z /RES na GND, stejně jako R2 v rev 1.2 (DPI-1 má v rev 1.2
R7 10k do vstupu 74LVC245). Bez Saleae, podle `bus pins` a logu DPI. Firmware beze změny.

- **SAPI vypnuté, DPI na USB:** `bus pins` /RES = 0 ve 20 čteních z 20 (dřív plaval a četl se jako 1). Studený start
  DPI: „start gate: SAPI off or in reset“, WAIT puštěný po 1,8 s, bez resetu SAPI, jako dřív.
- **Zapnutí SAPI:** „SAPI switched on: held in WAIT 309 ms; start gate: the emulated cards checked before the Z80
  ran“ (dřív 300–301 ms). ECMON ukázal menu, po „3“ naběhlo CP/M **bez resetu** (dřív s DPI-1L bylo po vypnutí
  potřeba „3“ a reset). Možné vysvětlení: /RES už při zapínání neplave v H a Z80 nestihne náhodné instrukce
  (2026-10-15 a 21 Saleae: ~100–120 /M1 před power-on resetem). Neověřeno.
- **10× `sapi reset` (/RTL) po 4 s:** 10× „SAPI stopped (reset)“, žádné falešné zapnutí, CP/M běží (konzole na
  AND-1V a klávesnici, `bus stats` čte 01h).
- **Tlačítko RESET a krátké vypnutí (~2 s):** reset jako „SAPI stopped“, vypnutí taky, zapnutí po 2 s poznané
  („SAPI switched on: held in WAIT 305 ms“, brána proběhla), CP/M naběhlo samo (podpis ECMONu v RAM přežil).
- `bench check` v pořádku, hlídač 0 odpovědí (ani při vypnutém nebo drženém SAPI), sniffer bez přetečení.

Závěr: pull-down na /RES funguje a nic nerozbil, do rev 1.2 obou desek patří. 4k7 zůstává na DPI-1L připájený.

## 2026-11-16 ~23:10: `dpi1l.local` nejde, IP ano (DPI-1L, 0.5.3)

Martin: web na `http://dpi1l.local/` nejde, na `http://192.168.1.184/` ano. Předtím DPI neodpovídala vůbec (ani na
IP), Martin ji restartoval přes RUN. Skripty `tools/hwtest/wifi_*.py` (2026-11-19 z pracovní složky do repa).
- PC (Ethernet 192.168.1.188) se ptá multicastem 224.0.0.251:5353 na A i AAAA `dpi1l.local`, ostatní zařízení
  v síti na mDNS odpovídají (jejich pakety PC vidí), **od DPI za 8 s nic**.
- **Dotaz unicastem přímo na 192.168.1.184:5353: DPI hned odpoví** A záznamem 192.168.1.184. Odpovídač lwIP běží.
- Po `wifi drop 3` DPI pošle multicastem 3 sondy (`dpi1l.local`, `DPI-1L dpi1l._http._tcp`) a 2 ohlášení, PC je
  vidí. **DPI multicast vysílá, ale nepřijímá:** na multicastové dotazy (QM ani QU) neodpoví ani po znovupřipojení.
- Jméno přes DNS routeru jde: `http://dpi1l/` (→ `dpi1l.localdomain`, 192.168.1.184).
- Síť DomaciSit má víc přístupových bodů (`wifi scan`: kanál 1 několikrát, −49 až −55 dBm, a 9 a 11 kolem −83 dBm).
  2026-10-17 DPI multicast přijímala (`mdns_claim.py`: přejmenování na `dpi-2` za běhu). Podezření: přístupový bod
  nebo mesh nepouští multicast z drátové sítě k DPI (IGMP snooping, převod multicastu), ověřit u routeru.
- Síť (Martin): UniFi Cloud Gateway Max a 3× AP U6 LR, od října nic neměnil (automatické aktualizace UniFi
  ověřit v historii). K prověření v UniFi Network u SSID DomaciSit: Multicast and Broadcast Control, Multicast
  Enhancement, IGMP Snooping a Multicast DNS v síti, ke kterému AP je DPI připojená.
- **DPI nepřijímá ani broadcast:** dotaz mDNS ze zdrojového portu ≠ 5353 (legacy, lwIP na něj odpoví unicastem
  i při cílové adrese broadcast, `mdns_recv`: `recv_unicast`, stejná podsíť) na 192.168.1.184 odpověď vždy, na
  192.168.1.255 a 255.255.255.255 nikdy, na 224.0.0.251 nikdy (`zrmd/grp_watch.py`: 150 s po `wifi drop 3`, každé
  ~5 s). Nedocházejí tedy žádné skupinové rámce (broadcast i multicast), unicast ano.
- UniFi (snímky od Martina): SSID DomaciSit 2,4 + 5 GHz, WPA2, PMF vypnuté, Multicast to Unicast, Proxy ARP,
  Multicast and Broadcast Blocker, UAPSD, Group Rekey Interval vypnuté, Auto 802.11 DTIM Period, Band Steering
  a BSS Transition zapnuté; síť Default: IGMP Snooping vypnuté, Gateway mDNS Proxy Auto. Nic, co by skupinové rámce
  blokovalo. Podezření: skupinový klíč (GTK) mezi AP a CYW43 (skupinové rámce šifruje AP skupinovým klíčem, při
  nesouladu je Wi-Fi čip tiše zahodí, unicast s párovým klíčem jde dál), nebo konkrétní AP. Zjistit, ke kterému AP je
  DPI (MAC 88:A2:9E:5D:1F:89) připojená, a historii aktualizací UniFi.

## 2026-11-18 noc: první DPI-1L rev 1.2 na stole (jen USB a Debug Probe, mimo SAPI)

Desky rev 1.2 přišly z výroby, Martin jednu osadil. Pico 2 W prázdné (BOOTSEL), `picotool info`: **RP2350 A2**
(zase, erratum E9 platí), flash devinfo 0x0C00. Nahraná 0.5.3 (`firmware/build/dpi.uf2` z 28. 10. 21:22, stejná jako
na rev 1.1), COM22 (konzole) a COM23 (linka DSM-1). V novém slotu (push-push Hirose DM3AT) karta Patriot
„DPILPAT16GB“ ze staré desky.
- `dpi`: kontrola desky OK, board pins `1C0000` (na stole GP18–20 = 1, **GP21 /RES = 0 proti vnitřnímu pull-upu: R2
  4k7**, GP8–11 a GP22 = 0), VSYS z USB 4,41–4,56 V.
- `bus pins`: D=00 A=00 /IOR=0 /IOW=0 RDY=0 /INT0=1 /INTA=1 /RES=0 /RTL=0 (na stole vše kromě R2 plave).
- Wi-Fi hned (6,9 s, 192.168.1.173, −53 dBm), NTP, web.
- SD 24 MHz: `sd stress 60` bez chyb (`sd`: errors none, 43,2 MB zapsáno), 2× stažení 4 MB přes web
  (`/ZRMD/A_1116C.BIN`, 5,5–5,7 s), CRC32 1192B2CC, shodné s obrazem na PC.
- **Falešné „SAPI switched on: not out of reset within 3 s, WAIT released“ každé 3 s** (i do `LOG.TXT`): na stole
  čte /INT0|/HOLD (GP19) plovoucí 1, takže monitor bere sběrnici jako napájenou, a /RES drží R2 v 0. `res_low_ms`
  zůstává na `DPI_PON_RES_MS`, podmínka `==` platí dál a po každém puštění WAIT se hlídání spustí znovu
  (`common/dpi_bus_dpi1l.c`, `monitor_callback`). Rev 1.1 bez R2 to na stole neměla (/RES plaval do 1). V SAPI
  vypnutém je GP19 na mrtvém pull-upu v 0, v zapnutém /RES v 1, takže v rámu se to neukáže; stejně se to ale opakuje,
  když SAPI drží reset déle než 3 s.
- **Opraveno (Martin: „udělej tu opravu“):** hlídání dlouhého /RES se spustí jednou za jeden low /RES (`res_fired`),
  znovu až po návratu /RES do 1 (DPI-1L i DPI-1, `common/dpi_bus_dpi1l.c`, `dpi_bus_dpi1.c`, popis v `dpi_bus.h`).
  Obě desky přeložené bez varování. Na rev 1.2 na stole: po startu jediný řádek (4 s), pak 80 s nic (dřív každé 3 s).
  Zapnutí a resety v SAPI ověřit regresí.
- Karta je z DPI-1L rev 1.1, jen přehozená; push-push slot vysouvá a zasouvá dobře (Martin).

## 2026-11-18 ~01:40–01:48: DPI-1L rev 1.2 v SAPI (místo rev 1.1), firmware s opravou hlídání /RES (`fbf1474`)

Martin dal rev 1.2 do rámu místo rev 1.1 (karta Patriot z rev 1.1, JP1/JP2 v BM, USB a Debug Probe připojené),
192.168.1.173, COM22/COM23. Skripty `tools/hwtest/l_full051.py` a `l_regr051.py` s adresou, COM a verzí 0.5.3
(scratchpad `r12/`).
- **Zapnutí SAPI:** „held in WAIT 309 ms; start gate: the emulated cards checked before the Z80 ran“ (rev 1.1
  305–309 ms). `bus pins` v chodu: /RES=1, RDY=1, /INT0=1, /HLDA=1. `bench check` v pořádku (JPR-1V, MPH-1V).
- **Bus master:** `ramdisk verify /ZRMD/A_1116C.BIN` (fyzická ZRMD-1): 4 MB, 0 rozdílů, 10,3 s (rev 1.1 10,1 s);
  /HOLD → /HLDA 1,2 µs.
- **Úplný test funkcí:** 72 PASS a 3 FAIL záměrně jako 28. 10. na rev 1.1 (`view ports`, `view tape`, MCP 13 nástrojů:
  DPI-1L je nemá). Čtvrtý FAIL jen ve staré kopii skriptu (`DPI GET /CTIMNE.TXT` čeká 768 B, soubor vzorové karty
  0.5.3 má 896 B, přenos správný). Prošly web a soubory, MCP, telnet a USB konzole, CP/M s DPI.COM (MD, CD, GET,
  PUT, REN, DIR, DEL), tiskárna (TCP 9100 a `/PRINT`), `DPI SDCARD PC` a zpět, `dpi restart` s CP/M běžícím dál.
- **Regrese CP/M** (telnet 2323): boot s DCD, `DPI INFO` v0.5.3, 40 KB SD → B: → D: → SD shodné, 5× reset `A>`,
  XMODEM linka A i B přes telnet 115200: 32 paketů tam, 4096 B zpět, 0 opakování, 0 NAK. `status` bez problémů.
  Skript přepsal `D:DPI.COM` (obraz `DEMO.2MB`) tím z A: (25. 10.), jako 28. 10.
- **Krátké vypnutí SAPI (~2 s, Martin):** „SAPI stopped“ (402 s), po zapnutí „held in WAIT 302 ms; start gate: the
  emulated cards checked before the Z80 ran“ (404 s), žádné falešné hlášení. CP/M po volbě 3 na klávesnici naběhlo ze
  ZRMD-1 (320 zápisů Z80 na 61h), `bench check` v pořádku.
- Závěr: **rev 1.2 se v SAPI chová jako rev 1.1**, oprava hlídání /RES zapnutí ani resety nezměnila.
- **mDNS a broadcast na rev 1.2** (jiné Pico, stejná síť, 2026-11-18 ~01:55): dotaz na 192.168.1.255
  i 255.255.255.255 zodpovězený, `http://dpi1l.local/` jde. Problém z 16. 11. (rev 1.1 nepřijímala skupinové rámce)
  tedy není obecné nastavení UniFi; zbývá stará deska nebo její tehdejší připojení k AP. Ověřit, až bude rev 1.1
  zase v síti.

## 2026-11-18 ráno: DPI-1L rev 1.2 přes noc nedostupná, hlídání spojení

DPI-1L rev 1.2 byla celou noc na USB ve vypnutém SAPI; ráno nešlo připojení, Martin ji vypnul a zapnul (ping ani USB
konzoli nezkoušel). `LOG.TXT` po posledním záznamu (vypnutí SAPI ~02:13) nic: firmware psal jen první připojení
k Wi-Fi a první NTP. **UniFi (události klienta 88:A2:9E:60:88:D8):** připojená 01:45:09 k U6 LR Hala, kanál 1,
−54 dBm, odpojená až 09:16:14 („Time Connected 7h 31m“, 1,29 MB nahoru, 1,73 MB dolů), znovu 09:16:35. Wi-Fi tedy
celou noc držela; podezření jako 16. 11.: DPI přestala přijímat skupinové rámce, ARP z PC (broadcast) pak nedojde.
Ping na bránu by to nepoznal (bránu si DPI ptá sama, odpověď je unicast).

Úpravy firmwaru (`common/wifi.c`, `common/config.c`, `docs/funkce/sit.md`):
- **Log:** `LOG.TXT` až 256 KB (s `LOG.OLD` asi 10 000 řádků), od nastavení hodin s datem a časem; `config log`
  ukazuje konec, `config log all` celý.
- **Události Wi-Fi:** ztráta, návrat (doba, pokusy, signál, IP), změna IP, hodinově během výpadku.
- **Hlídání:** skupinové rámce (ticho ≥ 10 min a ≥ 10× obvyklá mezera, jen v síti, kde chodí) a ping na bránu (5×
  za sebou); pak nové připojení se zdvojnásobením čekání, z pingu po 3 marných restart DPI jen při vypnutém SAPI.

Zkoušky na rev 1.2 (SAPI vypnuté, 2026-11-18 09:30–09:46):
- normál: brána odpovídá za 1 ms, skupinových rámců 494 za první ~90 s (obvyklá mezera 170 ms), hranice ticha 600 s;
- `wifi watch 192.168.1.99 5` (adresa mimo DHCP, nikdo): po 5, 10 a 20 nezodpovězených pingách nové připojení, vždy
  za 4 s se stejnou IP a −48 až −49 dBm; po 40 „also after 3 new connections: restarting the DPI“, restart se stavem
  karet z RAM, Wi-Fi za 6 s, hlídání zpět v normálu;
- `wifi watch deaf 30`: po 30 s ticha nové připojení, pak po 60 s znovu (zdvojnásobení), restart žádný; `wifi watch`
  vrátí normál.
- Na PC běží hlídání (`tools/hwtest/wifi_bcast_watch.py`): každé 2 min dotaz mDNS na DPI unicastem, broadcastem
  a multicastem; zatím vše zodpovězené. Pokud DPI skupinové rámce zase přestane přijímat, je vidět kdy, a v logu DPI
  pak má být nové připojení a jestli pomohlo.

## 2026-11-18 dopoledne: soubory po síti (web) a FTP, DPI-1L rev 1.2 (SAPI vypnuté)

Plán `docs/plan.md` bod 13 (Martin: „začni bodem 1 a pak plynule pokračuj dál“). Zkoušky skripty proti DPI
(`tools/hwtest/webfiles_test.py`, `ftptest_dpi.py`) a stránka v headless Chrome přes `tools/web_proxy.py`.
- **Kopie na kartě** (`/api/v1/copy`): 17 zkoušek v pořádku. Obraz 4 MB za 12,0 s i s kontrolním čtením (karta čte
  2× a zapisuje 1×, 340 KB/s), CRC32 shodné; přepsání jen s `overwrite`, zastavení uprostřed nenechá soubor ani
  `~DPICPY.TMP`; složka se složkami a českými jmény bajt po bajtu; kopie `/DPI` bez `SECRET.INI`; `SECRET.INI` ani pod
  jiným zápisem cesty ne.
- **Nalezeno:** složku `/PMD32` s vloženými disketami šlo přejmenovat (PMD32 drží cestu k obrazu vůči své složce,
  kontrola ji nenašla). Opraveno (`pmd32_root()` v `sdguard.c`), teď `409` i pro `/IDE`; složku jsem hned vrátil, karty
  jely dál (FatFs drží otevřený soubor podle položky adresáře, ne podle cesty).
- **Stránka:** přetažení řádku na složku (přesun), výběr a Kopírovat do (kopie s průběhem), soubor z PC na seznam
  i na složku, složka přetažená na cestu nahoře; prohlížeč text (KOI-8 pozná sám), hex po 8 KB; adresář CP/M:
  RAM disk 4 MB (145 souborů, 1,3 MB; poškozené položky uživatelů 4, 10 a 11 se jmény s `*` a `:` daly napřed 59 MB,
  velikost je teď omezená bloky), disketa 8" `.8SD` (35 souborů, prokládání 6), PMD32 2MB (139 souborů), obraz FDC
  256 256 B (30 souborů), RMD-1 1 MB J. Bíby (37 souborů); RMD-1 256 KB vzorové karty je prázdný (celý E5h).
- **FTP:** 63 zkoušek, 0 chyb (Unicard + pravidla DPI). RETR 4 MB 6,2 s (660 KB/s), STOR 4 MB 5,0 s (820 KB/s).
  Nalezeno při oživení: (1) čas začátku přenosu nastaví příkaz až po tom, co si smyčka vzala „teď“: rozdíl bez znaménka
  vyšel obrovský a každý přenos byl hned „zaseknutý“ (`older()` se znaménkem); (2) RETR se zastavil po 5840 B: kus do
  konce kruhu kratší než segment se zaokrouhlil na nulu a kruh se už nevyprázdnil (kus do konce kruhu jde, jak je).
  Datové spojení, které nepřijde: `425` po 30,0 s. Hlavní smyčka při FTP nejvýš 15–20 ms, 28 ms při smazání 4 MB
  souboru, 33 ms u nové složky (jako web).
- **RAM:** statická 261 → 270 KB (hlídání Wi-Fi, kopie, FTP; jedna společná `FILINFO` a cesta pro příkazy FTP ušetřily
  3,4 KB); FTP si během přenosu půjčí 2 nebo 4 stránky z poolu. Stránka 65,7 → 73,4 KB gzip.
- Souběh s CP/M (PMD32-SD, RAM disk) neověřen: SAPI bylo vypnuté (Martin remote).

## 2026-11-18 09:26–20:57: skupinové rámce na rev 1.2 přes den

`tools/hwtest/wifi_bcast_watch.py` každé 2 min dotaz mDNS na DPI-1L rev 1.2 (192.168.1.173) unicastem, broadcastem
(192.168.1.255) a multicastem (224.0.0.251): **346 zkoušek za 11,5 h, všechny zodpovězené**, včetně doby nahrávání
firmwaru a zkoušek FTP. Výpadek z noci 17./18. 11. se přes den nezopakoval. Večer Martin DPI vypnul (Debug Probe
a zkouška DPI-1S jinde), noční zkouška s hlídáním spojení tedy zatím neproběhla.

## 2026-11-18 večer: první DPI-1S (SMD, rev 1.2) na stole, bez SAPI a bez FRB

Podrobně v SAPI_DPI-1 `smd/docs/oziveni.md`. 5 kusů z JLCPCB: **2 se ohlásí na USB, 3 ne** (podezření na pájení
plošek TP2/TP3 pod modulem nebo USB-C). Deska č. 1: Pico 2 W RP2350 A2 `CF38E8E7DE03ECEA`, prázdná flash, nahraný
`build-dpi1/dpi.elf` z `94783a6` (`picotool load -x … -f`), COM25 konzole, COM24 linka DSM-1, karta „DPI1S1“ se
vzorovým obsahem 0.5.3 bez `SECRET.INI`.
- `dpi`: kontrola desky OK, `400F00` (jako DPI-1), VSYS 4,61 V z USB.
- `bus pins`: U6 budí PB, `E0` (~BTN, CFG1, CFG2 = 1, /RES = 0 přes R7 10k, /HLDA, /AEN, MAP1, MAP2 plavou v 0).
  Řádek „status U6 FF“ je mimo SAPI stará hodnota (`dpi1_status()` při běžícím rámci portů nedostane vzorek a vrátí
  výchozí FF), `plan.md` bod 14.
- BTN (`tools/hwtest/btn_watch.py COM25 40`): 17 stisků `E0` ↔ `C0`, RESET restartuje Pico. BOOT (SW3) nešel:
  studený spoj zemního vývodu tlačítka, Martin propájel, pak BOOTSEL v pořádku (TP6 ve schématu Pico 2 W je uzel
  tlačítka BOOTSEL, přes R11 1k na QSPI_SS).
- Karta SD: `sd stress 20` 25 MB bez chyby (24 MHz), `sd pc` přes USB-C 7 547 sektorů bez chyby, `sd sapi` zpět.
- **+5 V ze zdroje** do děr FRB (15–18, GND 19/20), bez USB: 60 mA, deska běží z +5 V přes D1, D3 bliká (`led=status`,
  bez Wi-Fi). S USB: VSYS 4,66 V, `bus led on/off/auto`, latch U9 `80`.
- Další krok: lupa (TSSOP, zemní vývody SW1/SW2), zapájet FRB, zkoušky v SAPI.

## 2026-11-19/20 v noci: DPI-1S č. 1 v SAPI, hardwarový test `tools/hwtest/board_test.py`

FRB zapájený, rám JPR-1V, RAM-1V, CGA-1V, AND-1V, ZRMD-1, MPH-1V, firmware 0.5.3+ (`94783a6`), jen USB (COM25
konzole, COM24 DSM-1V A), bez Wi-Fi. Postup a pokrytí po signálech: SAPI_DPI-1 `docs/oziveni.md`, výsledky karty
`smd/docs/oziveni.md` tamtéž.

- Nový program `tests/z80/hwbus.asm` (bloky R, W, I pod `bus trace`, D pro data) a skript `board_test.py`:
  **všechny automatické etapy PASS**, ručně LED D3 a BTN; napájení jen ze SAPI (USB 22 s venku, VSYS nejníž 4,67 V).
- `bus holdtest 20 200`: /HLDA 1,8–4,6 µs po puštění WAIT. Bus master `bus peek`: /HOLD → /HLDA ~18,6 µs (CP/M).
- `bus int0 100` (IM 1) s `INT0T.COM`: Z80 100 přerušení, /INTA jen u 79–86 pulsů (pulsy vzaté dvakrát, `plan.md`
  bod 15); s IM 2 (`IM2T.COM`, vektor 40h) 100/100, 0 chybných vektorů. /INT0 → /INTA průměrně 5–8 µs, nejvýš 29 µs.
- `bus trace`: v ~1/3 záznamů chybí 40–90 cyklů, nebo je tam ~6 posledních znovu; zbytek bit po bitu správně
  (firmware, `plan.md` bod 15). `bus cycles all` v čekání CP/M na klávesu M1 220/s při IN 139 000/s (špatně).
- `sd stress 10` při běžícím SAPI: 3237 operací (12 MB), 0 chyb. Jedna FatFs 1 při prvním `DIR B:` po resetu
  (obnoveno za 38 ms, IDE-1 nechala stav 51h, BIOS visel).
- `wifi scan` bez `SECRET.INI`: 36 odpovědí, nejsilnější −54 dBm (anténa nad výřezem v pořádku).
- Po doplnění `/DPI/SECRET.INI` (Martin, ~1:35): připojení, NTP, web `dpi.local` (192.168.1.226) v pořádku, signál −60 dBm, ping na bránu 2 ms.

## 2026-11-20 ~01:40–02:10: nová DPI-1 rev 1.2 č. 1 (THT), hardwarový test

Prázdné Pico 2 W (`0F8B9233990EF2F1`), `build-dpi1/dpi.elf` z `main`, micro USB: COM27 konzole, COM28 DSM-1V A; SD
s kopií obsahu staré DPI-1 (Wi-Fi, `dpi.local`, 192.168.1.173). Výsledky: SAPI_DPI-1 `docs/oziveni.md`.

- Stůl: `400F00`, VSYS 4,65 V, U6 `20` (CFG1/CFG2 v 0: propojky JP1/JP2 nasazené; sundání → 1), /RES = 0 (R7),
  `sd stress 10` 0 chyb, `wifi scan` −56 dBm, BTN a RESET.
- SAPI (rám jako u DPI-1S): `board_test.py` 29 z 30 PASS, /HOLD → /HLDA 1,9–2,1 µs (DPI-1S 1,8–4,6 µs), VSYS 4,83 V,
  LED D3 (Martin). IM 2 v jízdě 2 chybné vektory ze 100, potom 4 × 100/100 bez chyby, /INT0 → /INTA ≤ 3 µs.
- Push-push slot vysunul kartu SD při zasouvání do rámu: bez `DPI.INI` žádná DSM-1V a ECMON čekal na port 11h
  (smyčka F326h `IN 11h`, `AND 40h`, `JP Z`), jako SAPI bez DSM-1 (Martin). Karta, `dpi restart`, `sapi reset`.
- Po celé jízdě ~01:59:29 „/RES low“ 49 s a „SAPI not running“ (U6 `20`), pak reset SAPI od DPI: `plan.md` bod 16.

## 2026-12-03 dopoledne: `bench check` ověří i fyzickou ZRD-1V (256 čtení 60h), DPI-1 rev 1.2

Martin: na webu v Rámu u ZRD-1V „? cannot check: reading its ports changes it“, i když kontrola emulovaných karet
čte RAM disk 256krát (od 0.5.1, viz 2026-10-26). Kontrola fyzických karet z `[bench]` ten způsob neměla. Teď ho má
(`read_ramdisk` v `common/benchcheck.c`, společné s kontrolou emulovaných karet): ZRD-1V, a ZRMD-1 bez rozsahu hodin,
čte datový port 256krát s nabitím střídavě 00h a FFh; odpovídá, když je aspoň jeden bajt jiný než nabití. RMD-1
zůstává „nejde ověřit“ (adresa 16 bitů, SAPIemu `docs/desky/RMD-1.md`).

DPI-1 rev 1.2 č. 1 v rámu (JPR-1V, fyzická ZRD-1V na 60h, RAM-1V, AND-1V), CP/M na výzvě, nahráno přes Debug Probe
(`dpi keep` napřed, CP/M běží dál). `bench check`: „ZRD-1V ok: data 60h answers (256 reads, the address as it was)“.

Adresa po kontrole (`tools/hwtest/rd_bench_addr.py`, jen čtení 60h bus masterem přes web, nic se nezapisuje):

| Zkouška | Výsledek |
|---|---|
| 256 čtení, pak další 4 | totéž jako prvních 4 (`00 00 00 E5`): čítač 61h se u této karty zalomí po 256 bez přenosu do 62h |
| 10× `bench check`, za každou 4 čtení | navazují přesně (stránka ale skoro celá E5, posun by se ukázal jen u začátku) |
| 5× `bench check` na místech, kde se 16 bajtů liší od všech posunutých kromě ±128, za každou 16 čtení | vše přesně (`+00`, `+52`, `+77`, `+C9`, `+DB`) |
| na konci čtení do násobku 256 | adresa zpět, kde ji nechal Z80 |

Potom (Martin: číst RAM disk tam, kde Z80 ještě neběžel) čte kontrola RAM disk z `[bench]` jen v bráně při startu
a na pokyn; sama po resetu nebo restartu DPI vezme poslední čtení. Na DPI-1 (SAPI běží, Martin remote):

| Zkouška | `bench` po ní |
|---|---|
| nahrání přes Debug Probe (restart DPI; záznam teplého stavu má novou délku, napoprvé se nepřenesl) | „cannot check: not read while the Z80 runs: 'bench check' or Check now“ |
| ruční `bench check` | „ok: data 60h answers (256 reads, the address as it was)“ |
| `dpi restart` | „ok: data 60h answers (read by the last 'bench check')“, teplý stav přenesl i ztlumení (`emulated cards muted`) |
| `dpi restart cold` (jako současné zapnutí DPI a SAPI: brána, pak reset SAPI; WAIT 1282 ms) | „ok: data 60h answers (read in the start gate)“ |

Skutečné vypnutí a zapnutí SAPI ověří Martin večer. Reset přes Debug Probe (openocd `reset`) je jen restart DPI
s teplým stavem, SAPI neresetuje (log: „restart: the cards keep their state“, žádný „cold start“).

## 2026-12-03 odpoledne: FTP podle Unicardu, obraz v použití, rychlost (DPI-1 rev 1.2)

Martin: projít úpravy FTP v Unicardu mk3b a mk4 po 18. 11. a vzít, co se hodí (body 1–4). Převzaté: QUIT s odpověďmi,
které klient nebere, skončí po 10 s; obraz v použití jde číst (Unicard to dovolí, my jsme odpovídali `450`). Navíc:
MLSD, MLST, MFMT, MDTM v UTC (dřív místní čas, klienti ukazovali hodinu posun) a příjem příkazů delších než 256 B
v jednom segmentu (dřív se řídicí spojení zaseklo). Nepřevzaté: zarovnání APPE na sektor (DMA STM32), vynechání kroku
při zápisu karty (neblokující SDIO). Popis a tabulky: [funkce/ftp.md](funkce/ftp.md), web
[funkce/web.md](funkce/web.md).

- `ftptest_dpi.py` 81/81, `ftpspeed.py`: RETR 707–716 → 1000–1015 KB/s, STOR 794–942 → 1089–1108 KB/s (krok 4 KB,
  kruh 16 KB); 8 KB už rychlejší není.
- Nové měření v `ftp` („main loop“): nejdelší krok přenosu běžně pod 35 ms, občas 87–99 ms (přerušení Wi-Fi a lwIP
  a čekání karty SD se počítají), příkazy do 33–50 ms (MKD). Konec STOR v jednom kroku nejvýš ~22 ms.
- Souběh s CP/M: 4× PIP s ověřením na emulovaném IDE během FTP bez chyby, hlídač 0.
- Web: stažení a prohlížeč `/IDE/SAPI_HDD.IMG` za běhu CP/M shodné s FTP, kopie na kartě se rozběhla (~480 KB/s)
  a zrušená uklidila; stránka Files v headless Chrome ukazuje u obrazu v použití Zobrazit a Stáhnout, bez přejmenování
  a mazání.

## 2026-12-04 dopoledne: zápis do flash za běhu SAPI (plán bod 18, krok 1), DPI-1 rev 1.2

- **Proč:** během mazání a zápisu flash vrací čtení z flash chybu sběrnice (RP2350 QMI, `DIRECT_CSR`: „memory-mapped
  accesses will generate bus errors“). Jádro 1 z RAM celé neběží: `tools/flashref.py` (nový) v ELF našel obsluhy na
  jádru 1, které volají funkce ve flash (Repository API `repo_out` → `repo_service`, RAM disky `time_us_64`,
  `memcpy` …).
- **Řešení** (`common/flashop.c`, bez změny programů PIO) pro každou operaci:
  1. RDY low ze SIO (`devio_hold_z80`): Z80 stojí na příštím cyklu jako v bráně při startu;
  2. jádro 1 zaparkuje na začátku smyčky v RAM se zakázanými přerušeními;
  3. jádro 0 smaže nebo zapíše se zakázanými přerušeními;
  4. jádro 1 jede dál, RDY zpět do PIO.

  Hlídač sběrnice během operace a 100 ms po ní mlčí.
- **`dpi flash test N`** (expert, oblast od 380000h, budoucí datový oddíl): smaže N sektorů, zapíše vzor, zkontroluje
  a zase smaže.
  - Časy: smazání prázdného sektoru ~1,7 ms, zapsaného ~36–38 ms; zápis 4 KB ~7,2 ms.
  - **Z80 stál nejdéle 39 ms** (`dpi flash`).
- **Zátěž:** PIP `B:=D:*.COM[V]` přes `bus run` (PMD32-SD na DPP-1 → IDE-1, s ověřením, 17 souborů):
  - **bez flash** 107 s;
  - **během 1024× `dpi flash test 1`** (po 0,1 s, 4236 operací) 172 s. Bez chyby, všechna data flash správně,
    problémy 0, hlídač 0.
- **Pozor, příčinu jsem nezjistil:** PIP během 3× `dpi flash test 64` uvízl hned na prvním příkazu PMD32-SD
  (`commands 0`, Z80 dál čte 2Ch/2Eh asi 28 000× za s, i 20 s po testech). Ten test drží hlavní smyčku jádra 0 asi
  3 s v kuse; PMD32-SD čte SD kartu v hlavní smyčce (podle `disk` snese ~15 s). SAPI se vrátilo až resetem.
  - **Pravidlo pro aktualizaci:** jedna operace na průchod hlavní smyčkou.
  - **Proč PMD32-SD po bloku ~3 s neobnoví:** prověřit zvlášť (mohlo by se stát i jinde). Odpoledne se to
    neopakovalo (níže, „PMD32-SD a dlouhý blok“).

## 2026-12-04 odpoledne: oddíly flash a firmware po síti (plán bod 18, kroky 2–4), DPI-1 rev 1.2

- **Převod:** `tools/probe_load.py dpi1 --pt` (Debug Probe).
  - Zapsal tabulku oddílů (picotool z `firmware/partitions.json`, 256 B), smazal první sektor B a firmware dal do A
    (982 KB za 8 s).
  - `dpi flash`: A 02000h–181FFFh (běží), B 182000h–301FFFh, data 302000h–3FCFFFh.
  - Web, karty, `dpi flash test` (čtení přes alias bez překladu adres) i SSTEST na SAPI beze změny.
- **Výběr oddílu podle zdrojáku zavaděče** (`pico-bootrom-rp2350`, `varm_flash_boot.c`
  `s_varm_crit_choose_by_tbyb_flash_update_boot_and_version`):
  - **bez „flash update“:** B vyhraje jen s vyšší verzí a bez TBYB, při stejné verzi A; A s TBYB prohraje;
  - **„flash update“ do oddílu, který verzí nevyhrává:** druhý se poznačí ke smazání a `explicit_buy` smaže jeho
    první sektor.
- **Aktualizace `dpi update`:**
  - **A → B** (B prázdný): kontrola 2 s, zápis 3854 stránek, celkem 8 s. Start z B „after an update“, potvrzení po
    4 s („the other partition erased“), Z80 stál při potvrzení 78 ms.
  - **B → A:** mazání 9 s (zbytek starého obrazu), celkem 16 s, potvrzení. B zůstal, A při stejné verzi vyhrává.
  - **MCP `firmware_update`** stejně. Nová verze s webem a MCP se na DPI-1 dostala sama aktualizací po síti.
- **Odmítnutí** (flash netknutá):
  - obraz DPI-1L: „a firmware for another board“;
  - `PIP.COM` jako `.uf2`: „not a UF2 file“;
  - obraz se zkaženou značkou: „no mark of the board in the image“.
- **Nepotvrzený firmware** (`-DDPI_TEST_NO_BUY=1`, `work/build-dpi1-nobuy`): start z B „not bought yet“, po ~17 s
  sám zpět na A, „last start normal“.
- **SAPI:** po celé řadě aktualizací CP/M u `A>`, SSTEST na B: a D: v pořádku, problémy 0.

- **Odpoledne, SAPI podržené** (Martin: s DRAM nebo namapovaným oknem či RAM-1V SAPI zastavit a pak restartovat):
  - **`dpi update … hold`:** při mazání a zápisu `bus stats` bez provozu (předtím 12 895 čtení 01h/s), celkem 26 s.
    Nový firmware studeným startem: „SAPI held in WAIT 1429 ms until the cards ran, then reset“, menu ECMONu,
    potvrzení po 4 s.
  - **`hold` a `dpi update stop` při mazání:** „firmware update failed while SAPI was held: SAPI reset“, provoz zpět
    (60 610 čtení 01h/s v menu), firmware dál z A.
  - **CP/M zpět:** telnet 2323, reset, volba 3, pak reset bez telnetu (konzole AND-1V).

- **Odpoledne, automatická aktualizace při startu** (`/DPI/UPDATE/DPI-1.UF2`, `AUTO.TXT`):
  - **ruční aktualizace z `NEW.UF2`:** soubor uložen jako `DPI-1.UF2`; po startu rychlá kontrola (CRC 969 KB
    z flash) **129 ms**, „runs“;
  - **jiný obraz (`DPI_TEST_ALT`) jako `DPI-1.UF2` a `dpi restart`:** v 9 s celá kontrola, zpráva na SAPI, SAPI
    podržené, zápis do B 17 s. Studený start (SAPI 1,4 s ve WAIT, reset), potvrzení, „runs“, `dpi flash` ukazuje
    zkušební obraz;
  - **verze bez potvrzení jako `DPI-1.UF2`:** zapsaná do B, start ve zkoušce, po ~17 s zavaděč zpět na A. Firmware
    v A soubor přejmenoval na `DPI-1.BAD`.
    - V prvním pokusu ho přejmenovala už sama verze ve zkoušce (s příznakem TBYB v obraze se nepoznala).
    - Proto se automatická kontrola nespouští, dokud firmware není potvrzený.
  - **LED DPI-1** během aktualizace přepíná (`bus led` vzorkovaný po 1 s ukazuje on i off).
- **Odpoledne, automatická aktualizace přesunutá na start DPI** (Martin: 6 s po startu by zamrznutí SAPI nikdo nečekal):
  - **CRC32 přes DMA sniffer** (`flashop_crc32`, `dpi flash crc`): 972 KB za **31 ms**, `web_crc32` 129 ms, stejný
    výsledek;
  - **`dpi restart` bez změny:** rychlá kontrola při startu **28 ms**;
  - **obraz Y jako `DPI-1.UF2` a `dpi restart cold`:** při startu kontrola 2 s, zápis do A 15 s, restart. Y
    studeným startem (SAPI 1,5 s ve WAIT, reset), potvrzení, „runs“. DPI asi 25 s bez webu;
  - **verze bez potvrzení a `dpi restart`:** SAPI podržené při startu, zápis, restart do zkoušky, po ~17 s zpět
    na Y. Y hned při startu (28 ms) přejmenoval soubor na `DPI-1.BAD`.
- **Odpoledne, víc sítí Wi-Fi** (`common/wifi.c`, test `wifi fake` před sítí ze `SECRET.INI`):
  - síť mimo dosah před skutečnou: „access point not found“ za 3 s, skutečná připojená za 7 s od odpojení;
  - skutečná síť se špatným heslem před správnou: 2× „refused“, pak další, připojeno za 13 s;
  - `wifi connect` ke stejné síti: stav zůstával „connecting“ (spojení se nezměnilo, chyba už dřív), opraveno.
- **Úloha Flash a F5 ve VS Code s oddíly:** `probe_load.py --elf` (bin vedle ELF, karta podle značky) i openocd
  `flash write_image erase dpi.elf 0x2000` zapsaly 995 072 B do oddílu A, tabulka oddílů (prvních 156 B) beze změny,
  DPI-1 naběhla z A („the last start normal“).
- **`DPI.COM` 0.5.3+ na SAPI** (`bus run`): verze v nápovědě i v `DPI INFO`, nápověda se vejde do 64 sloupců AND-1V.
- **Soubor nouzové aktualizace poslouží jednou** (Martin: „po úspěšné aktualizaci ten soubor přejmenovali na old“):
  ruční aktualizace → po potvrzení `DPI-1.OLD`; běžící firmware položený jako `DPI-1.UF2` → při startu celá kontrola
  2 s, `.OLD`; jiný obraz při `dpi restart cold` → zapsán, běží, `.OLD`; verze bez potvrzení → zpět, `.BAD`.
- **WIFIINFO B1h a `DPI INFO`** (`bus run` na DPI-1): se starším firmwarem řádek Wi-Fi chybí (chyba 1), s novým
  „Wi-Fi: 192.168.1.173 (dpi1.local), -51 dBm“. Pozor na z88dk: `(int)(signed char)` znaménko nerozšíří (ukázalo
  202 dBm), převod ručně.
- **PMD32-SD a dlouhý blok hlavní smyčky, znovu** (ranní zaseknutí při `dpi flash test 64`): **neopakuje se.**
  - SSTEST `D:` (81 sektorů) a hned `dpi flash test 64` (hlavní smyčka 3 s v kuse, Z80 stojí až 81 ms na operaci),
    blok v 0 až 1 s po startu: 10× doběhl. Z80 čekal na hlavní smyčku až 2,8 s (dovolí ~15 s), pak pokračoval.
  - Původní zátěž PIP `B:=D:*.COM[V]` (PMD32-SD → IDE-1, 17 souborů) se 3× `dpi flash test 64`, blok od 0,2 s, 0,5 s
    a 2 s: 3× doběhl za 115–116 s (bez bloku 107 s), 4092–10494 příkazů bez chyby.
  - Restart DPI (`dpi restart`, teplý) uprostřed SSTEST `D:` v 0 až 1,2 s: 5× doběhl, PMD32 pokračovala po restartu
    (příkazy 1–8 po startu) a další SSTEST prošel.
  - Ráno ukazovalo `commands 0`. Počítadlo se od startu DPI nenuluje, takže PMD32 od posledního startu nedostala
    žádný příkaz. Spíš to souviselo se startem po nahrání kabelem než s blokem. Kód se od rána v držení Z80 ani
    v PMD32 nezměnil. Sledovat, při opakování hned `pmd` a `bus stats`.
- **Kontrola kódu dne** (nezávislý agent, `flashop`, `fwupdate`, Wi-Fi), opravy ověřené na DPI-1:
  - druhá aktualizace na firmwaru ve zkoušce (verze bez potvrzení): „not confirmed yet“; zavaděč pak vrátil starý,
    soubor `.BAD`;
  - `dpi restart` během aktualizace: se starým firmwarem aktualizaci přerušil (chyba potvrzená), s novým odmítnut
    a aktualizace doběhla;
  - studený start po aktualizaci ze SD: „bought in the start gate“ před resetem SAPI (dřív se potvrzovalo až 3 s po
    resetu a Z80 stál znovu ~80 ms);
  - Wi-Fi: síť mimo dosah a odmítnutá síť před skutečnou jako dřív (připojeno za 7 a 13 s).
  Neověřené na železe (chybí podmínky): opakování potvrzení a operací, když jádro 1 čeká na jádro 0; „down“ po
  odmítnutém heslu (UniFi tak nedělá); plná karta při zápisu `AUTO.TXT`.
- **Tlačítko Update firmware v prohlížeči** (Chrome bez okna, DevTools; doplněk Claude se připojil k prohlížeči, který
  neumí otevřít okno): výběr souboru nahrazený souborem staženým z DPI, zbytek beze změny. Dialog „Update the
  firmware“, nahrání 1,9 MB za 2,3 s s CRC32, průběh kontroly, mazání a zápisu oddílu A, „restarting into the new
  firmware“, pak „Firmware updated: v0.5.3 runs from partition A“; celkem 66 s. Firefox zbývá (Martin).
- **První nahrání přes USB a BOOTSEL a picotool s oddíly** (DPI-1, USB z Pico zapojené Martinem; BOOTSEL přes
  `picotool reboot -u -f`):
  - karta bez oddílů (Debug Probe: `program dpi.elf` od 10000000h, první sektor B smazaný): `dpi flash` „partitions
    none“;
  - `SAPI_DPI_partitions.uf2` zkopírovaný na disk `RP2350`: tabulka zapsaná, disk zůstal 12 s připojený;
  - firmware `.uf2` na tentýž disk (kopie 13 s): zavaděč zapsal oddíl B, start „after an update“ (log „power on
    or the debug probe“, bez studeného startu), potvrzení, karty z `WARM.BIN`, SAPI bez resetu u `A>`;
  - druhé přetažení: oddíl A, potvrzení, po `dpi restart` dál A;
  - `picotool load -x dpi.elf -f`: „Family ID 'rp2350-arm-s' can be downloaded in partition 1“, běží z B, tabulka
    beze změny.
  - DPI-1 má čip **RP2350 A2** (Martin), stejně jako DPI-1L: cesta přes BOOTSEL je tím ověřená i s chybou E10.

## 2026-12-05: DPI-1L rev 1.2 v rámu: převod na oddíly a regrese bez Wi-Fi

Rám jako s DPI-1: JPR-1V, RAM-1V, CGA-1V, AND-1V, ZRMD-1, MPH-1V a DPI-1L (Pico A9349EB97ED566C7, konzole COM22,
DSM-1V linka A na COM23). DPI-1L měla firmware z 18. 11. a na SD kartě Wi-Fi jiného místa, takže se nepřipojila;
všechno níže šlo přes USB a SD kartu půjčenou PC (`sd pc`).
- **Převod přes BOOTSEL** (`picotool reboot -u -f`, pak kopie na disk `RP2350`): `SAPI_DPI_partitions.uf2`, disk
  zůstal, firmware `.uf2` (4,6 s): oddíl B, „after an update“, potvrzení. Čip A2.
- **`bench check`:** ZRD-1V „data 60h answers (256 reads, the address as it was)“, MPH-1V „STATUS 53h: C0“,
  JPR-1V ok, paměťové karty „cannot check“ (DPI-1L vidí jen I/O).
- **Nouzová aktualizace ze SD** (soubor přes `sd pc`):
  - běžící firmware jako `DPI-1L.UF2`, `dpi restart`: kontrola při startu, `.OLD`;
  - jiný obraz (`DPI_TEST_ALT`) jako `NEW.UF2`, `dpi update NEW.UF2` v konzoli: oddíl A 14 s, potvrzení, `.OLD`;
  - normální obraz jako `DPI-1L.UF2`, `dpi restart cold`: zápis do B 13 s se SAPI ve WAIT, potvrzení **v bráně**,
    SAPI 1,5 s ve WAIT, reset, `.OLD`;
  - totéž po `dpi restart`: DPI podržela SAPI sama (RDY), zápis do A, brána, reset, `.OLD`;
  - verze bez potvrzení: zapsaná, zkouška, zavaděč vrátil B, `DPI-1L.BAD` (25 ms). Zkušební překlad přitom psal
    do logu i „bought in the start gate“, i když nekoupil: opraveno (jen log zkušebního překladu).
- **CP/M přes COM23** (ECMON po resetu bootuje CP/M sám, konzole AND-1V i DSM-1V): nový `DPI.COM` stažený starým
  z D: jako `A:NDPI.COM`, nápověda s verzí, `NDPI INFO` „Wi-Fi: not connected“ (WIFIINFO B1h); `DIR D:`, `DIR E:`
  (PMD32-SD, 314 sektorů), `PIP B:NDPI.COM=A:NDPI.COM[V]` (IDE) bez chyby.
- **DPI-1L po síti** (Martin doplnil domácí síť do `SECRET.INI` přes `sd pc`, DPI-1L 192.168.1.175, `dpi1l.local`):
  aktualizace webovým API (nahrání 2,2 s, kontrola, mazání a zápis A 15 s, zpět za 27 s, potvrzení, `.OLD`).
- **`wifi add` a `wifi forget`** na USB konzoli DPI-1L: výpis 4 sítí v dosahu; Enter u výběru zruší; číslo, pak
  Ctrl+C u hesla: „cancelled, nothing saved“; `wifi add DPI-TEST-NET` s testovacím heslem: při psaní jen `*`,
  uloženo jako `ssid3`, šipka nahoru ukáže `wifi add DPI-TEST-NET` (heslo v historii není), v logu jen jméno;
  `wifi` ukázal `ssid, ssid2, ssid3`; `wifi forget DPI-TEST-NET` smazal `ssid3` i heslo; přes web „only on the USB
  console“.
- **`wifi scan` bez opakování** (DPI-1L): dřív každá Martinova síť několikrát (3 AP na kanálech 1, 6, 11, každý
  i víckrát), teď 5 sítí po jednom řádku, Martinovy dvě „3 AP, ch 1, 6, 11“, a „2 hidden access points“.
- **Testy po síti na DPI-1L:** `mcp_files_test.py` 26/26, `webfiles_test.py` 17/17 (2×; test si teď malý soubor
  vytvoří sám, karta DPI-1L nemá `/HELLO.COM`). `ftptest_dpi.py` odmítnut „421 Too many sessions“: přihlášený byl
  Martinův klient ze 192.168.1.188 (DPI pouští jedno spojení FTP), zopakovat.
- **Vypnutí a zapnutí SAPI s DPI-1L** (Martin): brána studeného startu drží SAPI 1,35 s, pak reset. Po krátkém
  vypnutí ale ECMON (podpis v RAM přežil, volba se rozpadla) bez menu nabootoval volbu 0 nebo 2 a stál za „LST:
  CENTRONIX“: `bus stats` 117 656 čtení/s portu **0Ch**, PMD32-SD 0 příkazů. 0Ch je hlavní stav (MSR) řadiče disket
  8272 na FDC-1 / MFC-1A (SAPIemu `docs/desky/FDC-1.md`, `MFC-1A.md`): BIOS ECBIF8 / ECBIM8 (volby 0 a 2, z RAM disku
  ZRMD-1) vypíše hlavičku a čeká na RQM; tyhle řadiče v rámu nejsou, sběrnice plave, čeká navěky. SAPIemu se chová
  stejně a jeho průvodci to říkají: „volby 0–2 čekají na řadič disket, který sestava nemá; pomůže stisknout 3 hned
  po resetu“. Není to chyba DPI; DPI-1 podpis po zapnutí maže, DPI-1L do paměti nevidí. Do návodu DPI-1L.
- **BOOTSEL tlačítkem** (Martin, DPI-1L, jak to udělá kamarád): SAPI vypnuté, BOOTSEL a připojení USB, v Průzkumníku
  `SAPI_DPI_partitions.uf2` a pak `SAPI_DPI-1L_v0.5.3-a63bd2e.uf2`. DPI-1L naběhla z oddílu A („after an update“),
  potvrzení v bráně („SAPI off or in reset“, bez resetu), Wi-Fi za 6,6 s; po zapnutí SAPI „SAPI switched on: held in
  WAIT 301 ms; start gate: the emulated cards checked before the Z80 ran“.
- **FTP na DPI-1L** (po zavření Martinova klienta): `ftptest_dpi.py` **81/81**, včetně odmítnutí `SECRET.INI`,
  obrazu v použití a QUIT; hlavní smyčka: krok přenosu nejvýš 71 ms, příkaz 54 ms. SAPI běží, problémy 0.
  Tím na DPI-1L prošly všechny testy po síti: web 17/17, MCP 26/26, FTP 81/81, aktualizace webovým API.
- **`/DPI/UPDATE` na čisté kartě** (při přípravě vzorové karty): firmware vytvářel jen `/DPI`, nahrání z webu do
  chybějící `/DPI/UPDATE` skončilo „404 no such folder“ (tlačítko Update firmware by na nové kartě selhalo). Teď ji
  `config_load` vytvoří při každém startu; na DPI-1L ověřeno: složka smazaná, `dpi restart`, je zpět a nahrání do ní
  prošlo.
- **`ZRDBENCH.COM` na kartě** (zdroj z repa PoP do `tests/z80/zrdbench.asm`, binárka shodná) a naostro: DPI-1L v rámu,
  fyzická ZRMD-1, MPH-1V a CGA-1V. Takt CPU 3,86 MHz; takty na bajt (v závorce bez čekání): `LDIR` paměť → paměť
  20,43 (21,18), `INIR` RAM disk → paměť 20,39 (21,14), `OTIR` 20,47 (21,22), smyčka `IN A,(C)` z 60h 24,21 (25,09),
  `LDIR` → CGA-1V 22,78 a zpět 21,96 (21,18). Fyzický RAM disk tedy bez čekání i s DPI-1L v rámu, CGA-1V přidá asi
  1,6 taktu na zápis. Pozor: konzole CP/M je na DSM-1V jen, když je při resetu SAPI COM port (nebo telnet)
  připojený (DCD); jinak jen AND-1V.

## 2026-12-05 večer: DPI-1 rev 1.2 v rámu převedená na vydání 0.6.0 (firmware, SD karta, RAM disk A:)

Martin dal do rámu zase DPI-1 (místo DPI-1L) a chtěl na ní „všechno na poslední verzi“.

- **Firmware:** vydaný `SAPI_DPI-1_v0.6.0.uf2` (soubor z vydání, ne z překladu) přes webové API a `dpi update`:
  kontrola, smazání a zápis oddílu A za 17 s, restart, zpět po 30 s; „bought, it stays“, REV `DPI-1 v0.6.0`,
  problémy 0. Před tím běžela vývojová 0.5.3 ze 4. 12. v oddílu B.
- **SD karta na vzorovou kartu 0.6.0, jen změny:** porovnání zipů 0.5.3 a 0.6.0 dalo seznam nových a změněných
  souborů; nahrány přes FTP `README.TXT`, `CTIMNE.TXT`, pět variant v `DPI/VARIANTY`, `RAMDISK/HRY.HEX` a `CPM.HEX`,
  `HRY/` JetPac, SAPI-Term, WorldClock, RAMTEST, ZRDBENCH a `SAPIMAN/knihovna/perina_dse.img`. **Nenahrány**
  `DPI/DPI.INI` (Martinova sestava) a `DPI/SECRET.INI` (ukázka by přepsala skutečnou Wi-Fi).
- **Obrazy v použití:** `PMD32/DEMO.2MB` (D:) a `IDE/SAPI_HDD.IMG` (B:) měly obsah souborů přesně jako vzorová karta
  0.5.3 (jiné bajty, stejné soubory), proto nahrazeny celé verzemi 0.6.0. Otevřený obraz web ani FTP nepřepíše (409):
  DEMO.2MB `disk eject pmd A`, nahrání, `disk mount pmd A DEMO.2MB`; IDE `card off ide`, `dpi restart`, FTP (128 MB za
  124 s), `card on ide`, `dpi restart`. `card off/on` přepsaly `DPI.INI` (jiný tvar) a `DPI.BAK`; `DPI.INI` vrácen
  bajt po bajtu z kopie. Po nahrání staženo zpět a porovnáno: `DEMO.2MB`, `HRY.HEX` a `SAPI_HDD.IMG` shodné s kartou
  0.6.0.
- **Fyzická ZRMD-1 (A:):** SAPI stálo v menu ECMONu (CP/M A: nepoužívalo). `ramdisk save /ZRMD/ZRMD_2026-12-05.BIN`
  (4 MB za 10,4 s, CRC32 BF7E23EC, záloha původního obsahu), na PC `cpmdisk.add` (SAPIemu `tools/cpmdisk.py`)
  `DPI.COM` 0.6.0 a pět nových programů, kontrola: systémová oblast stejná, změněno 35 dříve volných bloků. Nahráno
  jako `/ZRMD/ZRMD_2026-12-05_DPI060.BIN` (CRC32 864732E4), `ramdisk load` 18,7 s se zpětným čtením, `ramdisk verify`
  0 rozdílů. Na A: dřív `DPI.COM` nebyl, jen stará zkušební `NDPI.COM` (16 KB), ta zůstala.

## 2026-12-05 večer: velké soubory přes web, náhodné 413 „too large“ (DPI-1 rev 1.2)

- **Otázka (Martin):** jak je to s přenosem větších souborů přes web (obraz IDE 128 MB dřív skončil „too large“).
- **Firmware 0.6.0, bez změny:** webové API (`PUT /api/v1/file`) 20 MB nahoru 24,6 s (834 KB/s) a zpět 28,6 s
  (716 KB/s), obsah shodný; 128 MB nahoru 156 s (839 KB/s), CRC32 na DPI = v PC. Velikost web neomezuje, „too large“
  se nezopakovalo.
- **Příčina z kódu:** `on_recv` ve stavu `C_READ` kopíroval celý řetěz pbuf do `rx` (2 KB); hlavičky PUT se
  rozpoznaly až potom. lwIP má frontu mimo pořadí (`TCP_QUEUE_OOSEQ` výchozí 1): ztratí-li se první segment, po
  jeho opakování přijde v jednom volání s až 7 dalšími (okno 8 × 1460 B). `rx` přeteče, `overflow` zůstane a odpověď
  je 413. Python (`http.client`) posílá hlavičky a tělo jedním zápisem, prohlížeč zvlášť; obojí se může ztratit.
- **Oprava (`common/web.c`):** kopie do `rx` se při přetečení zastaví; jsou-li v `rx` celé hlavičky PUT, `overflow`
  se zruší a zbytek řetězu jde do kruhu nahrání (`ring_put`), okno TCP se mu otevře až po zápisu (`u_owed`), ne hned.
  Dlouhé hlavičky (bez konce v 2 KB) dál 413.
- **Test na PC `tests/host/web_test.c`** (gcc msys64 ucrt64 nebo MSVC, lwIP a cyw43 nahrazené v `tests/host/stub`):
  nahrání 100 000 B po segmentech, prvních 8 segmentů v jednom řetězu, hlavičky rozdělené a pak řetěz 10 KB, 3 000 B
  celé v prvním řetězu; kontrola odpovědi 200, `put_end` jednou, obsahu, vráceného okna TCP a přetečení kruhu;
  hlavičky 4 KB → 413. S opravou 21/21 PASS; se starým `web.c` všechny tři řetězy „413 Payload Too Large“.
- **Na DPI-1** (překlad s opravou po síti do oddílu B; Martin pak: verze **0.6.1**): 20 MB nahoru 844 KB/s a zpět shodně, 300 nahrání 1 B až 24 KB
  (3,5 MB za 21 s) bez chyby s CRC32, `sapisync` 128 MB za 158 s (dřív by mu vypršel limit 120 s), testy souborů na
  webu `tools/hwtest/webfiles_test.py` 17/17 (test si 4 MB soubor vytvoří sám, dřív chtěl obraz z karty DPI-1L).
- **Nástroje na PC:** Python od 3.5 počítá časový limit soketu na celé `sendall`, takže pevných 60 s (`sdput.py`,
  `sapimem.py`) nebo 120 s (`sapisync.py`) uťalo nahrání nad ~48 nebo ~95 MB. Teď 120 s a 1 s na každých 200 KB.

## 2026-12-27: oko u obrazů, disk IDE a kontrola GitHubu na webu, 0.6.2 (DPI-1 rev 1.2)

- **Martin:** ikonka oka k obrazům na stránce Disky a kazeta, obsah jen ke čtení jako ve Files.
- **Web:** tlačítko oka u každé vložené diskety (PMD32-SD, RPD-1, FDC-1 / MFC-1A), u kazety a u obrazu emulovaného
  RAM disku (řádek `image`; fyzická karta soubor nemá, oko nemá). Velikost z výpisu složky, pak `openViewer` ze
  stránky Files s novým parametrem `start = 'disk'`: rovnou karta Adresář CP/M, když velikost odpovídá disku.
- **Ověřeno:** stránka z disku přes `tools/web_proxy.py` a pak z firmwaru po síti na DPI-1, Chrome bez okna
  (`tools/web_eval.mjs`): dvě oka, `DEMO.2MB` (D:, v mechanice) PMD32-SD 2MB 49 souborů, `SLUZEB_A.8SD` (E:) 8" 39
  souborů, žádná chyba; česká kontrola `tools/web_i18n_check.mjs` bez nového nálezu. Kazeta a emulovaný RAM disk
  nejsou v sestavě zapnuté, jejich oko vyzkoušené není.
- **Prázdné tlačítko (Martin, snímek):** SVG ikony má velikost v CSS jen v tabulce souborů a pár lištách, v kartě
  mechaniky měla nulovou šířku. Obecné pravidlo `.btn.ic svg` (16 px) pro tlačítka jen s ikonou; snímek z Chrome bez
  okna na DPI-1: oko vidět u obou disket.
- **Update z GitHubu (Martinova otázka):** API vydání (`api.github.com/.../releases/latest`) posílá
  `Access-Control-Allow-Origin: *`, stránka DPI ho tedy přečíst smí. Soubor vydání ale ne: `github.com/.../releases/download/...`
  i API `releases/assets/<id>` (octet-stream) přesměrují na `release-assets.githubusercontent.com` a ten CORS hlavičku
  nevrací, prohlížeč obsah stránce nevydá. Stažení by tedy musela dělat DPI sama (HTTPS: mbedTLS).
- **Disk IDE (Martin: přidat i IDE):** stránka bere obraz z výpisu karet (`IDE-1`, řádek `disk`). Prohlížeč pozná obraz
  podle velikosti (násobek 8 MB, 16 až 128 MB) a nabídne sloty; adresář slotu je 768 položek = 24 KB na začátku slotu,
  EXM 3 a bloky 8 KB počítá stejný kód jako u ostatních disků. Na DPI-1 `/IDE/SAPI_HDD.IMG` v použití: B: 49 souborů,
  769,9 KB (stejné jako D: ze vzorové karty), C: a slot 15 prázdné; totéž ze stránky Files.
- **Zkontrolovat na GitHubu:** v Chrome bez okna proti skutečnému GitHubu: DPI s 0.6.1 „má poslední vydání“; s podvrženou
  verzí 0.6.0 nabídne 0.6.1 s poznámkami a `SAPI_DPI-1_v0.6.1.uf2`, s 0.7.0 řekne, že DPI má novější. Kliknutí na odkaz
  soubor stáhlo (SHA-256 stejné jako ve vydání) a stránka zůstala otevřená. Bez spojení hláška „GitHub neodpovídá“.
  Nepřihlášený dotaz má u GitHubu limit 60 za hodinu na adresu.
- **Vysvětlivka k „poznat XMODEM“ (Martin, po 0.6.2):** text tam byl, ale krátký, bez značky a stránka Emulované karty se
  každých 5 s překreslí celá, takže bublina pod myší zmizela. Teď otazník u zaškrtávátka (bublina, po kliknutí okno)
  a `every` na téhle stránce počká, dokud je myš na vysvětlivce. V Chrome bez okna na DPI-1: bez myši se prvek za 8 s
  vymění, s myší zůstane; nastavení linek zkouška nemění. Stejný otazník pak i u „UTF-8 / binary“ (Martin).
- **Okno prohlížeče zmizelo ve Firefoxu (našel Martin, IDE a karta UTF-8):** u obrazu disku je za adresářem dlouhá řada
  E5h, v UTF-8 tisíce znaků bez místa k zalomení. Okno je vystředěné v mřížce `.veil`, jejíž sloupec se ve Firefoxu
  roztáhl podle té řady (asi 40 000 px), a okno tak vyjelo přes 20 000 px doprava. Chrome řadu zalomí, proto to zkoušky
  nenašly; dělaly to všechny obrazy, i v 0.6.2. Oprava: sloupec `minmax(0, 1fr)` pro všechna okna a `overflow-wrap:
  anywhere` u textu. Kontrola `tools/hwtest/web_viewer_tabs.js` jde pustit v Chrome i ve Firefoxu 162 (nový
  `tools/web_eval_ff.mjs`): stará stránka 3 z 12 pohledů mimo obrazovku, nová 0.
- **Ostatní novinky ve Firefoxu 162** (stejná zkouška jako v Chrome): oko, sloty IDE, soubor ze stránky Files
  a Zkontrolovat na GitHubu v pořádku, žádná chyba stránky.

## 2026-12-27 večer: debugger přes MCP od začátku do konce (ukázka pro článek na blog), DPI-1 rev 1.2

- **Zadání (Martin):** vyzkoušet hledání chyby přes MCP, v článku to přiznat jako připravenou ukázku. Program
  (`work/mcp_demo/`, mimo git) napsal jiný asistent a schoval do něj chybu, řešení se otevřelo až po opravě.
- **CP/M bez klávesnice:** ECMON v menu; `bus poke F792 AA 55 00` (podpis) a `bus poke 003B 03` (volba) a `sapi reset`:
  ECMON zavede volbu 3 sám, konzole na AND-1V (linka DSM-1V bez terminálu, DCD neaktivní).
- **Bod přerušení v programu, který se teprve spustí:** `bus load X.COM 0100`, `debug break …`, `bus run -`. `run`
  se souborem by body v programu přepsal novým nahráním.
- **Průběh:** `run`, `screen` (4 záznamy dvakrát, 4 chybí), bod po řazení a `peek` (seznam v pořádku, domněnka o řazení
  vyvrácená), bod s podmínkou `A=08` v `recadr`, 5× `step` (A 08 → 10 → 20 → 40 → 80 → 00, C), `to` konec podprogramu
  (HL = 01B8h místo 02B8h). 8 × 32 v osmi bitech. Oprava v HL, výpis správně, shodná se schovaným řešením.
  Podruhé celé skriptem přes `POST /mcp` se snímky, bez chyby.
- **Nalezená chyba webu:** stránka Ladění otevřená u zastaveného programu vypsala kód dvakrát (`refresh(true)`
  a `every` naráz, obě smazaly a obě doplnily). Teď napřed čtení paměti, pak celý výpis najednou a jen to novější;
  Chrome i Firefox 24 řádků, 24 různých.

## 2026-12-27 večer: DPI-1 bez adresy z DHCP a SD karta s vadným místem

**Wi-Fi bez adresy (našel Martin: LED pomalu bliká).** Po vypnutí a zapnutí SAPI se DPI-1 4× po sobě nedostala do sítě.
- Konzole na USB: „connecting“, stav linky 2 (připojená, bez IP), v logu nic. Debug Probe za běhu (RAM, `dhcp_client`):
  stav SELECTING, 10 dotazů, žádná nabídka; IP paketů přijatých 370, zahozených 363 (skupinové rámce chodí).
- Router je v pořádku: DHCPDISCOVER z PC (neznámá MAC i MAC DPI-1) dostal nabídku do 0,3 s, pro DPI-1 192.168.1.173.
  PC poslouchající na portu 67 slyšelo žádost jiného zařízení z Wi-Fi, žádost DPI-1 za tu dobu ne: přístupový bod
  její rámce dál nepouštěl. `wifi connect` nepomohl (není to nové přihlášení), `wifi drop 3` ano: adresa do 7 s.
  Příbuzné s 2026-11-18 (připojená celou noc, nedostupná).
- **Chyba firmwaru:** stav „bez IP adresy“ neměl časový limit. Oprava v `wifi_poll`: 30 s ve stavu přihlašování nebo
  bez adresy = odejít a připojit se znovu, první tři pokusy do logu, `wifi` to ukáže. Zkouška `wifi watch nodhcp 1`
  (zastaví DHCP a smaže adresu, lwIP si starou jinak po novém připojení nechá): po 30 s odchod, za 6 s zpět v síti.
  Pořadí víc sítí (druhý pokus, pak další síť) používá stejný `next_net` jako neúspěšné heslo, zvlášť nezkoušené.

**SD karta „DPI1R12“ (16 GB) s vadným místem (našel Martin: `B:DPI` skončí „Bdos Err On P: Select“).**
- `/IDE/SAPI_HDD.IMG`: 12 sektorů z prvních 1800 (28–29, 48–53, 60–63 obrazu, tedy i začátek `DPI.COM` na B:) vrací při
  každém čtení jiné bity (50 až 137 bajtů na sektor), ostatní bezchybně. 24, 10 ani 4 MHz to nemění, CRC16 přenosu sedí
  a žádná chyba se nehlásí: data se kazí uvnitř karty a DPI to nemá jak poznat. Kontrola disku ve Windows nic
  nenašla (hlídá souborový systém, ne obsah).
- Obraz byl 5. 12. v 18:16 nahraný a hned celý přečtený bez chyby. Pak ten večer několik zapnutí a vypnutí a od 5. do
  26. 12. bez napájení. Jestli za to může vypnutí uprostřed vnitřní práce karty po zápisu 128 MB, nebo slabé
  buňky a tři týdny bez proudu, se zpětně určit nedá.
- **Oprava:** vadný obraz přejmenovaný na `/IDE/VADNY_SAPI_HDD.IMG` (drží vadné místo obsazené, nemazat), nový nahraný
  a přečtený dvakrát bez rozdílu. A: (fyzická ZRMD-1, po delším vypnutí obnovená ze staršího souboru) vrácená na
  `/ZRMD/ZRMD_2026-12-05_DPI060.BIN` (CRC32 864732E4, `verify` 0 rozdílů); stav před tím je v
  `/ZRMD/ZRMD_2026-12-27_PRED.BIN`. `B:DPI INFO` i `DPI DIR` z A: na SAPI v pořádku.
- **Celá karta zkontrolovaná:** 449 souborů (924 MB s vadným obrazem, ten se nečetl), špatný žádný. 360 stejných jako
  kopie na PC (i nový obraz IDE, celých 128 MB), 4 Intel HEX se správnými součty, 85 přečtených dvakrát stejně. U těch
  85 to říká jen, že se čtou stále stejně, s předlohou je porovnat nešlo. Volné místo karty zkontrolované není.
