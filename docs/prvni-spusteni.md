# První spuštění a konzole

Jak DPI poprvé zprovoznit se SD kartou a Wi-Fi a jak ji ovládat z konzole. Nahrání firmwaru do Pico je v [stavba.md](stavba.md#nahrání-do-pico), rychlý přehled v [README](../README.md#rychlý-start).

## První spuštění

**Vzorová karta:** obsah `DPI_SD_DEMO-<verze>.zip` (příloha vydání, skládá ho `tools/make_demo_sd.py`,
[sd/README.md](../sd/README.md)) zkopírujte do kořene karty: `DPI.INI` pro rám s ECMONem, fyzickým RAM diskem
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

   Ručně: soubor `/DPI/SECRET.INI` v PC (na vzorové kartě je s ukázkovou sítí `MojeSit` a heslem `MojeHeslo`, stačí
   je přepsat). Kartu do čtečky, nebo ji DPI půjčí PC jako disk: v konzoli `sd pc`, na SAPI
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

   Všechny klíče jsou v [funkce/konfigurace.md](funkce/konfigurace.md) a u jednotlivých karet
   v [karty/](karty/).
5. Restartujte DPI a SAPI. `config log` v konzoli ukáže, co se zapnulo, problémy jsou i v `/DPI/LOG.TXT`.


## Konzole

Pico se na USB hlásí jako virtuální COM port (115200 Bd, na rychlosti nezáleží), druhý COM port je linka emulované
DSM-1. Terminál (Tera Term, PuTTY) nebo `python tools/dpi_console.py "příkaz" …`. Po připojení vypíše krátký
přehled. Výzva `DPI>` je běžný režim, po `expert` je `DPI#` a přibudou vývojářské příkazy. Nápověda `help`,
`help <příkaz>`, `?` při psaní, Tab doplňuje, šipky listují historií. Podrobně
[funkce/konzole.md](funkce/konzole.md).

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
| `sd [pc\|sapi]` | SD karta: chyby, hlášky ovladače; půjčit do PC jako USB disk, vrátit ([funkce/sd.md](funkce/sd.md)) |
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
| `debug [stop\|go\|step\|over\|to\|set\|break\|clear]` | DPI-1: lehký debugger, program SAPI zastavený přes NMI, registry, pokračování, kroky, body přerušení (i s podmínkou `if A=03`, `every n`), krok přes smyčku, běh na adresu ([funkce/debug.md](funkce/debug.md)) |
| `sd spi\|reinit\|test\|probe\|stress` | SD karta: takt SPI, zotavení, zkoušky |
| `usb`, `usb reconnect` | navíc čítače druhého COM portu (SOF, uspání, DTR, bajty), nové vyjmenování |
| `wifi drop <s>`, `net relay …`, `net get <host>` | zkouška ztráty Wi-Fi, jiná relay, HTTP GET přes TCP Repository |

`bus in <port> <nabití>` přečte port se sběrnicí nabitou na zvolenou hodnotu (prázdný port ji vrátí).

Výpisy mají jednotný vzhled: název karty s porty, pod ním popisek a hodnota. Po `expert` přibudou registry
a čítače. Stará jména (`pmd`, `rpd`, `zrd`, `bm`, `sdcard`, `ngame`, `rtl`, `rdir`, `zrdsave`, `bmin`, `pins` …) fungují dál, jen je
nápověda neukazuje.


## Poznámky

- **„Vysunout“ SD kartu ve Windows** odpojí celé USB zařízení DPI i s konzolí (kód 47 ve Správci zařízení) a další
  půjčení karty pak hned skončí. Kartu proto vracejte na webu tlačítkem „Take the card back“, příkazem `sd sapi`
  nebo `DPI SDCARD SAPI`. Po vysunutí pomůže jen přepojení USB kabelu, restart DPI ne.
