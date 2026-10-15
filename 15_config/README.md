# Krok 15: konfigurace na microSD (`/DPI/DPI.INI`)

Všechno z kroku 14 (Repository API, Wi-Fi, TCP/DNS 80–89h, NET A0–A9h). K tomu konfigurace podle
[docs/konfigurace.md](../docs/konfigurace.md) v modulu `common/config`.

## Soubory ve složce `/DPI`

| Soubor | Obsah | Repository API |
|---|---|---|
| `DPI.INI` | nastavení: `[bus]`, `[repo]`, `[net]` (později `[bench]`, `[card.*]`) | číst i zapsat (GETCONFIG/SETCONFIG nebo jako soubor) |
| `SECRET.INI` | `[wifi] ssid, password` | skrytý: nevypíše, neotevře, nepřejmenuje, nesmaže |
| `LOG.TXT` | start, chyby v `DPI.INI`, SETCONFIG; nad 64 KB se přejmenuje na `LOG.OLD` | číst |

## Start (`config_load`)

1. Vytvoří `/DPI`, pokud chybí.
2. **Starý `/DPI.INI` z kroku 12** (heslo k Wi-Fi v kořeni) přejmenuje na `/DPI/SECRET.INI`. Obsah nečte. Když
   `SECRET.INI` už existuje, nechá oba a zapíše to do logu. Zástupný `SECRET.INI` z příkazu `fixture` (krok 13d)
   pozná podle přesného obsahu a smaže ho.
3. Když `DPI.INI` chybí (nebo je to zástupný soubor z 13d), vytvoří výchozí, kde jsou všechny klíče s komentáři.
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
  Soubor nad 4 KB: chyba FatFs (FR_DENIED).
- `SECRET.INI` tyto příkazy nikdy nečtou ani nemění.

## Konzole

- `config`: použité hodnoty, jestli je `SECRET.INI` a jestli zůstal starý `/DPI.INI` (jen ano/ne).
- `config file`: `DPI.INI` tak, jak je na SD (`SECRET.INI` nikdy).
- `config log`: `/DPI/LOG.TXT`.
- Ostatní příkazy jako v kroku 14 (`repo`, `rdir`, `wifi`, `ngame`, `tget` …).

## Zajímavá místa v kódu

- `file_is` v `common/config.c`: zástupný `SECRET.INI` se pozná přečtením, ale jen soubor přesně stejné délky jako
  zástupný text. Skutečný soubor s heslem se tak nikdy nenačte do paměti.
- `ini_set` v `common/ini.c`: jeden průchod souborem, prázdné řádky na konci sekce se pozdrží, aby nový klíč šel
  před ně. Zápis přes dočasný soubor a `f_rename`.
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
