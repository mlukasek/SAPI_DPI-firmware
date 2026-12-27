# Funkce firmwaru DPI

Co firmware karet DPI-1L a DPI-1 umí, podrobně. Přehled je v [README](../README.md), jednotlivé funkce mají vlastní stránky v [funkce/](funkce/).

## Repository API (Unicard) na B0h/B1h

- Soubory a adresáře na microSD (FAT/exFAT, dlouhá jména). Programy na SAPI je otevírají, čtou, zapisují a procházejí
  stejnými příkazy jako na kartě Unicard (NOBOMI). Jména jsou pro SAPI v KOI-8čs2, jeho znakové sadě.
- Chyby originálu, které správný program nepozná, jsou opravené (SEEK, OPEN, zápis přes 4 KB …), viz
  [unicard.md](unicard.md).
- Rozšíření MZPico: INFO, GETCONFIG/SETCONFIG, WIFISTATUS, SDCARD.
- **`DPI.COM`** pro CP/M: `DPI DIR`, `CD`, `GET`, `PUT`, `DEL`, `REN`, `MD`, `INFO`, `SDCARD` ([cpm/](../cpm/)).
- Skryté `/DPI/SECRET.INI` (heslo k Wi-Fi) program na SAPI nepřečte ani nevypíše.

## Síť

