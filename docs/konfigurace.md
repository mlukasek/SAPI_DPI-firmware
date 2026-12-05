# Konfigurace DPI (návrh k domluvě, 2026-10-15)

**Stav: návrh schválený Martinem 2026-10-15. Modul `common/config` z něj udělal `[bus]`, `[repo]`,
`[net]`, `SECRET.INI`, `LOG.TXT` a GETCONFIG/SETCONFIG; podrobnosti a zápis hodnot v
[funkce/konfigurace.md](funkce/konfigurace.md).** Sekce karet `[card.*]` jsou popsané v [karty/](karty/). Navazuje na [unicard.md](unicard.md)
a [emulace_karet.md](emulace_karet.md).

## Rozhodnutí (Martin 2026-10-15)

- **Všechny konfigurační soubory ve složce `/DPI` na microSD:**
  - `/DPI/DPI.INI` je **jeden soubor se vším**, sekce podle návrhu níže;
  - `/DPI/SECRET.INI` obsahuje tajné údaje: Wi-Fi a později hesla k síťovým službám;
  - `/DPI/LOG.TXT` je log.
- **`SECRET.INI` Repository API nepřečte.** Návrh: ani ho nevypíše v adresáři a nejde přejmenovat ani smazat. Web a
  konzole ukážou jen „nastaveno“.
- `DPI.INI` půjde ze SAPI číst a měnit přes GETCONFIG/SETCONFIG (92h/99h z MZPico).
- První verze firmwaru četla `[wifi]` z `/DPI.INI` v kořeni. Teď ho firmware přesune do `/DPI/SECRET.INI` (přejmenováním).
- **DSM-1 přes USB:** Pico se na USB přihlásí jako **dvě sériová zařízení** (TinyUSB, 2× CDC): konfigurační konzole
  a emulovaný DSM-1. Backend `usb` vedle `telnet` a `raw`.
- Připojování obrazů ze SAPI (bod 5 níže) se probere později.

## Co už je (stav po kroku 16)

- `/DPI/DPI.INI` se sekcemi `[bus]`, `[repo]`, `[net]`, `/DPI/SECRET.INI` s `[wifi]`, `/DPI/LOG.TXT`,
  GETCONFIG/SETCONFIG: [funkce/konfigurace.md](funkce/konfigurace.md).
- Původně (krok 12): `DPI.INI` v kořeni microSD, sekce `[wifi]` s klíči `ssid` a `password`.
- Jednoduchý parser: `[sekce]`, `klíč=hodnota`, komentáře `;` a `#`.
- Heslo se na SD dostane přes `tools/sdput.py soubor /DPI/SECRET.INI` (USB: karta se na chvíli půjčí do PC, obsah se
  nikde nevypíše), nebo když kartu půjčíš do PC a soubor tam zkopíruješ. Web `SECRET.INI` nikdy nezapíše.

## Inspirace

- **Unicard:** soubory `/unicard/*.cfg`, jeden na funkci: `network.cfg` (IP, DNS, TCPADDR, NETRELAYADDR…),
  `fd0..3.cfg` (cesta k obrazu), `qd.cfg`, `ramdisc.cfg`. Z80 mění připojené obrazy příkazem MOUNT.
- **MZPico:** jeden INI (iniparser), sekce na zařízení (`[pico_mgr] base_port=…`, `[ramdisk]`, `[fdc]`…), Z80 ho
  čte a mění příkazy GETCONFIG/SETCONFIG (92h/99h).
- **SAPIemu:** katalog karet, kde každý parametr má typ (volba, číslo, hex port, bool, soubor), výchozí hodnotu
  a rozsah. Z katalogu vzniká formulář i kontrola. Mapa portů: dvě čtecí karty na jednom portu jsou chyba, překryv
  zápisů je varování. Média mají `image`, `mode = rw | nosave | readonly` a automatické uložení. Sériové linky
  mají backend `tcp{port, protocol telnet|raw, dcd_follows}`.

