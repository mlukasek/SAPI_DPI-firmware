# Konfigurace na microSD (`/DPI/DPI.INI`)

Konfigurace DPI na microSD podle návrhu [konfigurace.md](../konfigurace.md), modul `common/config`. Sekce emulovaných
karet jsou popsané u karet ([karty/](../karty/)), `[time]` u [hodin](../karty/rtc.md).

## Soubory ve složce `/DPI`

| Soubor | Obsah | Repository API |
|---|---|---|
| `DPI.INI` | nastavení: `[bus]`, `[repo]`, `[net]` (později `[bench]`, `[card.*]`) | číst i zapsat (GETCONFIG/SETCONFIG nebo jako soubor) |
| `SECRET.INI` | `[wifi] ssid, password` | skrytý: nevypíše, neotevře, nepřejmenuje, nesmaže |
| `LOG.TXT` | start, chyby v `DPI.INI`, SETCONFIG, události Wi-Fi; nad 256 KB (do 2026-11-18 64 KB) se přejmenuje na `LOG.OLD`; řádky mají od nastavení hodin datum a čas | číst |

## Start (`config_load`)

1. Vytvoří `/DPI`, pokud chybí.
2. **Starý `/DPI.INI` v kořeni karty** (první verze firmwaru, heslo k Wi-Fi) přejmenuje na `/DPI/SECRET.INI`. Obsah nečte. Když
   `SECRET.INI` už existuje, nechá oba a zapíše to do logu. Zástupný `SECRET.INI` z příkazu `fixture`
   pozná podle přesného obsahu a smaže ho.
3. Když `DPI.INI` chybí, vytvoří výchozí, kde jsou všechny klíče s komentáři.
4. Načte hodnoty. Chybějící klíč má výchozí hodnotu, chybná hodnota se zapíše do logu a platí výchozí.
5. Použije je: `repo_init(port)` (jen když `enable=1`), `netgame_config` (relay), `net_set_default` (TCPOPEN).

## Hodnoty

| Sekce | Klíč | Výchozí | Zápis |
|---|---|---|---|
| `[bus]` | `dram` | 0 | 0/1, no/yes, off/on, false/true. Zatím se jen načte, omezení WAIT přijde s emulací karet. |
| `[repo]` | `enable` | 1 | jako `dram` |
| | `port` | B0h | `B0h`, `0xB0`, `$B0` šestnáctkově, samotné číslice desítkově; data na port+1 |
| `[net]` | `relay` | `api.mzpico.com:80` | `host[:port]`; bez portu 80 pro `ws`, 8766 pro `tcp` |
| | `transport` | `ws` | `ws` (WebSocket, MZPico) nebo `tcp` (řádky JSON, `relay.py`, Unicard) |
| | `tcp_default` | prázdné (0.0.0.0:0) | `a.b.c.d:port`, cíl TCPOPEN, dokud ho Z80 nenastaví |

Komentář za hodnotou (`;` nebo `#` po mezeře) se ignoruje.

## GETCONFIG 92h a SETCONFIG 99h (rozšíření MZPico)

- **GETCONFIG** `S` sekce: proud záznamů jako READDIR. Dokud je ve stavu bit 04h, Z80 čte záznamy po 80 B: klíč
  (16 B s nulou) a hodnota (64 B s nulou, bez komentáře). Neexistující sekce: žádný záznam, žádná chyba.
- **SETCONFIG** `SSS` sekce, klíč, hodnota: přepíše `DPI.INI`. Prázdná hodnota klíč smaže. Komentář za hodnotou
  zůstane ve stejném sloupci, ostatní řádky beze změny, chybějící sekce se přidá na konec. Zápis přes `DPI.INI.TMP`,
  takže přerušení soubor neztratí. Platí **od dalšího startu** (jako MZPico).
- Chyba 2: sekce s `[ ]`, klíč s `= ; # [`, konec řádku v hodnotě, sekce nad 32, klíč nad 15, hodnota nad 63 znaků.
  Velikost souboru už není omezená (od 2026-10-19 se přepisuje po řádcích, dřív nejvýš 4 KB).
- `SECRET.INI` tyto příkazy nikdy nečtou ani nemění.

## Konzole

- `config`: použité hodnoty, jestli je `SECRET.INI` a jestli zůstal starý `/DPI.INI` (jen ano/ne).
- `config file`: `DPI.INI` tak, jak je na SD (`SECRET.INI` nikdy).
- `config log`: konec `/DPI/LOG.TXT` (asi 120 řádků), `config log all` celý. Web (Configuration, Log) ukazuje celý.
- Ostatní příkazy: `repo`, `repo dir`, `wifi`, `net`, `net get` … (`help`).