- Wi-Fi s DHCP a DNS. Po výpadku se DPI připojí znovu samo.
- **TCP/DNS** (příkazy 80h–89h): spojení ze SAPI kamkoli na internet.
- **NET** (A0h–A9h): síťová hra přes relay `api.mzpico.com` (WebSocket, hraní napříč platformami s MZPico
  a emulátory), nebo přes vlastní relay BomberNet (TCP). **Ověřeno hrou:** síťový BomberNet pro SAPI
  ([SAPI-BomberNet](https://github.com/mlukasek/SAPI-BomberNet)) hraje na skutečném SAPI s DPI-1L proti SAPIemu
  přes produkční relay. Emulátor SAPIemu (od 0.6.0) umí síťovou část DPI-1L podle
  [sapiemu_dpi.md](sapiemu_dpi.md).
- **Systémový čas z NTP** s českým časovým pásmem. Používají ho hodiny RTC, Unicard GETTIME a časy souborů na SD.

## Emulované karty

Zapínají se v `/DPI/DPI.INI`. Karta odpovídá na portech skutečné karty, takže ECMON, BIOS CP/M i programy fungují
beze změny. Propojky JP1/JP2 na DPI-1L zůstávají v poloze BM (software SAPI přerušení karet nepoužívá).

| Karta | Porty | Co dělá | Popis |
|---|---|---|---|
| RPD-1 | 20h–25h, 3Ch–3Fh | řadič 8" disket bez DMA: disketa se točí podle času Pico, obrazy `.8SD`, v CP/M disky B: a C: (ECMON volba 1) | [karty/rpd1.md](karty/rpd1.md) |
| DPP-1 + PMD32-SD | 28h–2Fh | emulátor disket PMD32-SD, v CP/M disky D: a E: z obrazů `.2MB` a `.8SD` | [karty/dpp1.md](karty/dpp1.md) |
| IDE-1 | 58h–5Fh | disk IDE z obrazu (B: a C: v BIOSu ECBIHD), PMD32-SD i na IDE-1 | [karty/ide1.md](karty/ide1.md) |
| DSM-1 / DSM-1V | 10h–17h | sériová linka na druhém COM portu USB, přes telnet, nebo obojí naráz (CP/M přes Wi-Fi bez USB), kazeta jako soubor `.DTP` | [karty/dsm1.md](karty/dsm1.md) |
| ZRD-1V / ZRMD-1 | 60h–63h | RAM disk 4 MB z obrazu na SD, cache 192 KB s předčítáním: CP/M i demo Bad Apple (3 MB videa) z něj běží plynule | [karty/ramdisk.md](karty/ramdisk.md) |
| RMD-1 / RMD-1Z | 40h–45h | RAM disk 256 KB nebo 1 MB pro CP/M J. Bíby, R. Peřiny a ELIS (všechny ověřené na JPR-1V), obraz na SD, sdílí cache se ZRD | [karty/rmd1.md](karty/rmd1.md) |
| FDC-1, MFC-1A (jen DPI-1) | 04h–0Fh | řadiče disket 8272 s DMA 8257: DPI přenáší sektory jako bus master do paměti SAPI, obrazy 8" SD, HD, DD a SAPI-1.5 na SD; ECMON volby 0 (FDC8) a 2 (MFC8), FORM6 | [karty/fdc1.md](karty/fdc1.md) |
| RTC ze ZRMD-1 | 70h–7Fh | hodiny Epson RTC-72421 s časem z NTP | [karty/rtc.md](karty/rtc.md) |
| RTC-1 | A0h–AFh | týdenní hodiny (8255 nad čítačem dvousekund), 2× 8253, watchdog na /RTL; čas z NTP | [karty/rtc1.md](karty/rtc1.md) |
| DSP-1 | 48h–4Ch | dva sériové kanály 8251 (USB nebo telnet / TCP), XMODEM programy J. Bíby | [karty/dsp1.md](karty/dsp1.md) |

Kartu jde přidat a odebrat z konzole i z webu (`card add DSM-1V 18`, `card remove dsp`, na stránce Emulované karty (Emulated cards) Add a card
a Remove; DPI předem zkontroluje porty a RAM). Vypnutí (`enable=0`, Disable, `card off`) má smysl pro kartu, jejíž
nastavení se má zachovat: nespustí se, nezabere porty ani RAM, v rámu na webu je zašedlá a se všemi parametry se
zapne zpátky. Z rámu zmizí až odebraná karta.
RAM si berou jen zapnuté karty, halda má pevnou rezervu a zbytek je cache RAM disku
([funkce/pamet.md](funkce/pamet.md), příkaz `mem`).
Porty jdou v `DPI.INI` přesunout, když v rámu sedí skutečná karta stejného typu. Fyzické karty se zapíšou do
`[bench]` a DPI pak žádnou kartu nepustí na port, kde by s nimi kolidovala při čtení (dvě karty na datové sběrnici).
DPI navíc **ověří, jestli karty z `[bench]` v rámu opravdu jsou** (`bench check`): jako bus master čte jen registry,
které kartu nezmění, a pozná, jestli odpovídá karta, nebo prázdná sběrnice. Na webu má každá fyzická karta v rámu
fajfku ✓ (odpovídá), ✗ (neodpovídá) nebo ? (nejde ověřit, třeba paměťová karta na DPI-1L; DPI-1 ověří i RAM-1V,
AND-1V a CGA-1V čtením jejich paměti)
([konfigurace.md](konfigurace.md)).
**`bench test`** (DPI-1) karty v rámu opravdu vyzkouší: paměti RAM-1V, AND-1V (obrazec s čísly po obvodu) a CGA-1V
(monoskop), ZRMD-1 se zálohou a nahráním zpět, MPH-1V (čítač, YM3812, melodie, joystick), DSM-1V (rychlost, smyčka)
a klávesnici JPR-1V; otázky („je obraz v pořádku?“) na webu, v konzoli i přes MCP. 2026-10-20 ověřený na všech
kartách v rámu ([funkce/benchtest.md](funkce/benchtest.md)).

## Záloha skutečného RAM disku

- DPI převezme sběrnici (bus master) a přečte nebo zapíše **fyzickou ZRD-1V / ZRMD-1** v rámu, zatímco CP/M
  i emulované karty běží dál. Sběrnici bere po 512 B, procesor SAPI tak stojí nejvýš 0,6 ms a neztratí ani znak
  z terminálu. 4 MB na SD kartu za 10 s binárně nebo za 15 s jako **Intel HEX** (záznam 04 po
  64 KB, stejný formát jako obrazy autora), zpět s ověřením, porovnání se souborem. Do PC přes USB disk nebo po
  konzoli (`tools/zrd.py`). Popis v [funkce/zrd_bm.md](funkce/zrd_bm.md).
- **Stažení a nahrání RAM disku na webu** (Disks & tape): emulovaný i fyzický, jako Intel HEX (stejný formát jako
  obrazy autora) nebo binárně. 4 MB jako HEX se stáhne za 11 s, nahraje za 19 s. HEX zapíše jen svoje bajty.
  V konzoli `ramdisk save|load|verify` se souborem na SD i pro emulovaný RAM disk.
  Popis v [funkce/ramdisk_hex.md](funkce/ramdisk_hex.md).

## DPI-1: paměť, bus master a přerušení

DPI-1 vidí i paměťové cykly a umí sběrnici převzít (/HOLD), proto má navíc:

- **Paměť SAPI z PC:** `tools/sapimem.py` (nebo `bus load`, `bus go`, `bus run` v konzoli) nahraje `.HEX`, `.COM` nebo
  binární soubor kamkoli do paměti a spustí ho přes **NMI**, i když SAPI zrovna něco dělá. `bus run PROGRAM.COM`
  spustí program CP/M ze SD karty, jako by ho uživatel napsal. `sapimem.py say "text"` napíše zprávu na horní řádek
  AND-1V. Výpis a zápis paměti `bus dump`/`peek`/`poke`, s přepnutými linkami MAP i do VRAM CGA-1V (`bus map`; `bus map …
  probe` pozná, jestli na adrese nějaká paměť odpovídá). **Na webu stránka Memory:** výpis hex a text s KOI-8 (RAM, obrazovka
  AND-1V, CGA-1V), zápis bajtu kliknutím, stažení 64 KB jako BIN nebo HEX, nahrání souboru a spuštění, **obraz
  AND-1V a CGA-1V** z videopaměti jako PNG
  ([funkce/sapimem.md](funkce/sapimem.md)).
- **Lehký debugger:** program SAPI se zastaví přes NMI (obsluha na chvíli v RAM 0066h–00D1h, obsah se vrátí),
  registry včetně alternativních se dají změnit, pak pokračuje. Na webu stránka Debug s disassemblerem
  (mnemoniky Zilog nebo Intel 8080), v konzoli `debug`, v MCP nástroj `debug`
  ([funkce/debug.md](funkce/debug.md)). **Body přerušení** (RST 30h, klik na řádek kódu, nejvýš 8)
  a **krokování** (Step, Over: dočasný bod tam, kam instrukce půjde). **Podmíněné body** (`A=03`, `(HL)<>FF`,
  každý n-tý průchod), **Over přes celou smyčku** (DJNZ, JR cc, JP cc dozadu) a **běh na adresu** (Run to).
- **Přerušení /INT0** (`bus int0`, IM 1, s vektorem i **IM 2**: DPI-1 dá vektor na sběrnici v cyklu INTA) a **NMI**
  přes /INT1 (`bus nmi`).
- **Okno paměti:** 16 KB paměti DPI na C000h–FFFFh po `OUT 63h,40h`, čtení i kód **bez čekacích taktů** (PIO + DMA,
  rezerva pro M1 asi 80 ns) ([funkce/okno.md](funkce/okno.md)).
- **Emulace karty RAM-1V:** DPI je celá paměť SAPI (64 KB s dírami pro AND-1V a CGA-1V podle MAP1/MAP2) a karta RAM-1V
  může být z rámu venku. CP/M, programy a testy paměti běží bez chyby. Tlačí ale hardware na hranu (rezerva 80 ns, I/O
  pomalejší), proto je volitelná (`bus ram1v on`) ([funkce/ram1v.md](funkce/ram1v.md)). **Pojistka:** když
  v rámu zůstane i karta RAM-1V (obě by budily sběrnici), DPI to pozná bus masterem, emulaci vypne a restartuje se;
  ve vaně na webu je pak RAM-1V červeně orámovaná.
- **Odposlech celé sběrnice:** `bus trace` zachytí cykly od zvolené adresy instrukce (M1, čtení, zápisy, I/O)
  i 32 cyklů před ní, `low` = program, který uletěl do 0008h–00FFh, a umí čekat až 120 s (tak se 23. 10. chytila
  vada karty RAM-1V); `bus cycles all` počítá cykly všech druhů.
- **Emulované porty bez čekacího taktu:** rozhodnutí „náš, nebo cizí port“ dělá PIO a DMA, takže cizí IN Z80 nebrzdí.

Rozdíly desek a stav po krocích: [dpi1.md](dpi1.md), časování a měření v [mereni.md](mereni.md).

## Tiskárna

- Co SAPI tiskne na LST: (ECMON zapisuje znaky na port 03h karty JPR), DPI odposlouchá a uloží: **každá tisková
  úloha je soubor** `/PRINT/LST-RRRRMMDD-HHMMSS.TXT` (UTF-8 z KOI-8čs2). Volitelně jde tisk zároveň **živě do PC**
  (`nc dpi.local 9100`, telnet nebo USB COM port). Fyzická karta JPR dál obsluhuje porty, DPI na ně neodpovídá.
  Bez tiskárny CP/M nečeká. Popis v [funkce/tiskarna.md](funkce/tiskarna.md).

## Web a telnet

Stránka v prohlížeči na `http://dpi.local/` (mDNS; `http://dpi/`, když router zná jména svých klientů, nebo IP
adresa). Jeden soubor bez knihoven a bez písem z internetu (270 KB, ve firmwaru 83 KB gzip), světlý i tmavý vzhled,
funguje i na telefonu. **Česky nebo anglicky:** podle jazyka prohlížeče, nebo tlačítkem CZ / EN vpravo nahoře
(výpisy firmwaru zůstávají anglicky jako v konzoli). Pohledy jsou výpisy příkazů konzole, které firmware posílá jako JSON, akce jsou příkazy
konzole: web, telnet i USB tak říkají vždy totéž. Popis, API a poučení z vývoje v
[funkce/web.md](funkce/web.md).

| Stránka | Co na ní je |
|---|---|
| **Overview** | SAPI (reset), DPI (verze, restart), čas z NTP, Wi-Fi se signálem, SD karta, USB; **rám SAPI** jako čelní panely karet: zdroj ZDR s tlačítkem RESET, fyzické karty z `[bench]`, DPI-1L a karty, které emuluje (klik otevře detail), vypnuté karty zašedlé (klik je zapne), u linek DSM-1 a DSP-1 port a rychlost, u kazety KAZ, VSYS na dlaždici DPI; vypnuté emulované karty jde přepínačem nad rámem skrýt; na panelu DPI-1 svítí LED D3 podle stavu |
| **Cards** | stav emulovaných karet, po přepnutí *expert* i registry a čítače; **Disable / Enable** karty (nastavení zůstane v `DPI.INI`); kdo je na sériových linkách (DCD) |
| **Memory** | jen DPI-1: paměť SAPI (RAM, obrazovka AND-1V, CGA-1V) jako hex a text (KOI-8), zápis bajtu kliknutím, stažení BIN/HEX, nahrání souboru (`.bin`, `.com`, Intel HEX) a spuštění; **obraz AND-1V a CGA-1V** z videopaměti, uložení jako PNG |
| **Disks & tape** | **oko** u obrazu: obsah jen ke čtení (u disku adresář CP/M, u disku IDE po slotech B:, C: …); disk IDE; diskety PMD32-SD a RPD-1, kazeta DSM-1: vložit (výběr ze souborů na SD), vysunout, ochrana proti zápisu, zápis změn; **RAM disk** stáhnout a nahrát (Intel HEX nebo BIN, emulovaný i fyzický), záloha, porovnání, výsledek úlohy zeleně nebo červeně a oznámení, když doběhne |
| **Files** | **správce souborů na SD**: procházení složek, stažení a nahrání (tlačítko i přetažení myší, s průběhem), přejmenování, smazání, nová složka. Soubory, které má emulovaná karta otevřené, jsou označené *in use* |
| **Ports** | mapa všech 256 portů: emulované karty, fyzické karty, kolize |
| **Rack** | fyzické karty v rámu (`bench`), jestli opravdu odpovídají (`bench check`, tlačítko Check now) |
| **Network**, **SD card & USB** | Wi-Fi, síťová hra, SD karta, půjčení karty do PC |
| **Configuration** | hodnoty v použití, **editor `DPI.INI`** (stará verze zůstane jako `DPI.BAK`), celý log |
| **Console** | příkazová řádka v prohlížeči s barvami a historií |
| **Terminal** | **terminál na emulované sériové lince**, hlavně konzole CP/M na DSM-1V bez PuTTY: písmo AND-1V (jeho znakový generátor, čeština z KOI-8, historie kolečkem) nebo text, barva jako propojky AND-1V, šipky jako WordStar ([funkce/terminal.md](funkce/terminal.md)) |

<p align="center"><img src="img/web_rack.png" alt="Rám SAPI na webu DPI-1" width="820"></p>
<p align="center"><sub>Rám podle skutečné sestavy autora (DPI-1, 2026-10-21): emulované karty s modrým rámečkem
(IDE-1 s PMD32-SD, DPP-1, DSM-1V, MFC-1A), vypnuté šedě (DISABLED, přepínač vpravo nahoře je skryje), fyzické karty
z <code>[bench]</code> vpravo, na panelu DPI-1 svítí LED D3 (Wi-Fi) a 3V3.</sub></p>

<p align="center"><img src="img/web_cards.png" alt="Karty a linky" width="620"></p>

<p align="center">
  <img src="img/web_files.png" alt="Správce souborů" width="410">
  <img src="img/web_disks.png" alt="Diskety, kazeta a RAM disk" width="410">
</p>
<p align="center"><img src="img/web_console.jpg" alt="Konzole v prohlížeči" width="620"></p>
<p align="center"><img src="img/web_terminal.png" alt="Terminál CP/M v prohlížeči písmem AND-1V" width="620"></p>
<p align="center"><sub>Stránka Terminal: <code>DIR</code> v CP/M přes emulovanou DSM-1V, písmem AND-1V.</sub></p>

- **Soubory bezpečně:** nahrávaný soubor jde do dočasného souboru a na své jméno se přejmenuje až celý, takže
  přerušený přenos starý soubor nepoškodí. Existující soubor se přepíše jen po potvrzení. Obraz, který má emulovaná
  karta otevřený, jde prohlédnout a stáhnout, ale ne přepsat ani smazat. Nahrání asi 0,8–1 MB/s, stažení asi 0,9 MB/s.
- **Kontrola celého přenosu:** každé stažení i nahrání má CRC32 celého souboru, které spočítá DPI i prohlížeč.
  Při neshodě se stažený soubor neuloží a web to ohlásí červeně. Wi-Fi, TCP, řádky Intel HEX i bloky SD karty
  (CRC16) mají navíc vlastní kontroly ([funkce/web.md](funkce/web.md)).
- **FTP** (2026-11-18): `ftp://dpi.local/` pro Total Commander, Salamander, FileZillu i Průzkumník; heslo jako web,
  české názvy (UTF-8), pasivní i aktivní režim, nejvýš 2 relace, stejná pravidla jako web (`SECRET.INI` nikdy,
  obraz v použití jen stáhnout, nahrávání přes dočasný soubor). Asi 830 KB/s ze DPI, 900 KB/s do DPI. `[ftp] port`
  ([funkce/ftp.md](funkce/ftp.md)).
- **Jméno v síti** `[web] name` v `DPI.INI` (výchozí `dpi`). Když jsou v síti dvě DPI-1L se stejným jménem, druhé
  si samo vezme `dpi-2`, `dpi-3` …, zapíše to do logu a ukáže na webu.
- **Telnet** `telnet dpi.local`: stejná konzole jako na USB, s nápovědou, Tabem, historií a barvami. Na konzoli
  i linkách SAPI je jeden klient; nový linku převezme (jako přepojený kabel) a mrtvé spojení uvolní TCP keepalive.
- **Linky SAPI přes Wi-Fi:** linka DSM-1 nebo DSP-1 může jít na USB COM port i na telnet zároveň
  (`backend=usb,telnet:2323`), s převodem češtiny KOI-8čs2 ↔ UTF-8 pro terminál (`charset=utf-8`). CP/M tak jde
  ovládat z PC bez USB kabelu, třeba z Tera Termu nebo PuTTY ([karty/dsm1.md](karty/dsm1.md)).
- **Problémy v `DPI.INI`** (kolize portů, chybné hodnoty) ukáže web červeným pruhem a konzole v `status`; editor
  na webu kontroluje porty už před uložením.
- **Zabezpečení:** volitelné heslo pro web i telnet (`[web] password` v `/DPI/SECRET.INI`). Každý dotaz na API
  musí mít hlavičku `X-DPI`, takže cizí stránka otevřená v prohlížeči nemůže DPI ovládat (CSRF). `SECRET.INI` web
  nikdy neukáže, nestáhne ani nezmění. HTTP je bez šifrování: na domácí síť, ne do internetu.
- **MCP server** `POST /mcp` pro AI asistenty (Claude Code): `claude mcp add --transport http dpi
  http://dpi.local/mcp --header "Authorization: Bearer <heslo>"`, nástroje pro stav, karty, log, soubory, obrazovku
  AND-1V, paměť SAPI, reset a konzoli ([funkce/mcp.md](funkce/mcp.md)). Nástroj **`cpm`** píše do CP/M
  a vrací její odpověď (konzole CP/M pro AI asistenta přes emulovanou DSM-1V).
- **Aktualizace firmwaru po síti** ([funkce/aktualizace.md](funkce/aktualizace.md)):
  - **Na webu** v dlaždici DPI tlačítko **Update firmware**: vybereš `.uf2` z PC, DPI ho zkontroluje (deska, UF2),
    zapíše do druhé poloviny flash a restartuje se do něj. Nový firmware, který nenaběhne, zavaděč RP2350 sám
    vymění zpět za starý. SAPI přitom běží dál; s dynamickou RAM nebo namapovanou RAM-1V stojí a pak se resetuje.
  - Tlačítko **Check on GitHub** zjistí, jestli je novější vydání, ukáže poznámky a odkaz na `.uf2` pro tuhle desku
    (ptá se prohlížeč, DPI na internet nechodí).
  - Jde to i z konzole (`dpi update`, soubor přes FTP) a z MCP (`firmware_update`).
  - **Nouzově ze SD karty**, bez sítě: soubor `/DPI/UPDATE/DPI-1L.UF2` (DPI-1: `DPI-1.UF2`) se zapíše při startu DPI,
    když se liší od běžícího firmwaru (jako `unicard.app` u Unicardu). Poslouží jednou: pak se přejmenuje na `.OLD`,
    takže později nic nepřepíše.
  - Kabelem je potřeba nahrát jen jednou, viz [Nahrání do Pico](stavba.md#nahrání-do-pico).
- **Emulátor SAPIemu podle skutečného SAPI** (`tools/sapisync.py`, nástroj na PC):
  - `config` z `DPI.INI` a profilu rámu udělá sestavu SAPIemu se stejnými kartami a porty, na přání i s kopiemi
    vložených obrazů a obsahem fyzické ZRD-1V;
  - `run` pustí jeden program CP/M na železe i v emulátoru a ukáže obě obrazovky vedle sebe
    ([funkce/sapisync.md](funkce/sapisync.md)).
- **DPI-1: LED a tlačítko** ([funkce/led_tlacitko.md](funkce/led_tlacitko.md)): LED D3 ukazuje stav
  (`[bus] led`: svítí = Wi-Fi, bliká = připojuje se, rychle bliká = problém). Tlačítko BTN krátce = IP adresa na
  obrazovce AND-1V, dlouze (2 s) = SD karta do PC jako disk a zpět.

## Další

- **SD karta jako USB disk:** na pokyn z webu („Lend to the PC“), z konzole (`sd pc`) nebo ze SAPI
  (`DPI SDCARD PC`) se microSD na chvíli „půjčí“ do PC a pak vrátí stejnou cestou („Take the card back“, `sd sapi`,
  `DPI SDCARD SAPI`), **ne „Vysunout“ ve Windows**. Když PC v posledních 3 s zapisovalo, DPI kartu ještě nevrátí,
  ať Windows dopíšou soubor ([funkce/usb.md](funkce/usb.md)).
- **Konzole na USB** (virtuální COM port) ve stylu Cisco IOS: výzva `DPI>`, po `expert` `DPI#` s vývojářskými
  příkazy, nápověda (`help`, `?` při psaní), doplňování Tabem, historie, barvy. Stav DPI a SAPI, karty (emulované
  `cards`, fyzické v rámu `bench`), obrazy disků, RAM disk, Wi-Fi, čas, SD karta, restart DPI
  ([funkce/konzole.md](funkce/konzole.md)).
- **Konfigurace** v `/DPI/DPI.INI`, log v `/DPI/LOG.TXT`. Ze SAPI jde číst i měnit (GETCONFIG/SETCONFIG).
- **Paměť:** z 512 KB RAM je asi 280 KB pevných, halda má 32 KB a zbytek (na DPI-1 152 KB) si berou zapnuté karty
  a cache RAM disku; co nikdo nepotřebuje, má cache. Mapu po funkcích
  vypíše `python tools/memmap.py`, volnou haldu za běhu `dpi` po `expert` ([funkce/pamet.md](funkce/pamet.md)).