## Návrh

### Jeden soubor `DPI.INI` se sekcemi

```ini
; /DPI/DPI.INI  (Wi-Fi a hesla jsou v /DPI/SECRET.INI: [wifi] ssid, password, další sítě ssid0 … ssid9, password0 … password9)

[bus]                   ; vlastnosti sestavy
dram=0                  ; 1 = v sestavě je DRAM s refreshem ze Z80 (RAM-1, RAM-1Z): WAIT nejvýš asi 1 ms,
                        ;     delší operace na pozadí (bit 6 IN_PROGRESS), viz unicard.md §1
                        ; 0 = jen SRAM (RAM-1V a moderní karty): WAIT do dokončení jako originál Unicard
ecmon_menu=1            ; DPI-1: po zapnutí SAPI smaže podpis ECMONu (AA 55 00 na F792h), ECMON ukáže menu
                        ;     volby systému (mereni.md 2026-10-19 večer); 0 = paměť se nechá, jak je
led=status              ; DPI-1, LED D3 (od 2026-10-21): status = svítí, když je Wi-Fi připojená, pomalu bliká,
                        ;     když se připojuje nebo síť není, rychle bliká při problému (chyba v DPI.INI,
                        ;     chyba nebo výpadek SD karty od startu); wifi = svítí s Wi-Fi; sapi = svítí, když
                        ;     SAPI běží; off. 'bus led on|off' ji přebije, 'bus led auto' vrátí. LED potřebuje
                        ;     +5 V ze SAPI. Zápis do latche U9 jen při změně (Z80 stojí ~1 µs)

; zrd_port=60h          ; fyzická ZRD-1V pro zálohu bus masterem (funkce/zrd_bm.md)

[repo]                  ; Repository API (Unicard)
enable=1
port=B0h                ; blok 4 portů B0-B3h
pc_type=7               ; typ počítače v REVD (návrh, domluvit s NOBOMIM)

[net]                   ; síť pro Repository API
relay=api.mzpico.com:80 ; relay pro NET A0-A9 (hraní napříč platformami s MZPico a emulátory)
transport=ws            ; ws (WebSocket, MZPico) | tcp (JSON řádky, BomberNet relay.py, Unicard net-bombernet)
tcp_default=host:port   ; výchozí cíl TCPOPEN (jako TCPADDR/TCPPORT v Unicardu)

[console]               ; konzole (funkce/konzole.md, funkce/web.md)
color=1                 ; ANSI barvy pro nový terminál
telnet=23               ; konzole přes telnet, 0 = vypnuto

[web]                   ; web http://dpi/ (heslo: [web] password v /DPI/SECRET.INI)
port=80                 ; 0 = vypnuto
name=dpi                ; jméno v síti: dpi.local (mDNS), dpi (DHCP); obsazené: dpi-2, dpi-3 ...

[mcp]                   ; MCP server POST /mcp pro Claude Code (funkce/mcp.md), heslo jako [web]
enable=1                ; 0 = /mcp vrací 404

[ftp]                   ; FTP pro soubory SD karty (funkce/ftp.md, 2026-11-18), heslo jako [web]
port=21                 ; 0 = vypnuto; pasivní data na 50000-50019

[bench]                 ; fyzické karty v rámu (kontrola kolizí, funkce/konfigurace.md)
ports=JPR-1V:00-02,DSM-1V:10-17,ZRD-1V:60-63
write=RAM-1V:63
other=CGA-1V            ; karty bez I/O portů, jen do seznamu (konzole 'bench')

[card.dpp]              ; DPP-1 (klíče v karty/dpp1.md)
type=DPP-1
base=28h
pmd_channel=2           ; PMD32-SD na kanálu 2

[card.ide]              ; IDE-1 (karty/ide1.md)
type=IDE-1
ide_base=58h
pmd_base=5Ch
image=/IDE/SAPI_HDD.IMG ; vytvoří se, když chybí (create_mb=128)
readonly=0
pmd=0                   ; 1 = PMD32-SD na IDE-1 místo na DPP-1

[pmd32]                 ; jednotka PMD32-SD (17, 18)
card=/PMD32
drive_a=1614.2MB
drive_b=1618_1.8SD

[card.dsm]              ; DSM-1 / DSM-1V (karty/dsm1.md)
type=DSM-1              ; DSM-1V: dva kanály, bez kazety
base=10h
baud=9600
backend=usb             ; usb (druhý COM port) | telnet:2323 | raw:2324 | none | usb,telnet:2323; DCD = PC připojené
charset=utf-8           ; telnet: KOI-8čs2 <-> UTF-8 pro terminál (bez klíče bajty beze změny, jako skutečná karta)
xmodem=1                ; XMODEM se pozná, převod se vypne a do PC jde jen protokol (bez klíče 0; karty/dsm1.md)
tape=/TAPE/TOOL80.DTP   ; kazeta (jen DSM-1), tape_wp=1

[card.zrd]              ; ZRD-1V / ZRMD-1 (karty/ramdisk.md)
type=ZRD-1V
base=60h
image=/RAMDISK/RD.BIN   ; 4 MB, vytvoří se (E5h), když chybí
;write_delay_ms=4000    ; změněný blok na SD nejpozději po tolika ms (nejvíc ztracené při vypnutí)

[card.rpd]              ; RPD-1, řadič 8" disket (karty/rpd1.md)
type=RPD-1
folder=/PMD32
drive_a=uzivat_prog.8sd
wp_a=1

[card.rtc1]             ; RTC-1 (karty/rtc1.md)
type=RTC-1
base=A0h

[card.dsp]              ; DSP-1 (karty/dsp1.md)
type=DSP-1
backend_x2=raw:2325
backend_x3=raw:2326

[time]                  ; systémový čas DPI (karty/rtc.md)
ntp=pool.ntp.org        ; off = bez NTP
tz=CET-1CEST,M3.5.0,M10.5.0/3

[card.rtc]              ; hodiny RTC 72421 ze ZRMD-1 (krok 21)
type=ZRMD-1             ; nebo RTC-72421
base=70h

[card.ram1v]            ; DPI-1: emulace RAM-1V (funkce/ram1v.md), jen bez karty RAM-1V v rámu
enable=0                ; 1 = 64 KB RAM Pica jako paměť SAPI (konzole 'bus ram1v on|off', platí po 'dpi restart')
```

