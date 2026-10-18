# Časování sběrnice SAPI-1 a odezvy DPI-1L (referenční údaje pro vývoj)

> Složky vývojových kroků (`01_hello` … `21_rtc`), na které se tu odkazuje, jsou od 2026-10-15 v gitu pod tagem
> `kroky-01-21` (`git checkout kroky-01-21`). Aktuální firmware je ve složce `firmware/`.

Naměřeno na skutečné sestavě (JPR-1V, ECMON, TURBO 4 MHz, Saleae Logic Pro 16 na DKS-1, 125 MS/s, rozlišení 8 ns)
a z dřívějších měření v SAPIemu (`..\SAPIemu\docs\zmeny-podle-hw.md`). Postup a surové výsledky jsou
v `docs/mereni.md`. Údaje doplňovat s datem.

## Sběrnice (JPR-1V)

| Údaj | Hodnota | Zdroj |
|---|---|---|
| hodiny CPU | 4,000 MHz (TURBO), jinak 2 MHz; takt T = 250 / 500 ns | SAPIemu |
| hodiny sběrnice Φ2 | vždy 2 MHz | SAPIemu |
| /IOR (IN bez WAIT) v L | **608–624 ns** při 4 MHz (2,5 T) | 2026-10-15 |
| /IOW (OUT) v L | 0,62 µs při 4 MHz | SAPIemu |
| **kdy Z80 vzorkuje /WAIT v I/O cyklu** | **RDY musí být v L do 320–330 ns po sestupu /IOR** (4 MHz; 312–320 ns vždy, 336–344 ns jen výjimečně) | 2026-10-15, 13a |
| kdy Z80 bere data při IN | na sestupné hraně T3, těsně před koncem /IOR | Z80 |
| STSTB | kladný pulz 88–96 ns u paměťových a I/O cyklů a INTA | SAPIemu |
| RDY: náběžná hrana | asi 140 ns (10–90 %), open-collector s pull-up 1k na JPR-1V | SAPIemu |
| pulz /RES (tlačítko i /RTL) | 6,2 µs (analyzátor), z přerušení Pico asi 5 µs | SAPIemu, 2026-10-14 |
| /RES po stažení /RTL z DPI-1L (přes R1 330 Ω) | **20,7 ms** (vybíjení 20 µF + synchronizace s /M1) | 2026-10-14 |
| návrat /RTL po uvolnění | pomalý, 20 µF a 10k, τ ≈ 200 ms (10 ms po uvolnění ještě L) | 2026-10-14 |
| /RES po zapnutí | asi 350 ms (MCP100) | navrh.md |
| ECMON v klidu | asi 12 900 čtení portu 01h za sekundu | 2026-10-14 |
| smyčka IN + OUT (porttest) | 80 000 čtení za sekundu, jedno čtení asi každých 12,5 µs | 2026-10-15 |

## Odezva DPI-1L (Pico 2 W, 150 MHz, PIO bez synchronizátoru vstupů)

