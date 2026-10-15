# Emulace karet SAPI-1 na DPI-1L (zpřesnění 2026-10-15)

> Složky vývojových kroků (`01_hello` … `21_rtc`), na které se tu odkazuje, jsou od 2026-10-15 v gitu pod tagem
> `kroky-01-21` (`git checkout kroky-01-21`). Aktuální firmware je ve složce `firmware/`.

Navazuje na rešerši všech desek ze sapi.cz `..\SAPI_DPI-1L\docs\emulace_desek.md` (2026-10-01, kategorie A/B/C).
Nové je posouzení **přerušení proti režimu BM**: propojky JP1/JP2 chce Martin nechat trvale v BM (/HOLD, /HLDA kvůli
nahrávání RAM disku). Do INT by se přepínaly, jen kdyby karta přerušení opravdu potřebovala.

Zdroje: modely karet SAPIemu (`..\SAPIemu\src\cards`, `docs\desky`, `machines`), zdrojové kódy ECMON a BIOSů
(`..\SAPI-karty\ZRMD-1\SRC`), MikroMon (`..\MikroMon`), programy J. Bíby v `SAPIemu\media`.

## Hlavní závěr

- **Žádný známý software nepoužívá přerušení portových karet, všechno je polling.**
  - ECMON + CP/M na ZRD-1V: žádné `EI`, `DI` ani `IM`. Jediný `HALT` je past na chybu v BIOSu FDC
    (`SAPI-karty\ZRMD-1\SRC\ECBIF8C.MAC:535-543`).
  - MikroMon začíná `DI` a přerušení nikdy nepovolí (`SAPIemu\docs\software\MikroMon.md:11`).
  - XMODEM J. Bíby pro DSP-1 zapisuje masku přerušení 0 (`SAPIemu\media\dsp-1\DOPCP.MAC:13,86-87`).
  - Přehrávače MPH-1V, BASIMS (DPS-1), ovladače IDE a PMD32-SD čtou stav.
  - Všechny sestavy SAPIemu mají přerušení karet vypnutá (`"rtc_int": "none"`, DSM-1 `"int0": false`). Návod
    ZPS-2 je doporučuje vypnout, protože BASIC EX dělá `EI` bez vektorů RST v RAM (`SAPIemu\docs\rozhodnuti.md:342-343`).
- **Propojky mohou zůstat trvale v BM.** Přerušení potřebují jen testovací programy (`z80/inttest.asm`). Nejde
  DMT-1 (INT1 = NMI) a karty s DMA nebo pamětí.
- Žádná kandidátní karta nedává vektor. Kdyby byl INT potřeba, stačí IM 1 (při /INTA čte Z80 FFh).
- **Nejvíc užitku: IDE-1 a PMD32-SD.** Obě čtou stav, ECMON a CP/M z ZRD-1V je už volají a jejich porty jsou v rámu
  volné. Dávají disky B:/C: (IDE) a D:/E: (PMD32-SD) z obrazů na microSD bez změny softwaru i propojek.

## Možnosti DPI pro odpověď (z `casovani.md`)

- Hodnota připravená předem v PIO je na sběrnici asi 128 ns po /IOR, bez WAIT.
- Hodnotu, kterou musí spočítat ARM, je třeba krýt WAIT (odezva z přerušení asi 0,5 µs, občas až 1,7 µs).
- `INIR`/`OTIR` při 4 MHz: jeden přístup za 5,25 µs (21 T, změřeno 21,14 T na bajt na ZRD-1V).
- Z80 během WAIT neobčerstvuje DRAM. Dlouhé WAIT (ms při práci s SD) jsou riziko podle typu RAM v sestavě.
- Pico 2 W má 520 KB SRAM a nemá PSRAM, obraz 4 MB musí být na SD s cache.

## Kandidáti

„Polling“ = známý software čte stav, přerušení nepotřebuje.