Skutečně hotové jsou `[card.dpp]`, `[card.ide]`, `[pmd32]`, `[card.dsm]`, `[card.zrd]`, `[time]`, `[card.rtc]`, `[card.rpd]`, `[card.rtc1]`, `[card.dsp]`, `[card.ram1v]` (DPI-1) a `[bench]`. Každá karta má pevné
jméno sekce. `[bench]` jde upravit i z konzole (`bench add`, `bench remove`, platí po `dpi restart`).

### Kontrola `[bench]` proti rámu (`bench check`, od 2026-10-18)

DPI ověří, jestli fyzické karty z `[bench]` v rámu opravdu jsou (`common/benchcheck.c`). Jako bus master čte jen
registry, jejichž čtení kartu nezmění, a každý port dvakrát: s datovou sběrnicí nabitou na 00h a na FFh
(`bm_in_charged`). Prázdná sběrnice podrží, co na ní bylo (změřeno: prázdný port vrátí přesně nabití, SAPIemu
`JPR-1V.md`: Z80 tam čte poslední bajt), karta budí svou hodnotu. Bity, které se nezmění, budí karta; jejich
hodnota se porovná s podpisem karty (SAPIemu `docs/desky`).

| Karta | Co se čte | Podpis |
|---|---|---|
| DSM-1V, DSM-1 | stav 6402 (+1, kanál B +5) | b5–b0 vždy 1 (v klidu 7Fh) |
| MPH-1V | STATUS (+3) | D2 a D1 vždy 0 |
| ZRMD-1 | hodiny 72421 (rozsah 16 portů, 70h–7Fh) | horní 4 bity vždy 1; vypíše čas, STOP, TEST |
| RTC-1 | 8255 port C (+2) | všechny bity buzené |
| DSP-1 | stav obou 8251 (+1, +3) | všechny bity buzené |
| IDE-1, DPP-1 | port C obou 8255 (+2, +6) | všechny bity buzené |
| RPD-1 | stav 25h | D1–D0 vždy 0 |
| JPR-1V | nic: její porty bus masteru neodpovídají (jen jejímu Z80) | karta je v pořádku, když SAPI běží |
| RAM-1V (DPI-1) | 12 bajtů po 4 KB v 0000h–BFFFh, mapa jak ji má Z80 | všechny bity buzené na všech adresách |
| AND-1V (DPI-1) | 16 bajtů v F800h–FFFFh při mapě 00 (MAP1 = L), pomalý strobe 1,5 µs | dtto |
| CGA-1V (DPI-1) | 16 bajtů v C000h–FFFFh při mapě C0 (MAP1 = MAP2 = H), pomalý strobe | dtto |
| paměťové karty na DPI-1L | DPI-1L paměť nevidí | „nejde ověřit“ |
| ZRD-1V (i ZRMD-1 bez rozsahu hodin) | datový port (60h) **256krát**, střídavě s nabitím 00h a FFh; čítač 61h se zalomí a adresa skončí, kde byla (od 2026-12-03). Čte se jen **v bráně při startu** (Z80 ještě nic neudělal) a **na pokyn** (`bench check`, Check now, `bench add`); kontrola sama po resetu nebo restartu DPI vezme poslední čtení | aspoň jeden bajt jiný než nabití (na obsahu RAM disku nezáleží) |
| RMD-1 | nic: každé čtení 42h posune 16bitovou adresu, zpět by byla až po 65 536 čteních | „nejde ověřit“ |

