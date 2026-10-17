# USB: konzole, SD karta jako USB disk pro PC, druhý COM port

USB zařízení DPI-1L má kromě konzole i disk (MSC), takže SD kartu jde na chvíli „půjčit“ do Windows,
porýpat se v ní a vrátit ji DPI. Modul `common/usb`.

## USB zařízení

| Rozhraní | Co | Poznámka |
|---|---|---|
| 0, 1 | konzole (CDC) | dál **COM14**: stejné VID/PID (2E8A:0009) a sériové číslo jako dřív |
| 2 | reset (Raspberry Pi) | `picotool` a `tools/load.py` fungují jako dřív, Windows nepotřebuje ovladač (MS OS 2.0) |
| 3 | disk (MSC) | „DPI-1L SD card“, bez média, dokud není karta půjčená |

- Popis zařízení je v `common/usb.c` místo výchozího z `pico_stdio_usb` (`PICO_STDIO_USB_USE_DEFAULT_DESCRIPTORS=0`).
  `common/usb/tusb_config.h` zapíná MSC jen v krocích, které linkují `dpi_usb`.
- Zpracování USB zůstává na pozadí v přerušení `pico_stdio_usb` s nízkou prioritou (jádro 0). Sektory se čtou a
  zapisují přímo v callbacku TinyUSB. Odpověď „ještě nepřipraveno“ by TinyUSB volalo znovu dokola v tomtéž
  přerušení a hlavní smyčka by se nedostala ke slovu.
- Flash +5 KB, RAM +4,7 KB (buffer 4 KB = 8 sektorů na jedno volání).

## Půjčení karty

- **Kartu má vždy jen jeden vlastník.** Při půjčení DPI zavře soubor a adresář Repository API (zapíše změny), uloží
  si aktuální adresář a odpojí FatFs. PC pak čte a zapisuje sektory. Při vrácení DPI FatFs znovu připojí a vrátí
  adresář.
- Během půjčení vrací Repository API na souborové příkazy **chybu 6, FatFs 12** (NOT_ENABLED). RESET projde.
  Wi-Fi, NET a nastavení z `DPI.INI` (načtené při startu) běží dál.
- Kartu PC půjčí:
  - **`DPI SDCARD PC`** pod CP/M (příkaz Repository API **SDCARD B0h**, parametr 1);
  - **`sd pc`** v konzoli.
- Kartu DPI dostane zpět:
  - **`DPI SDCARD SAPI`** (B0h, parametr 0) nebo `sd sapi`. **Doporučená cesta:** Windows ukážou prázdnou čtečku a
    konzole zůstane;
  - **„Vysunout“ ve Windows:** Windows „bezpečně odeberou“ **celé** zařízení DPI-1L včetně konzole COM14 (i se dvěma
    LUNy jako čtečka karet, vyzkoušeno). Disku nic nepošlou, jen se ho přestanou ptát. DPI to pozná, když 5 s
    nepřijde žádný příkaz (`PC_IDLE_MS`; Windows se ptají TEST UNIT READY asi 1× za sekundu, i když disk nepoužívají),
    a kartu si vezme. Konzole se vrátí až po přepojení kabelu: Windows zařízení drží jako „připravené k odebrání“
    (Správce zařízení: kód 47) a nové připojení z DPI ani restart DPI nepomůže (vyzkoušeno 2026-10-17, port zůstal
    zablokovaný). Na webu vracet tlačítkem „Take the card back“ (stránka SD card & USB), ne vysunutím ve Windows;
  - odpojením USB.
- **Pojistka (2026-10-17):** když PC v posledních 3 s zapisovalo na kartu, vrácení (`sd sapi`, web, `DPI SDCARD
  SAPI`) odpoví „busy“ a kartu nechá PC: Windows možná ještě dopisují soubor, FAT nebo adresář. Windows mají u
  karty výchozí „Rychlé odebrání“ (bez zpožděné mezipaměti zápisu), takže po dokončení kopírování je na kartě
  všechno. Ověřeno: 3 MB zkopírované ve Windows, vrácení během kopírování odmítnuto, soubor celý (MD5).
  `DPI.COM` pak napíše „The PC is still writing to the card: let it finish, then again.“