| Karta | Porty a registry | Přerušení | Software | Časování | Backend | Verdikt (BM) |
|---|---|---|---|---|---|---|
| **PMD32-SD** (za DPP-1 nebo IDE-1) | 8255 port A v módu 2 (CW C4h), host čte INTRA (PC3), INTE přes set/reset 09h, 0Ch, 08h, 0Dh; synchronizace AAh, příkazy Q/T, XOR CRC (`SAPIemu\docs\desky\PMD32-SD.md:20-78`) | INTRA jen jako stavový bit | polling, ECMON `IsIntra` s timeoutem asi 5 ms (`ECMONM.MAC:1036-1083`) | bity IBF/OBF/INTRA předem, čtení PA maže IBF | microSD přímo, stejný `images.cfg` a formáty `.2MB`/`.8SD` jako skutečné zařízení | **ano, nejlepší kandidát** |
| **DPP-1** | 2× 8255, báze+0..3 a +4..7, báze přepínačem S1 v 00–3Fh. ECMON: 28–2Bh PUN: (CW AEh, port A mód 1), 2C–2Fh PMD32-SD (CW C4h) (`DPP-1.md:28-41,79-82`) | INT0 jen vyvedené na X2/X3 | polling | handshake 8255 předem | PMD32-SD, PUN: do souboru nebo TCP | **ano.** ECMON v PicoROM je varianta DPP a po resetu píše 2Bh a 2Fh. |
| **IDE-1** | 2× 8255. Software: **IDE 58–5Bh** (PA = D0–7, PB = D8–15, PC = DA0–2, /CS, /DIOW, /DIOR, /RESET; CW 92h čtení, 80h zápis) a **PMD32-SD 5C–5Fh** (`IDE-1.md:33-73`) | žádné (INTRQ nezapojen, `IDE-1.md:25`) | polling, BIOS `ECBIHD` (`ECBIHDC.MAC:650-697`). CP/M z ZRD-1V ho má: bez IDE vypíše „INIT HDD YXYX…“ | čtení registru při hraně PC6, pak `IN PB`, `IN PA` o pár µs později; BIOS **nemá timeouty** na DRQ/BSY (`IDE-1.md:102`) | surový `.img`, 16 slotů po 8 MB bez MBR, LBA = (stopa + posun)·32 + záznam/4 (`IDE-1.md:104-112`) | **ano, nejlepší kandidát** |
| **DSM-1** | báze 10h (14h, 18h, 1Ch propojkou); +0 R stav modemu / W řízení modemu, +1 R stav UART / W řízení UART, +2 data, +3 W reset | DR·IER + TBRE·IET → /INT0 | polling. ECMON píše MCR 01h na 10h a 00h na 14h (`ECMONM.MAC:1356-1358,1438-1442`), MikroMon 03h, MIKOS kazeta 38h/30h; IER/IET nikdo | stav +1 podle skutečné rychlosti, čtení +2 maže DR, vše předem bez WAIT; MikroMon LOAD 115,2 kBd v těsné smyčce | telnet/TCP nebo USB CDC, **DCD podle připojeného klienta**; kazeta (2400 Bd, 8N2) jako soubor | **ano.** Koliduje s DSM-1V, viz níže. |
| DSM-1V | dva kanály DSM-1 bez kazety, +3 čte FFh | DR·IER + TBRE·IET obou kanálů → /INT0 bez propojky | polling | jako DSM-1 | jako DSM-1 | ano (fyzická karta je v rámu) |
| **RTC ze ZRMD-1** | 70–7Fh, 72421 (na webu „72412“), 4bitové registry, horní nibble čte 1 | periodický výstup → INT0 nebo NMI (JP3) | polling, `RTC421.COM` J. Bíby (`ZRMD-1.md:95-97`); BIOS CP/M RTC nepoužívá | triviální | čas z NTP | **ano**, v rámu volné (ZRD-1V 70–7Fh nedekóduje) |
| **RAM disk ZRMD-1 / ZRD-1V** | 60h data s autoinkrementem v rámci stránky 256 B, 61h/62h/63h zápis adresy | ZRD-1V žádné | polling, BIOS CP/M | 60h jako fronta, bajt za 5,25 µs, první bajt asi 10 µs po zápisu 63h; WAIT při chybě cache | obraz 4 MB na SD (`rw`/`nosave`/`readonly`) s cache | **ano**, ale koliduje se ZRD-1V na 60h |
| RMD-1 / RMD-1Z | 40h řada (A16–A19), 41h A8–A15 s A0–7 = 00h, 45h totéž s 80h, 43h příprava čtení, 42h data s inkrementem a přenosem do A8 (ne do A16) (`RMD-1.md:19-35`) | žádné | Peřina CP/M, ELIS `INIRMD5`, J. Bíba `BIRMD`. **BIOS ECMON ho neumí.** | jako RAM disk | trvalý soubor na SD (lepší než originál) | ano, jen pro systémy Bíba/Peřina/ELIS |
| RTC-1 | 16 portů od báze (A0h u J. Bíby, F0h v APS-5): 8255 čítač 0,5 Hz, 2× 8253 (taktováno Φ2), zápis čítače (`RTC-1.md:22-56`) | /INT jen kabelem XC2/14; watchdog → /RTL | polling, `RTCZ` čte dvakrát do shody | čítače z času Pico za předpokladu Φ2 = 2 MHz (DPI nevidí CLK) | NTP, watchdog přes /RTL | ano |
| DSP-1 | 2× 8251, výchozí 48/49h kanál 2, 4A/4Bh kanál 1, 4Ch maska přerušení (`DSP-1.md:19-41`) | maska → /INT0 | polling, maska 0 | stav 8251 předem | telnet/USB, TCP pro XMODEM | ano |
| Z-136 | 9C–9Fh zápis (watchdog) | výstup jen reset | software neznámý | triviální | časovač + /RTL | ano, malý užitek |
| ROM-1 | D1–D3h adresa, D0h čtení s inkrementem | žádné | **žádný známý software** (`SAPIemu\docs\SOUHRN.md:446`) | jako RAM disk | obraz na SD | ano, ale chce vlastní ovladač |
| RPD-1 (A+B) | 20–25h, 3C–3Fh (`RPD-1.md:22-42`) | INTE a 3Fh existují, software je nepoužívá | polling, ECMON volba 1 `ECBIR8` | **proud bajtů každých 32 µs** (8" FM), nejtěžší časování | obrazy 8" | ano, ale pracné. Levný trik: 3Ch = FFh, aby ECMON volba 1 nezamrzla. |
| RKD-1 (A+B) | 40–4Ch (8253, 8255, vyrovnávací RAM 1 KB přes port) (`RKD-1.md:92-115`) | nepoužito | polling, Tesla CP/M | přes vyrovnávací paměť | obraz `.rkd` | ano, malý užitek; koliduje s RMD-1 a DSP-1 |
| RMP-1 | C0–CBh | žádné na X1 | polling | asi 10 kB/s | obraz pásky | ano, okrajové |
| DPS-1 | 30–37h, 2× 8255 (IMS-2) | → /INT0 | polling (BASIMS) | předem | virtuální přístroj přes TCP | ano, okrajové |
| MPH-1V | 50–57h (82C54, stav, myš, YM3812) | → /INT0 | polling | — | DPI nemá zvuk | jen částečně |
| FDC-1 (8272 + 8257), MFC-1A | 04–0Fh | → /INT0 | data přes **DMA 8257** ve všech BIOSech | — | — | **ne** (DMA potřebuje /MR, /MW, A8–A15) |
| FDC-1 „bez DMA“ | E0, E1, E4, E6, E8h z PROM | ? | žádný software, neznámý programový model | — | — | zatím ne |
| DMT-1 | 80h (zrcadlí 80–8Fh) | INT1 = NMI | APS-5 | — | — | **ne** |
| DBS-1A, DGD-1/1V, CGA-1V, AND-*, BGP-1S, CRM-1, RAM-* | paměťově mapované | — | — | — | — | **ne** |

## DSM-1 × DSM-1V

| | DSM-1 (Tesla) | DSM-1V (L. Lasota, rev 1.1) |
|---|---|---|
| UART | MHB1012 (AY-5-1013) | HD3-6402R-9, **dva nezávislé kanály A/B** |
| Báze | propojky 16-12…16-15 → 10/14/18/1Ch, z výroby 10h | 74LS688, A4 = 1, A5–A7 = 0; S3 pro každý kanál A2, A3 a **povolení**; výchozí A = 10h, B = 14h, v rámu 10–17h |
| Rychlost | krystal 12,288 MHz, propojka 50–9600 Bd, z výroby 600 Bd | 3,6864 MHz → 74HC40103, **Bd = 230400 / (256 − N)**, 900–115200 Bd; S2 kanál A, S1 kanál B |
| +0 čtení | b7 CTS, b6 DSR, b5 DCD (0 = aktivní), b4 RI = linka RxD (BREAK), b3 PE, b2 FE, b1 OE, b0 INTR | totéž, b4 = RXD |
| +0 zápis | b7 IER, b6 IET, **b5 relé magnetofonu, b4 KAZ, b3 RD**, b2 BRK, b1 DTR, b0 RTS; /RES nuluje | b7 IER, b6 IET, b5 START (nezapojeno), b2 BRK, b1 DTR, b0 RTS; **bez kazety** |
| +1 | R: b7 DR, b6 TBRE, b5–0 = 1; W: b0 PI, b1 SBS, b3–2 délka slova, b4 EPS | totéž (klid 7Fh) |
| +2 | data, čtení maže DR, zápis TBRE | totéž; znak jde do posuvného registru až s další hranou hodin 16×, dva zápisy v jedné periodě pošlou jen druhý |
| +3 | zápis = reset UART, čtení nedekódováno | zápis = reset, **čtení FFh** (změřeno) |
| Reset | — | MR drží klopný obvod 74LS10: nastaví ho /RES nebo zápis +3, **uvolní až další čtení paměti (/MR)**. Do té doby se ztrácejí data a stav čte 7Fh (`DSM-1V.md:53-57`). |
| Linky | RS-232, proudová smyčka, kazetový modem (2400 Bd) | RS-232 (DB9), kanál A i TTL konektor |

- **Software je nerozlišuje.** Nemají identifikační registr a registry jsou stejné. Přítomnost se pozná podle DCD:
  - MikroMon zkouší 10h, 14h, 18h a bere kanál, když bit 5 = 0;
  - ECMON volí konzoli CP/M podle DCD na 10h (`ECMONM.MAC:1438-1445`) a PUN:/RDR: dává na 14h.
- Kazetu MIKOS (KAZ) umí jen DSM-1.
- Bit 0 řízení UART: rovnice ECMON uvádějí 0Dh jako „EVEN + 8 bitů + 2 stop“, manuál a MikroMon jako 8N1. Oba píšou
  0Dh, virtuálnímu backendu je to jedno.
- Pozor na falešnou detekci: JPR-1V u `IN A,(n)` z neobsazeného portu vrací n. Na 18h je bit 5 = 0, program by tam
  „našel“ kanál (úvaha). `IN A,(C)` vrací 78h, to je bezpečné.

**Hypotéza k zatuhnutí SAPI nad portem 11h** (otevřená otázka v [plan_faze2.md](plan_faze2.md)): buď ECMON zvolí
sériovou konzoli, protože terminál na COM17 drží DCD aktivní, a pak čeká na znak v `DSMIN`
(`ECMONM.MAC:714-717`), nebo jde o zámek MR na DSM-1V. Ověřit.

## ZRMD-1 × ZRD-1V

| | ZRMD-1 (J. Bíba) | ZRD-1V rev 1.1 (Martin) / rev 2.1 |
|---|---|---|
| Kapacita | 1–8× 512 KB SRAM, až 4 MB | 8× AS6C4008 = 4 MB |
| Dekódování | GAL: 60h R/W, **61–63h jen zápis**, 70–7Fh RTC, 64–6Fh nedekódováno; báze pevně 60h (ZZRMD umí i 68h) | 74LS688, **libovolný násobek 4**, výchozí 60h; 64–7Fh nedekódováno |
| Čítač adresy | 61h plní 74LS193, inkrement po každém přístupu na 60h, **přetečení FF → 00 uvnitř stránky** bez přenosu do 62h | totéž |
| 63h | b0–5 = A16–A21, **b6/b7 → MAP1/MAP2 přes JP2** | jen b0–5, **bez MAP**. MAP registr RAM-1V je ve stejném portu 63h. |
| Čtení 61–63h | nedekódováno | **FFh, a tato FFh se zároveň zapíše do registru** (rev 1.1, změřeno). DPI v BM nesmí 61–63h číst. |
| /RES | nuluje **jen 63h** (A16–A21 i MAP) | **nenuluje nic** |
| RTC | 72421 na 70–7Fh, přerušení INT0 nebo NMI | není |
| Ochrana zápisu | DIP S1–S4 po 1 MB | rev 1.1 není; rev 2.1 **zámek**: zápis na 60h mimo okno 20 ms po přístupu na 62h zamkne kartu do /RES |
| Zálohování | NiCd/NiMH přes MAX691 nebo z napájení sběrnice | 2× AAA, MAX808L; rev 2.1 měří baterii (MAX187 na D5 portu 61h) |

**Co čeká BIOS CP/M** (všechny čtyři varianty ECMON sdílejí ovladač A:, `ECBIHDC.MAC:41,161-171,307-335`):
- báze `Z_R_W EQU 60H` napevno;
- na záznam 128 B: `OUT 61h,(sektor&1)<<7`, `OUT 62h,stopa_lo`, `OUT 63h,stopa_hi`, pak 128× `INIR`/`OTIR` na 60h;
- DPB: SPT 2, BSH 5 (bloky 4 KB), DSM 1015, DRM 1023, OFF 128; systém 32 KB (4× 8 KB variant), adresář od 8000h;
- 61–63h nikdy nečte, RTC ani přerušení nepoužívá;
- **stopa_hi ≤ 3Fh**, takže každý přístup na disk zapíše MAP1 = MAP2 = 0. WBOOT dělá `OUT 63h,0`. Zápisy DPI do 63h
  musí zachovat b6/b7 (už v `common/zrd`).

MikroMon 1.3 při startu: `OUT 61h,FF; OUT 62h,FF; OUT 63h,3F`, 100 ms, `OUT 60h,0`. Na rev 1.1 a ZRMD-1 tím zapíše
00h na adresu 3FFFFFh, na rev 2.1 kartu zamkne. Zároveň nastaví MAP RAM-1V na 00.

## Kolize portů v rámu

V rámu: JPR-1V (00–03h), DSM-1V (10–17h), ZRD-1V (60–63h, čtení má vedlejší účinky), RAM-1V (63h zápis MAP),
DPI (okno B0–BFh). DKS-1 asi porty nemá (neověřeno). Software navíc sahá na 28–2Fh, 58/59h, 0Ch/3Ch (ECMON) a
1D–1Fh, 60–63h (MikroMon).

| Emulovaná karta | Porty | V rámu | Přesun |
|---|---|---|---|
| IDE-1 | 58–5Fh | volné | BIOS má 58h napevno, nechat |
| DPP-1 + PMD32-SD | 28–2Fh | volné | ECMON má 28h/2Ch napevno, nechat |
| RTC ZRMD-1 | 70–7Fh | volné | pevně, `RTC421.COM` čeká 70h |
| RAM disk ZRMD-1/ZRD-1V | 60–63h | **koliduje** se ZRD-1V | ECMON a BIOS mají 60h napevno. Řešení: fyzickou ZRD-1V přepojit jinam (násobek 4, ZZRMD umí 68h) a DPI bude disk na 60h. Zápis 63h může sdílet s RAM-1V (oba jen přijímají). |
| DSM-1 | 10h / 14h | **koliduje** s DSM-1V | Vypnout jeden kanál DSM-1V (S3) a uvolnit 10h (konzole ECMON, DCD = připojený telnet) nebo 14h (PUN:/RDR:). Na 18h/1Ch jen MikroMon nebo nový software. |
| RMD-1 | 40–45h | volné | J. Bíba napevno 40h |
| RKD-1 | 40–4Ch | volné, překryv s emulovanou RMD-1/DSP-1 | pevně (PROM) |
| DSP-1 | 48–4Dh | volné | J. Bíba napevno 48h |
| RTC-1 | A0–AFh | volné, vedle okna DPI | RTCZ napevno A0h |
| RPD-1 | 20–25h, 3C–3Fh | volné | pevně |
| ROM-1 | D0–D3h | volné | software není |
| Z-136 | 9C–9Fh | volné | — |

## Navržené pořadí emulace

Propojky zůstanou v BM.

1. **PMD32-SD na DPP-1 (28–2Fh).** ECMON v PicoROM je varianta DPP, disky D:/E: ze SD. **Hotovo 2026-10-15,
   krok `17_dpp1`.**
2. **IDE-1 (58–5Fh)**, disky B:/C:. **Hotovo 2026-10-15, krok `18_ide1`** (i s PMD32-SD na 5Ch).
3. **DSM-1 přes telnet nebo druhý virtuální COM port Pico** (**sériový kanál hotový 2026-10-15, krok `19_dsm1`**,
   kazeta v 19b) (USB 2× CDC vedle konfigurační konzole, Martin
   2026-10-15) na uvolněném kanálu DSM-1V. DCD podle klienta, takže ECMON po resetu zvolí tu konzoli. Fyzický
   DSM-1V zůstane v rámu, dokud emulace nefunguje (Claude přes něj ovládá CP/M, `tools/load.py --reset serial`),
   pak ho Martin může vyndat.
4. **RTC ZRMD-1 (70–7Fh)** z NTP. **Hotové 2026-10-15 (krok `21_rtc`).**
5. **RAM disk na 60h** po přepojení fyzické ZRD-1V. **Emulace hotová 2026-10-15 (krok `20_ramdisk`), na pracovišti
   zatím na 68h.**
6. Dále podle zájmu: RMD-1, Z-136. **RTC-1 a DSP-1 hotové 2026-10-15** (`karty/rtc1.md`, `karty/dsp1.md`). **RPD-1 hotové 2026-10-15** (`karty/rpd1.md`): ECMON volba 1,
   disky B: a C: z obrazů `.8SD`, Z80 bajty z otáčející se diskety stíhá i s WAIT DPI.

## Otevřené otázky

- DSM-1: má výstup INT0 propojku? Pořadí bitů délky slova; nechává reset DR = 1?
- Má DSM-1V v rámu opravdu A = 10h a B = 14h?
- ZRD-1V rev 2.1 je popsaná jen ze schématu, Martin má rev 1.1.
- DKS-1 bez portů je předpoklad.
- ~~Typ RAM kvůli dlouhému WAIT~~: RAM-1V a moderní karty mají SRAM, RAM-1 a RAM-1Z DRAM s refreshem ze Z80
  (Martin 2026-10-15). Řeší nastavení `dram` v [konfigurace.md](konfigurace.md).
- Hypotéza k zatuhnutí nad 11h potvrzena: konzole CP/M na DSM-1V při aktivním DCD (otevřený COM17), viz `mereni.md`.
