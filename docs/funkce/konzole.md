# Konzole DPI (od 2026-10-16)

Konzole běží na prvním COM portu USB (COM14 na pracovišti, 115200 Bd, na rychlosti nezáleží), přes telnet
(`telnet dpi`, port 23, [web.md](web.md)) a v prohlížeči na stránce Console webu DPI. Terminál: Tera Term,
PuTTY, Windows Terminal, nebo `python tools/dpi_console.py "příkaz" …`. Kód: `common/shell.c/.h` (tabulka,
nápověda, editor řádku, barvy) a `firmware/commands.c` (příkazy DPI, přivítání, `status`). Stejná tabulka má
později sloužit i pro telnet a web.

## Po připojení

Po otevření portu DPI vypíše krátký přehled a výzvu:

```
DPI-1L firmware v0.4.0   SAPI running   SD card OK
Wi-Fi 192.168.1.184, …

cards DSM-1 10h, RPD-1 20h, DPP-1 28h, DSP-1 48h, IDE-1 58h, RAM disk 60h,
      RTC 72421 70h, RTC-1 A0h, Repository B0h
Type help or ? for the commands.
DPI>
```

Každé nové připojení začíná v běžném režimu, se zapnutým echem a s barvami podle `DPI.INI`.

## Dva režimy

| Výzva | Režim | Příkazy |
|---|---|---|
| `DPI>` | běžný | `status`, `cards`, `ports`, `bench`, `disk`, `tape`, `ramdisk`, `time`, `wifi`, `net`, `sd`, `config`, `sapi`, `dpi`, `usb`, `help`, `expert`, `color` |
| `DPI#` | expert (po `expert`, zpět `user`) | navíc `repo`, `bus`, `sd spi\|reinit\|test\|probe\|stress`, `wifi drop\|watch\|fake`, `net relay\|get`, `usb reconnect`; ve výpisech registry a čítače |

Jako u Cisco IOS: `enable` = `expert`, `exit` a `disable` = `user`. Vývojářský příkaz v běžném režimu skončí hláškou
„is a developer command: type 'expert' first“.

## Nápověda a editor řádku

- `help`: skupiny příkazů. `help disk` nebo `disk ?` (s Enter): příkazy skupiny. `help disk mount`: syntaxe,
  popis a příklad.
- Příkaz skupiny napsaný samotný (`ramdisk`, `time`, `sd` …) vypíše stav a na posledním šedém řádku, co
  ještě má: `also: time sync, set, rtc  ('help time')`. Vývojářské jen v režimu expert.
- **`?` při psaní** (bez Enter, mimo `"text"`): co může na tomto místě následovat. Řádek zůstane rozepsaný.
- **Tab** doplní slovo příkazu. Když se hodí víc slov, doplní společný začátek, napodruhé je vypíše.
- **↑ ↓** (Ctrl+P, Ctrl+N): posledních 10 příkazů. **← →** (Ctrl+B, Ctrl+F), **Home End** (Ctrl+A, Ctrl+E):
  pohyb po řádku, psaní vkládá. **Del** (Ctrl+D) a **Backspace** mažou znak, **Ctrl+U** začátek řádku, **Ctrl+K**
  zbytek, **Ctrl+W** slovo, **Ctrl+C** zahodí řádek, **Ctrl+L** smaže obrazovku.
- Čeština (UTF-8) funguje i uprostřed řádku. Příkazy `repo` ji převedou do KOI-8čs2.
- Velikost písmen u slov příkazu nehraje roli.

## Barvy

Decentní ANSI barvy: tučná jména, zeleně v pořádku, červeně problém, světle šedé jen nápovědy, co napsat dál
(256barevná šedá 247, dřív tmavá 90). Výzva je modrozelená, v režimu expert červená. Vypnout pro jedno připojení: `color off`. Natrvalo v `DPI.INI`:

```ini
[console]
color=0
```

## Příkazy

Úplný seznam vypíše `help` (v režimu expert i vývojářské). Přehled:

| Skupina | Příkazy | Co dělá |
|---|---|---|
| `status` | | přehled: SAPI, čas, Wi-Fi, SD karta, karty |
| `cards`, `ports` | | stav emulovaných karet, mapa portů ([bench]) |
| `bench` | `add <jméno> [porty] [writes]`, `remove <jméno>`, `check` | fyzické karty v rámu (`DPI.INI [bench]`, platí po `dpi restart`); `check`: jsou v rámu? ([konfigurace.md](konfigurace.md)) |
| `disk` | `list`, `mount pmd\|rpd <mechanika> <obraz> [wp]`, `eject pmd\|rpd <mechanika>`, `flush` | PMD32-SD a RPD-1 |
| `tape` | `load <soubor> [wp]`, `new`, `eject`, `rewind`, `wp on\|off` | kazeta DSM-1 |
| `ramdisk` | `flush`; `save [soubor] [addr len]`, `load <soubor> [addr]`, `verify <soubor> [addr]`, `stop` | emulovaný RAM disk ZRD-1V / ZRMD-1; `save`, `load`, `verify` pracují s fyzickou ZRD-1V jako bus master ([zrd_bm.md](zrd_bm.md)), nebo s emulovaným, když sedí na portu fyzické karty ([ramdisk_hex.md](ramdisk_hex.md)) |
| `time` | `sync`, `set YYYY-MM-DD HH:MM[:SS]`, `rtc` | systémový čas, NTP, karta RTC |
| `wifi` | `scan`, `connect`, `add [jméno]`, `forget <jméno>\|<klíč>` (jen USB); expert `drop <s>`, `watch [<ip>\|deaf [s]]`, `fake <ssid> [heslo]\|off` | Wi-Fi, hlídání spojení, víc sítí, přidání a smazání sítě |
| `net` | expert `relay <host> [port] [ws\|tcp]`, `get <host> [cesta]` | síťová hra NET, HTTP GET přes TCP Repository |
| `ftp` | | FTP server: port, relace (adresa, složka, přenos), počty od startu ([ftp.md](ftp.md), 2026-11-18) |
| `sd` | `pc`, `sapi`; expert `spi`, `reinit`, `test`, `probe`, `stress` | SD karta ([sd.md](sd.md)) |
| `config` | `file`, `log [all]` | konfigurace, `DPI.INI`, konec `LOG.TXT` (`all` celý) |
| `sapi` | `reset` | běží SAPI, reset přes /RTL |
| `card` | `on <karta>`, `off <karta>` | vypnout nebo zapnout emulovanou kartu (`enable=` v její sekci `DPI.INI`, nastavení zůstane), platí po `dpi restart` |
| `lines` | | kdo je na které lince: DSM-1, DSP-1, tiskárna (TCP port, adresa klienta, jak dlouho, USB COM port, DCD) a konzole (USB, telnet) |
| `printer` | `on [port]`, `off` | tiskárna LST:: stav, úlohy v `/PRINT`, zachytávání zapnout nebo vypnout do restartu ([tiskarna.md](tiskarna.md)) |
| `dpi` | `restart` | verze, doba běhu, takt, napájení VSYS (teď a rozsah od startu, `common/vsys.c`), po `expert` nejhlubší místo zásobníků obou jader (`common/stackmon.c`) a volná halda; restart jen DPI (soubory se nejdřív zapíšou, SAPI běží dál, COM porty na chvíli zmizí; emulované karty se snaží vrátit ve stavu, v jakém je SAPI nechalo, `common/warm.c`; jistý je reset SAPI) |
| `repo` (expert) | `<cmd> [hex \| "text" …]`, `dir`, `list`, `get`, `put`, `big`, `in`, `out`, `fixture` | Repository API jako ze Z80 |
| `usb` | expert `reconnect` | oba COM porty (k čemu je druhý), SD karta jako USB disk |
| `bus` (expert) | `pins`, `stats`, `counters`, `loop`, `log [clear\|port <hex>]`, `in <port>`, `out <port> <hodnota>` | piny, porty za 1 s, čítače, hlavní smyčka, zápisy na port BFh (nebo jiný), jeden cyklus bus masteru |
| `debug` (expert, DPI-1) | `stop`, `go`, `step`, `over`, `set <reg> <hex>`, `break <adresa>`, `clear <adresa>\|all` | lehký debugger: zastavení přes NMI, registry, změna, pokračování, body přerušení, kroky ([debug.md](debug.md)) |

## Stará jména

Fungují dál, jen je `help` neukazuje (vývojářská jen v režimu expert):

| Staré | Nové |
|---|---|
| `pmd …`, `rpd …` | `disk … pmd`, `disk … rpd` |
| `zrd [flush]` | `ramdisk [flush]` |
| `scan`, `auto` | `wifi scan`, `wifi connect` |
| `sdcard [pc\|sapi]` | `sd pc`, `sd sapi` |
| `ngame [relay …]` | `net`, `net relay …` |
| `rtl` | `sapi reset` |
| `rdir`, `rlist`, `rget`, `rput`, `rbig`, `rin`, `rout`, `fixture` | `repo dir`, `repo list`, … |
| `tget` | `net get` |
| `pins`, `stats`, `loop`, `log` | `bus pins`, `bus stats`, … |
| `status` (čítače rámce) | `bus counters` (`status` je teď přehled) |
| `zrdhw`, `zrdsave`, `zrdload`, `zrdverify`, `bm …` | `ramdisk`, `ramdisk save`, `ramdisk load`, `ramdisk verify`, `ramdisk stop` |
| `bmin`, `bmout`, `bm in`, `bm out` | `bus in`, `bus out` |

