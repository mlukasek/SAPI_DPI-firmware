# DPI-1: rozdíly proti DPI-1L a dopad na firmware

Rozbor 2026-10-17. Firmware vznikl na DPI-1L a je na ní ověřený. DPI-1 (plná karta, `..\SAPI_DPI-1`) běží se
stejným firmwarem (`-DDPI_BOARD=DPI1`). Zapojení DPI-1 je ověřené z netů v `DPI-1.kicad_pcb` (Pico A1, U1–U12, RN1–RN3,
J1) a shoduje se s `SAPI_DPI-1/docs/navrh.md`.

**Stav 2026-10-21:** rychlejší emulovaný RAM disk (krok 11). **Stav 2026-10-20: firmware 0.4.0** (kroky 8–10 níže: `bench test`, paměť na webu, lehký debugger; regrese DPI-1L
prošla). **Stav 2026-10-18 (firmware 0.3.0):** deska osazená a oživená, v SAPI ověřeno všechno z postupu níže: emulace portů
bez čekacího taktu, sniffer celé sběrnice, bus master do paměti a I/O, NMI (`bus run`, `tools/sapimem.py`), /INT0,
okno paměti, emulace RAM-1V bez karty a celá regrese s kartou RAM-1V zpět v rámu (`mereni.md`), vektor pro IM 2
(`bus int0 <n> <vektor>`). Zbývá podle potřeby: jiná okna (ROM). `bench check` ověří na DPI-1 i paměťové karty.
Nápady do budoucna (DMA řadiče FDC-1 a MFC-1C, destruktivní test karet, MCP server, přidělování paměti):
`plan.md`, sekce „Nápady do budoucna“.

## Rozdíly v zapojení

| | DPI-1L | DPI-1 |
|---|---|---|
| Sběrnice → Pico | přímo na GPIO (FT 5 V), D0–7 přes RN1 100 Ω | přes 74LVC245 (3V3), sdílená sběrnice PB0–7 = GP0–7 |
| Adresa | A0–A7 na GP8–15 | A0–A15 přes PB ve dvou fázích: U1 (~OE_AL GP8), U2 (~OE_AH GP9) |
| Data | GP0–7 | PB přes U3: ~OE_D GP10, DIR_D GP11 (pull-up 10k, H = sběrnice → Pico) |
| Stroby | /IOR GP16, /IOW GP17 | /MR /MW /IOR /IOW na GP12–15 přes U4 (vidět trvale, směr = bit MASTER) |
| /M1, /INTA | – / /INTA na GP20 (JP2 v INT) | /M1 GP16, /INTA GP17 přes U5 (vidět trvale) |
| RDY | GP18 open-drain (mění se pindir), L = WAIT | GP18 push-pull, **H = WAIT** → 74LS05 → RDY, pull-down 1k |
| /RES | GP21, přerušení na hranu | **jen ve stavovém registru U6** (~OE_ST GP22), bez hrany |
| /HLDA, /AEN | /HLDA na GP20 (JP2 v BM), /AEN ne | obojí jen v U6 |
| /HOLD, /RTL, /INT0, /INT1, MAP1/2, LED | /HOLD nebo /INT0 na GP19, /RTL na GP22, open-drain | **latch U9 74HCT273** (CLK_CTL GP21) → 74LS05 OC, latch jen zápisový |
| Bus master | jen I/O cykly, A0–A7 | plný: A0–A15 z U7/U8 (CLK_AL GP19, CLK_AH GP20), /MR /MW /IOR /IOW |
| Paměť | ne | emulace ROM/RAM, MAP1/MAP2, NMI (/INT1), sledování /M1 |
| Uživatelské prvky | LED na Pico (CYW43), BOOTSEL | LED D3 (U9 Q7), tlačítko SW2 a propojky JP1/JP2 (CFG1/2) v U6 |

Shodné: Pico 2 W, VSYS přes 1N5817, SD karta na SPI1 GP26–28 s CS na GND (`firmware/hw_config.c` beze změny),
WAIT na GP18, měření VSYS (GPIO29).

### Bity latche U9 a stavového registru U6