- Zápůjčky a vrácení (i s důvodem) se zapisují do `/DPI/LOG.TXT`.
- Pico je napájené ze sběrnice SAPI, takže ho přepojení USB nerestartuje.

## SDCARD B0h (rozšíření DPI)

Názvy `SDCARD PC` / `SDCARD SAPI` vybral Martin (původně DISK / DISK OFF): říkají, s čím se manipuluje a kam
karta jde. `DPI SDCARD` bez parametru jen vypíše, kde karta je.

| Parametr | Akce | Výstup (1 B) | Chyby |
|---|---|---|---|
| 01 | půjčit kartu PC | 01 = karta u PC | 5 = na USB není PC, 6 = není karta |
| 00 | vrátit kartu pro SAPI | 00 = karta u SAPI (DPI) | |
| FF | jen zjistit stav | 00/01 | |

Kód je z rozsahu B0–BFh, který navrhujeme NOBOMIMU pro rozšíření DPI (`docs/unicard_mzpico.md`). Zatím je to
předběžné.

## Konzole

- `sd`: kde je karta (SAPI nebo PC), chyby SD.
- `usb`: oba COM porty (k čemu je druhý, např. „DSM-1 line A, 10h“, a jestli ho má PC otevřený), kde je SD karta,
  při zápůjčce sektory a chyby. Po `expert` navíc počet TEST UNIT READY, doba od posledního příkazu PC a čítače
  druhého COM portu (DTR, SOF, uspání, bajty).
- `sd pc`, `sd sapi`: přes Repository API (B0h), stejně jako `DPI.COM`.

## Zajímavá místa v kódu

- `tud_msc_read10_cb` / `tud_msc_write10_cb` v `common/usb.c`: rovnou `read_blocks` / `write_blocks` ovladače SD.
  Je to bezpečné jen proto, že FatFs je odpojený. Ovladač čeká na DMA aktivně a jeho mutex je volný.
- `usb_disk_return`: běží na jádru 0 stejně jako přerušení USB, takže žádný callback sektoru není rozpracovaný.
- `usb_poll`: tři důvody k vrácení (vysunutí, odpojené USB, PC se 5 s neptá).

## Výsledky (2026-10-15, `docs/mereni.md`)

| Zkouška | Výsledek |
|---|---|
| Windows po nahrání | COM14 zůstal, přibyl „USB Mass Storage Device“, `load.py` dál funguje |
| `sd pc` | F: „SAPI_DPI-1L“, FAT32, 30 GB |
| čtení / zápis 4 MB z Windows | 676 / 742 KB/s |
| soubor zapsaný Windows, čtený přes DPI | stejný součet bajtů (4 MB i 1 MB zapsaný těsně před `sd sapi`) |
| `DPI SDCARD PC`, `DPI DIR`, `DPI SDCARD SAPI`, `DPI SDCARD` ze Z80 | půjčeno, chyba 6 s vysvětlením, vráceno, stav |
| „Vysunout“ ve Windows | zařízení odebráno celé; DPI si kartu vzalo samo po 5 s („the PC stopped asking“) |

## Druhý COM port po novém připojení USB (2026-10-15)

TinyUSB při resetu sběrnice (USB zapojené až po startu Pico, „Vysunout“, nová enumerace) smaže svůj stav včetně
callbacku SOF, který přenáší druhý CDC. `usb_poll` ho proto po každém novém připojení zapne znovu. Bez toho COM18
po zapojení kabelu k už běžícímu DPI nepřenášel nic.

## Druhý COM port po hodinách bez dat (2026-10-16, otevřené)

Po několika hodinách provozu, bez přepojení kabelu a bez restartu DPI, COM18 přestal přenášet: DSM-1 `received`
v `cards` stálo, DCD neaktivní i s otevřeným portem, `sent` rostlo. Pomohl restart DPI (nová enumerace USB).
Oprava z 2026-10-15 zapíná SOF jen po novém připojení (`tud_mounted` z 0 na 1). Podezření: uspání a probuzení USB
ve Windows. Úkol: SOF znovu i v `tud_resume_cb`, v `status` počítadlo SOF a bajtů druhého CDC. Měření
v [mereni.md](../mereni.md).
