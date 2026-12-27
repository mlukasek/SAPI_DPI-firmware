# Web a telnet (od 2026-10-16)

DPI má vedle konzole na USB ještě dva přístupy přes Wi-Fi:

- **web** `http://dpi.local/` (mDNS), `http://dpi/` (když router zná jména svých klientů) nebo `http://<IP>/`:
  přehledná stránka se stavem, kartami, disky, soubory, porty a konzolí;
- **telnet** `telnet dpi` (port 23): stejná konzole jako na USB, s nápovědou, Tabem, historií a barvami.

Oba používají tutéž tabulku příkazů (`firmware/commands.c`), takže web, telnet i USB říkají vždy totéž.

## Jak web vypadá

Jedna stránka bez knihoven a bez písem z internetu (`firmware/web/index.html`, asi 270 KB, gzip 83 KB), světlý
i tmavý vzhled podle systému (přepínač vpravo nahoře), **česky nebo anglicky** (níže „Jazyk“). Logo (i favikona) je karta: DPI-1L (`SAPI_DPI-1L/docs/DPI-1L_ikona.svg`), na DPI-1 ji stránka po prvním `/api/v1/status` vymění za DPI-1 (`SAPI_DPI-1/docs/DPI-1_ikona.svg`: Pico v rohu, 11 obvodů). V rámu má DPI-1 svůj čelní panel: SD, RST (reset Pico), BTN, LED D3, 3V3 (D4). Nahoře stav SAPI, Wi-Fi, SD a čas, přepínač `expert`
(přidá registry a čítače jako v konzoli). Vlevo stránky:

| Stránka | Co na ní je |
|---|---|
| Overview | dlaždice SAPI (reset), DPI (verze, doba běhu, restart), čas (NTP), Wi-Fi (signál), SD karta (jmenovka, obsazení, půjčit do PC), USB; **rám SAPI** jako čelní panely karet jako v sestavě Libora Lasoty (a v SAPIemu; u FRB30 linek DSM-1 a DSP-1 port a rychlost, u kazety KAZ): zprava zdroj ZDR (kontrolka, tlačítko RESET), fyzické karty z `[bench]` (JPR první), DPI-1L, pak karty, které DPI emuluje (tyrkysový štítek, klik otevře detail). DPI nezná pozice v rámu, pod panely jsou proto porty. Vypnuté emulované karty jde přepínačem ve vysvětlivkách skrýt (prohlížeč si to pamatuje). Na panelu DPI-1 svítí LED D3 podle `[bus] led` (stav z DPI), 3V3 žlutě |
| Cards | nahoře **Add a card** (katalog `GET /api/v1/catalog`: karta, typ, báze, kolik RAM ubude cache; `card add`), u každé karty **Disable** a **Remove** (`card remove`, záloha `DPI.BAK`), vypnuté karty sbalené v „Disabled, settings kept“ s **Enable** a **Remove** (`enable=` v `DPI.INI`, vše nabídne restart DPI; v rámu na Overview je vypnutá karta zašedlá, klik ji zapne, odebraná karta z rámu zmizí); pod kartami **Lines**: kdo je na sériových linkách, DCD; tlačítko pro registry a čítače (= přepínač expert); výpis `cards` jako karty, s `expert` i registry |
| Memory | jen DPI-1: paměť SAPI jako bus master, výpis hex a text s KOI-8 (RAM, obrazovka AND-1V, stránka CGA-1V), zápis bajtu kliknutím, stažení BIN/HEX, nahrání souboru a spuštění; **Screen:** obraz AND-1V a CGA-1V z videopaměti, uložení PNG ([sapimem.md](sapimem.md)) |
| Debug | jen DPI-1: lehký debugger, program SAPI zastavený přes NMI, registry (změna kliknutím), pokračování, Step a Over, body přerušení (klik na řádek kódu), kód od PC nebo od adresy s mnemonikami Zilog nebo Intel 8080, zásobník ([debug.md](debug.md)) |
| Disks & tape | **oko** u každého obrazu (diskety, disk IDE, kazeta, obraz emulovaného RAM disku): prohlížeč ze stránky Files jen ke čtení, u disku rovnou adresář CP/M (od 2026-12-27); **disk IDE** karty IDE-1 (obraz a velikost; vyměnit jde jen v `DPI.INI` a restartem DPI); mechaniky PMD32-SD A–D, RPD-1 A–B a FDC-1 / MFC-1A A–D (DPI-1): vložit (výběr ze souborů na SD, ochrana proti zápisu), vyměnit, vysunout; kazeta DSM-1: nahrát, převinout, chránit, vysunout, nová; RAM disk: zapsat změny, u fyzické ZRD-1V záloha, nahrání, porovnání |
| Files | soubory na SD kartě: procházení složek (adresa `#files/DPI/...`, funguje Zpět), velikost a datum, stažení s průběhem a zrušením. Soubor, který má emulovaná karta otevřený pro zápis (vložená disketa, disk IDE, RAM disk, kazeta), má místo tlačítka značku „in use“ (nejdřív vysunout; obraz s ochranou proti zápisu stáhnout jde). **Nahrání** tlačítkem Upload (i víc souborů) nebo přetažením na seznam, s průběhem a zrušením; existující soubor jen po potvrzení „Replace“. U každé položky přejmenování (tužka) a smazání (koš, s potvrzením; složka jen prázdná), nahoře New folder. Složka `/DPI` tlačítka nemá. **Od 2026-11-18:** zaškrtnutím víc položek a lišta **Move to / Copy to / Delete** (výběr cílové složky v okně); řádky jdou **přetáhnout** na složku, na `..` nebo na cestu nahoře (přesun, s Ctrl kopie); soubory i **celé složky z PC** jdou pustit na seznam nebo na složku (složky se založí); při více nahrazeních Přeskočit vše / Nahradit vše. Kopie běží na DPI s průběhem a zrušením. **Prohlížeč** (oko u souboru): text KOI-8 (SAPI) nebo UTF-8 (pozná sám; text CP/M končí prvním ^Z), hex výpis se znaky KOI-8, po 8 KB (PgUp, PgDn); u obrazu disku i **adresář CP/M** (RAM disk ZRD-1V/ZRMD-1 4 MB, PMD32-SD 2MB, disketa 8" `.8SD`/`.SAP`/FDC 256 256 B, RMD-1 256 KB a 1 MB): uživatel, jméno, velikost, R/O a SYS, poškozené položky zvlášť. Obraz vložený v mechanice prohlížet nejde (FatFs ho má zamčený), jen vysunutý |
| Ports | mapa všech 256 portů 16 × 16: emulované, fyzické, jen zápis, kolize; pod ní rozsahy |
| Rack | fyzické karty (`bench`): přidat, změnit, odebrat, restart DPI pro použití; sloupec „in the rack“ (`bench check`: ✓ odpovídá, ✗ neodpovídá, ? nejde ověřit; na DPI-1 i paměťové karty RAM-1V, AND-1V, CGA-1V) a tlačítko Check now. Stejné fajfky jsou na přehledu pod fyzickými kartami v rámu |
| Network | `wifi` a `net`, hledání sítí, nové připojení |
| SD card & USB | `sd` a `usb`, půjčit kartu do PC a vrátit |
| (každá stránka) | **červený pruh**, když něco z `DPI.INI` při startu neprošlo (kolize portů, chybná hodnota), s odkazy na editor a log; vedle nadpisu „loading …“, když odpověď DPI trvá déle než 350 ms |
| Configuration | hodnoty v použití; **editor `DPI.INI`** (před uložením kontrola TCP portů, USB a hodnot linek; Save uloží starou verzi jako `/DPI/DPI.BAK`, konce řádků CRLF zachová; změna platí po Restart DPI); celý log |
| Console | příkazová řádka v prohlížeči s historií (šipky), rychlá tlačítka, barvy jako v terminálu; příkazy jdou po jednom v pořadí zadání, `cls`, `clear` nebo Ctrl+L smaže výpis (jen na stránce) |
| Terminal | **terminál na emulované sériové lince** (od 2026-10-21): konzole CP/M na DSM-1V bez PuTTY, vedle telnetu a USB; výběr linky, obrazovka 80 sloupců, šipky jako WordStar ([terminal.md](terminal.md)) |

Inspirace (rešerše 2026-10-16): FujiNet (web na zařízení pro nastavení a vkládání obrazů disků), Ultimate 64 /
Ultimate II+ (REST API `/v1/...` v JSON, heslo v hlavičce `X-Password`), ESPHome v3 (karty seskupené podle
zařízení), Minnow Server (celá aplikace v čistém HTML/CSS/JS do 40 KB).

## Obraz v použití (2026-12-03)

Soubor, který má emulovaná karta otevřený (štítek „in use“), jde na stránce Files **zobrazit a stáhnout** a jde ho
zkopírovat na kartě, stejně přes FTP: čte se přes kartu (`sdg_open_read`, `common/sdguard.c`), stáhne se obraz, jak je
v tu chvíli (popis ve [ftp.md](ftp.md)). Přejmenovat, přesunout, smazat ani přepsat ho dál nejde, nejdřív vysunout.
Prohlížeč tak ukáže i adresář CP/M běžícího obrazu disku. U disku IDE (násobek 8 MB, nejvýš 16 slotů) se vybírá
slot: `B:` = slot 0, `C:` = slot 1, dál podle čísla; čte se vždy jen adresář vybraného slotu (24 KB). Ověřeno na DPI-1 s `/IDE/SAPI_HDD.IMG` (128 MB, disk B:
a C:): stažení, prohlížeč a FTP dávají stejná data, kopie na kartě běží a zrušená uklidí dočasný soubor.

## Popisky tlačítek (2026-12-03)

Tlačítka, u kterých z nápisu není jasné, odkud a kam jdou data, mají popisek (`title`, ukáže se po najetí myší),
česky i anglicky přes slovník `CS`. Hlavně RAM disk, kde jsou česky vedle sebe „Načíst“ (záloha ze SD karty do
karty) a „Nahrát“ (soubor z PC do karty) a u „Uložit“ nebylo vidět kam (Martin ráno obnovoval obsah ZRD-1V po
vybitém superkapacitoru a nebyl si jistý). Dál disky a kazeta, zápis změn na SD, reset SAPI, restart DPI, půjčení
SD karty do PC, karty (přidat, vypnout, odebrat), Rám (Check now, test karet), Files (nová složka, nahrání),
`DPI.INI` (uložit, vrátit), paměť SAPI (stažení, nahrání souboru) a Wi-Fi. Kontrola `tools/web_i18n_check.mjs`:
žádný nový popisek nezůstal anglicky. Nový popisek: `title:` u tlačítka a stejný anglický text s překladem do `CS`
(oddíl „tooltips of the buttons“).

## Jazyk (2026-10-20)

- **Česky nebo anglicky:** automaticky podle jazyka prohlížeče (cs, sk: česky, jinak anglicky), ručně tlačítkem
  **CZ / EN** vpravo nahoře vedle přepínače vzhledu; volba se pamatuje v prohlížeči (`localStorage` `dpi.lang`).
- **Česky je jen GUI stránky** (Martin): nadpisy, tlačítka, popisky, nápovědy, dialogy a hlášky, které skládá
  stránka. Co říká firmware, zůstává anglicky jako v konzoli: bloky výpisů (`.kv`, nadpis a štítek bloku s třídou
  `fw`), konzole, log, výstupy v `<pre>`, odpovědi příkazů v hláškách.
- **Jak je to uděláno:** kód stránky píše anglicky jako dřív. Slovník `CS` (anglický text → český) a vrstva
  `tr()`/`trNode()` s `MutationObserver` přeloží každý text, který se do stránky dostane (i `title`
  a `placeholder`). `{}` v klíči je libovolný text, `{t}` text, který se sám přeloží (např. důvod zastavení
  debuggeru); delší klíče se zkouší dřív. Texty složené v kódu z kousků a texty uvnitř přeskakovaných prvků
  (konzole, kód debuggeru) jdou přes `T(klíč, části…)`, české množné číslo přes `plural()`. Klíče jen pro `T()`
  (jako vzor nad vším textem by chytaly moc) jsou v `CS_T`. Co ve slovníku chybí, zůstane anglicky.
- **Nový text na stránce:** přidat ho do `CS` (přesně tak, jak se na stránce objeví, bez okrajových mezer).
  Kontrola: `tools/web_proxy.py` (stránka z disku, `/api` do DPI, bez nahrání firmwaru), headless Chrome
  s `--lang=cs-CZ` a `tools/web_i18n_check.mjs`: projde všechny stránky a vypíše texty bez českých znaků mimo
  přeskakované prvky (2026-10-20 zbyla jen jména, příkazy a texty firmwaru). Česká návěští v CSS
  (`VYPNUTÁ` na panelu vypnuté karty, `načítám …`) přes `:lang(cs)`.
- Stránka tím narostla z 45 KB na 56 KB gzip.

## API

| Požadavek | Odpověď |
|---|---|
| `GET /` | stránka (gzip) |
| `GET /api/v1/status` | JSON: verze, doba běhu, SAPI, čas, Wi-Fi (stav, SSID, IP, jméno, RSSI), SD (jmenovka, systém, velikost, volno, chyby), USB (k čemu je druhý COM port), telnet, heslo, karty s porty |
| `GET /api/v1/view?cmd=X[&detail=1]` | bloky čtecího příkazu konzole jako JSON (`status`, `cards`, `ports`, `bench`, `disk`, `tape`, `ramdisk`, `time`, `wifi`, `net`, `sd`, `config`, `usb`, `sapi`, `dpi`) |
| `GET /api/v1/ports` | mapa portů: rozsahy s emulovanou kartou pro čtení a zápis a fyzickou kartou |
| `GET /api/v1/catalog` | karty, které DPI umí emulovat: jméno, sekce, typy, popis, báze (pevná?), stav (`on`, `off`, `none`), RAM; cache RAM disku a její minimum (2026-10-19) |
| `GET /api/v1/files?dir=/X` | adresář SD karty (`more` 1 = víc položek, než se vešlo do odpovědi 16 KB, asi 230): `n` jméno, `s` velikost, `d` složka, `t` datum, `u` 1 = otevřený emulovanou kartou pro zápis (FatFs ho podruhé neotevře; zkouší se jen u jmen, která mají karty otevřená: otevřít všech 22 souborů `/PMD32` drželo hlavní smyčku 46 ms) (`SECRET.INI` a staré `/DPI.INI` nikdy) |
| `PUT /api/v1/file?path=/X/Y[&overwrite=1]` | nahrání: tělo je soubor. 409 = existuje (bez `overwrite`), otevřený kartou, nebo je to složka; 403 = `SECRET.INI`, `/DPI.INI`; 404 = složka není; 503 = běží jiné nahrávání nebo je karta v PC; 507 = plná karta. Odpověď `{"ok","path","size","ms"}` |
| `DELETE /api/v1/file?path=/X` | smazání souboru nebo prázdné složky (409 = složka není prázdná nebo soubor otevřený kartou) |
| `POST /api/v1/rename?from=/X&to=/Y` | přejmenování nebo přesun souboru či složky (409 = cíl existuje nebo je otevřený, nebo je ve složce obraz otevřený kartou; 400 = složka do sebe) |
| `POST /api/v1/copy?from=/X&to=/Y[&overwrite=1]` | kopie souboru nebo celé složky na kartě na pozadí (2026-11-18, `common/filecopy.c`); 409 = cíl existuje (soubor jen bez `overwrite`, složka vždy), 400 = do sebe, 403 = `SECRET.INI`, 503 = běží jiná kopie nebo nahrávání, karta v PC, nebo pool nedal stránku |
| `GET /api/v1/peek?path=/X/Y&from=N&len=M` | část souboru pro prohlížeč, binárně: `len` nejvýš 16 KB (výchozí 8 KB), záporné `from` = od konce; 404 = není nebo `SECRET.INI`, 409 = otevřený kartou, 503 = běží stažení (sdílí jeho `FIL`) |
| `GET /api/v1/copy` | stav kopie: `state` (`idle`, `copying`, `verifying`, `done`, `error`), `from`, `to`, `now`, `files`, `bytes`, `file_bytes`, `file_size`, `ms`, `error` |
| `DELETE /api/v1/copy` | zastavit kopii: co je hotové, zůstane, rozpracovaný soubor zmizí |
| `POST /api/v1/mkdir?path=/X` | nová složka (409 = existuje) |
| `GET /api/v1/xfer?id=N` | CRC32 a počet bajtů, které poslal stream N (hlavička `X-Stream` u stažení souboru a RAM disku) |
| `GET /api/v1/ramdisk[?format=bin]` | obsah emulovaného RAM disku jako Intel HEX (nebo binárně), jak ho vidí Z80 ([ramdisk_hex.md](ramdisk_hex.md)) |
| `PUT /api/v1/ramdisk[?format=bin]` | soubor do emulovaného RAM disku: HEX jen svoje bajty na svoje adresy, BIN od 000000 |
| `GET /api/v1/mem?addr=&len=[&map=][&format=bin\|hex]` | paměť SAPI (DPI-1): bez `format` JSON pro výpis (nejvýš 4 KB), jinak stažení ([sapimem.md](sapimem.md)) |
| `PUT /api/v1/mem?addr=[&map=]&format=bin\|hex` | do paměti SAPI: BIN od `addr`, HEX na své adresy, každý kus přečtený zpět |
| `GET /api/v1/file?path=/X/Y` | stažení souboru (`Content-Disposition: attachment`); 409 = má ho otevřený emulovaná karta, 503 = karta je v PC nebo běží jiné stažení |
| `POST /api/v1/cmd[?expert=1][&color=1]` | jeden řádek příkazu v těle, odpověď je text výstupu; s `color=1` s ANSI barvami konzole (stránka Console je převádí na barevný text) |
| `GET/POST /api/v1/term?line=&from=` | terminál DPI na sériové lince: co SAPI poslalo od `from`, tělo POST jsou klávesy ([terminal.md](terminal.md)) |

Bloky `view` vznikají z `sh_head` a `sh_line` (`common/shell.c`, `shell_capture`): `[{"name","info","s","lines":
[{"l","v","s"}]}]`, `s` 1 = v pořádku (konzole zeleně), 2 = problém (červeně). Výstup přes obyčejný `printf` se do
JSON nedostane, proto výpisy používají `sh_line` (pravidlo v `docs/funkce/konzole.md`).

## Kontrola celého přenosu (CRC32, 2026-10-17)

Jednotlivé vrstvy mají vlastní kontroly:
- Wi-Fi: CRC32 rámce a MIC u WPA2.
- TCP: součet, číslování a opakování.
- Intel HEX: součet na řádku.
- SD karta: CRC7 příkazů a CRC16 každého bloku v režimu SPI (`SD_CRC_ENABLED`).

Navíc se kontroluje celý soubor mezi prohlížečem a DPI:
- **Stažení:** DPI počítá CRC32 bajtů, které čte do streamu (`web_crc32` v `common/web.c`, tabulka po 4 bitech,
  64 B RAM). Odpověď má hlavičku `X-Stream: N`. Stránka počítá CRC32 toho, co přišlo, a pak se zeptá
  `/api/v1/xfer?id=N`. Při neshodě soubor neuloží a ohlásí to červeně, při shodě je v hlášce „CRC32 … ok“.
- **Nahrání:** DPI počítá CRC32 bajtů předaných k zápisu a vrátí ho v odpovědi (`"crc"`). Stránka ho porovná
  s CRC32 souboru u sebe. Neshoda znamená nahrát znovu.

Ověřeno: záloha ZRD-1V 10 MB (`755356FD`, stejné jako soubor v PC spočítaný v Pythonu), `DPI.INI`, náhodný
soubor 300 KB nahraný a zpět, podvržené špatné CRC stránka odmítla.

## Bezpečnost

- Každý požadavek na `/api` musí mít hlavičku **`X-DPI: 1`**. Cizí stránka ji v prohlížeči nepošle bez
  předchozího dotazu (CORS), který DPI nezná. Jinak by stačila návštěva zlé stránky na počítači v síti a ta by
  přes prohlížeč mohla resetovat SAPI (CSRF).
- `view` spustí jen čtecí příkazy ze seznamu, akce jdou jen přes `POST /api/v1/cmd`.
- **Heslo** (volitelné): `[web] password=...` v `/DPI/SECRET.INI`, platí pro web i telnet. Stránka se zeptá
  a pošle ho v hlavičce `X-Password`, telnet se zeptá před výzvou (3 pokusy). Firmware drží jen jeho otisk
  (FNV-1a 64) a soubor čte znovu po minutě. Bez hesla smí kdokoli v síti všechno, co konzole.
- HTTP bez šifrování: heslo jde po síti čitelně. Na domácí síť stačí, do internetu DPI nepouštět.

## Nastavení (`DPI.INI`)

```ini
[console]
telnet=23          ; port telnetu, 0 = vypnuto
[web]
port=80            ; 0 = vypnuto
name=dpi           ; jméno v síti: mDNS http://dpi.local, DHCP http://dpi (když router vede DNS svých klientů)
```

**Víc DPI-1L v jedné síti:** každé může mít v `[web] name` své jméno (písmena, číslice, pomlčka), změna platí
po restartu DPI (editor `DPI.INI` na stránce Configuration). Když mají dvě stejné, druhé to pozná (mDNS se
před ohlášením ptá, jestli jméno už někdo nemá, a hlídá to i potom) a vezme si `dpi-2`, `dpi-3` ... jako
tiskárny. Zapíše to do logu, `wifi` ukáže jméno červeně s důvodem a web ho má vlevo dole. `DPI.INI` se nemění,
další start zkusí zase `dpi`. lwIP sám při konfliktu jen přestane jméno ohlašovat (v `mdns.c` je na tom místě
TODO), přejmenování dělá `common/wifi.c` (`mdns_result`, `mdns_poll`). Vyzkoušet bez druhého DPI:
`python tools/mdns_claim.py dpi` se z PC za `dpi.local` vydává (2026-10-17: DPI přešlo na `dpi-2.local` za běhu
i při startu, po skončení skriptu a restartu zpět na `dpi.local`; Windows si cizí odpověď pamatují 120 s).

## Jak je to uděláno

- `common/web.c`: HTTP/1.0 nad lwIP raw API. Callbacky lwIP (přerušení s nízkou prioritou, jádro 0) jen sbírají
  požadavek (do 2 KB). Hlavní smyčka (`web_poll`) ho obslouží a pošle odpověď po kouscích bez kopírování
  (statická stránka z flash, dynamická z bufferu 16 KB, jedna naráz). 4 spojení, `Connection: close`.
  **Sloty (od 22. 10.):** spojení, které nepošle celý požadavek, slot uvolní po 5 s (dřív 10 s); při plných slotech
  dostane místo nové spojení a zavře se nejstarší, které víc než 1 s neposlalo ani bajt (rezervní spojení prohlížeče);
  RST jen když takové není. Upload (od posledních bajtů), odložená odpověď a odesílání (od posledního potvrzení)
  mají dál 30 s. **Stránka:** GET a HEAD se při chybě sítě nebo 503 tiše zopakují po 0,3 s a 1 s, POST, PUT
  a DELETE nikdy (nejde poznat, jestli došly); stav se ptá jen jednou naráz s limitem 10 s.
  Stažení souboru jde kruhem 8 KB (`WEB_STREAM_BUF`): hlavní smyčka čte ze SD po 2 KB mimo zámek lwIP, kus se
  přepíše až po potvrzení od klienta; lwIP heap (16 KB, sdílí ho telnet a NET) se nepoužije. Rychlost asi
  870 KB/s (4 MB za 4,8 s), obsah ověřený proti kartě v PC. Jedno stažení naráz.
- Cesta z dotazu se čistí (`clean_path`): žádné prázdné části, `.`, `..`, jméno končící tečkou nebo mezerou ani
  znaky `\:*?"<>|`. FatFs by jinak otevřel i `/DPI/./SECRET.INI` nebo `//DPI/SECRET.INI` (2026-10-17 se tak
  `SECRET.INI` dal stáhnout). Navíc se otevřený soubor porovná s `SECRET.INI` jako položka adresáře.
- Nahrání (`PUT`, 2026-10-17): `web.c` předá obsluze hned hlavičky (stav `C_HEAD`), tělo pak teče kruhem 16 KB
  (`WEB_UPLOAD_BUF`, víc než okno TCP 11,7 KB) a hlavní smyčka ho po 2 KB zapisuje (`put`). Okno TCP se otevře
  (`tcp_recved`) až po zápisu, takže pomalá karta odesílatele přibrzdí. Zápis jde do `~DPIUPL.TMP` ve stejné
  složce a přejmenuje se až po celém těle; přerušené nahrání ho smaže a starý soubor zůstane. Jedno nahrání
  naráz. Naměřeno: 4 MB za 5,5 s (760 KB/s), z prohlížeče 3 MB asi 970 KB/s, obsah ověřený stažením; hlavní
  smyčka při zápisu nejvýš 24 ms. Záznam do logu (nahráno, přerušeno).
  **Ztracený první segment (oprava 2026-12-05):** lwIP po jeho opakování předá najednou i segmenty, které mezitím
  přišly (fronta mimo pořadí, řetěz až 11,7 KB). Dřív se celý řetěz kopíroval do bufferu požadavku (2 KB), ten
  přetekl a nahrání dostalo **413 „too large“**, i soubor 3 KB; náhodně, spíš u velkých souborů na horší Wi-Fi.
  Teď jde tělo za hlavičkami PUT rovnou do kruhu nahrání a okno TCP se mu otevře až po zápisu. Test na PC
  `tests/host/web_test.c` (lwIP nahrazené, řetězy segmentů, okno, 413 u dlouhých hlaviček): s opravou vše
  PASS, se starým `web.c` řetězy 413. Velikost souboru web neomezuje (128 MB za 156 s, 840 KB/s).
- Mazání, přejmenování a nová složka (2026-10-17) hlídají totéž co nahrání (`changeable`): čistá cesta, nikdy
  `SECRET.INI` ani `/DPI.INI` (ani jako nové jméno, ani pod jiným zápisem), ne složka `/DPI`, ne `~DPIUPL.TMP`;
  soubor otevřený kartou odmítne zámek FatFs (`FR_LOCKED`). Každá změna jde do logu.
- **Pravidla cest jsou sdílená** (`common/sdguard.c`, 2026-11-18): web, MCP, kopie a později FTP. Navíc: složku, ve které
  je obraz otevřený emulovanou kartou, nejde přesunout ani přejmenovat (FatFs zamyká jen samotný soubor a karta by
  zůstala s cestou, která už neexistuje; PMD32 drží cestu vůči své složce, `pmd32_root()`).
- **Kopie** (`common/filecopy.c`, 2026-11-18): jedna naráz, 2 KB za průchod hlavní smyčky. Soubor jde do `~DPICPY.TMP`
  v cílové složce, pak se přečte zpět a porovná CRC32 s originálem a teprve potom přejmenuje; zastavení, plná karta
  nebo odevzdání karty do PC (`dpi_sd_leaving`) nenechají půlku souboru pod správným jménem. Složka se kopíruje celá
  (nejvýš 8 úrovní), skryté a systémové položky a `SECRET.INI` ne. Buffer a oba soubory jsou ve stránce půjčené
  z poolu jen po dobu kopie; při kopii nejde nic měnit (503). Naměřeno: 4 MB za 12 s i s kontrolním čtením
  (340 KB/s; karta čte 2× a zapisuje 1×), složka se složkami a českými jmény shodná bajt po bajtu.
- **Adresář CP/M obrazu** skládá stránka (2026-11-18): přes `peek` přečte jen záznamy adresáře (RAM disk 32 KB od 8000h,
  PMD32 2MB 8 KB od 0, disketa 8" stopa 2 s prokládáním 6 nebo bez něj, podle toho, co dá platnější položky, RMD-1 záznam
  na `sektor·64K + stopa·128`; DPB ze SAPIemu `docs/desky`). Velikost souboru je menší z toho, co říká poslední položka
  (extent, záznamy), a z jeho bloků: poškozené položky RAM disku (uživatelé 4, 10, 11, jména s `*`, `:`) jinak daly 59 MB.
- **`PICO_MALLOC_PANIC=0`** (`firmware/CMakeLists.txt`): FatFs si u `f_mkdir` (`dir_clear`) říká o 32 KB a při
  neúspěchu zkusí menší kus. SDK ale při nedostatku paměti volá `panic("Out of memory")`: první nová složka
  z webu DPI zastavila (jádro na `bkpt`, nalezeno přes Debug Probe: registry, text `panic` ze zásobníku). Teď
  `malloc` vrátí NULL a FatFs si poradí.
- Nahrání bez `Content-Length` (chunked, např. `curl -T -`) odmítne 411: dřív by se uložil prázdný soubor.
- Záložka Log stránky Configuration čte `LOG.TXT` přes `GET /api/v1/file` (celý, nejnovější dole): výpis
  příkazu `config log` se do 16 KB odpovědi nevešel a ukazoval jen začátek.
- mDNS (`dpi.local`, služba `_http._tcp`) z lwIP, spustí se po prvním připojení k Wi-Fi (`common/wifi.c`).
- `firmware/web_api.c`: cesty a JSON. Stránka se při překladu zabalí: `tools/web_embed.py` (gzip, C pole,
  `build/web_assets.c`), CMake ho spustí při každé změně `index.html`.
- `common/telnet.c`: konzole přes `common/tcpser` (telnet: WILL ECHO, WILL SGA), jeden klient.
- `common/shell.c`: více terminálů (USB, telnet), každý má svůj řádek, historii, režim a barvy. Hlášky na
  pozadí jdou do všech, výstup příkazu jen do terminálu, který ho zadal. `shell_capture` pro web zachytí výstup
  jako text nebo bloky jako JSON.

## Poučení z oživení (2026-10-16 a 17)

- **Pád s mDNS 2026-10-16:** v `lwipopts.h` chybělo `LWIP_NUM_NETIF_CLIENT_DATA 1`. `mdns_resp_init()` si bere
  slot na netif a bez něj skončí v `LWIP_ASSERT`, v Pico SDK to je `panic()` a `bkpt` (Debug Probe ukázal jádro
  stojící). Tehdy jsme to přisoudili zásobníku a mDNS vyhodili; 2026-10-17 vráceno se správným nastavením.
- **Zásobník jádra 0** (2026-10-17, `common/stackmon.c`, `dpi` v režimu expert): lwIP mDNS má rámce až 2 KB
  (`mdns_handle_probe_tiebreaking` 2104 B, `-fstack-usage`) a běží v přerušení lwIP nad hlavní smyčkou. Jádro 0
  mělo jen 4 KB, než by přepsalo zásobník jádra 1 (emulace sběrnice); první měření s mDNS ukázalo 3840 B. Jádro 1
  má proto zásobník ve spodních 2 KB scratch X (`devio_start`), jádro 0 souvislých 6 KB. Pak naměřeno: po startu
  1624 B, s Wi-Fi 2048 B, po 3 minutách dotazů a vyhledávání `dpi.local` 2160 B; jádro 1 jen 104 B. Velikosti rámců: přeložit
  s `-DCMAKE_PROJECT_INCLUDE=` souborem `add_compile_options(-fstack-usage)` do jiné složky a seřadit `*.su`.
- **Čas v obsluze spojení:** `now - c->t0` bez znaménka. Callback lwIP (přerušení) zapíše `t0` mezitím, takže
  bývá novější než `now` a rozdíl přeteče na „30 s bez pokroku“: stažení se utnulo uprostřed. Teď `int32_t`.
  Nejspíš to byla i příčina asi 1 z 300 dotazů zavřených bez odpovědi z 2026-10-16.
- Jméno přes DHCP funguje i bez mDNS: router ho publikuje (`dpi` → `dpi.localdomain` → IP).
- **Hledání pádu bez zastavení jádra:** registr DWT PCSR (`0xE000101C`) za běhu vrací adresu, kde jádro právě je
  (`openocd ... -c init -c "mww 0xE000EDFC 0x01000000" -c "mdw 0xE000101C"`, pak `arm-none-eabi-addr2line`).
  `0xFFFFFFFF` = jádro stojí (v ladicím stavu, třeba na `bkpt` po HardFault). Proměnné jdou číst `mdw`/`mdb`
  za běhu podle adres z `arm-none-eabi-nm -l`.
- **USB po pádu:** Windows si pamatují „Unknown USB Device (Device Descriptor Request Failed)“ a nové firmware
  na tom portu znovu nenabídnou. Pomůže odpojit a připojit kabel nebo „Vyhledat změny hardwaru“ s právy správce.
  `load.py` (picotool přes USB) pak nefunguje, nahrává se přes Debug Probe (`openocd ... program ... verify reset`).