| Bit | U9 (zápis, CLK_CTL) | U6 (čtení, ~OE_ST) |
|---|---|---|
| 0 | MASTER | /RES |
| 1 | HOLD_O (/HOLD = L) | /HLDA |
| 2 | RTL_O (/RTL = L) | /AEN |
| 3 | INT0_O (/INT0 = L → Z80 /INT) | MAP1 |
| 4 | INT1_O (/INT1 = L → Z80 /NMI) | MAP2 |
| 5 | MAP1_O (MAP1 = L) | ~BTN (L = stisknuto) |
| 6 | MAP2_O (MAP2 = L) | CFG1 (L = JP1 osazena) |
| 7 | LED_O (D3 svítí) | CFG2 (L = JP2 osazena) |

U9 nuluje jen supervisor MCP100 (U12) při náběhu +5 V.

## Zjištění důležitá pro firmware

1. **Latch U9 přežije reset Pico.** Při pádu, watchdogu, `dpi restart` nebo nahrání přes picotool zůstanou MASTER,
   /HOLD, /INT0 i /RTL tak, jak byly.
   - Při MASTER = 1 je U4 otočený ven a budí stroby sběrnice z nenastavených GP12–15. Po resetu mají jen slabý
     pull-down, na RP2350 A2 (erratum E9) neurčitou úroveň. Hrozí aktivní /MR, /MW, /IOR i /IOW současně.
   - Firmware proto musí jako **úplně první věc** po startu vynulovat U9: ~OE vše H, PB = 0 na výstup, puls CLK_CTL.
   - MASTER smí být 1 jen v krátké kritické sekci.
   - Pro rev 1.1 zvážit nulování U9 i při resetu Pico (viz `SAPI_DPI-1/docs/navrh.md`, otevřené body).
2. **/RES nemá vlastní GPIO.** Po /RTL přijde jen pulz /RES dlouhý jednotky µs. DPI-1L ho chytá přerušením na hranu
   (`dpi_bus.c`, `res_irq_callback`), na DPI-1 se musí U6 číst dost často. Navrhuji to dělat v PIO v klidu sběrnice
   (mezi cykly, jedno čtení asi 100 ns), při změně /RES dát IRQ.
3. **„SAPI běží“.** `running_now()` (`common/dpi_bus.c`) potřebuje /RES a pull-up 1k na GP19 nebo RDY. Na DPI-1 tyto
   signály na GPIO nejsou. Zůstává pravidlo „/IOR a /IOW současně v L = SAPI vypnuté“ (na DPI-1 jde přidat /MR a /MW)
   a /RES z U6. Vstup /RES na U6 při vypnutém SAPI plave (pull-up na kartě není), proto mu samotnému nevěřit,
   stejně jako na DPI-1L.
4. **/RTL nemá sériový odpor.** LS05 vybíjí kondenzátor 20 µF na JPR-1V přes R13 100 Ω. Špička je až desítky mA
   (5 V / 100 Ω = 50 mA, τ ≈ 2 ms), LS05 má I_OL 8 mA. Nejspíš to přežije, pro rev 1.1 ale přidat 330 Ω jako na
   DPI-1L. Firmware drží /RTL ≥ 100 ms jako dnes. Také platí, že /RTL CPU v resetu nedrží (jen jeden pulz /RES).
5. **WAIT má opačnou polaritu a je push-pull** (H = WAIT, `set pins` místo pindirs). Pull-down 1k uvolní WAIT při
   resetu Pico. LS05 přidá asi 15–20 ns. Na I/O je rezerva (DPI-1L: RDY v L 136–160 ns po /IOR, termín 320 ns,
   [casovani.md](casovani.md)). U paměťových cyklů při 4 MHz je termín asi jeden takt, to je otevřený bod DPI-1.
6. **PB je sdílená.** Adresu, data, stavový registr i zápisy do latchí obsluhuje jeden automat PIO (vlastník PB).
   Jádra o čtení U6 a zápis U9 žádají přes FIFO. U9 nejde přečíst, v RAM proto musí být jeho kopie.
   Aktivní smí být vždy jen jeden z ~OE_AL, ~OE_AH, ~OE_D a ~OE_ST.
