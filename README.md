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

Hardware karet je v repech [SAPI_DPI-1L](https://github.com/mlukasek/SAPI_DPI-1L) a
[SAPI_DPI-1](https://github.com/mlukasek/SAPI_DPI-1) (KiCad, výrobní data, BOM pro Mouser). Aktuální hardware obou karet
je rev 1.2 (čtyřvrstvá deska, slot microSD push-push). Obě jsou vyrobené a ověřené v SAPI: DPI-1L rev 1.2 od
2026-11-18, DPI-1 rev 1.2 od 2026-11-20. Ověřená je i **DPI-1S**, SMD varianta DPI-1 osazená v JLCPCB (repo SAPI_DPI-1,
složka `smd/`), která má stejný firmware jako DPI-1. Firmware běží beze změny i na starších deskách (DPI-1 rev 1.0,
DPI-1L rev 1.1).

Kartu jde ovládat konzolí na USB, telnetem i z **webu** v prohlížeči (`http://dpi.local/`): stav, rám SAPI, výměna
disket, stažení a nahrání RAM disku, správce souborů na SD, konfigurace.

<p align="center">
  <img src="docs/img/DPI-1L_karta.png" alt="DPI-1L" width="300">
  &nbsp;&nbsp;
  <img src="docs/img/DPI-1_karta.png" alt="DPI-1" width="300">
</p>
<p align="center"><sub>Vlevo DPI-1L (Pico přímo na sběrnici), vpravo DPI-1 (Pico v rohu, 11 obvodů: oddělovače, latche,
stavový registr). Render z KiCadu, konektor FRB dole.</sub></p>
<p align="center"><img src="docs/img/web_overview.jpg" alt="Web DPI-1L: přehled" width="620"></p>

**Stav:** verze 0.6.0 (2026-12-05, [vydání s `.uf2` pro obě karty, tabulkou oddílů, vzorovou SD kartou `DPI_SD_DEMO-0.6.0.zip`, `DPI.COM`, `RAMTEST.COM` a `ZRDBENCH.COM`, každý i jako `.HEX`](https://github.com/mlukasek/SAPI_DPI-firmware/releases/tag/v0.6.0): **aktualizace firmwaru po síti** (z webu jedním tlačítkem), **FTP server**, správce souborů na webu, **víc sítí Wi-Fi a `wifi add`** z konzole; flash je od 0.6.0 rozdělená na oddíly, poprvé se proto nahrává kabelem, viz [Nahrání do Pico](#nahrání-do-pico)).
Všechny funkce níže jsou ověřené na skutečném SAPI-1 s procesorovou deskou JPR-1V (Z80),
monitorem ECMON a CP/M, podrobnosti v [docs/mereni.md](docs/mereni.md). Emulace karet a Repository API běží na obou
kartách. Funkce v části „DPI-1: paměť, bus master a přerušení“ jsou jen na DPI-1. SAPI-1 měl
původně procesor 8080 (deska JPR-1), desky se Z80 přišly později. S 8080 zatím karta vyzkoušená není.

## Funkce

### Repository API (Unicard) na B0h/B1h

- Soubory a adresáře na microSD (FAT/exFAT, dlouhá jména). Programy na SAPI je otevírají, čtou, zapisují a procházejí
  stejnými příkazy jako na kartě Unicard (NOBOMI). Jména jsou pro SAPI v KOI-8čs2, jeho znakové sadě.
- Chyby originálu, které správný program nepozná, jsou opravené (SEEK, OPEN, zápis přes 4 KB …), viz
  [docs/unicard.md](docs/unicard.md).
- Rozšíření MZPico: INFO, GETCONFIG/SETCONFIG, WIFISTATUS, SDCARD.
- **`DPI.COM`** pro CP/M: `DPI DIR`, `CD`, `GET`, `PUT`, `DEL`, `REN`, `MD`, `INFO`, `SDCARD` ([cpm/](cpm/)).
- Skryté `/DPI/SECRET.INI` (heslo k Wi-Fi) program na SAPI nepřečte ani nevypíše.

### Síť

- Wi-Fi s DHCP a DNS. Po výpadku se DPI připojí znovu samo.
- **TCP/DNS** (příkazy 80h–89h): spojení ze SAPI kamkoli na internet.
- **NET** (A0h–A9h): síťová hra přes relay `api.mzpico.com` (WebSocket, hraní napříč platformami s MZPico
  a emulátory), nebo přes vlastní relay BomberNet (TCP). **Ověřeno hrou:** síťový BomberNet pro SAPI
  ([SAPI-BomberNet](https://github.com/mlukasek/SAPI-BomberNet)) hraje na skutečném SAPI s DPI-1L proti SAPIemu
  přes produkční relay. Emulátor SAPIemu (od 0.6.0) umí síťovou část DPI-1L podle
  [docs/sapiemu_dpi.md](docs/sapiemu_dpi.md).
- **Systémový čas z NTP** s českým časovým pásmem. Používají ho hodiny RTC, Unicard GETTIME a časy souborů na SD.

### Emulované karty

Zapínají se v `/DPI/DPI.INI`. Karta odpovídá na portech skutečné karty, takže ECMON, BIOS CP/M i programy fungují
beze změny. Propojky JP1/JP2 na DPI-1L zůstávají v poloze BM (software SAPI přerušení karet nepoužívá).

| Karta | Porty | Co dělá | Popis |
|---|---|---|---|
| RPD-1 | 20h–25h, 3Ch–3Fh | řadič 8" disket bez DMA: disketa se točí podle času Pico, obrazy `.8SD`, v CP/M disky B: a C: (ECMON volba 1) | [docs/karty/rpd1.md](docs/karty/rpd1.md) |
| DPP-1 + PMD32-SD | 28h–2Fh | emulátor disket PMD32-SD, v CP/M disky D: a E: z obrazů `.2MB` a `.8SD` | [docs/karty/dpp1.md](docs/karty/dpp1.md) |
| IDE-1 | 58h–5Fh | disk IDE z obrazu (B: a C: v BIOSu ECBIHD), PMD32-SD i na IDE-1 | [docs/karty/ide1.md](docs/karty/ide1.md) |
| DSM-1 / DSM-1V | 10h–17h | sériová linka na druhém COM portu USB, přes telnet, nebo obojí naráz (CP/M přes Wi-Fi bez USB), kazeta jako soubor `.DTP` | [docs/karty/dsm1.md](docs/karty/dsm1.md) |
| ZRD-1V / ZRMD-1 | 60h–63h | RAM disk 4 MB z obrazu na SD, cache 192 KB s předčítáním: CP/M i demo Bad Apple (3 MB videa) z něj běží plynule | [docs/karty/ramdisk.md](docs/karty/ramdisk.md) |
| RMD-1 / RMD-1Z | 40h–45h | RAM disk 256 KB nebo 1 MB pro CP/M J. Bíby, R. Peřiny a ELIS (všechny ověřené na JPR-1V), obraz na SD, sdílí cache se ZRD | [docs/karty/rmd1.md](docs/karty/rmd1.md) |
| FDC-1, MFC-1A (jen DPI-1) | 04h–0Fh | řadiče disket 8272 s DMA 8257: DPI přenáší sektory jako bus master do paměti SAPI, obrazy 8" SD, HD, DD a SAPI-1.5 na SD; ECMON volby 0 (FDC8) a 2 (MFC8), FORM6 | [docs/karty/fdc1.md](docs/karty/fdc1.md) |
| RTC ze ZRMD-1 | 70h–7Fh | hodiny Epson RTC-72421 s časem z NTP | [docs/karty/rtc.md](docs/karty/rtc.md) |
| RTC-1 | A0h–AFh | týdenní hodiny (8255 nad čítačem dvousekund), 2× 8253, watchdog na /RTL; čas z NTP | [docs/karty/rtc1.md](docs/karty/rtc1.md) |
| DSP-1 | 48h–4Ch | dva sériové kanály 8251 (USB nebo telnet / TCP), XMODEM programy J. Bíby | [docs/karty/dsp1.md](docs/karty/dsp1.md) |

Kartu jde přidat a odebrat z konzole i z webu (`card add DSM-1V 18`, `card remove dsp`, na stránce Emulované karty (Emulated cards) Add a card
a Remove; DPI předem zkontroluje porty a RAM). Vypnutí (`enable=0`, Disable, `card off`) má smysl pro kartu, jejíž
nastavení se má zachovat: nespustí se, nezabere porty ani RAM, v rámu na webu je zašedlá a se všemi parametry se
zapne zpátky. Z rámu zmizí až odebraná karta.
RAM si berou jen zapnuté karty, halda má pevnou rezervu a zbytek je cache RAM disku
([docs/funkce/pamet.md](docs/funkce/pamet.md), příkaz `mem`).
Porty jdou v `DPI.INI` přesunout, když v rámu sedí skutečná karta stejného typu. Fyzické karty se zapíšou do
`[bench]` a DPI pak žádnou kartu nepustí na port, kde by s nimi kolidovala při čtení (dvě karty na datové sběrnici).
DPI navíc **ověří, jestli karty z `[bench]` v rámu opravdu jsou** (`bench check`): jako bus master čte jen registry,
které kartu nezmění, a pozná, jestli odpovídá karta, nebo prázdná sběrnice. Na webu má každá fyzická karta v rámu
fajfku ✓ (odpovídá), ✗ (neodpovídá) nebo ? (nejde ověřit, třeba paměťová karta na DPI-1L; DPI-1 ověří i RAM-1V,
AND-1V a CGA-1V čtením jejich paměti)
([docs/konfigurace.md](docs/konfigurace.md)).
**`bench test`** (DPI-1) karty v rámu opravdu vyzkouší: paměti RAM-1V, AND-1V (obrazec s čísly po obvodu) a CGA-1V
(monoskop), ZRMD-1 se zálohou a nahráním zpět, MPH-1V (čítač, YM3812, melodie, joystick), DSM-1V (rychlost, smyčka)
a klávesnici JPR-1V; otázky („je obraz v pořádku?“) na webu, v konzoli i přes MCP. 2026-10-20 ověřený na všech
kartách v rámu ([docs/funkce/benchtest.md](docs/funkce/benchtest.md)).

### Záloha skutečného RAM disku

- DPI převezme sběrnici (bus master) a přečte nebo zapíše **fyzickou ZRD-1V / ZRMD-1** v rámu, zatímco CP/M
  i emulované karty běží dál. Sběrnici bere po 512 B, procesor SAPI tak stojí nejvýš 0,6 ms a neztratí ani znak
  z terminálu. 4 MB na SD kartu za 10 s binárně nebo za 15 s jako **Intel HEX** (záznam 04 po
  64 KB, stejný formát jako obrazy autora), zpět s ověřením, porovnání se souborem. Do PC přes USB disk nebo po
  konzoli (`tools/zrd.py`). Popis v [docs/funkce/zrd_bm.md](docs/funkce/zrd_bm.md).
- **Stažení a nahrání RAM disku na webu** (Disks & tape): emulovaný i fyzický, jako Intel HEX (stejný formát jako
  obrazy autora) nebo binárně. 4 MB jako HEX se stáhne za 11 s, nahraje za 19 s. HEX zapíše jen svoje bajty.
  V konzoli `ramdisk save|load|verify` se souborem na SD i pro emulovaný RAM disk.
  Popis v [docs/funkce/ramdisk_hex.md](docs/funkce/ramdisk_hex.md).

### DPI-1: paměť, bus master a přerušení

DPI-1 vidí i paměťové cykly a umí sběrnici převzít (/HOLD), proto má navíc:

- **Paměť SAPI z PC:** `tools/sapimem.py` (nebo `bus load`, `bus go`, `bus run` v konzoli) nahraje `.HEX`, `.COM` nebo
  binární soubor kamkoli do paměti a spustí ho přes **NMI**, i když SAPI zrovna něco dělá. `bus run PROGRAM.COM`
  spustí program CP/M ze SD karty, jako by ho uživatel napsal. `sapimem.py say "text"` napíše zprávu na horní řádek
  AND-1V. Výpis a zápis paměti `bus dump`/`peek`/`poke`, s přepnutými linkami MAP i do VRAM CGA-1V (`bus map`; `bus map …
  probe` pozná, jestli na adrese nějaká paměť odpovídá). **Na webu stránka Memory:** výpis hex a text s KOI-8 (RAM, obrazovka
  AND-1V, CGA-1V), zápis bajtu kliknutím, stažení 64 KB jako BIN nebo HEX, nahrání souboru a spuštění, **obraz
  AND-1V a CGA-1V** z videopaměti jako PNG
  ([docs/funkce/sapimem.md](docs/funkce/sapimem.md)).
- **Lehký debugger:** program SAPI se zastaví přes NMI (obsluha na chvíli v RAM 0066h–00D1h, obsah se vrátí),
  registry včetně alternativních se dají změnit, pak pokračuje. Na webu stránka Debug s disassemblerem
  (mnemoniky Zilog nebo Intel 8080), v konzoli `debug`, v MCP nástroj `debug`
  ([docs/funkce/debug.md](docs/funkce/debug.md)). **Body přerušení** (RST 30h, klik na řádek kódu, nejvýš 8)
  a **krokování** (Step, Over: dočasný bod tam, kam instrukce půjde). **Podmíněné body** (`A=03`, `(HL)<>FF`,
  každý n-tý průchod), **Over přes celou smyčku** (DJNZ, JR cc, JP cc dozadu) a **běh na adresu** (Run to).
- **Přerušení /INT0** (`bus int0`, IM 1, s vektorem i **IM 2**: DPI-1 dá vektor na sběrnici v cyklu INTA) a **NMI**
  přes /INT1 (`bus nmi`).
- **Okno paměti:** 16 KB paměti DPI na C000h–FFFFh po `OUT 63h,40h`, čtení i kód **bez čekacích taktů** (PIO + DMA,
  rezerva pro M1 asi 80 ns) ([docs/funkce/okno.md](docs/funkce/okno.md)).
- **Emulace karty RAM-1V:** DPI je celá paměť SAPI (64 KB s dírami pro AND-1V a CGA-1V podle MAP1/MAP2) a karta RAM-1V
  může být z rámu venku. CP/M, programy a testy paměti běží bez chyby. Tlačí ale hardware na hranu (rezerva 80 ns, I/O
  pomalejší), proto je volitelná (`bus ram1v on`) ([docs/funkce/ram1v.md](docs/funkce/ram1v.md)). **Pojistka:** když
  v rámu zůstane i karta RAM-1V (obě by budily sběrnici), DPI to pozná bus masterem, emulaci vypne a restartuje se;
  ve vaně na webu je pak RAM-1V červeně orámovaná.
- **Odposlech celé sběrnice:** `bus trace` zachytí cykly od zvolené adresy instrukce (M1, čtení, zápisy, I/O)
  i 32 cyklů před ní, `low` = program, který uletěl do 0008h–00FFh, a umí čekat až 120 s (tak se 23. 10. chytila
  vada karty RAM-1V); `bus cycles all` počítá cykly všech druhů.
- **Emulované porty bez čekacího taktu:** rozhodnutí „náš, nebo cizí port“ dělá PIO a DMA, takže cizí IN Z80 nebrzdí.

Rozdíly desek a stav po krocích: [docs/dpi1.md](docs/dpi1.md), časování a měření v [docs/mereni.md](docs/mereni.md).

### Tiskárna

- Co SAPI tiskne na LST: (ECMON zapisuje znaky na port 03h karty JPR), DPI odposlouchá a uloží: **každá tisková
  úloha je soubor** `/PRINT/LST-RRRRMMDD-HHMMSS.TXT` (UTF-8 z KOI-8čs2). Volitelně jde tisk zároveň **živě do PC**
  (`nc dpi.local 9100`, telnet nebo USB COM port). Fyzická karta JPR dál obsluhuje porty, DPI na ně neodpovídá.
  Bez tiskárny CP/M nečeká. Popis v [docs/funkce/tiskarna.md](docs/funkce/tiskarna.md).

### Web a telnet

Stránka v prohlížeči na `http://dpi.local/` (mDNS; `http://dpi/`, když router zná jména svých klientů, nebo IP
adresa). Jeden soubor bez knihoven a bez písem z internetu (188 KB, ve firmwaru 56 KB gzip), světlý i tmavý vzhled,
funguje i na telefonu. **Česky nebo anglicky:** podle jazyka prohlížeče, nebo tlačítkem CZ / EN vpravo nahoře
(výpisy firmwaru zůstávají anglicky jako v konzoli). Pohledy jsou výpisy příkazů konzole, které firmware posílá jako JSON, akce jsou příkazy
konzole: web, telnet i USB tak říkají vždy totéž. Popis, API a poučení z vývoje v
[docs/funkce/web.md](docs/funkce/web.md).

| Stránka | Co na ní je |
|---|---|
| **Overview** | SAPI (reset), DPI (verze, restart), čas z NTP, Wi-Fi se signálem, SD karta, USB; **rám SAPI** jako čelní panely karet: zdroj ZDR s tlačítkem RESET, fyzické karty z `[bench]`, DPI-1L a karty, které emuluje (klik otevře detail), vypnuté karty zašedlé (klik je zapne), u linek DSM-1 a DSP-1 port a rychlost, u kazety KAZ, VSYS na dlaždici DPI; vypnuté emulované karty jde přepínačem nad rámem skrýt; na panelu DPI-1 svítí LED D3 podle stavu |
| **Cards** | stav emulovaných karet, po přepnutí *expert* i registry a čítače; **Disable / Enable** karty (nastavení zůstane v `DPI.INI`); kdo je na sériových linkách (DCD) |
| **Memory** | jen DPI-1: paměť SAPI (RAM, obrazovka AND-1V, CGA-1V) jako hex a text (KOI-8), zápis bajtu kliknutím, stažení BIN/HEX, nahrání souboru (`.bin`, `.com`, Intel HEX) a spuštění; **obraz AND-1V a CGA-1V** z videopaměti, uložení jako PNG |
| **Disks & tape** | diskety PMD32-SD a RPD-1, kazeta DSM-1: vložit (výběr ze souborů na SD), vysunout, ochrana proti zápisu, zápis změn; **RAM disk** stáhnout a nahrát (Intel HEX nebo BIN, emulovaný i fyzický), záloha, porovnání, výsledek úlohy zeleně nebo červeně a oznámení, když doběhne |
| **Files** | **správce souborů na SD**: procházení složek, stažení a nahrání (tlačítko i přetažení myší, s průběhem), přejmenování, smazání, nová složka. Soubory, které má emulovaná karta otevřené, jsou označené *in use* |
| **Ports** | mapa všech 256 portů: emulované karty, fyzické karty, kolize |
| **Rack** | fyzické karty v rámu (`bench`), jestli opravdu odpovídají (`bench check`, tlačítko Check now) |
| **Network**, **SD card & USB** | Wi-Fi, síťová hra, SD karta, půjčení karty do PC |
| **Configuration** | hodnoty v použití, **editor `DPI.INI`** (stará verze zůstane jako `DPI.BAK`), celý log |
| **Console** | příkazová řádka v prohlížeči s barvami a historií |
| **Terminal** | **terminál na emulované sériové lince**, hlavně konzole CP/M na DSM-1V bez PuTTY: písmo AND-1V (jeho znakový generátor, čeština z KOI-8, historie kolečkem) nebo text, barva jako propojky AND-1V, šipky jako WordStar ([docs/funkce/terminal.md](docs/funkce/terminal.md)) |

<p align="center"><img src="docs/img/web_rack.png" alt="Rám SAPI na webu DPI-1" width="820"></p>
<p align="center"><sub>Rám podle skutečné sestavy autora (DPI-1, 2026-10-21): emulované karty s modrým rámečkem
(IDE-1 s PMD32-SD, DPP-1, DSM-1V, MFC-1A), vypnuté šedě (DISABLED, přepínač vpravo nahoře je skryje), fyzické karty
z <code>[bench]</code> vpravo, na panelu DPI-1 svítí LED D3 (Wi-Fi) a 3V3.</sub></p>

<p align="center"><img src="docs/img/web_cards.png" alt="Karty a linky" width="620"></p>

<p align="center">
  <img src="docs/img/web_files.png" alt="Správce souborů" width="410">
  <img src="docs/img/web_disks.png" alt="Diskety, kazeta a RAM disk" width="410">
</p>
<p align="center"><img src="docs/img/web_console.jpg" alt="Konzole v prohlížeči" width="620"></p>
<p align="center"><img src="docs/img/web_terminal.png" alt="Terminál CP/M v prohlížeči písmem AND-1V" width="620"></p>
<p align="center"><sub>Stránka Terminal: <code>DIR</code> v CP/M přes emulovanou DSM-1V, písmem AND-1V.</sub></p>

- **Soubory bezpečně:** nahrávaný soubor jde do dočasného souboru a na své jméno se přejmenuje až celý, takže
  přerušený přenos starý soubor nepoškodí. Existující soubor se přepíše jen po potvrzení. Obraz, který má emulovaná
  karta otevřený, nejde stáhnout, přepsat ani smazat. Nahrání asi 0,8–1 MB/s, stažení asi 0,9 MB/s.
- **Kontrola celého přenosu:** každé stažení i nahrání má CRC32 celého souboru, které spočítá DPI i prohlížeč.
  Při neshodě se stažený soubor neuloží a web to ohlásí červeně. Wi-Fi, TCP, řádky Intel HEX i bloky SD karty
  (CRC16) mají navíc vlastní kontroly ([docs/funkce/web.md](docs/funkce/web.md)).
- **FTP** (2026-11-18): `ftp://dpi.local/` pro Total Commander, Salamander, FileZillu i Průzkumník; heslo jako web,
  české názvy (UTF-8), pasivní i aktivní režim, nejvýš 2 relace, stejná pravidla jako web (`SECRET.INI` nikdy,
  obraz v použití ne, nahrávání přes dočasný soubor). Asi 660 KB/s ze DPI, 820 KB/s do DPI. `[ftp] port`
  ([docs/funkce/ftp.md](docs/funkce/ftp.md)).
- **Jméno v síti** `[web] name` v `DPI.INI` (výchozí `dpi`). Když jsou v síti dvě DPI-1L se stejným jménem, druhé
  si samo vezme `dpi-2`, `dpi-3` …, zapíše to do logu a ukáže na webu.
- **Telnet** `telnet dpi.local`: stejná konzole jako na USB, s nápovědou, Tabem, historií a barvami. Na konzoli
  i linkách SAPI je jeden klient; nový linku převezme (jako přepojený kabel) a mrtvé spojení uvolní TCP keepalive.
- **Linky SAPI přes Wi-Fi:** linka DSM-1 nebo DSP-1 může jít na USB COM port i na telnet zároveň
  (`backend=usb,telnet:2323`), s převodem češtiny KOI-8čs2 ↔ UTF-8 pro terminál (`charset=utf-8`). CP/M tak jde
  ovládat z PC bez USB kabelu, třeba z Tera Termu nebo PuTTY ([docs/karty/dsm1.md](docs/karty/dsm1.md)).
- **Problémy v `DPI.INI`** (kolize portů, chybné hodnoty) ukáže web červeným pruhem a konzole v `status`; editor
  na webu kontroluje porty už před uložením.
- **Zabezpečení:** volitelné heslo pro web i telnet (`[web] password` v `/DPI/SECRET.INI`). Každý dotaz na API
  musí mít hlavičku `X-DPI`, takže cizí stránka otevřená v prohlížeči nemůže DPI ovládat (CSRF). `SECRET.INI` web
  nikdy neukáže, nestáhne ani nezmění. HTTP je bez šifrování: na domácí síť, ne do internetu.
- **MCP server** `POST /mcp` pro AI asistenty (Claude Code): `claude mcp add --transport http dpi
  http://dpi.local/mcp --header "Authorization: Bearer <heslo>"`, nástroje pro stav, karty, log, soubory, obrazovku
  AND-1V, paměť SAPI, reset a konzoli ([docs/funkce/mcp.md](docs/funkce/mcp.md)). Nástroj **`cpm`** píše do CP/M
  a vrací její odpověď (konzole CP/M pro AI asistenta přes emulovanou DSM-1V).
- **Aktualizace firmwaru po síti** ([docs/funkce/aktualizace.md](docs/funkce/aktualizace.md)):
  - **Na webu** v dlaždici DPI tlačítko **Update firmware**: vybereš `.uf2` z PC, DPI ho zkontroluje (deska, UF2),
    zapíše do druhé poloviny flash a restartuje se do něj. Nový firmware, který nenaběhne, zavaděč RP2350 sám
    vymění zpět za starý. SAPI přitom běží dál; s dynamickou RAM nebo namapovanou RAM-1V stojí a pak se resetuje.
  - Jde to i z konzole (`dpi update`, soubor přes FTP) a z MCP (`firmware_update`).
  - **Nouzově ze SD karty**, bez sítě: soubor `/DPI/UPDATE/DPI-1L.UF2` (DPI-1: `DPI-1.UF2`) se zapíše při startu DPI,
    když se liší od běžícího firmwaru (jako `unicard.app` u Unicardu). Poslouží jednou: pak se přejmenuje na `.OLD`,
    takže později nic nepřepíše.
  - Kabelem je potřeba nahrát jen jednou, viz [Nahrání do Pico](#nahrání-do-pico).
- **Emulátor SAPIemu podle skutečného SAPI** (`tools/sapisync.py`, nástroj na PC):
  - `config` z `DPI.INI` a profilu rámu udělá sestavu SAPIemu se stejnými kartami a porty, na přání i s kopiemi
    vložených obrazů a obsahem fyzické ZRD-1V;
  - `run` pustí jeden program CP/M na železe i v emulátoru a ukáže obě obrazovky vedle sebe
    ([docs/funkce/sapisync.md](docs/funkce/sapisync.md)).
- **DPI-1: LED a tlačítko** ([docs/funkce/led_tlacitko.md](docs/funkce/led_tlacitko.md)): LED D3 ukazuje stav
  (`[bus] led`: svítí = Wi-Fi, bliká = připojuje se, rychle bliká = problém). Tlačítko BTN krátce = IP adresa na
  obrazovce AND-1V, dlouze (2 s) = SD karta do PC jako disk a zpět.

### Další

- **SD karta jako USB disk:** na pokyn z webu („Lend to the PC“), z konzole (`sd pc`) nebo ze SAPI
  (`DPI SDCARD PC`) se microSD na chvíli „půjčí“ do PC a pak vrátí stejnou cestou („Take the card back“, `sd sapi`,
  `DPI SDCARD SAPI`), **ne „Vysunout“ ve Windows**. Když PC v posledních 3 s zapisovalo, DPI kartu ještě nevrátí,
  ať Windows dopíšou soubor ([docs/funkce/usb.md](docs/funkce/usb.md)).
- **Konzole na USB** (virtuální COM port) ve stylu Cisco IOS: výzva `DPI>`, po `expert` `DPI#` s vývojářskými
  příkazy, nápověda (`help`, `?` při psaní), doplňování Tabem, historie, barvy. Stav DPI a SAPI, karty (emulované
  `cards`, fyzické v rámu `bench`), obrazy disků, RAM disk, Wi-Fi, čas, SD karta, restart DPI
  ([docs/funkce/konzole.md](docs/funkce/konzole.md)).
- **Konfigurace** v `/DPI/DPI.INI`, log v `/DPI/LOG.TXT`. Ze SAPI jde číst i měnit (GETCONFIG/SETCONFIG).
- **Paměť:** 497 KB z 512 KB RAM je statických (40 % cache RAM disku), halda má 15 KB. Mapu po funkcích
  vypíše `python tools/memmap.py`, volnou haldu za běhu `dpi` po `expert` ([docs/funkce/pamet.md](docs/funkce/pamet.md)).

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

## Co je potřeba

- Karta **DPI-1L** nebo **DPI-1** s Raspberry Pi Pico 2 W a microSD kartou (FAT32 nebo exFAT).
- **SAPI-1** se sběrnicí ARB-1C (propojka JP3 v poloze AEN) a procesorovou deskou, ověřeno s JPR-1V (Z80).
- Pro překlad: [Pico SDK](https://github.com/raspberrypi/pico-sdk) 2.3.1, ARM GCC 15.2 (`15_2_Rel1`), CMake, Ninja,
  picotool 2.3.1. Nejjednodušší je VS Code s rozšířením **Raspberry Pi Pico**, které všechno stáhne do
  `~/.pico-sdk`.
- Pro programy pod CP/M: [z88dk](https://github.com/z88dk/z88dk) (nightly; 2.4 mělo chyby). Pro testovací ROM:
  [pasmo](https://pasmo.speccy.org/) 0.5.3. Skripty v `tools/`: Python 3 s `pyserial`.

## Sestavení

```sh
git clone --recurse-submodules https://github.com/mlukasek/SAPI_DPI-firmware.git
cd SAPI_DPI-firmware/firmware
cmake -S . -B build -G Ninja
cmake --build build
```

Výsledek je `firmware/build/dpi.uf2` (a `dpi.elf`) pro **DPI-1L**. Pro **DPI-1** se překládá do vlastní složky:

```sh
cmake -S . -B build-dpi1 -G Ninja -DDPI_BOARD=DPI1
cmake --build build-dpi1
```

Vedle `dpi.uf2` a `dpi.elf` vznikne při každém překladu jejich kopie se jménem karty a verze, jako jsou soubory ve
vydání: `SAPI_DPI-1L_v0.5.4.uf2`, `SAPI_DPI-1_v0.5.4.uf2` (a `.elf`). Čisté jméno má jen překlad přesně na tagu
vydání `v<verze>` bez necommitnutých změn; jinak je ve jméně i commit a případně `-dirty`
(`SAPI_DPI-1L_v0.5.3-fd41cb9-dirty.uf2`), aby se zkušební překlad nedal splést s vydáním
(`firmware/release_name.cmake`).

Firmware pro jinou desku se při startu pozná podle odporů na kartě a sběrnice nechá být. Bez `--recurse-submodules` je potřeba dodatečně
`git submodule update --init` (knihovna FatFs v `lib/no-OS-FatFS`).

Nástroje z rozšíření VS Code jsou v `~/.pico-sdk`. Na příkazové řádce (Git Bash) je stačí přidat do `PATH`:

```sh
P=~/.pico-sdk
export PATH="$P/cmake/v4.3.4/bin:$P/ninja/v1.13.2:$P/toolchain/15_2_Rel1/bin:$PATH"
```

Ve VS Code stačí otevřít složku `firmware/`. Rozšíření Pico pozná `CMakeLists.txt` a nabídne Compile, Run (picotool)
a ladění přes Debug Probe (F5).

## Nahrání do Pico

Od verze 0.6.0 je flash rozdělená na **oddíly** (`firmware/partitions.json`):
- tabulka oddílů v prvních 8 KB;
- dva oddíly po 1,5 MB pro firmware (A a B): nový firmware jde vždy do toho, ve kterém zrovna neběží;
- 1 MB pro data.

Díky tomu jde firmware aktualizovat po síti. Kabelem se nahrává jen poprvé.

- **Běžně: po síti**, na webu tlačítko Update firmware ([docs/funkce/aktualizace.md](docs/funkce/aktualizace.md)).
- **Poprvé, kabelem** (nová karta, nebo karta s firmwarem 0.5.3 a starším):
  - **Debug Probe (SWD):** `python tools/probe_load.py dpi1l --pt` (DPI-1 a DPI-1S: `dpi1`). Zapíše tabulku
    oddílů a firmware dá do oddílu A.
  - **USB a BOOTSEL** (bez Debug Probe): podržet BOOTSEL, připojit USB a na disk `RP2350` přetáhnout napřed
    tabulku oddílů `SAPI_DPI_partitions.uf2` (vzniká při překladu, je ve vydání). Disk zůstane připojený, pak na něj
    přetáhnout firmware `.uf2`. Zavaděč ho zapíše do oddílu a spustí. SAPI musí být vypnuté: v zapnutém rámu
    Pico napájí sběrnice a BOOTSEL se čte jen při jeho zapnutí. Ověřeno na DPI-1 a DPI-1L ve Windows.
- **Při vývoji kabelem** (karta už oddíly má):
  - **Debug Probe:** `python tools/probe_load.py dpi1l` dá firmware do oddílu A. Soubor nouzové aktualizace
    `/DPI/UPDATE/<deska>.UF2`, pokud tam čeká, napřed přejmenuje na `.OLD`, jinak by ho DPI při startu zapsala.
  - **VS Code:** úloha Flash a F5 volají `probe_load.py --elf` (karta podle značky v obrazu, DPI se hledá jako
    `$DPI_HOST`, `dpi1.local` / `dpi1l.local`, pak `dpi.local`). Konfigurace s vlastním openocd píše ELF o 2000h
    výš, do oddílu A; soubor nouzové aktualizace tam přejmenuj sám.
  - **Nepoužívat `openocd … program dpi.elf` ani gdb `load`:** píšou od adresy 10000000h přes tabulku oddílů.
    Karta pak běží bez oddílů a `dpi update` odmítne, napraví to `probe_load.py --pt`.
  - **USB a BOOTSEL, nebo picotool** (`picotool load -x firmware/build/dpi.elf -f`, `python tools/load.py
    firmware`): s oddíly jde nový firmware vždy do oddílu, ve kterém zrovna neběží, a zavaděč ho spustí. Tabulka
    oddílů zůstane. `-f` restartuje běžící Pico do BOOTSEL. Když je na USB víc zařízení Raspberry Pi (třeba PicoROM
    nebo Debug Probe), přidat `--ser <sériové číslo Pico>`.
- UART z Debug Probe použít nejde, GP0/GP1 jsou datová sběrnice. Konzole je vždy na USB.

**Po nahrání firmwaru nebo restartu DPI je jistota reset SAPI** (na webu tlačítko RESET, v konzoli `sapi reset`).
DPI se snaží, aby to nebylo nutné: emulované karty si přes restart drží stav, který jim SAPI nastavilo (obvody
8255, adresu RAM disku, polohu hlav RPD-1, nastavení UARTů), a CP/M u výzvy obvykle běží dál. Záruka to ale
není: ztratí se rozdělaná operace (sektor, příkaz PMD32-SD, přenos), RAM disk nezapíše změny, které ještě neodešly
na SD kartu (nahrání firmwaru přijde bez varování), a program může spoléhat na stav, který karta nepředává.

## První spuštění

**Vzorová karta:** obsah `DPI_SD_DEMO-<verze>.zip` (příloha vydání, skládá ho `tools/make_demo_sd.py`,
[sd/README.md](sd/README.md)) zkopírujte do kořene karty: `DPI.INI` pro rám s ECMONem, fyzickým RAM diskem
a emulovanou DSM-1V, demo disk D: s hrami a dema (od 0.5.3 i síťový BomberNet), varianty pro jiné sestavy,
návod `README.TXT`.

1. Do DPI vložte microSD kartu (FAT32 nebo exFAT).
2. Firmware při startu vytvoří `/DPI/DPI.INI` s výchozími hodnotami a komentáři.
3. **Wi-Fi** (síť 2,4 GHz s heslem, WPA2). Nejjednodušší je konzole na USB:
   1. Pico připojte USB kabelem k PC a otevřete jeho COM port v terminálu (Tera Term, PuTTY; viz [Konzole](#konzole)).
   2. Napište `wifi add`. DPI do 10 s vypíše sítě v dosahu.
   3. Napište číslo sítě (skrytou zadejte jménem), pak heslo. Při psaní se ukazují jen hvězdičky.
   4. DPI síť uloží do `/DPI/SECRET.INI` a připojí se. `wifi` ukáže stav, IP adresu a uložené sítě.

   Další síť přidáte stejně, `wifi forget <jméno>` ji smaže. Jde to jen na konzoli na USB: po síti (telnet, web,
   MCP) DPI `SECRET.INI` nikdy nezapisuje. Když se nepřipojí, `wifi scan` ukáže sítě v dosahu a `config log` proč
   („access point not found“, „refused“ = špatné heslo).

   Ručně: soubor `/DPI/SECRET.INI` v PC. Kartu do čtečky, nebo ji DPI půjčí PC jako disk: v konzoli `sd pc`, na SAPI
   `DPI SDCARD PC`, na DPI-1 tlačítko 2 s; zpět `sd sapi`, `DPI SDCARD SAPI` nebo tlačítkem, ne „Vysunout“ ve Windows:

   ```ini
   [wifi]
   ssid=MojeSit
   password="heslo"
   ssid2=Chalupa           ; další sítě, nepovinné: ssid0 až ssid9
   password2="heslo2"
   ```

   Víc sítí: `ssid` bez čísla a `ssid0` až `ssid9`, každá se svým `password…` se stejným číslem, mezery
   v číslování nevadí. DPI je zkouší v tomto pořadí (napřed `ssid`, pak podle čísla) a zůstane u první, ke které se
   připojí. Po ztrátě spojení začne zase od první. Jen sítě 2,4 GHz s heslem (WPA2), heslo do uvozovek.

4. Do `DPI.INI` přidejte karty, které chcete emulovat, například:

   ```ini
   [card.dpp]              ; DPP-1 s PMD32-SD: v CP/M disky D: a E:
   type=DPP-1
   base=28h
   pmd_channel=2

   [pmd32]
   card=/PMD32             ; obrazy disket
   drive_a=1614.2MB
   drive_b=1618_1.8SD

   [card.zrd]              ; RAM disk
   type=ZRD-1V
   base=60h
   image=/RAMDISK/RD.BIN   ; vytvoří se (4 MB), když chybí

   [card.rtc]              ; hodiny
   type=ZRMD-1
   base=70h
   ```

   Všechny klíče jsou v [docs/funkce/konfigurace.md](docs/funkce/konfigurace.md) a u jednotlivých karet
   v [docs/karty/](docs/karty/).
5. Restartujte DPI a SAPI. `config log` v konzoli ukáže, co se zapnulo, problémy jsou i v `/DPI/LOG.TXT`.

## Konzole

Pico se na USB hlásí jako virtuální COM port (115200 Bd, na rychlosti nezáleží), druhý COM port je linka emulované
DSM-1. Terminál (Tera Term, PuTTY) nebo `python tools/dpi_console.py "příkaz" …`. Po připojení vypíše krátký
přehled. Výzva `DPI>` je běžný režim, po `expert` je `DPI#` a přibudou vývojářské příkazy. Nápověda `help`,
`help <příkaz>`, `?` při psaní, Tab doplňuje, šipky listují historií. Podrobně
[docs/funkce/konzole.md](docs/funkce/konzole.md).

| Příkaz | Co dělá |
|---|---|
| `status` | přehled: SAPI, čas, Wi-Fi, SD karta, karty |
| `cards`, `ports` | emulované karty a jejich stav (i vypnuté); mapa portů, i fyzické karty z `[bench]` |
| `card on\|off <karta>` | vypnout nebo zapnout emulovanou kartu, nastavení zůstane (`enable=` v `DPI.INI`) |
| `card list\|add\|remove` | karty, které DPI umí emulovat; přidat novou do `DPI.INI` (`card add DSM-1V 18`); odebrat se všemi klíči (záloha `DPI.BAK`) |
| `mem` | RAM: halda (nejvyšší bod, odmítnutí), co si vzaly karty, půjčené stránky, cache RAM disku, zásobníky |
| `bench [add\|remove\|check]` | fyzické karty v rámu: seznam, přidat (`bench add MPH-1V 50-57`, `bench add CGA-1V`), odebrat, ověřit, že jsou v rámu |
| `disk [list\|mount\|eject\|flush]` | disky PMD32-SD a diskety RPD-1: `disk mount pmd A CPM.PMD`, `disk eject rpd B` |
| `tape [load\|new\|eject\|rewind\|wp]` | kazeta DSM-1 |
| `ramdisk [flush\|save\|load\|verify\|stop]` | RAM disk: emulovaný (cache, zápis změn na SD); záloha, nahrání a porovnání se souborem na SD (`.bin`, `.hex`): fyzická ZRD-1V jako bus master, nebo emulovaný RAM disk na jejím portu |
| `time [sync\|set\|rtc]` | systémový čas, NTP, hodiny RTC |
| `wifi [scan\|connect]` | stav Wi-Fi, sítě v dosahu, nové připojení |
| `net` | síťová hra NET: relay, spojení, místnost, odeslané a neodeslané zprávy, počty příkazů A0–A9 |
| `sd [pc\|sapi]` | SD karta: chyby, hlášky ovladače; půjčit do PC jako USB disk, vrátit ([docs/funkce/sd.md](docs/funkce/sd.md)) |
| `config [file\|log]` | konfigurace, obsah `DPI.INI`, log |
| `sapi [reset]` | běží SAPI, reset přes /RTL |
| `dpi [restart]` | verze, doba běhu (po `expert` i hloubka zásobníků obou jader a volná halda); restart jen DPI (SAPI běží dál) |
| `usb` | oba COM porty (k čemu je druhý, např. DSM-1 10h), SD karta jako USB disk |
| `lines` | kdo je na sériových linkách (USB, telnet s adresou klienta) a kdo drží DCD |
| `printer [on\|off]` | tiskárna LST:: stav, úlohy v `/PRINT`, zapnout nebo vypnout zachytávání do restartu |
| `help`, `expert`, `user`, `color on\|off` | nápověda, vývojářské příkazy zapnout a vypnout, barvy |

Po `expert`:

| Příkaz | Co dělá |
|---|---|
| `repo <cmd> [p …]`, `repo dir\|list\|get\|put\|big\|in\|out\|fixture` | Repository API z konzole (testy) |
| `bus pins\|stats\|counters\|loop\|log\|in\|out` | piny sběrnice, porty za 1 s, čítače rámce, časy hlavní smyčky, zápisy na port BFh (`bus log port 03` jiný port), jeden cyklus bus masteru |
| `bus dump\|peek\|poke\|load\|go\|run\|nmi\|int0\|map\|say` | DPI-1: paměť SAPI jako bus master, spuštění programu přes NMI, přerušení /INT0, zpráva na AND-1V |
| `bus win\|ram1v\|trace\|cycles` | DPI-1: okno paměti, emulace RAM-1V, odposlech cyklů od adresy, počty cyklů |
| `debug [stop\|go\|step\|over\|to\|set\|break\|clear]` | DPI-1: lehký debugger, program SAPI zastavený přes NMI, registry, pokračování, kroky, body přerušení (i s podmínkou `if A=03`, `every n`), krok přes smyčku, běh na adresu ([docs/funkce/debug.md](docs/funkce/debug.md)) |
| `sd spi\|reinit\|test\|probe\|stress` | SD karta: takt SPI, zotavení, zkoušky |
| `usb`, `usb reconnect` | navíc čítače druhého COM portu (SOF, uspání, DTR, bajty), nové vyjmenování |
| `wifi drop <s>`, `net relay …`, `net get <host>` | zkouška ztráty Wi-Fi, jiná relay, HTTP GET přes TCP Repository |

`bus in <port> <nabití>` přečte port se sběrnicí nabitou na zvolenou hodnotu (prázdný port ji vrátí).

Výpisy mají jednotný vzhled: název karty s porty, pod ním popisek a hodnota. Po `expert` přibudou registry
a čítače. Stará jména (`pmd`, `rpd`, `zrd`, `bm`, `sdcard`, `ngame`, `rtl`, `rdir`, `zrdsave`, `bmin`, `pins` …) fungují dál, jen je
nápověda neukazuje.

## Struktura repozitáře

| Složka | Obsah |
|---|---|
| `firmware/` | hlavní program (`main.c`, příkazy konzole `commands.c`, API webu `web_api.c`, stránka `web/index.html`), sestavení (CMake), nastavení VS Code |
| `common/` | moduly: sběrnice (`dpi_bus`, `devio`, PIO), Repository API (`repo`, `repo_fs`), síť (`wifi`, `net`, `netgame`, `ntp`), karty (`cards`, `dpp1`, `pmd32`, `ide1`, `dsm1`, `dsp1`, `tape`, `ramdisk`, `rdhex`, `rtc72421`, `rtc1`, `rpd1`, `printer`), `config`, `usb`, `systime`, bus master `bm`, `zrd`, `zrdhw`, konzole `shell`, `telnet`, web server `web`, hloubka zásobníků `stackmon` |
| `lib/no-OS-FatFS/` | knihovna FatFs pro SD kartu (git submodul) |
| `cpm/` | `DPI.COM` pro CP/M (z88dk) |
| `sd/` | vzorová SD karta: `DPI.INI`, `README.TXT`, `CTIMNE.TXT`; skládá ji `tools/make_demo_sd.py` do `sd/out/` ([sd/README.md](sd/README.md)) |
| `tests/z80/` | testy emulace pro CP/M (z88dk) |
| `z80/` | testovací ROM pro oživení desky (pasmo, PicoROM) |
| `tools/` | skripty na PC (Python): nahrání, konzole, CP/M přes sériovou linku, XMODEM, kazety, Saleae |
| `docs/` | dokumentace: funkce, karty, rozbory, měření ([docs/README.md](docs/README.md)) |

### Nástroje na PC (`tools/`)

| Skript | Co dělá |
|---|---|
| `probe_load.py` | firmware přes Debug Probe do oddílu A (`--pt` napoprvé i s tabulkou oddílů, `--elf` pro VS Code); napřed `dpi keep` a přejmenování souboru nouzové aktualizace |
| `release.py`, `mkhex.py` | soubory vydání do `work/release/v<verze>/`: `.uf2` obou karet, tabulka oddílů, `DPI.COM`, `RAMTEST.COM`, `ZRDBENCH.COM` s `.HEX` (Intel HEX od 0100h), `SHA256SUMS.txt`; napřed kontrola, že verze všude souhlasí |
| `load.py` | před nahráním pošle DPI `dpi keep` (změny na SD, stav karet), nahraje firmware (picotool) a resetuje SAPI s konzolí CP/M na AND-1V nebo na sériové lince, `--boot N` zvolí systém v ECMONu |
| `web_proxy.py`, `web_i18n_check.mjs` | stránka z disku s `/api` přeposlaným do DPI (zkouška bez nahrání firmwaru); kontrola, co na české stránce zůstalo anglicky |
| `web_embed.py` | stránku webu zabalí do firmwaru (gzip, C pole; spouští CMake) |
| `gen_and1v_font.py` | generátor znaků AND-1V (ROM 32 KB ze SAPIemu) do stránky webu pro obraz obrazovky |
| `gen_memz80.py` | test paměti pro Z80 (`tests/z80/memz80.asm`) přeloží pro 8000h a 0100h do `firmware/memz80.h` |
| `gen_dbgstub.py` | obsluha NMI lehkého debuggeru (`tests/z80/dbgstub.asm`, 0066h) do `firmware/dbgstub.h` |
| `web_eval.mjs` | spustí JavaScript stránky webu v headless Chromu (Node): funkce stránky jde vyzkoušet bez klikání |
| `memmap.py` | mapa paměti z překladu: RAM a flash po funkcích a modulech, halda, největší buffery |
| `mdns_claim.py` | z PC se vydává za `<jméno>.local` (test, jak DPI řeší obsazené jméno) |
| `dpi_console.py` | pošle příkazy do konzole DPI a vypíše odpověď (sám přepne `expert`, `--user` ne) |
| `cpm_run.py`, `xmodem_send.py` | příkazy CP/M a přenos souborů XMODEMem přes sériovou linku SAPI; `--baud 115200`, `--pace` (psát po znacích a čekat na echo, CP/M při 115200 nestíhá celý řádek), `xmodem_send --rtscts` (řízení toku jen pro pakety). `load.py` má také `--baud` |
| `xmodem_tcp.py` | XMODEM přes TCP s emulovanou sériovou kartou (DSP-1, DSM-1): protistrana `DOPCP`/`DOCPMP` |
| `tape.py` | kazety DSM-1: nahrávka WAV ↔ `.DTP` |
| `net_peer.py` | druhý hráč NET na PC (test síťové hry) |
| `rom.py` | PicoROM: ECMON, monitor J. Bíby (`jb-rpd`) nebo testovací ROM do patice ROM na JPR-1V, pak reset SAPI přes /RTL |
| `logic_capture.py`, `*_timing.py` | záznam a vyhodnocení analyzátoru Saleae Logic |
| `gen_ramtest.py` | `tests/z80/RAMTEST.COM`: test paměti pod CP/M bez DPI ([docs/funkce/ramtest.md](docs/funkce/ramtest.md)) |
| `ramx.py` | důkladné testy RAM SAPI na Z80 v plné rychlosti přes web DPI-1 (`tests/z80/ramx.asm`; paměť SAPI se přepíše) |
| `power_on_capture.py` | zapnutí SAPI pod Saleae: power-on reset, /M1, WAIT od DPI, reset po startu (studený start i DPI na USB; najde zapnutí i v záznamu, který začal se zapnutým SAPI) |
| `zrd.py` | fyzická ZRD-1V ↔ PC po konzoli (`.bin`, `.hex`), porovnání obrazů |
| `sd_soak.py` | zátěž SD skutečnou prací: XMODEM na disk A: dokola, po každém kole stav SD |
| `repo_record.py` | referenční záznamy Repository API přes konzoli (pro SAPIemu) |
| `sdput.py` | soubor z PC na SD kartu: přes USB (karta se na chvíli půjčí do PC, i `/DPI/SECRET.INI`, obsah se nevypíše) nebo `--web` přes Wi-Fi |

## Plány

- **SD karta:** SanDisk Ultra 32 GB třikrát přestala za běhu odpovídat, vždy při zápisu (chyba FatFs 1), pomohlo jen
  vypnutí. CS karty je na DPI-1L trvale na zemi. Analyzátor vyloučil napájení (3V3 při zátěži nejníž 3,24 V) a při
  třetí poruše ukázal, že karta dostává takt i příkazy a nikdy nebudí MISO: zamrzlý řadič karty. Od 2026-10-17 je
  v DPI Patriot VX V30 16 GB, sleduje se, jestli se porucha vrátí ([docs/mereni.md](docs/mereni.md),
  [docs/funkce/sd.md](docs/funkce/sd.md)). Od 2026-10-20 DPI počítá, kolik se na kartu zapsalo (`sd`).
- **Druhý COM port USB** (linka DSM-1) „po hodinách bez dat“: nejspíš vyřešeno 2026-10-17. Znak z PC v DSM-1
  a DSP-1 po 35,8 minutách klidu na lince čekal až dalších 36 minut (čas příjmu porovnaný se znaménkem); opraveno.
- **mDNS** (2026-11-16): DPI-1L rev 1.1 v síti UniFi nepřijímala broadcast ani multicast (`dpi1l.local` nešlo,
  IP a `http://dpi1l/` ano), rev 1.2 ve stejné síti ano. Rozbor v [docs/mereni.md](docs/mereni.md).
- Nastavení pro sestavy s DRAM, kde procesor nesmí čekat dlouho (`[bus] dram`).
- Další karty podle [docs/emulace_karet.md](docs/emulace_karet.md): RKD-1 … (FDC-1 a MFC-1A ne: potřebují DMA).
  RMD-1 hotová a ověřená se všemi systémy, které ji používají (J. Bíba, R. Peřina, ELIS).
- Joystick z Bluetooth gamepadu (Xbox) jako registr JOY karty MPH-1V nebo vstup JPR-1S.
- Podrobný plán a otevřené otázky: [docs/plan_faze2.md](docs/plan_faze2.md).

## Historie vývoje

Firmware vznikl postupně, ve vývojových krocích `01_hello` až `21_rtc`. Každý krok byl samostatný projekt:
od blikání LED přes odposlech sběrnice, WAIT, bus master a Repository API až po emulaci karet. Kroky jsou v gitu
pod tagem **`kroky-01-21`** (`git checkout kroky-01-21`), měření z nich v [docs/mereni.md](docs/mereni.md).

### Verze

Verze jdou od nejstarší. U každé je nahoře tučně souhrn, pod ním podrobnosti podle data.

| Verze | Datum | Co přinesla |
|---|---|---|
| 0.1 | 2026-10-14 | vývojové kroky na DPI-1L: odposlech sběrnice, WAIT, bus master, Repository API, Wi-Fi, síť |
| 0.2 | 2026-10-15 | jeden firmware ve `firmware/`, emulované karty, web a telnet, tiskárna, RAM disk jako Intel HEX |
| **0.3.0** | 2026-10-18 | **karta DPI-1**: volba desky při překladu a kontrola při startu, porty v PIO + DMA bez čekacího taktu, bus master do celé paměti, NMI a `tools/sapimem.py`, /INT0, okno paměti a emulace RAM-1V. Pro obě karty: bus master ZRMD-1 po 512 B (znaky z terminálu se neztrácí), záloha RAM disku zkusí dlouhý WAIT Repository znovu, `bus poke` až 64 bajtů. Verze má tři čísla: REV `DPI-1 v0.3.0`, REVD dál `00 03 'D' deska` |
| **0.4.0** | 2026-10-20 | **souhrn** (podrobně v řádcích níže): `bench check` a `bench test` (skutečný test karet v rámu), PMD32-SD v přerušení časovače, RAM podle zapnutých karet a `card add/remove`, dva kusy karet, studený start, FDC-1 a MFC-1A s DMA (DPI-1), MCP server pro Claude Code, paměť SAPI a obrazovky na webu (DPI-1), lehký debugger s body přerušení a krokováním (DPI-1), web česky i anglicky, RAM disk na SD z kopie a nejpozději 4 s po změně, cache „nezměněné napřed“, ověřené systémy ZPS-4 s RMD-1. Na DPI-1 ověřeno postupně (řádky níže), regrese na DPI-1L prošla celá. REV `DPI-1L v0.4.0` / `DPI-1 v0.4.0`, REVD `00 04 44 deska` |
| 0.4.0 | 2026-10-18 | **`bench check`**: jsou fyzické karty z `[bench]` opravdu v rámu? (čtení s nabitou sběrnicí, podpisy karet; fajfky ✓ ✗ ? pod kartami v rámu na webu a na stránce Rack; na DPI-1 i paměťové karty RAM-1V, AND-1V, CGA-1V), `bus in <port> <nabití>`, `bus map … probe` |
| 0.4.0 | 2026-10-19 | **PMD32-SD v přerušení časovače**: výměna bajtů se Z80 už nečeká na hlavní smyčku, práce se SD až po potvrzení příkazu. Při souběhu s prací DPI na SD (`bench check`, `ramdisk save`, web) už žádné „R/W err!“ v CP/M, nanejvýš zpomalení. **Vektor IM 2** v cyklu INTA (`bus int0 <n> <vektor>`, DPI-1). DPI-1: halda zase ~5 KB (`bench check` bez statických polí), `config` hlásí nečitelný SECRET.INI. DPI-1L: sniffer bez falešného přetečení při startu. Noční zátěžový test DPI-1 7,5 h bez chyby DPI (`docs/mereni.md`). Bus master: když Z80 čeká ve WAIT na DPI, příkazy konzole a `bench check` to obslouží a zkusí znovu (žádné „no /HLDA“); relace počká, než Z80 dobere vložené znaky z DSM-1V, a během přenosu XMODEM (DOCPM10, DOPC10, Z80 přepíná RTS) DPI se sběrnicí počká na jeho konec (ověřeno i při 115200 Bd) |
| 0.4.0 | 2026-10-19 | **RAM podle karet:** halda pevně 32 KB (dřív zbytek, ~13 KB na DPI-1) s hlídáním, nad ní pool stránek: zapnuté karty si berou jen to, co potřebují (RPD-1, linky TCP, okno, RAM-1V), práce na chvíli si půjčuje (záloha ZRMD-1, `sd stress`), zbytek je cache RAM disku (DPI-1 164 KB). Přepis `DPI.INI` po řádcích, bez limitu 4 KB. **`card add`, `card remove`, `card list`**, na webu Add a card a Remove (vypnutá karta v rámu zašedlá, odebraná zmizí), `mem`. **Dva kusy** DPP-1, IDE-1, DSM-1/DSM-1V, ZRD-1V/ZRMD-1 a RMD-1 (`[card.dpp.2]`, `card add` najde volnou bázi). **Studený start:** DPI zapnutá spolu se SAPI drží Z80 ve WAIT, dokud karty neběží (asi 1,2 s), pak SAPI jednou resetuje (`dpi restart cold` to vyzkouší); nahrání firmwaru ani `dpi restart` SAPI nezastaví. Ověřeno skutečným zapnutím: WAIT 70 ms po náběhu, dřív než skončí power-on reset SAPI (289 ms). **Menu ECMONu po zapnutí** (jen DPI-1, `[bus] ecmon_menu`): podpis AA 55 00 na F792h přežíval krátké vypnutí a ECMON zaváděl rozpadlou volbu z 003Bh. DPI ho po zapnutí SAPI smaže bus masterem, i když je napájená z USB (pozná zapnutí, drží WAIT do konce resetu). **FDC-1 a MFC-1A** (jen DPI-1): 8272 + DMA 8257, DMA bus masterem, ECMON FDC8 a MFC8 (oprava RET v ZRMD-1), PIP, FORM6, boot z diskety s monitory J. Bíby v PicoROM (`rom.py jb-fdc`, `jb-mfc`) |
| 0.4.0 | 2026-10-20 | **`bench test`** (DPI-1): skutečný test karet v rámu bus masterem, Z80 v HALT přes NMI, paměti RAM-1V, AND-1V, CGA-1V (s obrázkem a otázkou), ZRMD-1 se zálohou a nahráním zpět, MPH-1V (82C54, YM3812, tón, joystick), DSM-1V (vysílání, smyčka), klávesnice; na webu Rack s otázkami Yes/No ([docs/funkce/benchtest.md](docs/funkce/benchtest.md)). **Diskety FDC-1 a MFC-1A na webu** (Disks & tape). **Oprava zámku mezi jádry** (livelock po 35 min nočního testu, nalezen přes SWD) |
| 0.4.0 | 2026-10-20 | **MCP server** `POST /mcp`: Claude Code ovládá DPI přímo přes Wi-Fi, 18 nástrojů (stav, karty, log, soubory, obrazovka AND-1V, paměť SAPI, reset, restart, konzole), heslo `[web] password` ([docs/funkce/mcp.md](docs/funkce/mcp.md)) |
| 0.4.0 | 2026-10-20 | **`bench test` ověřený s Martinem na všech kartách v rámu**: RAM-1V, AND-1V, CGA-1V, ZRMD-1 (data po testu beze změny, porovnáno se zálohou), MPH-1V, DSM-1V se smyčkou, klávesnice JPR-1V; AND-1V obrazec s čísly po obvodu, CGA-1V monoskop, MPH-1V melodie. **RAM disk:** blok jde na SD z kopie (při Prince of Persia karta odmítala bloky kvůli CRC: ovladač počítal CRC z bufferu, do kterého Z80 dál psal; teď 0 chyb za hodinu), změněný blok na SD nejpozději `write_delay_ms` (4 s) po první změně, počítadlo zápisů na kartu (`sd`, `/DPI/SDWEAR.TXT`). Superkapacitor ZRMD-1 udržel data i hodiny 9,7 h bez napájení ([docs/mereni.md](docs/mereni.md)). |
| 0.4.0 | 2026-10-20 | **Paměť SAPI na webu** (stránka Memory, DPI-1): výpis hex a text s KOI-8, zápis bajtu kliknutím, stažení BIN/HEX, nahrání `.bin`/`.com`/HEX a spuštění, `bus dump`; **obraz AND-1V a CGA-1V** z videopaměti a uložení PNG (font karty ve stránce; u CGA-1V paleta volbou, COLMASK a CONFIG ze SRAM pod registry). **Bench test:** po 4 průchodech **March C-** a totéž **na Z80 v plné rychlosti** (`tests/z80/memz80.asm`; RAM-1V, AND-1V, CGA-1V). **Cache RAM disku** vyhazuje napřed nezměněné bloky (při zátěži jako PoP o 67 % méně zápisů na SD). Diskety MFC-1A na webu ověřené z CP/M. MCP server připojený v Claude Code (`dpi1`). |
| 0.4.0 | 2026-10-20 | **Lehký debugger, etapa 1** (DPI-1): `debug stop`, `go`, `set` (NMI, obsluha v půjčené RAM 0066h–00D1h, registry včetně alternativních, I, R, IFF2), stránka Debug s disassemblerem Z80 (Zilog / Intel 8080), `/api/v1/debug`, MCP `debug` ([docs/funkce/debug.md](docs/funkce/debug.md)) |
| 0.4.0 | 2026-10-20 | **Lehký debugger, etapa 2** (DPI-1): body přerušení `debug break`/`clear` (RST 30h, na 0030h–0037h smyčka, DPI ji hlídá každých 10 ms), `debug step` a `over` (dočasný bod tam, kam instrukce půjde, `firmware/z80next.c`), pokračování z bodu, po resetu SAPI vrátí své bajty; na webu Step, Over a klik na řádek kódu ([docs/funkce/debug.md](docs/funkce/debug.md)) |
| 0.4.0 | 2026-10-20 | **Web česky i anglicky**: automaticky podle prohlížeče nebo tlačítkem CZ / EN; česky celé GUI, výpisy firmwaru anglicky jako v konzoli ([docs/funkce/web.md](docs/funkce/web.md), „Jazyk“) |
| 0.4.0 | 2026-10-20 | **Systémy ZPS-4 s emulovanou RMD-1** ověřené s Martinem na JPR-1V s PicoROM: CP/M 2.2/P R. Peřiny z RPD-1 (MOR62Z) i z FDC-1 (MOR62ZF) a ELIS v7.01 z RPD-1; zavedení, inicializace RAM disku, `SAVE`, `PIP` (kopie z diskety shodná). **Konzole na seriové lince:** MOR62Z ji při startu s připojeným PC (/DCD na DSM-1) přepne na linku, MOR62ZF a ELIS ne ([docs/karty/rmd1.md](docs/karty/rmd1.md)) |
| 0.4.0 | 2026-10-20 | **Regrese DPI-1L** s firmwarem po 0.3.0: bus master ZRMD-1, data přes všechny disky, PMD32-SD souběžně se zálohou (bez „R/W err!“), RPD-1, RMD-1 1 MB, DSP-1, tiskárna, 10× reset, 2× nahrání za běhu, web, MCP a studený start (WAIT 1,2 s, pak reset): vše prošlo ([docs/mereni.md](docs/mereni.md)) |
| **0.4.1** | 2026-10-22 | **souhrn** (podrobně v řádcích níže): **oprava zaseknutí CP/M v přístupu na D: 71,6 min po resetu SAPI** (přetečení času, reset emulovaných karet) a po jednom chybném vzorku monitoru, terminál CP/M na webu a MCP `cpm`, telnet převezme nový klient a keepalive, DPI-1: rychlejší emulovaný RAM disk, pojistka emulace RAM-1V, LED D3 a tlačítko BTN, záznam událostí monitoru (`bus monitor`), web: rám s přepínačem vypnutých karet. Regrese DPI-1L prošla, DPI-1 noční test linek. REV `DPI-1L v0.4.1` / `DPI-1 v0.4.1`, REVD beze změny (`00 04 44 deska`) |
| 0.4.1 | 2026-10-21 | **DPI-1: rychlejší emulovaný RAM disk.** Čekání na naše porty prodlužovala délka kódu jádra 1, ne sběrnice (~440 taktů na `IN`, měřeno čítačem cyklů a na Saleae). Rychlá cesta jádra 1 pro běžný případ, blok v cache bez hledání, nový příznak `DEVIO_WRITE_ORDER` (zápis na RAM disk: Z80 jede dál hned po přečtení bajtu, obsluha potom). `INIR` z emulované ZRD-1V 27,9 → 25,6 T na bajt, `OTIR` 29,0 → 24,9 T (DPI-1L 24,0, fyzická karta 21,1 / 21,2); data ověřená zápisem i součty celých 4 MB proti PC ([docs/mereni.md](docs/mereni.md), [docs/devio.md](docs/devio.md)). Na DPI-1 i `bench test` s 0.4.0 na všech kartách v rámu a `ZRDBENCH` |
| 0.4.1 | 2026-10-21 | **Pojistka emulace RAM-1V** (DPI-1): `bus ram1v on` ji odmítne, když v 0000h–BFFFh odpovídá karta; s emulací zapnutou to DPI zkusí 1 s po náběhu SAPI a při nálezu karty emulaci vypne (`[card.ram1v] stopped=`) a restartuje se. Ve vaně na webu je **emulovaná RAM-1V** vidět, po zásahu pojistky šedá s nápisem KARTA V RÁMU a červeným rámečkem; řádek RAM-1V i v `status` a `cards`. **Emulovaná DSM-1V** se ve vaně kreslí jako DSM-1V (dřív jako DSM-1). Ověřeno: virtuální DSM-1V přes telnet (boot CP/M i výpisy), emulace RAM-1V s novým kódem (`RAMT`, `MEMIO` 0 rozdílů, NMI, `bus run`, rezerva M1 ~90 ns), cizí `OUT` na DPI-1 čeká ~1 µs ([docs/mereni.md](docs/mereni.md)) |
| 0.4.1 | 2026-10-21 | **Terminál CP/M na webu a MCP `cpm`**: DPI je sama terminálem na emulované sériové lince (stránka Terminal, písmo AND-1V nebo text, barva; `/api/v1/term`), nástroj MCP `cpm` napíše příkaz do CP/M a vrátí odpověď (odložená odpověď webu, kruh 4 KB půjčený z poolu jen při použití) ([docs/funkce/terminal.md](docs/funkce/terminal.md)) |
| 0.4.1 | 2026-10-21 | **DPI-1: LED D3 a tlačítko BTN** (`[bus] led`, krátký stisk IP adresa na AND-1V, dlouhý SD karta do PC a zpět; tlačítko čte U6 z monitoru, Z80 nečeká), zprávy DPI na obrazovku SAPI (`notice`, připraveno na další karty). **Web:** přepínač vypnutých karet nad rámem, kolečko myši rámem nehýbe, vysvětlivky podle vzhledu karet |
| 0.4.1 | 2026-10-21 | **Oprava: CP/M se občas zasekla v přístupu na D: (PMD32-SD).** Monitor sběrnice po jednom chybném vzorku ohlásil „SAPI neběží“, hlavní smyčka resetovala karty a 8255 DPP-1 spadl do módu 0. Monitor teď věří až 3 ms v řadě, události zapisuje (`bus monitor`, `LOG.TXT`); jedna delší událost (17:56) se ještě sleduje ([docs/mereni.md](docs/mereni.md)). **Telnet:** nové spojení převezme linku, TCP keepalive uvolní mrtvé (mrtvé spojení drželo linku 16 min). Měření zápisu RAM disku na SD (`ramdisk`, `bus loop` s časem maxima) |
| 0.4.1 | 2026-10-21 | **Regrese DPI-1L** s firmwarem z 21. 10.: bus master ZRMD-1, 40 KB přes A:, B:, C:, E: i v souběhu se zálohou, XMODEM přes emulovanou DSM-1V a DSP-1, tiskárna, RMD-1 (`RMDT`), terminál, MCP `cpm`, převzetí telnetu, 10× reset, nahrání za běhu CP/M: vše v pořádku ([docs/mereni.md](docs/mereni.md)) |
| 0.4.1 | 2026-10-22 | **Oprava: CP/M se zasekla v přístupu na D: vždy 71,6 min po resetu SAPI.** `dpi_bus_sapi_running()` počítalo 32bitový rozdíl `time_us_32()`; po 2^32 µs na 200 ms hlásilo „SAPI neběží“ a hlavní smyčka resetovala emulované karty (8255 PMD32-SD do módu 0). Teď příznak v obsluze monitoru (DPI-1 i DPI-1L). Chyba je i ve vydání 0.4.0 ([docs/mereni.md](docs/mereni.md)) |
| **0.4.2** | 2026-10-22 | **souhrn** (podrobně v řádcích níže): **vzorová SD karta** pro obě desky (`DPI_SD_DEMO-0.4.2.zip` ve vydání: výchozí `DPI.INI` a varianty A–F, demo disk D: s hrami a dema, RAM disky v Intel HEX s Bad Apple!!, monitory v `/ROM`, média SAPIemu; ověřená na DPI-1 i DPI-1L), web odolnější proti špatné Wi-Fi (tiché opakování GET, dřívější uvolnění slotů), DPI-1: reset s namapovaným oknem C000h resetuje emulované karty. REV `DPI-1L v0.4.2` / `DPI-1 v0.4.2`, REVD beze změny |
| 0.4.2 | 2026-10-22 | **Web odolnější proti špatné Wi-Fi:** stránka se při chybě sítě nebo 503 tiše zeptá znovu (jen GET, po 0,3 s a 1 s), stav jen jednou naráz; server uvolní slot nepřišlého požadavku po 5 s a při plných slotech ustoupí nejstarší mlčící spojení ([docs/funkce/web.md](docs/funkce/web.md)) |
| 0.4.2 | 2026-10-22 | DPI-1: **reset SAPI s namapovaným oknem C000h** resetuje emulované karty jako každý jiný reset (dřív zůstaly, jak byly; [docs/funkce/okno.md](docs/funkce/okno.md)) |
| 0.4.2 | 2026-10-22 | **Vzorová SD karta** (`sd/`, `tools/make_demo_sd.py`): výchozí `DPI.INI` (ECMON pro DPP-1, fyzický RAM disk, emulovaná DSM-1V) a varianty B–F, demo disk `DEMO.2MB` (D:) s `DPI.COM`, hrami a dema, E: 8" disk s nástroji, RAM disky `HRY.HEX` (s Bad Apple!!) a `CPM.HEX` v Intel HEX, monitory v `/ROM`, média SAPIemu; **všechny varianty A–F ověřené na DPI-1** s Martinem (hry, Bad Apple, PoP; [sd/README.md](sd/README.md)) |
| **0.4.3** | 2026-10-24 | **souhrn** (podrobně v řádcích níže): **`RAMTEST.COM`** (test RAM pod CP/M bez DPI, režim smyčky `L` najde i vadu, kterou testy March nenajdou) a `RAMX` přes web DPI-1, DPI-1: **fyzická karta na portech emulované karty** se pozná při startu SAPI (emulovaná se ztlumí, na webu červeně), **debugger etapa 3** (podmíněné body, `every`, Over přes smyčku, `debug to`), `bus run` a debugger odolné proti dvojitému NMI, `bus trace` se spouštěčem `low` a čekáním až 120 s, hodiny 72421 v `bench check` s příznaky STOP a TEST. REV `DPI-1L v0.4.3` / `DPI-1 v0.4.3`, REVD beze změny |
| 0.4.3 | 2026-10-23 | `bus trace <addr\|any\|low> [n] [s]`: čekání až 120 s a spouštěč `low` (čtení instrukce z 0008h–00FFh); s ním chycena vada karty RAM-1V (čtení 049Ch občas D3 = 1, [docs/mereni.md](docs/mereni.md)) |
| 0.4.3 | 2026-10-23 | **Lehký debugger, etapa 3** (DPI-1): podmíněné body `debug break <adr> if A=03 every 5` (registr, `(HL)`/`(IX)`/`(IY)`/`(adresa)`, porovnání hex; neplatná podmínka = program hned pokračuje, ~10 ms na průchod), `over` přes celou smyčku (DJNZ, JR cc, JP cc dozadu), `debug to <adr>`; web pole podmínky a Run to, MCP `to`, `cond`, `every`. **Odolnost proti dvojitému NMI:** /INT1 dole až do zastavení obsluhy, pak `RETN` na 0066h a `EI` podle IFF2 před návratem (jednou se NMI vzalo dvakrát a debugger ukazoval nesmysly) ([docs/funkce/debug.md](docs/funkce/debug.md)) |
| 0.4.3 | 2026-10-23 | **`bus run` odolný proti dvojitému NMI:** můstek pod CCP (46 B) čeká, DPI drží /INT1 dole, dá na 0066h RETN, pustí /INT1 a pak můstek pustí; přerušení CCP zachová (`LD A,I`, EI podle něj). Dřív by druhé NMI po vrácení FCB 1 skočilo do dat FCB ([docs/funkce/sapimem.md](docs/funkce/sapimem.md)) |
| 0.4.3 | 2026-10-24 | **Testy RAM:** `RAMX` (`tools/ramx.py`, na Z80 přes web DPI-1: March C-, LFSR, kladivo, běh náhodného kódu přes celou paměť) a **`RAMTEST.COM`** pro kohokoli pod CP/M bez DPI (běžný režim, hloubkový `H`, režim smyčky `L`, rozsah, tečky, past `RST 38h`; [docs/funkce/ramtest.md](docs/funkce/ramtest.md)); vada čipu RAM-1V objasněná ([docs/mereni.md](docs/mereni.md)) |
| 0.4.3 | 2026-10-24 | DPI-1: **fyzická karta na portech emulované karty** (i mimo `[bench]`) se pozná hned po startu SAPI a v `bench check`; emulovaná karta pak neodpovídá na čtení, problém na webu a ve vaně červeně, bez fyzické karty se při dalším startu vrátí sama ([docs/konfigurace.md](docs/konfigurace.md)). Hodiny 72421 ZRMD-1 v `bench check` s příznaky STOP a TEST |
| **0.5.0** | 2026-10-25 | **souhrn** (podrobně v řádcích níže): **zásobník jádra 0 v hlavní SRAM** (16 KB místo 6 KB ve scratch, MSPLIM na obou jádrech; pod plnou zátěží šel na 5176 B ze 6 KB), příkaz **`bus perf`** (kolize v bankách SRAM), **`DPI.COM` 7–8× rychlejší** (bloky `INIR`/`OTIR`, z88dk-nightly), vzorová SD karta znovu (`DPI_SD_DEMO-0.5.0.zip`, nový `DPI.COM` v obrazech). REV `DPI-1L v0.5.0` / `DPI-1 v0.5.0`, **REVD 00 05** |
| 0.5.0 | 2026-10-25 | **`DPI.COM` 7–8× rychlejší:** GET a PUT v blocích po 128 B (`INIR`/`OTIR`), 40 KB na A: za ~3 s místo ~37 s, na B: ~4 s, na D: ~9 s (dřív ~1 KB/s na kterýkoli disk); DPI samo dá přes 30 KB/s ([cpm/README.md](cpm/README.md)) |
| 0.5.0 | 2026-10-25 | **Zásobník jádra 0 v hlavní SRAM** (horních 16 KB místo 6 KB ve scratch, MSPLIM na obou jádrech; pod plnou zátěží šel na 5176 B ze 6 KB) a příkaz `bus perf` (kolize v bankách SRAM); okno C000h dál bez čekacích taktů ([docs/funkce/pamet.md](docs/funkce/pamet.md)) |
| **0.5.1** | 2026-10-26 | **souhrn** (podrobně v řádcích níže): **oprava `bus stats` a `bus cycles`** (emulovaný RAM disk dostával FFh od hlídače), **DPI-1 pozná fyzický RAM disk** na portech emulovaného (256 čtení 60h) a ztlumený nezapisuje data. REV `DPI-1L v0.5.1` / `DPI-1 v0.5.1`, REVD 00 05 beze změny |
| 0.5.1 | 2026-10-26 | **Oprava: `bus stats` a `bus cycles`** držely hlavní smyčku 1 s bez obsluhy karet, blok emulovaného RAM disku mimo cache pak dostal FFh od hlídače (noc 25./26. 10.: 1375×). Teď obsluhují karty jako hlavní smyčka; den s PoP z emulované ZRD-1V 8 h bez zaseknutí, hlídač 0× ([docs/mereni.md](docs/mereni.md)) |
| 0.5.1 | 2026-10-26 | **DPI-1 pozná fyzický RAM disk** (ZRD-1V, ZRMD-1) na portech emulovaného: 60h čte 256krát, adresa se zalamuje po 256 B a skončí, kde byla; ztlumený RAM disk nezapisuje data fyzické karty do obrazu. Kontroly po startu SAPI drží Z80 ~0,65 ms, s emulovaným RAM diskem ~1,4 ms ([docs/konfigurace.md](docs/konfigurace.md)) |
| **0.5.2** | 2026-10-27 | **souhrn** (podrobně v řádcích níže): **brána při startu SAPI** (po zapnutí a studeném startu Z80 čeká ve WAIT, DPI zkontroluje emulované karty proti rámu a ztlumí, pak první instrukce; i na DPI-1L), **jádro 0 nestojí v čekání** (latch U9, obsluha karet v čekání příkazů a webu), oprava časového razítka (`gate_ok` po resetech). REV `DPI-1L v0.5.2` / `DPI-1 v0.5.2`, REVD 00 05 beze změny |
| 0.5.2 | 2026-10-26/27 | **Brána při startu SAPI (obě desky):** po zapnutí i při studeném startu drží DPI Z80 ve WAIT v prvním M1, 10 ms po konci power-on resetu /HOLD a puštění WAIT (/HLDA za ~1 µs), kontrola emulovaných karet proti rámu a ztlumení v jedné relaci (~0,15 ms), na DPI-1 i smazání podpisu ECMONu; teprve pak první instrukce. Zapnutí s DPI na USB: Z80 čeká 300 ms (bez brány 289 ms). Kontrola emulovaných karet nově i na DPI-1L. Po resetu se nedrží (ztlumení reset přežije), přes `dpi restart` ztlumení přetrvá (teplý stav). Zapnutí i podle /RES ≥ 150 ms. Příkazy `bus holdtest`, `dpi boot` (časy startu firmwaru) ([docs/plan.md](docs/plan.md) 9f, [docs/mereni.md](docs/mereni.md)) |
| 0.5.2 | 2026-10-27 | **Oprava: DPI-1L po každém druhém resetu nekontrolovala emulované karty.** Čas zastavení SAPI se ukládal jako `now \| 1u`, při sudé ms o 1 ms napřed; rozdíl přetekl a příznak brány (`gate_ok`) se hned smazal, nepřenesl se ani přes `dpi restart`. Totéž ještě u `ok_since_us` (DPI-1L) a `busy_since` (ZRMD-1). Zkoušky DPI-1L s Martinem: zapnutí s USB (WAIT 301 ms, brána 118 µs), studený start, RESET, 10× `sapi reset`, ztlumení přes `dpi restart`, test funkcí 72/75 (3 záměrně), regrese CP/M a XMODEM ([docs/mereni.md](docs/mereni.md)) |
| 0.5.2 | 2026-10-27 | **Jádro 0 nestojí v čekání:** kontrola kódu agenty (kde jádro 0 stojí přes 50 ms, zatímco Z80 může čekat): na DPI-1 se zápis do latche U9 při čekajícím Z80 točil až 100 ms (`bm_begin` ~202 ms, LED), teď jedním pokusem a s obsluhou Z80; čekání příkazů (NET, `net get`, `bus int0`, `wifi scan`, debugger) a webu obsluhují karty; odpověď hlídače FFh se zapíše do `LOG.TXT` ([docs/mereni.md](docs/mereni.md)) |
| **0.5.3** | 2026-10-28 | **souhrn** (podrobně v řádcích níže): **XMODEM s Tera Termem přes telnet** (DPI pozná přenos a do PC pouští jen protokol), **nastavení linek DSM-1V a DSP-1 za běhu** (rychlost, UTF-8 / binary, XMODEM; konzole `lines set` a web), hlídač při zapnutí a vypnutí SAPI se nepočítá jako chyba, opravy časových razítek (RTC-1, `bench check`, USB, RPD-1, RAM disk), `DPI DIR` bez skrytých položek, **nová vzorová SD karta** (`DPI_SD_DEMO-0.5.3.zip`: `xmodem=1`, BomberNet 0.3.0). REV `DPI-1 v0.5.3` / `DPI-1L v0.5.3`, REVD 00 05 beze změny |
| 0.5.3 | 2026-10-28 | **XMODEM s Tera Termem přes telnet:** DPI pozná přenos XMODEM (hlavička paketu nebo NAK od SAPI), na jeho dobu vypne převod a do PC pouští jen protokol; konec paketu pozná podle kontrolního bajtu. Texty programů J. Bíby mezi pakety by Tera Termu zahodily pakety a „C“ z „Cekam“ ho přepnulo na CRC (zjištěno prostředníkem mezi Tera Termem a DPI, ověřeno s autorem na 9600 i 115200 Bd, UTF-8 i binary). Klíč `xmodem=1`; u DOCPM10 pustit odeslání v PC až po „Cekam paket #01“ ([docs/karty/dsm1.md](docs/karty/dsm1.md)) |
| 0.5.3 | 2026-10-28 | **Nastavení linek DSM-1V za běhu:** rychlost, UTF-8 / binary a rozpoznávání XMODEMu každé linky (`lines set <port> baud\|charset\|xmodem`, web na stránce „Emulované karty“, dřív Cards), platí hned a zapíše se do `DPI.INI`; na panelu emulované DSM-1V v rámu místo K3/K2 port, rychlost a převod. Rychlost z konzole a webu do 460800 Bd jako skutečná karta, v `DPI.INI` ručně do 921600; CP/M přes BDOS stihne ~1,8 KB/s při jakékoli rychlosti ([docs/mereni.md](docs/mereni.md)). Bez klíčů jako skutečná karta (bez převodu i rozpoznávání) |
| 0.5.3 | 2026-10-28 | **DSP-1 jako DSM-1V:** rychlost (SA3 / SA4: 9600 až 200 Bd), UTF-8 / binary a rozpoznávání XMODEMu obou linek za běhu (`lines set`, web, panel v rámu), bez RAM navíc; ověřeno s DOPCP a DOCPMP tam i zpět ([docs/karty/dsp1.md](docs/karty/dsp1.md)) |
| 0.5.3 | 2026-10-28 | **Hlídač při zapnutí a vypnutí SAPI:** zákmit na rampě napájení nechal PIO DPI-1 s cyklem, na který jádro 1 neodpoví; hlídač ho uvolní jako dřív, ale když je SAPI vypnuté nebo držené po zapnutí, počítá se zvlášť (`bus counters`: „while SAPI was off or held at power-on“) a nezapíše se do logu; ke skutečné odpovědi hlídače se do `LOG.TXT` zapíše poslední slovo cyklu a stav PIO. Ověřeno vypnutím a zapnutím: 2 odpovědi jen v novém počítadle ([docs/plan.md](docs/plan.md) 12.4) |
| 0.5.3 | 2026-10-28 | **Opravy časových razítek** (kontrola kódu agenty, [docs/plan.md](docs/plan.md) 12.3): RTC-1 počítá čítače 0/1 proti čítači 2 v 64 bitech (dřív po 35,8 min falešně vypršel hlídač 8253 a resetoval SAPI); automatický `bench check` po startu SAPI se po ~25 dnech nepřestane spouštět; čas posledního zápisu USB disku a RPD-1 se čte před hodinami; RAM disk po vrácení SD z PC zkusí chybějící blok hned |
| 0.5.3 | 2026-10-28 | **Skryté položky SD i v Repository API:** `DPI DIR` pod CP/M už nevypisuje skryté a systémové soubory a adresáře (atributy H, S; hlavně `System Volume Information` z Windows), stejně jako web, MCP a výpis PMD32-SD |
| 0.5.3 | 2026-10-28 | **Vzorová SD karta 0.5.3** (`DPI_SD_DEMO-0.5.3.zip`): na lince 10h `charset=utf-8` a `xmodem=1`, **BomberNet 0.3.0** na D:, v `/HRY` a v `HRY.HEX` (síťová hra přes Wi-Fi DPI), jinak varianty A–F jako v 0.5.0; prohlédnutá s autorem na DPI-1, nahraná i na DPI-1L ([sd/README.md](sd/README.md)) |
| **0.6.0** | 2026-12-05 | **souhrn** (podrobně v řádcích níže): **aktualizace firmwaru po síti** (web Update firmware, FTP a `dpi update`, MCP; oddíly A/B, nový firmware se do 3 s potvrdí, jinak se zavaděč vrátí ke starému; nouzově soubor `/DPI/UPDATE/<deska>.UF2` na SD), **první nahrání přes BOOTSEL s tabulkou oddílů** `SAPI_DPI_partitions.uf2`, **FTP server**, **správce souborů na webu** (přesun, kopie, prohlížeč, adresáře CP/M obrazů), **víc sítí Wi-Fi** (`ssid`, `ssid0` až `ssid9`) a **`wifi add` / `wifi forget`** na konzoli USB, `DPI INFO` s Wi-Fi (WIFIINFO B1h), hlídání spojení Wi-Fi, nástroje MCP pro soubory a `DPI.INI`, `bench check` fyzické ZRD-1V, popisky tlačítek na webu; **vzorová karta 0.6.0** (SAPI-Term, WorldClock, JetPac, RAMTEST, ZRDBENCH, disk IDE s programy na B:). Ověřeno na DPI-1 i DPI-1L rev 1.2. REV `DPI-1L v0.6.0` / `DPI-1 v0.6.0`, REVD `00 06` |
| 0.6.0 | 2026-11-18 | **Hlídání zapnutí podle /RES jednou**: dlouho stažený /RES (SAPI držené v resetu, nebo pull-down R2 desky DPI-1L rev 1.2 na stole bez SAPI) spustil hlídání zapnutí a WAIT znovu každé 3 s a zapsal to do `LOG.TXT`; teď jednou, další až po návratu /RES do 1. Ověřeno na DPI-1L rev 1.2 na stole i v SAPI (zapnutí, krátké vypnutí, resety, regrese) ([docs/mereni.md](docs/mereni.md)) |
| 0.6.0 | 2026-11-18 | **Hlídání spojení Wi-Fi**: DPI pozná spojení, které visí, i když Wi-Fi hlásí připojení (žádný broadcast ani multicast déle než 10 min a než desetinásobek obvyklé mezery, nebo brána neodpovídá na ping), znovu se připojí a jen při vypnutém SAPI se po třech marných pokusech restartuje. Do `LOG.TXT` jdou ztráty a návraty spojení, log má datum a čas a až 256 KB, `config log` ukazuje konec ([docs/funkce/sit.md](docs/funkce/sit.md)) |
| 0.6.0 | 2026-12-03 | **MCP: soubory a `DPI.INI`**: nové nástroje `write_file` (text nebo base64, delší soubor po kusech), `ini_set` (jeden klíč `DPI.INI`, záloha `DPI.BAK`), `move`, `mkdir` a `copy`, se stejnými pravidly jako web; 25 nástrojů ([docs/funkce/mcp.md](docs/funkce/mcp.md)) |
| 0.6.0 | 2026-12-03 | **FTP podle Unicardu a rychlejší**: MLSD, MLST a MFMT (Total Commander a FileZilla mají přesné časy a nahraný soubor si nechá svůj čas), MDTM v UTC (dřív hodina posun), **obraz v použití jde stáhnout** přes FTP i web (čte se přes kartu, jak je v tu chvíli; měnit ho dál nejde), QUIT s nepřevzatými odpověďmi skončí po 10 s, příkazy delší než 256 B v jednom segmentu už spojení nezaseknou. RETR 0,7 → 1,0 MB/s, STOR 0,9 → 1,1 MB/s. Ověřeno na DPI-1 za běhu CP/M ([docs/funkce/ftp.md](docs/funkce/ftp.md)) |
| 0.6.0 | 2026-12-04 | **Víc sítí Wi-Fi**: v `SECRET.INI` vedle `ssid` i `ssid0` až `ssid9` (s `password0` až `password9`); DPI je zkouší v pořadí a zůstane u první, ke které se připojí, po ztrátě spojení začne zase od první ([docs/funkce/sit.md](docs/funkce/sit.md)). `DPI.COM` ukazuje svou verzi (nápověda, `DPI INFO`) a v `DPI INFO` i Wi-Fi: IP, jméno a signál (nový příkaz WIFIINFO B1h). Pro vydání: tabulka oddílů `SAPI_DPI_partitions.uf2` z překladu, `tools/release.py` (soubory vydání s `.HEX` ke každému `.COM`), úloha Flash a F5 ve VS Code do oddílu A |
| 0.6.0 | 2026-12-04 | **Firmware po síti**: `.uf2` přes web (Update firmware), FTP nebo MCP `firmware_update`; DPI ho zkontroluje (deska, UF2), zapíše do druhé poloviny flash (oddíly A/B 1,5 MB, data 1 MB) a spustí; když se nový firmware do 3 s po startu nepotvrdí, zavaděč RP2350 se po 17 s vrátí ke starému. Nouzově ze SD karty: `/DPI/UPDATE/<deska>.UF2` se hned při startu DPI zapíše, když se liší (SAPI podržené a resetované), a pak přejmenuje na `.OLD`; bez souboru start nic nekontroluje. SAPI běží dál (Z80 stojí nejvýš ~40 ms na operaci). Karta se na oddíly převádí jednou kabelem (`tools/probe_load.py --pt`) ([docs/funkce/aktualizace.md](docs/funkce/aktualizace.md)) |
| 0.6.0 | 2026-12-03 | **SAPIemu podle skutečného SAPI** (nástroj na PC, firmware beze změny): `tools/sapisync.py config` udělá z `DPI.INI` a profilu rámu (`tools/sapisync/rack_v.sapi`) sestavu SAPIemu, na přání s kopiemi vložených obrazů (stahuje jen změněné) a obsahem fyzické ZRD-1V, a nahraje ji do běžícího emulátoru; `run` pustí program CP/M na železe (`bus run`) i v emulátoru a ukáže obrazovky vedle sebe. Ověřeno na DPI-1 a SAPIemu 0.7.1: disky A:, B: a D: stejné (`cpm/sstest.asm`) ([docs/funkce/sapisync.md](docs/funkce/sapisync.md)) |
| 0.6.0 | 2026-12-03 | **Popisky tlačítek na webu**: po najetí myší řeknou, odkud a kam jdou data, hlavně u RAM disku (Uložit / Načíst / Porovnat se zálohou na SD, Stáhnout HEX do PC, Nahrát z PC), dál disky, kazeta, SD karta, karty, Rám, Files a `DPI.INI` ([docs/funkce/web.md](docs/funkce/web.md)) |
| 0.6.0 | 2026-12-03 | **`bench check` ověří i fyzickou ZRD-1V**: datový port 60h čte 256krát jako kontrola emulovaných karet (čítač 61h se zalomí, adresa skončí, kde byla), na webu v Rámu ✓ místo „? nejde ověřit“. Čte ho jen v bráně při startu SAPI (Z80 ještě neběžel) a na pokyn, kontrola sama po resetu vezme poslední čtení. Ověřeno na DPI-1 rev 1.2: 15× `bench check` a čtení 60h po každé, adresa ani o bajt jinde; brána přes `dpi restart cold` ([docs/mereni.md](docs/mereni.md), [docs/konfigurace.md](docs/konfigurace.md)) |
| 0.6.0 | 2026-11-18 | **Soubory po síti**: na webu výběr položek, **přesun a kopie** (přetažením na složku nebo na cestu, s Ctrl kopie, nebo Move to / Copy to), nahrání celých složek z PC, **prohlížeč** (text KOI-8 / UTF-8, hex) a **adresář CP/M obrazů disků** (RAM disk, PMD32 2MB, 8", RMD-1); kopie běží na DPI s kontrolním čtením a CRC32. **FTP server** (z Unicardu mk4) se stejnými pravidly jako web. Složku s obrazem v použití už nejde přesunout ([docs/funkce/web.md](docs/funkce/web.md), [docs/funkce/ftp.md](docs/funkce/ftp.md)) |
| 0.6.0 | 2026-12-04 | **Opravy z nezávislé kontroly kódu** (`flashop`, `fwupdate`, Wi-Fi): aktualizace během zkoušky nového firmwaru odmítnuta, potvrzení nového firmwaru se opakuje a po aktualizaci s podrženým SAPI proběhne v bráně studeného startu, `dpi restart` během aktualizace odmítnut, Wi-Fi zkouší další sítě i u přístupových bodů, které po špatném heslu odpojí ([docs/funkce/aktualizace.md](docs/funkce/aktualizace.md)) |
| 0.6.0 | 2026-12-05 | **Wi-Fi z konzole:** `wifi add` vypíše sítě v dosahu, číslo, heslo skrytě (hvězdičky, ne do historie), uloží do `SECRET.INI` a připojí se; `wifi forget`; jen konzole na USB. `wifi scan` každou síť jednou („3 AP, ch 1, 6, 11“). `SECRET.INI` i s BOM na začátku. `/DPI/UPDATE` vzniká při startu (tlačítko Update firmware na nové kartě) ([docs/funkce/sit.md](docs/funkce/sit.md)) |
| 0.6.0 | 2026-12-05 | **Vzorová SD karta 0.6.0** (`DPI_SD_DEMO-0.6.0.zip`): nové SAPI-Term (BBS přes DPI), WorldClock, JetPac, RAMTEST a ZRDBENCH (rychlost RAM disku a CGA-1V pro vývojáře her), nový `DPI.COM` všude, hry, dema a programy i na disku IDE (B:), přepsaný `README.TXT` ([sd/README.md](sd/README.md)) |

Nápady do budoucna (odposlech obrazovky AND-1V, výkon her z fyzického a emulovaného RAM disku) jsou
v [docs/plan.md](docs/plan.md), sekce „Nápady do budoucna“. Debugger a důkladnější test paměti karet už jsou hotové.

## Poznámky

- **Pico na první DPI-1L i na DPI-1 rev 1.2 č. 1 má RP2350 A2.** Erratum E9: interní pull-down nepoužívat, plovoucí vstup může zůstat na
  asi 2,2 V. Firmware žádné pull-down nepoužívá.
- **„Vysunout“ SD kartu ve Windows** odpojí celé USB zařízení DPI i s konzolí (kód 47 ve Správci zařízení) a další
  půjčení karty pak hned skončí. Kartu proto vracejte na webu tlačítkem „Take the card back“, příkazem `sd sapi`
  nebo `DPI SDCARD SAPI`. Po vysunutí pomůže jen přepojení USB kabelu, restart DPI ne.
- **Ladění (F5) s GDB z toolchainu 15_2_Rel1 padá** („no response from gdb“): GDB odpovídá až po 3–10 s.
  `firmware/.vscode/launch.json` proto používá GDB z `14_2_Rel1`, který je potřeba mít také nainstalovaný.
- **Takt 250 MHz** (VREG 1,15 V) kvůli odezvě na sběrnici. Výš se Pico nepřetaktovává.

## Licence a poděkování

Firmware je pod licencí **GNU GPL v3** ([LICENSE](LICENSE)), stejně jako hardware.

- Repository API vychází z karty **Unicard** (NOBOMI, GPLv2+), rozšíření a síťová hra z **MZPico** (Martin Matyáš).
- Emulace karet (8255, PMD32-SD, IDE, DSM-1, RTC 72421, KOI-8čs2) je převzatá z emulátoru **SAPIemu** (GPLv3).
- Programy J. Bíby (BIOS CP/M, `RTC421.COM`) a monitor ECMON posloužily jako referenční software.
- [no-OS-FatFS](https://github.com/carlk3/no-OS-FatFS-SD-SDIO-SPI-RPi-Pico) (Apache 2.0), Pico SDK, lwIP, TinyUSB.

Autor: Martin Lukášek ([8bity.cz](https://8bity.cz)).
