# Dokumentace firmwaru DPI

Přehled je v [README](../README.md). Hlavní stránky:

| Dokument | Obsah |
|---|---|
| [prvni-spusteni.md](prvni-spusteni.md) | první spuštění (SD karta, Wi-Fi, `DPI.INI`) a konzole |
| [funkce.md](funkce.md) | co firmware umí, podrobně |
| [stavba.md](stavba.md) | co je potřeba, překlad, nahrání do Pico, struktura repozitáře, nástroje na PC |
| [historie.md](historie.md) | plány a historie verzí |

## Funkce firmwaru

| Dokument | Obsah |
|---|---|
| [funkce/devio.md](funkce/devio.md) | rámec emulovaných portů: PIO + DMA tabulka 256 portů, jádro 1, RDY |
| [funkce/repository.md](funkce/repository.md) | Repository API (Unicard) na B0h/B1h: protokol, soubory na microSD, jména v KOI-8čs2 |
| [funkce/sit.md](funkce/sit.md) | Wi-Fi, TCP/DNS (80h–89h), NET (A0h–A9h, síťová hra přes relay) |
| [funkce/konfigurace.md](funkce/konfigurace.md) | `/DPI/DPI.INI`, `SECRET.INI`, `LOG.TXT`, GETCONFIG/SETCONFIG |
| [funkce/usb.md](funkce/usb.md) | USB zařízení: konzole, SD karta jako USB disk pro PC, druhý COM port |
| [funkce/konzole.md](funkce/konzole.md) | konzole na USB: přivítání, režimy `DPI>` a `DPI#`, nápověda, editor řádku, barvy, stará jména |
| [funkce/web.md](funkce/web.md) | web `http://dpi/` (stránky, API `/api/v1`, bezpečnost) a telnet konzole |
| [funkce/benchtest.md](funkce/benchtest.md) | `bench test`: skutečný test karet v rámu bus masterem (paměti, ZRMD-1 se zálohou, MPH-1V, DSM-1V, klávesnice), otázky na webu, DPI-1 (2026-10-20) |
| [funkce/aktualizace.md](funkce/aktualizace.md) | aktualizace firmwaru po síti (oddíly A/B, web, FTP, MCP, nouzově ze SD), první nahrání přes BOOTSEL |
| [funkce/ftp.md](funkce/ftp.md) | FTP server: soubory SD karty po síti |
| [funkce/terminal.md](funkce/terminal.md) | terminál na emulované sériové lince (web Terminal, MCP `cpm`) |
| [funkce/led_tlacitko.md](funkce/led_tlacitko.md) | DPI-1: LED D3, tlačítko SW2, zprávy na obrazovce SAPI |
| [funkce/ramtest.md](funkce/ramtest.md) | `RAMTEST.COM`: důkladný test paměti pod CP/M (bez DPI) |
| [funkce/sapisync.md](funkce/sapisync.md) | SAPIemu podle skutečného SAPI a jeden program na obou |
| [funkce/mcp.md](funkce/mcp.md) | MCP server `POST /mcp` pro Claude Code: nástroje, heslo, protokol (2026-10-20) |
| [funkce/sd.md](funkce/sd.md) | SD karta: chyby, zotavení za běhu, zátěžové testy, rychlost SPI |
| [funkce/zrd_bm.md](funkce/zrd_bm.md) | bus master: záloha a nahrání fyzické ZRD-1V (SD, `.bin`, `.hex`, PC) |
| [funkce/ramdisk_hex.md](funkce/ramdisk_hex.md) | RAM disk do PC a zpět přes web a konzoli: Intel HEX, BIN, emulovaný i fyzický, rychlosti |
| [funkce/tiskarna.md](funkce/tiskarna.md) | tiskárna LST:: odposlech portu JPR 03h, úlohy do `/PRINT`, živě na TCP 9100 |
| [funkce/pamet.md](funkce/pamet.md) | RAM podle karet (2026-10-19): halda s pevnou rezervou, pool stránek pro zapnuté karty a práci, zbytek cache RAM disku; `mem`; flash |
| [funkce/okno.md](funkce/okno.md) | okno paměti DPI-1: 16 KB na C000h při `OUT 63h,40h` (emulace paměti, `mem1.pio`) |
| [funkce/ram1v.md](funkce/ram1v.md) | DPI-1 místo karty RAM-1V: 64 KB, díry podle MAP, MAP1/MAP2 z latche, bez čekacích taktů |
| [funkce/sapimem.md](funkce/sapimem.md) | paměť SAPI z PC (DPI-1): nahrání `.HEX`/`.COM`, spuštění přes NMI, zprávy na AND-1V |
| [funkce/debug.md](funkce/debug.md) | lehký debugger (DPI-1, 2026-10-20): zastavení přes NMI, registry, změna, pokračování, body přerušení (RST 30h), kroky, disassembler Zilog / Intel 8080 na webu |