7. **Pořadí bus mastera** (jiné než na DPI-1L):
   1. HOLD_O = 1,
   2. čekat na /HLDA = L v U6, s timeoutem,
   3. adresa do U7/U8,
   4. GP12–15 na výstup v H,
   5. MASTER = 1,
   6. cykly, data přes U3.

   Konec: MASTER = 0, GP12–15 na vstup, HOLD_O = 0.
8. **Kontrola desky při startu.** Firmware pro jinou desku je nebezpečný:
   - Firmware DPI-1 na DPI-1L by budil GP8–11 proti A0–A3.
   - Firmware DPI-1L na DPI-1 by přes GP22 povolil U6 na PB.

   Deska jde poznat podle odporů na kartě. DPI-1 má pull-up 10k na GP8–11 a GP22 a pull-down 4k7 na GP19–21.
   Test: zapnout vnitřní pull opačně a přečíst piny. Na DPI-1L by test neměl vyjít. Při zapnutém SAPI má GP19 pull-up
   1k na JPR-1V, při vypnutém jsou GP8–11 a GP22 v L. **Ověřit měřením na obou deskách.** Když deska nesouhlasí,
   firmware na sběrnici nesáhne a nahlásí to (konzole, web, `LOG.TXT`).

## Co ve firmwaru závisí na desce

Volba desky zatím neexistuje. `DPI_BOARD 0x01` v `common/repo.h` je jen bajt pro REVD a INFO.

| Místo | Co předpokládá |
|---|---|
| `common/dpi_bus.h/.c` | mapa pinů, `dpi_bus_init_passive`, `running_now`, monitor /RES na GP21, `dpi_bus_print`, `dpi_bus_padtest` |
| `common/io_cycle.pio`, `sniffer.c` | snímek pinů = D0–7, A0–7, /IOR, /IOW od GP0 |
| `common/devio.pio`, `devio.c` | IN_BASE GP8 (adresa), OUT GP0, RDY jako side-set pindirs, JMP pin /IOR a /IOW; jádro 1 čte adresu a data přímo z `sio_hw->gpio_in` (`read_word`, obsluha cyklu) |
| `common/bm.c` | /HOLD a /HLDA na GPIO, cykly přes SIO na A0–7, D0–7 a strobech |
| `common/zrd.c` (`zrd_track_pins`), `firmware/commands.c` (`commands_cycle`, `pins`) | dekódují surový snímek pinů |
| `firmware/main.c` (`sapi_reset_pulse`), `common/rtc1.c` (watchdog) | /RTL přímo na GP22 |
| `repo.c`, `commands.c`, `usb.c`, `wifi.c`, `telnet.c`, `netgame.c`, `config.c`, `ide_disk.c`, `firmware/web/index.html` | jméno „DPI-1L“, bit desky v REVD |

Na desce nezávisí: Repository API, FatFs, síť, web, USB, konzole, konfigurace, všechny emulované karty (jdou přes
`devio_map`) a `zrdhw` (přes API `bm`).

## Postup (rozhodnuto 2026-10-17)

Deska se volí **při překladu** (`DPI_BOARD=DPI1L|DPI1`, viz [plan.md](plan.md)) a firmware ji při startu
zkontroluje (bod 8). Každý krok samostatně, chování DPI-1L se nesmí změnit.