| Údaj | Hodnota | Krok |
|---|---|---|
| jedna instrukce PIO | 6,67 ns | – |
| odposlech: vzorek dat před koncem strobe | nejvýš 27 ns (4 instrukce) | 03_sniffer |
| **IN čistě z PIO: data platná na sběrnici** | **120–128 ns** po sestupné hraně /IOR (14 instrukcí = 93 ns + pad, RN1, sběrnice); rezerva do konce /IOR asi 480 ns | 04_port_in |
| uvolnění D0–D7 po konci /IOR | 3 instrukce (20 ns); další změna dat na sběrnici nejdřív za 280 ns | 04_port_in |
| **RDY v L po začátku /IOR** | **88–96 ns** (8 instrukcí = 53 ns + výstup) | 05_wait |
| odpověď ARM přes přerušení PIO | RDY v L asi **464 ns**, občas až 1,7 µs (souběh s jiným přerušením, např. USB) | 05_wait |
| /IOR s jedním čekacím taktem | 864 ns (bez WAIT 616 ns) | 05_wait |
| po uvolnění RDY Z80 dokončí cyklus | za 280–540 ns | 05_wait |
| **/HOLD L → /HLDA L** (Z80 pustí sběrnici) | **373–1 633 ns**, medián asi 800 ns (konec strojového cyklu) | 06_hold |
| **/HOLD H → /HLDA H** (Z80 zase běží) | **326–386 ns** | 06_hold |
| **/INT0 L → /INTA L** (Z80 přijme přerušení) | **1,0–2,3 µs** analyzátorem (z Pico 1,0–4,0 µs), dokončení instrukce, smyčka `JR $` | 08_int |
| **/INTA v L** | **368 ns** (1,5 taktu při 4 MHz), STSTB 16 ns po začátku | 08_int |
| Pico pustí /INT0 po začátku /INTA | 88–160 ns (smyčka na ARM s vypnutými přerušeními) | 08_int |
| **rámec `devio`: /IOR → RDY v L** (PIO + DMA tabulka 256 portů) | **136–160 ns** (termín 320 ns) | 13b_devio |
| rámec `devio`: RDY v L (odezva jádra 1) | 424–656 ns, /IOR 1 112 ns = 2 čekací takty | 13b_devio |
| rámec `devio` při 250 MHz: IN i OUT s WAIT, jednoduché zařízení | /IOR, /IOW 864 ns = 1 čekací takt | 13d |
| Repository API při 250 MHz: IN stavu, OUT dat | 1 120 ns = 2 čekací takty | 13d |
| **DPI-1**, rozhodnutí náš/cizí na jádru 1 (WAIT na každém I/O) | +1 čekací takt na každém I/O cyklu systému (CP/M `IN 11h`: 153 100/s místo 159 550/s) | 2026-10-18, `29b601d` |
| **DPI-1**, rozhodnutí v PIO + DMA tabulce (`devio1.pio`) | cizí IN bez čekacího taktu: 159 551 IN/s = stejně jako bez WAIT (159 530/s) | 2026-10-18 |
| **DPI-1, cizí IN: /IOR → RDY v L / zpět v H** (Saleae) | **48–64 ns / 128–136 ns** (termín 320 ns) | 2026-10-18 ráno |
| DPI-1, půjčka PB pro čtení U6 (1× za ms) | RDY v L 3,85 µs, Z80 stojí (do 2538031) | 2026-10-18 ráno |
| DPI-1 s U6 otevřeným v klidu: cizí IN | RDY v L 104 ns, žádné dlouhé pulzy | 2026-10-18 dopoledne |
| DPI-1, řetěz DMA RX → C → TX (kruh až potom) | cizí IN: /IOR → RDY L 64–72 ns, H 156–172 ns | 2026-10-18 odpoledne |
| DPI-1, okno paměti: M1 / čtení z DPI | data nejpozději 248 / 244 ns po /MR (Z80: 328 / 456 ns) | 2026-10-18 odpoledne |
| /RES po /RTL (JPR-1V) | jeden pulz 6 µs, ~36 ms po `rtl` | 2026-10-18 dopoledne |
| DPI-1, přepnutí do režimu „vše“ | WAIT drží 46 µs | 2026-10-18 dopoledne |
| Repository API při 150 MHz (bez WAIT v OUT): RDY na čtení | medián 1,34 µs | 13d |
| Repository API: RDY při práci s kartou (OPEN, zápis stránky 4 KB, CLOSE) | 1,3–8,1 ms | 13d |
| **bus master: /IOW a /IOR z Pico** | **680–696 ns** (nastaveno 600 ns), adresa a data 100 ns předem | 09_bm_io |
| bus master: /HLDA L → první strobe | 480–520 ns | 09_bm_io |
| bus master: konec strobe → /HOLD H → /HLDA H | 352–368 ns, pak 152–408 ns | 09_bm_io |
| bus master: relace s 1 zápisem a 1 čtením | /HOLD v L asi 3–5 µs celkem | 09_bm_io |
| čtení ZRD-1V jako bus master | asi 1,13 µs na bajt (4 KB za 4,63 ms v jedné relaci) | 10_zrd_read |
| záloha celého ZRD-1V (4 MB) na SD | 8,6 s (úseky 4 KB, pauza 1 ms) | 10_zrd_read |
| přenos 4 MB do PC přes USB konzoli (hex řádky) | 87 s, 47 KB/s (k zrychlení) | 10_zrd_read |
| zápis ZRD-1V jako bus master | asi 1,15 µs na bajt; 4 MB zapsat a ověřit z SD 16,2 s | 11_zrd_write |
| zápis z PC (`zrdput` 256 B, ověřený) | asi 5 ms na 256 B, 50 KB/s | 11_zrd_write |
| Wi-Fi: od startu Pico do připojení s IP (DPI.INI) | asi 17 s (první pokus po tvrdém restartu vždy odmítnut, opakování za 2 s) | 12_wifi |
| microSD (SPI1 25 MHz, FatFs, bloky 4 KB) | zápis asi 2,1 MB/s, čtení asi 1,9 MB/s i s porovnáním; init karty 243 ms | 07_sd |

## Co z toho plyne pro firmware

- **Odpověď na IN z PIO stíhá bez WAIT s velkou rezervou** (data za 128 ns, Z80 je bere za 600 ns).
  Registry, které zná PIO předem (stav, data z FIFO), WAIT nepotřebují.
- **Když odpověď počítá ARM, je WAIT nutný.** Latence přerušení (asi 0,5 µs) je delší než zbytek cyklu.
  Kratší odezva by šla s vyhrazeným jádrem v těsné smyčce (MZPico-firmware, `listen_loop`).
- RDY se musí stáhnout do 320 ns po začátku /IOR (změřeno v 13a), v čase PIO do asi 270 ns, s rezervou do 230 ns.
  PIO s jedním portem to dělá za 90 ns. Na rozhodnutí „náš port“ (tabulka přes DMA) zbývá asi 140 ns.
- Dlouhý WAIT nevadí paměti RAM-1V (SRAM), ale zdrží přerušení a příjem na DSM-1V. Při WAIT nejde resetovat.
- Režim BM: na sběrnici je potřeba počítat až 1,6 µs na její získání a 0,4 µs na vrácení. Vlastní I/O cyklus
  (strobe 300–500 ns) je proti tomu krátký, dávky proto dělat delší než jeden bajt, ale do stovek µs.
- **Vektor IM 2** by Pico muselo vystavit během /INTA (368 ns). PIO s reakcí kolem 100 ns to stihne, ARM přes
  přerušení ne. Bez vektoru čte Z80 během INTA FFh (pull-upy).
- Časově kritický kód na ARM spouštět z RAM (`__not_in_flash_func`), první běh z flash přes XIP cache je pomalejší.