## Emulované karty

| Dokument | Karta | Porty |
|---|---|---|
| [karty/fdc1.md](karty/fdc1.md) | FDC-1 a MFC-1A: řadiče disket 8272 s DMA 8257 (DMA bus masterem, jen DPI-1), ECMON volby 0 a 2 | 04h–0Fh |
| [karty/rpd1.md](karty/rpd1.md) | RPD-1: řadič 8" disket bez DMA, disky B: a C: (ECMON volba 1) | 20h–25h, 3Ch–3Fh |
| [karty/dpp1.md](karty/dpp1.md) | DPP-1 s emulátorem disket PMD32-SD | 28h–2Fh |
| [karty/ide1.md](karty/ide1.md) | IDE-1: disk IDE z obrazu, PMD32-SD na IDE-1 | 58h–5Fh |
| [karty/dsm1.md](karty/dsm1.md) | DSM-1 / DSM-1V: sériová linka (USB nebo telnet), kazeta `.DTP` | 10h–17h |
| [karty/ramdisk.md](karty/ramdisk.md) | RAM disk ZRD-1V / ZRMD-1, obraz 4 MB s cache | 60h–63h |
| [karty/rmd1.md](karty/rmd1.md) | RAM disk RMD-1 / RMD-1Z, 256 KB nebo 1 MB; systémy J. Bíby, R. Peřiny a ELIS (ZPS-4), konzole ZPS-4 na seriové lince | 40h–45h |
| [karty/rtc.md](karty/rtc.md) | hodiny RTC 72421 (ZRMD-1), systémový čas z NTP | 70h–7Fh |
| [karty/rtc1.md](karty/rtc1.md) | RTC-1: týdenní hodiny, 2× 8253, watchdog | A0h–AFh |
| [karty/dsp1.md](karty/dsp1.md) | DSP-1: dva sériové kanály 8251 | 48h–4Ch |

## Návrh a rozbory

| Dokument | Obsah |
|---|---|
| [unicard.md](unicard.md) | specifikace Repository API podle originálu Unicardu (NOBOMI), chyby originálu a jejich opravy |
| [unicard_mzpico.md](unicard_mzpico.md) | srovnání Unicard × větev `net-bombernet` × MZPico |
| [net.md](net.md) | NET: protokol síťové hry, relay, WebSocket |
| [sapiemu_dpi.md](sapiemu_dpi.md) | zadání pro SAPIemu: síťová část DPI-1L (Repository API + NET), záznamy ze skutečné karty |
| [sapiemu_dpi_repo.md](sapiemu_dpi_repo.md) | referenční záznamy zbytku Repository API (soubory, nastavení, RTC, TCP/DNS) ze skutečné karty pro SAPIemu |
| [emulace_karet.md](emulace_karet.md) | které karty SAPI-1 jde emulovat, jak je používá software, pořadí |
| [konfigurace.md](konfigurace.md) | návrh konfigurace (`DPI.INI`, sekce karet, `[bench]`, kontrola karet v rámu `bench check`) |
| [porty.md](porty.md) | mapa I/O portů karet SAPI-1, okno DPI |
| [devio.md](devio.md) | rámec portů: varianty a měření ceny |
| [dpi1.md](dpi1.md) | DPI-1 (plná karta): rozdíly proti DPI-1L, rizika, co ve firmwaru závisí na desce, postup |

## Měření a vývoj

| Dokument | Obsah |
|---|---|
| [mereni.md](mereni.md) | deník měření na skutečném SAPI-1 (Saleae, testy ze Z80) |
| [casovani.md](casovani.md) | souhrn časování sběrnice a odezev DPI-1L |
| [pracoviste.md](pracoviste.md) | zkušební sestava: karty v rámu, COM porty, PicoROM, Saleae, emulátor |
| [plan.md](plan.md) | fáze 1: oživení desky (kroky 01–08); na konci nápady do budoucna (DMA řadiče, test karet, MCP server, paměť) |
| [plan_faze2.md](plan_faze2.md) | fáze 2: bus master, Repository API, emulace karet; stav, otevřené otázky |