1. **Abstrakce desky.** Hotovo a ověřeno 2026-10-17 (commity `6e21f8c`, `f11e436`, `8bc16d4`).
   - `cmake -DDPI_BOARD=DPI1L|DPI1` (výchozí DPI1L, DPI1 zatím skončí hláškou), `common/board.h`: `DPI_BOARD_NAME`
     a `DPI_BOARD_REVD` místo „DPI-1L“ v textech (konzole, USB, mDNS, telnet, REV/REVD/INFO, IDE, web přes
     `"board"` v `/api/v1/status`).
   - Kontrola desky `board_check()` (bod 8): vnitřní pull proti odporům DPI-1 na GP8–11, GP22 a GP18–21. Na cizí
     desce `main.c` nespustí devio, karty, monitor /RES ani `warm` a `dpi_bus_rtl()` nic neudělá. Problém ukáže
     `config`, `status`, `dpi` (v režimu expert i přečtené piny) a web.
   - /RTL jen přes `dpi_bus_rtl()` (`main.c`, `rtc1.c`).
   - Místo struktury „dekódovaný cyklus“ zůstalo 32bitové **slovo cyklu** a inline funkce `dpi_cycle_port`,
     `dpi_cycle_data`, `dpi_cycle_is_read` a `dpi_cycle_is_write` (`dpi_bus.h`). Jádro 1 tím nic neplatí: strojový
     kód `devio_core1_loop`, `commands_cycle` a `zrd_track_pins` je stejný jako předtím. PIO DPI-1 si slovo poskládá
     samo (adresu A8–A15 a příznaky /MR, /MW, /M1 přidá do volných bitů).
   - Na piny DPI-1L sahá už jen nastavení PIO v `devio.c` (`devio_init`, `read_word`, `bm_bus_taken`) a `bm.c`.
     To se pro DPI-1 píše znovu v krocích 3 a 4.
   - Zbývá: API pro HOLD/HLDA, INT0, LED a tlačítko (až s krokem 2, na DPI-1L pro ně zatím nic není).
   - **Ověřeno 2026-10-17** ([mereni.md](mereni.md)): DPI-1L se SAPI zapnutým (`7C0C00`) i vypnutým (`300000`)
     check OK, mimo rám taky (`3C0000`), `rtl`, CP/M z RPD-1, karty a web jako dřív. Nová DPI-1 mimo SAPI (jen USB) → WRONG BOARD (`400F00`),
     sběrnice nedotčená.
2. **Oživení DPI-1** (po vzoru fáze 1 DPI-1L): nulování U9, padtest, LED přes latch, čtení U6 (BTN, CFG, /RES),
   pasivní sniffer. Měřit na lištách J3–J8.
   **Hotovo 2026-10-18** (commity `26c3f38`, `120a2b6`, [mereni.md](mereni.md)), kromě snifferu:
   - sestavení `-DDPI_BOARD=DPI1` (`build-dpi1/`): `dpi_bus_dpi1.c` (U6 `dpi1_status`, U9 `dpi1_latch_write`,
     monitor /RES 1× za ms, /RTL a LED přes U9), devio a bm v něm zatím vypnuté (tabulky portů a karty zůstávají);
   - mimo SAPI: U6 budí PB (test s nabitím PB na 00 a FF), ~BTN, CFG1, CFG2;
   - v SAPI: „SAPI running“, U6 (/RES, /HLDA, /AEN, MAP1, MAP2), stroby živé, LED D3 přes U9, **reset přes /RTL**;
   - padtest je zatím jen pro DPI-1L.
   - **Sniffer** (2026-10-18, `common/sniff1.pio`, `sniffer_dpi1.c`): jeden automat, cykly v pořadí, brány
     ~OE_AL/AH/D side-setem (48 ns před čtením, 16 ns bylo málo), DIR_D trvale 1. Slovo cyklu: bity 0–4
     /MR /MW /IOR /IOW /M1 ze začátku cyklu, 8–23 A0–A15, 24–31 D0–D7. Jádro 1 posílá I/O cykly do hooku
     (`bus stats`, `bus log`, tiskárna, ZRD). `bus cycles [all]`, `bus trace <addr|any|low> [n] [s]` (s = jak dlouho čekat, 1–120 s; `low` od 23. 10.). Ověřeno proti kódu
     ECMON v RAM (`mereni.md`). ARM si PB půjčuje mezi cykly (`sniffer_pb_take`): asi 0,01 % cyklů se pak rozbije,
     v kroku 3 to převezme PIO.
