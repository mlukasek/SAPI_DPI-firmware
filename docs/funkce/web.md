# Web a telnet (od 2026-10-16)

DPI má vedle konzole na USB ještě dva přístupy přes Wi-Fi:

- **web** `http://dpi/` (nebo `http://<IP>/`): přehledná stránka se stavem, kartami, disky, porty a konzolí;
- **telnet** `telnet dpi` (port 23): stejná konzole jako na USB, s nápovědou, Tabem, historií a barvami.

Oba používají tutéž tabulku příkazů (`firmware/commands.c`), takže web, telnet i USB říkají vždy totéž.

## Jak web vypadá

Jedna stránka bez knihoven a bez písem z internetu (`firmware/web/index.html`, asi 64 KB, gzip 19 KB), světlý
i tmavý vzhled podle systému (přepínač vpravo nahoře). Logo je karta DPI-1L (`SAPI_DPI-1L/docs/DPI-1L_ikona.svg`). Nahoře stav SAPI, Wi-Fi, SD a čas, přepínač `expert`
(přidá registry a čítače jako v konzoli). Vlevo stránky:

| Stránka | Co na ní je |
|---|---|
| Overview | dlaždice SAPI (reset), DPI (verze, doba běhu, restart), čas (NTP), Wi-Fi (signál), SD karta (jmenovka, obsazení, půjčit do PC), USB; **rám SAPI** jako čelní panely karet jako v sestavě Libora Lasoty (a v SAPIemu): zprava zdroj ZDR (kontrolka, tlačítko RESET), fyzické karty z `[bench]` (JPR první), DPI-1L, pak karty, které DPI emuluje (tyrkysový štítek, klik otevře detail). DPI nezná pozice v rámu, pod panely jsou proto porty |
| Cards | výpis `cards` jako karty, s `expert` i registry |
| Disks & tape | mechaniky PMD32-SD A–D a RPD-1 A–B: vložit (výběr ze souborů na SD, ochrana proti zápisu), vyměnit, vysunout; kazeta DSM-1: nahrát, převinout, chránit, vysunout, nová; RAM disk: zapsat změny, u fyzické ZRD-1V záloha, nahrání, porovnání |
| Ports | mapa všech 256 portů 16 × 16: emulované, fyzické, jen zápis, kolize; pod ní rozsahy |
| Rack | fyzické karty (`bench`): přidat, změnit, odebrat, restart DPI pro použití |
| Network | `wifi` a `net`, hledání sítí, nové připojení |
| SD card & USB | `sd` a `usb`, půjčit kartu do PC a vrátit |
| Configuration | hodnoty v použití, `DPI.INI`, log |
| Console | příkazová řádka v prohlížeči s historií (šipky), rychlá tlačítka, barvy jako v terminálu; příkazy jdou po jednom v pořadí zadání, `cls`, `clear` nebo Ctrl+L smaže výpis (jen na stránce) |

Inspirace (rešerše 2026-10-16): FujiNet (web na zařízení pro nastavení a vkládání obrazů disků), Ultimate 64 /
Ultimate II+ (REST API `/v1/...` v JSON, heslo v hlavičce `X-Password`), ESPHome v3 (karty seskupené podle
zařízení), Minnow Server (celá aplikace v čistém HTML/CSS/JS do 40 KB).

## API

| Požadavek | Odpověď |
|---|---|
| `GET /` | stránka (gzip) |
| `GET /api/v1/status` | JSON: verze, doba běhu, SAPI, čas, Wi-Fi (stav, SSID, IP, jméno, RSSI), SD (jmenovka, systém, velikost, volno, chyby), USB (k čemu je druhý COM port), telnet, heslo, karty s porty |
| `GET /api/v1/view?cmd=X[&detail=1]` | bloky čtecího příkazu konzole jako JSON (`status`, `cards`, `ports`, `bench`, `disk`, `tape`, `ramdisk`, `time`, `wifi`, `net`, `sd`, `config`, `usb`, `sapi`, `dpi`) |
| `GET /api/v1/ports` | mapa portů: rozsahy s emulovanou kartou pro čtení a zápis a fyzickou kartou |
| `GET /api/v1/files?dir=/X` | adresář SD karty (`SECRET.INI` a staré `/DPI.INI` nikdy) |
| `POST /api/v1/cmd[?expert=1][&color=1]` | jeden řádek příkazu v těle, odpověď je text výstupu; s `color=1` s ANSI barvami konzole (stránka Console je převádí na barevný text) |

Bloky `view` vznikají z `sh_head` a `sh_line` (`common/shell.c`, `shell_capture`): `[{"name","info","s","lines":
[{"l","v","s"}]}]`, `s` 1 = v pořádku (konzole zeleně), 2 = problém (červeně). Výstup přes obyčejný `printf` se do
JSON nedostane, proto výpisy používají `sh_line` (pravidlo v `docs/funkce/konzole.md`).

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
name=dpi           ; jméno pro DHCP: http://dpi, když router vede DNS svých klientů
```

## Jak je to uděláno

- `common/web.c`: HTTP/1.0 nad lwIP raw API. Callbacky lwIP (přerušení s nízkou prioritou, jádro 0) jen sbírají
  požadavek (do 2 KB). Hlavní smyčka (`web_poll`) ho obslouží a pošle odpověď po kouscích bez kopírování
  (statická stránka z flash, dynamická z bufferu 16 KB, jedna naráz). 4 spojení, `Connection: close`.
- `firmware/web_api.c`: cesty a JSON. Stránka se při překladu zabalí: `tools/web_embed.py` (gzip, C pole,
  `build/web_assets.c`), CMake ho spustí při každé změně `index.html`.
- `common/telnet.c`: konzole přes `common/tcpser` (telnet: WILL ECHO, WILL SGA), jeden klient.
- `common/shell.c`: více terminálů (USB, telnet), každý má svůj řádek, historii, režim a barvy. Hlášky na
  pozadí jdou do všech, výstup příkazu jen do terminálu, který ho zadal. `shell_capture` pro web zachytí výstup
  jako text nebo bloky jako JSON.

## Poučení z oživení (2026-10-16)

- **mDNS (`dpi.local`) a NetBIOS ve firmwaru nejsou.** Verze s nimi spadla chvíli po připojení k Wi-Fi
  (jádro 0 stálo na `bkpt` obsluhy chyby). Pakety mDNS se staví v přerušení lwIP na 2KB zásobníku jádra 0.
  Jméno přes DHCP stačí: router ho publikuje (`dpi` → `dpi.localdomain` → IP).
- **Hledání pádu bez zastavení jádra:** registr DWT PCSR (`0xE000101C`) za běhu vrací adresu, kde jádro právě je
  (`openocd ... -c init -c "mww 0xE000EDFC 0x01000000" -c "mdw 0xE000101C"`, pak `arm-none-eabi-addr2line`).
  `0xFFFFFFFF` = jádro stojí (v ladicím stavu, třeba na `bkpt` po HardFault). Proměnné jdou číst `mdw`/`mdb`
  za běhu podle adres z `arm-none-eabi-nm -l`.
- **USB po pádu:** Windows si pamatují „Unknown USB Device (Device Descriptor Request Failed)“ a nové firmware
  na tom portu znovu nenabídnou. Pomůže odpojit a připojit kabel nebo „Vyhledat změny hardwaru“ s právy správce.
  `load.py` (picotool přes USB) pak nefunguje, nahrává se přes Debug Probe (`openocd ... program ... verify reset`).