Nikdy se nečtou data UARTu (smaže přijatý znak), 42h RMD-1, čítače 8253 (přehodí pořadí bajtů) ani port A 8255
v módu 1 a 2. 60h RAM disku jen po 256 (adresa skončí, kde byla, viz níže u kontroly emulovaných karet), a to jen
v bráně při zapnutí SAPI nebo studeném startu, kdy Z80 ještě neběžel, a na pokyn. Kontrola, která běží sama 2 s po
resetu SAPI nebo po startu DPI, RAM disk nečte a ukáže výsledek z brány nebo z posledního `bench check` („read in the
start gate“, „read by the last 'bench check'“); není-li žádný, „? not read while the Z80 runs“. Výsledek platí, dokud
SAPI není vypnuté nebo v resetu přes 500 ms (kartu z rámu za běhu vyndat nejde), a přežije restart DPI (teplý stav).
Důvod (Martin, 2026-12-03): 256 čtení adresu vrátí (změřeno), ale v bráně by neublížila ani karta, která by se
nezalomila, protože BIOS si adresu nastaví před každým sektorem. Kontrola běží sama 2 s poté, co SAPI běží (po startu DPI a po každém
zapnutí SAPI), po `bench add` a `bench remove`, a na příkaz `bench check`. Výsledek je ve výpisu `bench` (blok
`bench check`) a na webu: fajfky pod fyzickými kartami v rámu na přehledu (✓ odpovídá, ✗ neodpovídá, ? nejde
ověřit; podrobnosti v bublině) a sloupec „in the rack“ s tlačítkem „Check now“ na stránce Rack. Bus master drží Z80
při kontrole asi 100 µs, 256 čtení RAM disku ~400 µs v jedné relaci. Na DPI-1L musí být propojky JP1/JP2 v BM, jinak kontrola hlásí chybu bus mastera.
Paměťové karty (DPI-1, `sapimem_probe`): mapu přepne jen na tu chvíli přes 63h (bity ZRMD-1 jak je nechal Z80, jako
`bus map`) a vrátí ji; když Z80 v posledních 50 ms použil RAM disk, kontrola paměti počká a zkusí to za 1 s (nejvýš
30×). Ručně: `bus map <b7b6>|FF probe <adresa> [n] [slow]` vypíše každý bajt s nabitím 00h/FFh, `*` = nic nebudí.