3. **PIO pro DPI-1.** Jeden automat vlastní PB.
   **Hotovo a ověřeno 2026-10-18** (`common/devio1.pio`, `sniffer_dpi1.c`, `devio.c` větev DPI-1, `mereni.md`):
   - WAIT na každém cyklu I/O hned po strobu, A0–A7 (u zápisu i D0–D7) do FIFO, rozhoduje jádro 1 (tabulka portů):
     cizí port jen uvolní WAIT, náš IN dostane bajt přes U3, náš OUT čeká na obsluhu. Žádné odložené zápisy.
   - Ze Z80 ověřené IDE-1 (disky B:, C: z obrazu na SD DPI-1) a Repository API (`DPI.COM` INFO, PUT bez chyby).
   - ARM si PB půjčuje (U6, U9) jen mezi cykly a drží přitom WAIT; cyklus čekající na jádro 1 se nikdy nepřerušuje.
   - **Rozhodnutí náš/cizí v PIO + DMA** (2026-10-18): U1 otevřený v klidu, slovo cyklu do kruhu v RAM (DMA A,
     jádro 1 čte odtud), bajt tabulky (DMA B, C) je adresa pro `out pc`. Cizí IN už nemá čekací takt (CP/M
     159 551 IN/s = jako bez WAIT). Zápisy dál čekají na jádro 1 (data čte z PB), tedy 1 čekací takt na OUT.
   - **U6 v PIO** (2026-10-18 dopoledne): v klidu otevřený U6, ~OE_ST řídí devio1 přes `set` (GP18–22), monitor
     a jádro 1 čtou stav z pinů. Z80 už nestojí (dřív 3,85 µs každou ms), jádro 1 vidí pulz /RES po /RTL (6 µs).
     RDY změřený analyzátorem (`casovani.md`).
   - **Pasti:** `pio_sm_init()` končí `jmp` se side-set 0 (otevře brány a U3 budí datovou sběrnici!), proto vlastní
     inicializace; `dma_channel_abort` na řetězených kanálech může viset (EN vypnout, abort naráz s limitem).
   - ~~Rozbité cykly v režimu „vše“ (0,2 %)~~ opraveno 2026-10-18: byla to stará slova kruhu DMA po přepnutí
     režimu (`ring_gen` jako seqlock, `mereni.md`).
