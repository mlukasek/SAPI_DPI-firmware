# SAPI_DPI-firmware

Firmware karet **DPI-1L** a **DPI-1** pro československý mikropočítačový systém **SAPI-1** (Tesla). Obě karty nesou
[Raspberry Pi Pico 2 W](https://www.raspberrypi.com/products/raspberry-pi-pico-2/) (RP2350, Wi-Fi):

- **DPI-1L** má Pico zasunuté přímo do sběrnice ARB-1C, bez dalších logických obvodů, a vidí jen I/O cykly.
- **DPI-1** je plná karta s oddělovači 74LVC245, latchi a stavovým registrem. Vidí celou sběrnici (adresy A0–A15,
  paměťové cykly, /M1), umí ji převzít a budit přerušení.

Jeden firmware se pro kartu přeloží volbou `DPI_BOARD` a při startu zkontroluje, že běží na správné desce. Dělá z ní:

- **úložiště souborů na microSD** pro programy na SAPI, kompatibilní s Repository API karty Unicard;
- **síťovou kartu**: TCP/DNS a síťová hra (NET) přes Wi-Fi;
- **emulátor karet SAPI-1**: řadič disket, diskové jednotky, IDE disk, sériové karty, kazetu, RAM disk a hodiny, všechno
  z obrazů na microSD a bez změny softwaru SAPI;
- **tiskárnu**: co SAPI tiskne, uloží do souborů na microSD a pošle do PC;
- **zálohu RAM disku** (emulovaného i fyzické ZRD-1V jako bus master) do PC a zpět, jako Intel HEX;
- na **DPI-1** navíc **přístup do celé paměti SAPI** (nahrání a spuštění programu z PC přes NMI, zprávy na obrazovku),
  přerušení /INT0, **okno paměti** a emulaci celé karty **RAM-1V**.


Kartu jde ovládat konzolí na USB, telnetem, FTP i z **webu** v prohlížeči (`http://dpi.local/`): stav, rám SAPI,
výměna disket, RAM disk, správce souborů na SD, konfigurace a aktualizace firmwaru.

<p align="center">
  <img src="docs/img/DPI-1L_karta.png" alt="DPI-1L" width="300">
  &nbsp;&nbsp;
  <img src="docs/img/DPI-1_karta.png" alt="DPI-1" width="300">
</p>
<p align="center"><sub>Vlevo DPI-1L (Pico přímo na sběrnici), vpravo DPI-1 (Pico v rohu, 11 obvodů: oddělovače, latche,
stavový registr). Render z KiCadu, konektor FRB dole.</sub></p>
<p align="center"><img src="docs/img/web_overview.jpg" alt="Web DPI-1L: přehled" width="620"></p>

**Stav:** verze **0.6.2** (2026-12-27, [vydání](https://github.com/mlukasek/SAPI_DPI-firmware/releases/tag/v0.6.2)): prohlížení obrazů disků na webu a kontrola nové
verze na GitHubu; první veřejné
vydání bylo 0.6.0 ([vydání](https://github.com/mlukasek/SAPI_DPI-firmware/releases/tag/v0.6.0)). Všechno je ověřené na
skutečném SAPI-1 s procesorovou deskou JPR-1V (Z80), monitorem ECMON a CP/M ([docs/mereni.md](docs/mereni.md)).
SAPI-1 měl původně procesor 8080 (deska JPR-1), s ním zatím karta vyzkoušená není. Co přinesla která verze:
[docs/historie.md](docs/historie.md).

## Hardware

| Karta | Repozitář | Co to je |
|---|---|---|
| **DPI-1L** | [SAPI_DPI-1L](https://github.com/mlukasek/SAPI_DPI-1L) | Pico přímo na sběrnici, bez logických obvodů, jen I/O; nejlevnější, THT |
| **DPI-1** | [SAPI_DPI-1](https://github.com/mlukasek/SAPI_DPI-1) | plná karta s oddělovači, celá sběrnice, bus master do paměti, přerušení; THT |
| **DPI-1S** | [SAPI_DPI-1](https://github.com/mlukasek/SAPI_DPI-1), složka `smd/` | DPI-1 v SMD, osazená v JLCPCB; firmware DPI-1 |

V repech desek je KiCad, výrobní data, BOM pro Mouser a postup oživení. Aktuální hardware obou karet je rev 1.2
(čtyřvrstvá deska, microSD push-push). Firmware běží beze změny i na starších deskách (DPI-1 rev 1.0, DPI-1L rev 1.1).

## Rychlý start

1. Z [posledního vydání](https://github.com/mlukasek/SAPI_DPI-firmware/releases/latest) stáhnout `SAPI_DPI_partitions.uf2`, firmware své karty
   (`SAPI_DPI-1L_v….uf2`, nebo `SAPI_DPI-1_v….uf2` pro DPI-1 a DPI-1S) a vzorovou kartu `DPI_SD_DEMO-….zip`.
2. **Firmware poprvé kabelem:** SAPI vypnout, Pico připojit k PC s podrženým tlačítkem BOOTSEL. Na disk `RP2350`
   přetáhnout napřed `SAPI_DPI_partitions.uf2`, disk zůstane připojený, pak firmware. Další verze už po síti:
   web DPI, tlačítko **Update firmware** ([docs/funkce/aktualizace.md](docs/funkce/aktualizace.md)).
3. **SD karta:** obsah `DPI_SD_DEMO-….zip` do kořene microSD (FAT32 nebo exFAT), kartu do DPI. Návod je na kartě
   v `README.TXT`.
4. **Wi-Fi:** konzole DPI na USB (Tera Term, PuTTY), příkaz `wifi add`, vybrat síť a zadat heslo. Nebo přepsat
   ukázku v `/DPI/SECRET.INI` na kartě.
5. DPI do vypnutého SAPI (DPI-1L s propojkami JP1/JP2 v BM), zapnout. Web `http://dpi.local/`, v konzoli `help`.

Podrobně: [docs/prvni-spusteni.md](docs/prvni-spusteni.md) (SD karta, Wi-Fi, `DPI.INI`, konzole) a
[docs/stavba.md](docs/stavba.md) (překlad a nahrání do Pico).

## Co umí

Podrobný popis všech funkcí je v [docs/funkce.md](docs/funkce.md), rejstřík dokumentace v [docs/README.md](docs/README.md).

- **Úložiště souborů pro SAPI:** Repository API karty Unicard na portech B0h/B1h, `DPI.COM` pro CP/M (`DIR`, `GET`,
  `PUT`, `INFO` …), jména v KOI-8čs2 ([docs/funkce/repository.md](docs/funkce/repository.md), [cpm/](cpm/)).
- **Síť přes Wi-Fi:** TCP/DNS pro programy SAPI, síťová hra NET (BomberNet), čas z NTP
  ([docs/funkce/sit.md](docs/funkce/sit.md)).
- **Emulované karty** z obrazů na microSD, bez změny softwaru SAPI ([docs/funkce.md](docs/funkce.md#emulované-karty),
  [docs/karty/](docs/karty/)):

  | Karta | Porty | |
  |---|---|---|
  | RPD-1 (řadič 8" disket) | 20h–25h, 3Ch–3Fh | [rpd1](docs/karty/rpd1.md) |
  | DPP-1 s PMD32-SD | 28h–2Fh | [dpp1](docs/karty/dpp1.md) |
  | IDE-1 | 58h–5Fh | [ide1](docs/karty/ide1.md) |
  | DSM-1 / DSM-1V (sériová linka, kazeta) | 10h–17h | [dsm1](docs/karty/dsm1.md) |
  | DSP-1 (dva kanály 8251) | 48h–4Ch | [dsp1](docs/karty/dsp1.md) |
  | ZRD-1V / ZRMD-1 (RAM disk 4 MB) | 60h–63h | [ramdisk](docs/karty/ramdisk.md) |
  | RMD-1 / RMD-1Z (RAM disk 256 KB / 1 MB) | 40h–45h | [rmd1](docs/karty/rmd1.md) |
  | hodiny RTC 72421 (ZRMD-1), RTC-1 | 70h–7Fh, A0h–AFh | [rtc](docs/karty/rtc.md), [rtc1](docs/karty/rtc1.md) |
  | FDC-1, MFC-1A s DMA (jen DPI-1) | 04h–0Fh | [fdc1](docs/karty/fdc1.md) |

- **Web, telnet, FTP a MCP:** přehled a rám SAPI, karty, diskety a RAM disk, správce souborů, konfigurace, konzole
  a terminál CP/M v prohlížeči, česky i anglicky ([docs/funkce/web.md](docs/funkce/web.md),
  [docs/funkce/ftp.md](docs/funkce/ftp.md), [docs/funkce/mcp.md](docs/funkce/mcp.md)).
- **Aktualizace firmwaru po síti** z webu, FTP nebo MCP, se zálohou starého firmwaru; nouzově ze SD
  ([docs/funkce/aktualizace.md](docs/funkce/aktualizace.md)).
- **Konzole** na USB ve stylu Cisco IOS: nápověda, Tab, historie ([docs/funkce/konzole.md](docs/funkce/konzole.md)).
- **Tiskárna:** co SAPI tiskne, uloží do `/PRINT` a pošle do PC ([docs/funkce/tiskarna.md](docs/funkce/tiskarna.md)).
- **RAM disk do PC a zpět** (emulovaný i fyzická ZRD-1V bus masterem), Intel HEX nebo BIN
  ([docs/funkce/ramdisk_hex.md](docs/funkce/ramdisk_hex.md)).
- **Jen DPI-1:** paměť SAPI z PC (nahrání a spuštění programu přes NMI), okno paměti, emulace RAM-1V, lehký debugger
  ([docs/funkce.md](docs/funkce.md#dpi-1-paměť-bus-master-a-přerušení)).

## Dokumentace

| Stránka | Obsah |
|---|---|
| [docs/prvni-spusteni.md](docs/prvni-spusteni.md) | první spuštění (SD karta, Wi-Fi, `DPI.INI`) a konzole |
| [docs/funkce.md](docs/funkce.md) | co firmware umí, podrobně: Repository API, síť, emulované karty, web, tiskárna, DPI-1 |
| [docs/stavba.md](docs/stavba.md) | co je potřeba, překlad, nahrání do Pico, struktura repozitáře, nástroje na PC |
| [docs/historie.md](docs/historie.md) | plány a historie verzí |
| [docs/README.md](docs/README.md) | rejstřík všech dokumentů: funkce, emulované karty, návrh, měření |
| [sd/README.md](sd/README.md) | vzorová SD karta: obsah, varianty `DPI.INI`, jak se skládá |
| [cpm/README.md](cpm/README.md) | `DPI.COM` a další programy pro CP/M |

## Jak to funguje

```
         SAPI-1 (procesor)                          Raspberry Pi Pico 2 W (RP2350, 250 MHz)
 ┌────────────────────────┐  /IOR, /IOW, A0-A7     ┌────────────────────────────────────────────────┐
 │ ECMON, CP/M, programy  │ ─────────────────────> │ PIO + DMA: tabulka 256 portů, RDY (WAIT)       │
 │                        │ <───────────────────── │ jádro 1: odpovědi na portech emulovaných       │
 │ IN/OUT na porty        │  D0-D7, RDY            │          zařízení (z RAM, bez čekání na flash) │
 └────────────────────────┘                        │ jádro 0: microSD (FatFs), Wi-Fi (lwIP), USB,   │
                                                   │          pomalá práce karet, konzole           │
                                                   └────────────────────────────────────────────────┘
```

- Cizí porty PIO ignoruje, procesor na nich nečeká. Na vlastních portech ho drží ve WAIT, dokud jádro 1 neodpoví.
  RDY jde dolů 136–160 ns po začátku /IOR, termín je 320 ns ([docs/casovani.md](docs/casovani.md)).
- Co potřebuje SD kartu nebo síť (blok RAM disku mimo cache, otevření souboru), dělá jádro 0. Procesor SAPI mezitím čeká
  ve WAIT, nebo se ptá na stav, jako u skutečné karty.
- Podrobně: [docs/funkce/devio.md](docs/funkce/devio.md), návrh desky a pravidla sběrnice v
  [SAPI_DPI-1L/docs/navrh.md](https://github.com/mlukasek/SAPI_DPI-1L/blob/main/docs/navrh.md).
- **Na DPI-1** jde sběrnice přes oddělovače na sdílenou osmibitovou sběrnici karty (PB0–PB7): adresu A0–A15, data
  i stavový registr čte jeden automat PIO postupně. V běžném režimu (`devio1.pio`) obsluhuje jen I/O. S oknem paměti
  nebo emulací RAM-1V běží `mem1.pio`, který čtení paměti odpovídá sám s DMA a jádro 1 jen ukládá zápisy
  ([docs/dpi1.md](docs/dpi1.md), [SAPI_DPI-1/docs/navrh.md](https://github.com/mlukasek/SAPI_DPI-1/blob/main/docs/navrh.md)).

## Licence a poděkování

Firmware je pod licencí **GNU GPL v3** ([LICENSE](LICENSE)), stejně jako hardware.

- Repository API vychází z karty **Unicard** (NOBOMI, GPLv2+), rozšíření a síťová hra z **MZPico** (Martin Matyáš).
- Emulace karet (8255, PMD32-SD, IDE, DSM-1, RTC 72421, KOI-8čs2) je převzatá z emulátoru **SAPIemu** (GPLv3).
- Programy J. Bíby (BIOS CP/M, `RTC421.COM`) a monitor ECMON posloužily jako referenční software.
- [no-OS-FatFS](https://github.com/carlk3/no-OS-FatFS-SD-SDIO-SPI-RPi-Pico) (Apache 2.0), Pico SDK, lwIP, TinyUSB.

Autor: Martin Lukášek ([8bity.cz](https://8bity.cz)).
