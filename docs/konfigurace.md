# Konfigurace DPI (návrh k domluvě, 2026-10-15)

**Stav: návrh, nic není rozhodnuté.** Slouží jako podklad pro domluvu s Martinem před krokem 15. Navazuje na
[unicard.md](unicard.md) a [emulace_karet.md](emulace_karet.md).

## Co už je

- `DPI.INI` v kořeni microSD, sekce `[wifi]` s klíči `ssid` a `password` (krok 12, `12_wifi/main.c:158-225`).
- Jednoduchý parser: `[sekce]`, `klíč=hodnota`, komentáře `;` a `#`.
- Heslo se na SD dostane jen přes `tools/sdput.py`, a ten obsah nikde nevypisuje.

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
[wifi]
ssid=...
password=...            ; nikdy se nevypisuje (viz Bezpečnost)

[bus]                   ; vlastnosti sestavy
dram=0                  ; 1 = v sestavě je DRAM s refreshem ze Z80 (RAM-1, RAM-1Z): WAIT nejvýš asi 1 ms,
                        ;     delší operace na pozadí (bit 6 IN_PROGRESS), viz unicard.md §1
                        ; 0 = jen SRAM (RAM-1V a moderní karty): WAIT do dokončení jako originál Unicard

[repo]                  ; Repository API (Unicard)
enable=1
port=B0h                ; blok 4 portů B0-B3h
pc_type=7               ; typ počítače v REVD (návrh, domluvit s NOBOMIM)

[net]                   ; síť pro Repository API
relay=api.example:8766  ; relay pro NET A0-A9
transport=tcp           ; tcp (JSON řádky, relay.py) | ws (WebSocket, MZPico)
tcp_default=host:port   ; výchozí cíl TCPOPEN (jako TCPADDR/TCPPORT v Unicardu)

[bench]                 ; porty obsazené fyzickými kartami v rámu (kontrola kolizí)
ports=00-03,10-17,60-63

[card.pmd]              ; jedna sekce na emulovanou kartu
type=DPP-1
base=28h
pmd_channel=2
images=PMD32/images.cfg

[card.ide]
type=IDE-1
base=58h
image=IDE/sapi_hdd.img
mode=rw                 ; rw | nosave | readonly

[card.con]
type=DSM-1
base=14h
backend=telnet:2323     ; telnet:port | raw:port | usb
dcd=follow              ; DCD aktivní, jen když je klient připojen

[card.rtc]
type=ZRMD-1-RTC
base=70h
time=ntp
```

### Pravidla

- Neznámý `type` nebo chybný parametr: karta se nespustí, chyba se vypíše na konzoli a uloží do logu na SD.
  Ostatní karty běží.
- **Kontrola portů při startu:** tabulka 256 portů pro čtení a zápis.
  - Dvě karty, které na stejném portu odpovídají na čtení, jsou chyba.
  - Kolize s `[bench]` je chyba, pokud jde o čtení.
  - Překryv zápisů je jen varování, například 63h u RAM-1V a RAM disku.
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

1. Jeden `DPI.INI`, nebo více souborů jako Unicard?
2. Pojmenování sekcí `[card.<jméno>]` a typy karet podle názvů SAPI (`DSM-1`, `IDE-1`…).
3. Oddělit tajné údaje do `/DPI/SECRET.INI` a skrýt je před Repository API?
4. Kam s logem a se stavem (např. `/DPI/LOG.TXT`)?
5. Připojování obrazů ze SAPI přes Repository API: nový příkaz, nebo zatím jen konzole a web?