4. **Bus master DPI-1** se stejným API `bm` (pak `zrdhw` beze změny), potom přímé nahrání do RAM bez zavaděče.
   **Hotovo 2026-10-18** (`common/bm_dpi1.c`, `dpi1_bus_lend/return`, `dpi1_latch_raw`, `dpi1_status_raw`):
   I/O i paměťové cykly (`bm_mem_read/write`, 16bitová adresa), příkazy `bus peek`, `bus poke`; `ramdisk
   save/verify` na fyzické ZRMD-1 ověřené (`mereni.md`).
   **NMI a spuštění programu, hotovo 2026-10-18:** `dpi_bus_nmi()` (bit INT1 latche U9, puls 2 µs, Z80 skočí na
   0066h), příkaz `bus nmi`. Příkaz **`bus run <soubor.COM> [parametry]`** nahraje program CP/M ze SD do TPA
   a spustí ho, jako by ho Martin napsal za `A>`:
   - jen když CCP čeká na příkaz (NMI přeruší cokoli, co Z80 právě dělá); kontrola, že na 0000h a 0005h je `JP`;
   - program na 0100h po 1 KB (sběrnice držená na jeden kus, Z80 mezi kusy dál běží v CCP), každý kus přečtený
     zpět; jen do začátku CCP (`(0006h) - 6 - 800h`), protože CCP během nahrávání pořád běží;
   - FCB 1 (005Ch), FCB 2 (006Ch) a ocas příkazu (0080h) jako od CCP (velká písmena, `d:`, `*` → `?`);
   - za programem můstek 25 B: vrátí 3 bajty FCB 1 pod skokem `JP můstek` na 0066h, `LD SP,(0006h)`, na zásobník
     0000h (konec programu = teplý start), `RETN` na 0100h (přerušení jako před NMI);
   - ověřeno `HELLO.COM` a `DPI.COM INFO`, po skončení `A>` a další příkazy normálně (`mereni.md`).
   **Z PC (2026-10-18 odpoledne):** `firmware/sapimem.c` + `tools/sapimem.py` (`load` .HEX/.COM/.BIN, `run`,
   `go`, `dump`, `say`), přes USB i Wi-Fi; můstek `run` je teď vždy těsně pod CCP; `bus load`, `bus go`,
   `bus say` (zpráva na AND-1V). Popis `funkce/sapimem.md`.
   **/INT0, hotovo 2026-10-18:** `dpi_bus_int0()` (bit INT0 latche U9 drží /INT0 dole, dokud nepřijde /INTA na GP17,
   nejvýš timeout), příkaz `bus int0 [n]`. Bajt cyklu INTA DPI nebudí: stačí pro IM 1 (RST 38h), který používají
   naše programy (SAPI-FXS4, Bad Apple, `z80/inttest.asm` z DPI-1L); CP/M v SAPI přerušení nepoužívá (Martin).
   Test `tests/z80/int0t.asm` (`mereni.md`).
   **Vektor pro IM 2, hotovo 2026-10-19:** `dpi_bus_int0_vector()`, `bus int0 <n> <vektor>`. devio1 má 32 instrukcí,
   proto ARM: jádro 0 s vypnutými přerušeními hlídá /INTA (GP17); při sestupu zastaví devio1 a přes `pio_sm_exec`
   vloží vektor do OSR, zavře U6, dá ho na PB a otevře U3 ven; po vzestupu /INTA brány zpět a devio1 od `start`
   (`dpi1_inta_answer`, celé v RAM). INTA na JPR-1V: /M1 996 ns, vektor bere Z80 při náběžné hraně ~972 ns, DPI ho má
   platný od 772–796 ns (rezerva ~175 ns). RDY cyklus INTA včas neprodlouží (JPR-1V ho synchronizuje se sběrnicí
   2 MHz). Jen v režimu devio1 (ne okno, RAM-1V, `bus cycles all`). Test `tests/z80/im2t.asm`.
   **MAP1/MAP2 (Martin 2026-10-18):** v této sestavě je budí RAM-1V (registr 63h); ZRMD-1 je nebudí (ověřeno bez
   karty). DPI je umí jen stáhnout do L, s kartou RAM-1V je proto nezapisuje, jen čte v U6 (`pins`). Při emulaci
   RAM-1V je budí DPI z latche (bod 7).
5. /M1 sleduje `mem1` (okno, RAM-1V); MAP1/2 zápisem při emulaci RAM-1V (bod 7).
6. **Okno paměti C000h, hotovo 2026-10-18** (`funkce/okno.md`): `OUT 63h,40h` (MAP1 = H, MAP2 = L) přepne
   `devio1.pio` na `mem1.pio`, 16 KB RAM Pica (půjčených z cache RAM disku) jako paměť Z80, **bez čekacích taktů**:
   čtení přes DMA přímo z PIO, zápisy ukládá jádro 1, I/O obsluhuje jádro 1 přes `exec`, MAP1/MAP2 a /RES v U6
   nejméně 1× za ms (synchronně s /M1). Ověřeno `WINT.COM`, `WINX.COM` (kód v okně) a reset uprostřed okna.
   M1 zrychlené na rezervu 80 ns (kratší řetěz DMA, U3 se otevře s bajtem).
7. **Emulace RAM-1V, hotovo 2026-10-18 večer** (`funkce/ram1v.md`): `[card.ram1v] enable=1` (`bus ram1v on`,
   `dpi restart`), karta RAM-1V venku. 64 KB z cache RAM disku, `mem1` pořád, díra podle mapy (F800h nebo C000h),
   MAP1/MAP2 z latche U9, reset podle /RES v U6 nebo čtení 0000h. Bez karty ověřeno: boot CP/M z HDD, `DPI INFO`,
   `RMDT`, RAMT, MEMIO, IORDT, IOOUT, MEMST, INT0T, ZRMD-1 save (CRC jako ráno), rezerva M1 80 ns. Opraveny tři
   chyby (`mereni.md`): `time_us_32()` na APB zdržoval jádro 1 až o 1 µs (čítač cyklů `dpi_cyc.h`), `mem1`
   zastavený v `skip` přeskočil zápis, jádro 1 ukládalo zápisy pozdě (celý kruh najednou, vše v RAM).
   **Regrese s kartou RAM-1V zpět v rámu** (18. 10. večer, `mereni.md`): všechny karty, data přes všechny disky,
   bus master, NMI, /INT0, okno (rezerva M1 jako dřív), časování `devio1`, souběh 400 s, 3× nahrání, 10× reset: bez
   regrese. Opraveno navíc `bus poke` (jen 13 bajtů) a `ramdisk save` při dlouhém WAIT Repository (znovu za 10 ms).