## Telnet a web

- Telnet: stejné příkazy, nápověda, Tab, historie a barvy; svůj režim (`DPI>`/`DPI#`) a historie, jeden klient. Nový klient konzoli převezme (staré spojení skončí, jeho relace taky: expert pryč, heslo znovu), mrtvé spojení uvolní TCP keepalive (od 2026-10-21).
  Hlášky na pozadí jdou do USB i do telnetu. Heslo `[web] password` v `/DPI/SECRET.INI`, když je nastavené.
- Web zobrazuje výpisy příkazů jako karty: `sh_head` a `sh_line` se tam posílají jako JSON. **Výpis, který má být
  na webu, proto nesmí psát přes `printf`**, jen přes `sh_head`/`sh_line` (obyčejný `printf` se do JSON nedostane).

## Vzhled výpisů

Všechny výpisy (`status`, `cards`, `disk`, `wifi`, `sd` …) mají stejný tvar: tučný název (karta s porty, `Wi-Fi`,
`SD card`) a pod ním odsazené řádky „popisek, hodnota“, hodnoty v jednom sloupci:

```
DSM-1 10h-13h
  line A     9600 Bd 8N1 to the second USB COM port, 550 B sent, 3 B received
  tape       /TAPE/TOOL80.DTP, write protected, at 0.0 s
RPD-1 20h-25h, 3Ch-3Fh
  drive A    /PMD32/RPDTEST.8SD (selected)
  drive B    /PMD32/b_rtc_zdp_zrmd.8sd, write protected
```

Registry a čítače pro ladění (8255, 8250, časy SD, cache RAM disku) jsou jen v režimu expert. `status` u SD karty
ukáže jmenovku, systém souborů, velikost a volné místo, u USB, k čemu je druhý COM port. V kódu: `sh_head`,
`sh_line`, `sh_hint`, `sh_path` a `sh_detail` v `common/shell.h`.

## Nástroje na PC

- `tools/dpi_console.py` po připojení potichu pošle `color off` a `expert`, takže projdou všechny příkazy i stará
  jména. `--user` zůstane v běžném režimu. Výzvu pozná jako `DPI> `, `DPI# ` i starou `> ` (funkce `start`,
  `read_until_prompt`, `at_prompt`, používají je i `load.py`, `reset_series.py` a `repo_record.py`).
- `tools/zrd.py` přepne `echo off`: bez echa, výzvy a editoru, řádek se bere bajt po bajtu jako dřív. Jeho příkazy
  `zrddump` a `zrdput` jsou povolené vždy a v nápovědě nejsou.
- **Hlášky na pozadí** (`[config] NTP …`, `[sd] …`, `[zrd] …`) rozepsaný řádek nerozbijí: výstup konzole jde
  přes vlastní ovladač stdio před `stdio_usb` (`common/shell.c`). Výstup mimo `shell_poll()` nejdřív smaže řádek
  s výzvou (`\r ESC[K`), vypíše se hláška a další `shell_poll()` vykreslí výzvu a rozepsaný řádek znovu, kurzor
  na stejném místě. Při `echo off` (nástroje) se nic nemaže. Ověřeno 2026-10-16: první NTP po startu při
  rozepsaném `sta`, pak dopsané `tus` a Enter spustilo `status`.

## Jak přidat příkaz

Řádek v tabulce `cmds[]` ve `firmware/commands.c`: cesta (`"disk mount"`), argumenty pro nápovědu (`NULL` = bez
argumentů, shell pak odmítne `disk foo`), jednořádkový popis, úroveň (`SH_USER`, `SH_EXPERT`, `SH_PROTOCOL`,
`| SH_ALIAS` pro skryté jméno), funkce `(argc, argv, raw)` a příklad. `argv` jsou slova za cestou (`"text"` jako
jedno slovo bez uvozovek), `raw` je zbytek řádku tak, jak byl napsaný. Nová skupina (první slovo) patří i do
`groups[]`. Popisy psát krátce, řádek nápovědy má mít nejvýš 80 znaků.