### Pravidla

- **Vypnutí karty** (2026-10-17): `enable=0` v sekci karty (`[card.dpp]`, `[card.ide]`, `[card.dsm]`, `[card.zrd]`,
  `[card.rtc]`, `[card.rpd]`, `[card.rtc1]`, `[card.dsp]`). Karta se při startu nespustí a nezabere porty, všechny
  její klíče zůstanou; `enable=1` nebo smazání řádku ji vrátí. Platí po restartu DPI. Konzole `card off <karta>`,
  `card on <karta>` (jméno, typ, sekce nebo zkratka: `dsp`, `zrd`, `rtc` …), `cards` ukáže vypnuté karty jedním
  řádkem; na webu tlačítko Disable / Enable na stránce Emulované karty (Emulated cards) a klik na zašedlou kartu v rámu (nabídne i restart
  DPI). Vypnutí má smysl pro kartu, jejíž nastavení se má zachovat. Vypnutá karta v rámu zůstane zašedlá, zmizí
  z něj až po odebrání z `DPI.INI` (Martin 2026-10-19).

- **Přidání a odebrání karty** (2026-10-19, Martin: „aby nikde nezavazely“):
  - `card list`: karty, které DPI umí emulovat, a jestli jsou v `DPI.INI` (zapnuté, vypnuté, `-`).
  - `card add <typ> [base]`: nová sekce s `type=`, bází a obvyklými klíči z katalogu `card_list[]`
    (`common/cards.c`), např. `card add DSM-1V 18`. Báze je hex jako všude v konzoli. Předem zkontroluje porty proti
    běžícím kartám a `[bench]` a RAM poolu (`docs/funkce/pamet.md`). Karta, která v `DPI.INI` je, ale vypnutá, se
    jen zapne.
  - `card remove <karta>`: celá sekce karty pryč se všemi klíči. Soubor předtím se uloží do `/DPI/DPI.BAK`, obrazy
    na SD zůstanou.
  - Na webu na stránce Emulované karty (Emulated cards): **Add a card** (výběr karty, typu a báze, kolik RAM vezme cache), u každé karty
    **Remove**. Vypnuté karty jsou sbalené v „Disabled, settings kept in DPI.INI“ s Enable a Remove.
  - API `GET /api/v1/catalog`, změny přes `POST /api/v1/cmd`. Vše platí po `dpi restart`.
  - **Dva kusy** (2026-10-19, `CARD_MAX` v `common/cards.h`): DPP-1, IDE-1, DSM-1/DSM-1V, ZRD-1V/ZRMD-1 a RMD-1.
    Druhý kus má sekci `[card.dpp.2]` atd. a v konzoli i na webu jméno `DPP-1 #2`. `card add` bez báze najde
    volnou (výchozí, pak po krocích karty, mimo běžící karty, `[bench]` a karty v `DPI.INI`, i vypnuté), obrazy
    druhého kusu mají číslo (`/RAMDISK/RD2.BIN`, `/IDE/SAPI_HDD2.IMG`, RMD podle báze `RMD68.BIN`). `card remove
    dpp #2`, `card off dsm #2`. Ostatní karty (RPD-1, DSP-1, hodiny) zůstávají po jednom.
  - PMD32-SD je jedna jednotka: připojí se k první DPP-1 (`pmd_channel=2`), druhá DPP-1 má `pmd_channel=0`.
    Kazeta patří první DSM-1. Web (`ramdisk` HEX, `rdhex`) a záloha bus masterem pracují s RAM diskem na portu
    `zrd_port` (jinak s prvním).