8. **`bench test`, ověřeno 2026-10-20** (`funkce/benchtest.md`): skutečný test karet v rámu bus masterem, Z80 v HALT
   přes NMI. S Martinem karta po kartě: RAM-1V, AND-1V, CGA-1V, ZRMD-1 (data beze změny), MPH-1V, DSM-1V se smyčkou,
   JPR-1V. Důkladnější test paměti (March C-, test na Z80) hotový týž den (`plan.md` bod 9).
9. **Paměť SAPI na webu, 2026-10-20** (`funkce/sapimem.md`): stránka Memory (výpis s KOI-8, zápis, stažení,
   nahrání a start), obraz AND-1V a CGA-1V z videopaměti jako PNG, `bus dump`, MCP server pro Claude Code.
10. **Lehký debugger, 2026-10-20 večer** (`funkce/debug.md`): etapa 1 zastavení přes NMI do obsluhy v půjčené
    RAM 0066h–00D1h, registry, změna, pokračování; etapa 2 body přerušení RST 30h (smyčka na 0030h–0037h,
    `debug_poll` každých 10 ms) a kroky (dočasný bod podle `z80next.c`). Web Debug s disassemblerem Zilog /
    Intel 8080, konzole `debug`, MCP `debug`. Bez změny PIO.
11. **Rychlejší emulovaný RAM disk, 2026-10-21** (`devio.md`, `mereni.md`): `INIR` z emulované ZRD-1V čekal o 3 T
    na bajt víc než na DPI-1L. Příčina: délka kódu jádra 1 (~440 taktů na `IN`). Rychlá cesta jádra 1, blok v cache
    bez hledání, `DEVIO_WRITE_ORDER`. `INIR` 27,9 → 25,6 T, `OTIR` 29,0 → 24,9 T. Bez změny PIO. Emulace RAM-1V
    s novým kódem ověřená týž den (`RAMT`, `MEMIO`, NMI, rezerva M1 ~90 ns). Zbývá regrese okna a DPI-1L s novým
    `devio.c` / `ramdisk.c`.
14. **Noční test linek a oprava přetečení času, 2026-10-22 ráno** (`mereni.md`): CP/M se zasekávala po 80 min, protože
    `dpi_bus_sapi_running()` počítalo 32bitový rozdíl µs a 2^32 µs (71,6 min) po resetu SAPI na 200 ms hlásilo
    „SAPI neběží“ (reset karet, 8255 PMD32-SD v módu 0). Oprava příznakem `stable` (i DPI-1L), na DPI-1 od 22. 10. 7:49.
13. **Terminál, LED, tlačítko, monitor, 2026-10-21 odpoledne a večer** (`funkce/terminal.md`, `funkce/led_tlacitko.md`,
    `mereni.md`): webový terminál a MCP `cpm` na emulované DSM-1V, LED D3 podle stavu, tlačítko BTN (IP adresa, SD do
    PC), monitor sběrnice věří „SAPI neběží“ až po 3 ms (jinak reset karet a zaseknutí CP/M v PMD32-SD), záznam
    událostí `bus monitor`, telnet převezme nový klient a keepalive. Ověřeno na DPI, K4 joysticku ne.
12. **Pojistka emulace RAM-1V a RAM-1V ve vaně na webu, 2026-10-21** (`funkce/ram1v.md`): karta RAM-1V v rámu spolu
    s emulací se pozná bus masterem, emulace se vypne. Emulovaná DSM-1V přes telnet ověřená (virtuální COM).