## Zajímavá místa v kódu

- `file_is` v `common/config.c`: zástupný `SECRET.INI` se pozná přečtením, ale jen soubor přesně stejné délky jako
  zástupný text. Skutečný soubor s heslem se tak nikdy nenačte do paměti.
- `ini_set` v `common/ini.c`: jeden průchod souborem po řádcích (od 2026-10-19 bez bufferu na celý soubor, každý
  řádek si nechá svůj konec řádku), prázdné řádky na konci sekce se pozdrží, aby nový klíč šel před ně. Zápis přes
  dočasný soubor a `f_rename`. Stejně `ini_remove_section` (celá sekce s klíči a komentáři až po další sekci,
  `card remove`) a `ini_copy` (záloha `DPI.BAK`).
- `netgame_reset` bere zámek lwIP jen tehdy, když je co rušit. Konfigurace relay totiž přichází před `wifi_init`,
  kdy lwIP ještě neběží.

## Výsledky (2026-10-15, `docs/mereni.md`)

| Zkouška | Výsledek |
|---|---|
| přesun `/DPI.INI` → `/DPI/SECRET.INI`, výchozí `DPI.INI`, log | v pořádku, Wi-Fi se připojí s heslem z nového místa |
| GETCONFIG `[repo]` | `enable`/`1`, `port`/`B0h`, pak konec proudu |
| SETCONFIG, chybné znaky, komentáře | uloženo, komentáře zůstaly, chyba 2 pro `a]` a `a=b` |
| po restartu `port=C0h` (Z80 program pod CP/M) | INFO odpovídá na C0h, B0h je volný |
| `transport=tcp`, relay bez portu | 8766 |

## Tiskárna (`[printer]`, 2026-10-17)

```ini
[printer]               ; tiskárna LST: odposlouchaná na portu JPR
port=03h                ; off = bez zachytávání (výchozí)
file=1                  ; úlohy do /PRINT
pause=5                 ; sekundy bez znaku = konec úlohy
charset=utf-8           ; soubor z KOI-8čs2 do UTF-8, raw = beze změny
line=raw:9100           ; živě do PC (jako linky DSM-1), none = výchozí
```

Podrobně v [tiskarna.md](tiskarna.md).

## Fyzické karty v rámu a kolize portů (`[bench]`, 2026-10-15)

```ini
[bench]                 ; karty, které v rámu fyzicky jsou
ports=JPR-1V:00-02,DSM-1V:10-17,ZRD-1V:60-63   ; odpovídají na čtení (a berou zápisy)
write=RAM-1V:63                                ; jen berou zápisy (MAP na RAM-1V)
other=CGA-1V                                   ; bez I/O portů (jen v paměti): jen do seznamu
```

- Rozsah je `a-b` nebo `a`, **vždy šestnáctkově** (10 = 10h), smí následovat `h`. `jméno:` před rozsahem je jen
  pro hlášení.
- **Chyba:** emulovaná karta (nebo Repository API) chce odpovídat na čtení portu, na který odpovídá fyzická karta
  z `[bench]` nebo jiná emulovaná karta. Datovou sběrnici by budily dvě karty najednou. Taková karta se **vůbec
  nepřipojí** (žádný její port) a do logu jde `ERROR: …` a `… is OFF the bus`.
- **Varování:** zápis na port, který bere i někdo jiný. Oba bajt přijmou, nic se nepoškodí (příklad: RPD-1 zapisuje
  3Dh–3Fh, kde nikdo nečte).
- Kontrola je v `devio_map` (`common/devio.c`), karty se ohlašují v `cards_init` (`common/cards.c`).
- Konzole `ports`: mapa všech portů, kdo na nich odpovídá (emulovaná karta pro čtení / zápis) a které fyzické karty
  na nich jsou.
- Bez `[bench]` DPI o fyzických kartách neví a hlídá jen kolize emulovaných karet mezi sebou.
- `[bench]` se čte jednou při startu. Z konzole (od 2026-10-16):
  - `bench`: seznam fyzických karet podle `DPI.INI`, s upozorněním, když se od startu změnil;
  - `bench add <jméno> [porty] [writes]`: karta a její porty (`bench add MPH-1V 50-57`, víc rozsahů
    `60-63,68`, `writes` = jen bere zápisy, bez portů = `other`, třeba `bench add CGA-1V`). Karta, která už
    v seznamu je, dostane jen nové porty;
  - `bench remove <jméno>`;
  - zapisuje do `DPI.INI` (komentáře zůstanou), platí po `dpi restart` (restart jen DPI, SAPI běží dál).