- **Problémy při startu** (2026-10-17): chybná hodnota, kolize I/O portů s jinou kartou nebo s `[bench]`, TCP port
  použitý dvakrát (linky DSM-1 a DSP-1, `[console] telnet`, `[web] port`), USB COM port chtěný dvěma linkami,
  chybějící obraz. Firmware je zapíše do logu a drží do dalšího startu: na webu **červený pruh nad každou
  stránkou**, v konzoli řádek `problems` ve `status`, výpis v `config` a hláška po připojení. Editor `DPI.INI`
  na webu kontroluje TCP porty, USB a hodnoty linek už **před uložením**. Kolize I/O portů ukáže až start.
- Log začíná řádkem `start (…)` s důvodem: zapnutí (SAPI zapnuté, nebo Debug Probe), `dpi restart` či nový
  firmware, výpadek napětí (brown-out).

- Neznámý `type` nebo chybný parametr: karta se nespustí, chyba se vypíše na konzoli a uloží do logu na SD.
  Ostatní karty běží.
- **Kontrola portů při startu:** tabulka 256 portů pro čtení a zápis.
  - Dvě karty, které na stejném portu odpovídají na čtení, jsou chyba.
  - Kolize s `[bench]` je chyba, pokud jde o čtení.
  - Překryv zápisů je jen varování, například 63h u RAM-1V a RAM disku.
- **Fyzická karta na portech emulované karty, i když není v `[bench]`** (2026-10-24, jen DPI-1): hned jak SAPI
  po zapnutí nebo resetu běží (asi 0,2 s, dřív než si BIOS vybere konzoli), a v `bench check`, přečte DPI bus
  masterem registry emulovaných karet bez vedlejších účinků (stav DSM-1, port C 8255 u IDE-1 a DPP-1, stav RPD-1,
  DSP-1, RTC-1, všech 16 registrů hodin 72421, hlavní stav 8272 u MFC-1A a FDC-1), každý s nabitou sběrnicí na 00h
  a na FFh. **RAM disk ZRD-1V / ZRMD-1** (od 2026-10-26) má ke čtení jen datový port a každé čtení posune spodní
  bajt adresy: čte se proto **256krát** (střídavě nabití 00h a FFh). Čítač 61h se u obou karet zalamuje po 256 B bez
  přenosu do 62h (pmd85.cz, SAPIemu `ZRMD-1.md`), adresa tedy skončí tam, kde ji měl Z80, i uprostřed sektoru a bez
  ohledu na reset (/RES ji nenuluje). Nic se nezapisuje, 62h (zámek ZRD-1V rev 2.1) ani 63h (MAP1, MAP2) se
  nedotkne; relace bus masteru trvá ~400 µs (změřeno; celá kontrola po startu SAPI drží Z80 ~0,65 ms, s emulovaným
  RAM diskem ~1,4 ms, `docs/mereni.md`). Je-li fyzická karta v `[bench]` na týchž portech, emulovaný RAM disk
  se vypne už při startu (kolize portů), kontrola je pro kartu zasunutou mimo `[bench]`. DPI-1 si při bus masteru sám neodpovídá (stavový automat stojí), prázdný port tedy vrátí náboj. Když
  vrátí něco jiného, odpovídá tam fyzická karta a obě by budily data: **emulovaná karta přestane odpovídat na čtení**
  (`devio_mute`, zápisy přijímá dál; ztlumený RAM disk zápisy dat na 60h zahodí, patří fyzické kartě, jinak by
  se do obrazu na SD zapisoval její disk), mezi problémy (web: červený pruh, ve vaně šedě s červeným rámečkem „KARTA
  V RÁMU“, klik vysvětlí) je „DSM-1 muted: a physical card answers on 11h too …“. Do `DPI.INI` se nic nezapisuje: při
  dalším startu SAPI bez fyzické karty emulace sama zase odpovídá a problém zmizí. Trvá pod 2 ms, start nezdrží.
  `bench check` ukazuje řádek `emulated`. **DPI-1L od 2026-10-26 taky:** své porty čte bus masterem s dočasně
  smazaným bitem čtení v tabulce PIO (`devio_quiet_reads`, jinak by si odpověděla sama); automaticky až poté, co od
  startu DPI prošla brána při zapnutí SAPI (ta ukáže propojky JP1/JP2 v BM), ručně `bench check` vždy. **Brána**
  (plán 9f, obě desky): po zapnutí SAPI i při studeném startu drží DPI Z80 ve WAIT v prvním M1, 10 ms po konci
  resetu /HOLD, puštění WAIT, /HLDA za ~0,7 µs (DPI-1 do ~3 µs), kontrola a ztlumení v jedné relaci (~0,1–0,3 ms;
  DPI-1 tam smaže i podpis ECMONu), teprve pak první instrukce. DPI-1 s oknem C000h nebo emulací RAM-1V bránu
  vynechá (dřívější postup). Dřív: DPI-1L své
  porty bus masterem nečetla (odpověděl by sám), tam se
  nekontroluje. (První verze téhož dne kartu vypínala v `DPI.INI` a restartovala DPI: s DSM-1V venku pak zůstala
  vypnutá a BIOS vzal plovoucí sběrnici na 10h za terminál, konzole šla na neexistující seriák.)
- Výchozí hodnoty jsou ve firmwaru (katalog karet podle SAPIemu). INI uvádí jen změny.
- Změna za běhu: příkazy konzole a později web. Uložení zpět do `DPI.INI` přepíše soubor, komentáře zůstanou.

### Ovládání

- Konzole (USB, později telnet):
  - `cards` vypíše karty a porty;
  - `card <jméno> on|off`;
  - `mount <karta> <obraz>`;
  - `config get|set`;
  - `ports` vypíše tabulku portů.
- Z80: Repository API (soubory). Připojování obrazů emulovaných karet z programu na SAPI se dá doplnit později,
  po domluvě s NOBOMIM o kódech (MOUNT 10h je pro mechaniky Sharpu).
- Web (později): stav, obrazy, konfigurace.

## Bezpečnost

- **Repository API zpřístupní celou microSD programům na SAPI**, tedy i `DPI.INI` s heslem k Wi-Fi. Stejně tak
  web nebo FTP. Návrh:
  1. tajné údaje oddělit do vlastního souboru, například `/DPI/SECRET.INI`;
  2. firmware tento soubor (a adresář `/DPI`) v Repository API skryje a odmítne otevřít;
  3. konzole ani web hodnoty z něj nikdy nevypíšou, ukážou jen „nastaveno“.
- Obrazy autora v `ZRMD/` zůstávají. Repository API nemá omezení zápisu, záleží na programu na SAPI.

## K domluvě

1. ~~Jeden `DPI.INI`, nebo více souborů?~~ Jeden `/DPI/DPI.INI`.
2. ~~Pojmenování sekcí~~: souhlas s `[card.<jméno>]` a typy podle názvů SAPI.
3. ~~Tajné údaje~~: `/DPI/SECRET.INI`, skrytý před Repository API.
4. ~~Log~~: `/DPI/LOG.TXT`.
5. **Připojování obrazů ze SAPI (k diskusi).** Jde o obrazy disků emulovaných karet: `.img` pro IDE-1, diskety
   PMD32-SD, 4 MB obraz RAM disku, obraz ROM-1. Otázka je, jestli si je program na SAPI (např. utilita pod CP/M)
   může vybrat a připojit přes Repository API. Unicard to dělá příkazem MOUNT 10h pro mechaniky Sharpu
   (jednotky 0–7), MZPico má FDDMOUNT 10h a MOUNTS 98h. Pro SAPI by to chtělo vlastní čísla jednotek (emulované
   karty) a domluvu s NOBOMIM. Do té doby obrazy jen z `DPI.INI`, konzole a později webu.
