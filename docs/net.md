# NET: síťová hra přes relay (Repository API A0h–A9h), podklad pro krok 14c

Rozbor 2026-10-15 ze tří zdrojů:
- protokol a relay BomberNet (`..\BomberNet\docs\net-protocol.md`, `relay\relay.py`, klient `c\common\netdev_card.c`);
- MZPico (`src\mz_devices\unicard_net.cpp`, `src\net_relay.cpp`, WebSocket);
- Unicard větev `net-bombernet` (`src\emu_NET.c`, TCP s řádky JSON).

Produkční relay (Cloudflare Durable Object) v repech není. Co se o něm píše, je odvozené z dokumentace a testů.

## Příkazy pro Z80 (stejné v MZPico i Unicardu)

WORD jsou little endian.

| Kód | Název | Parametry | Výstup | |
|---|---|---|---|---|
| A0 | STATUS | – | 8 B: stav, slot, členové, maska ready, rtt (vždy 0), „frames buffered“, zpráv ve frontě, poslední chyba | |
| A1 | CREATE | game W, build W, slots 1–4, bytes 1–4, settings_len 0–16, 16 B nastavení (23 B) | 6 B: 4 znaky kódu, 0Dh, slot | **asynchronní** |
| A2 | JOIN | game W, build W, kód (řetězec do bajtu < 20h) | 20 B: slot (FFh = divák), slots, bytes, settings_len, 16 B | **asynchronní** |
| A3 | LEAVE | – | – | |
| A4 | READY | 1 B (0/1) | seed W, start frame W (FFFF FFFF = čeká se) | |
| A5 | SEND | frame W + 4 B (použije se `bytes`) | – | |
| A6 | POLL | frame W | avail W + slots × bytes (chybějící snímek: nuly) | |
| A7 | HASH | frame W, hash W | – | |
| A8 | MSG | komu (FFh = všem), délka (max 32), 32 B | – | |
| A9 | RECV | – | 34 B: od koho (FFh = nic), délka, 32 B | |

- **CREATE a JOIN:** stavový bit 6 IN_PROGRESS. Dokončí se při čtení stavu (bajt 0). Úspěch = `room` od relay,
  pak OUTPUT. Chyba = ERROR s kódem v bajtu 2.
- **Stavy:** 0 NOLINK, 1 READY, 2 IN_ROOM, 3 RUNNING, 4 DESYNC, 5 DROPPED, 6 SPECTATOR.
- **Chyby:** 6 BUILD, 7 ROOM, 8 NOROOM, 9 NOLINK, 10 PARAM, 11 FULL.
- **Okno snímků:** 128. Vlastní vstup se ukládá lokálně, relay ho neposílá zpět. `avail` = poslední souvislý
  kompletní snímek, nebo FFFFh.
- **Fronta zpráv RECV:** 4 položky.

## Relay

**Zařízení → relay:** řádky JSON:
- `create` {game, build, slots, bytes, settings hex}
- `join` {game, build, code}
- `ready` {ready}
- `input` {frame, data hex}
- `hash` {frame, hash}
- `msg` {to, data}
- `leave`

**Relay → zařízení:**
- `room` {code, slot, slots, bytes, settings[, spectator]}
- `members` {count, ready}
- `start` {seed, frame 0, mask}
- `input` {frame, slot, data}
- `desync` {frame}
- `msg` {from, data}
- `dropped` {slot[, reason]}
- `error` {code, text}

relay.py píše mezery (`"a": 1`), Cloudflare ne. Parser musí mezery přeskočit.

**Transport:**
- **TCP s řádky JSON** (relay.py port 8766, Unicard). relay.py naslouchá **jen na 127.0.0.1**.
- **WebSocket** `ws://api.mzpico.com/net?game=<dec>&create=1` nebo `&code=ABCD` (MZPico, produkce).
  - Handshake HTTP/1.1 Upgrade, Host bez portu, `Sec-WebSocket-Accept` se neověřuje.
  - Klient posílá rámce maskované, server nemaskované.
  - Na ping je nutné odpovědět pong se stejným obsahem.
  - Rámce s 64bitovou délkou a fragmentované rámce MZPico nepodporuje.
  - BomberNet má game = 16974 (424Eh).
- **Kód místnosti:** 4 písmena z 24 (bez I a O). Joiner dostane nejnižší volný slot, plná nebo běžící místnost
  udělá z joinera diváka. Seed je 1–FFFFh, a **FFFFh koliduje s „čeká se“** (relay by měla dávat 1–FFFEh).
  Nečinná místnost se po 600 s zruší.

## Rozdíly MZPico a Unicard, chyby

| | MZPico | Unicard |
|---|---|---|
| transport | WebSocket | TCP řádky na IP:port |
| nový příkaz během CREATE/JOIN | chyba 5 BUSY | zruší čekání |
| časový limit | 15 s jen na připojení, po otevření žádný | 10 s celkem |
| RESET 00h | opustí místnost | ne (jen reset Sharpu) |
| REVD bajt 2 | 4Dh „M“ | 3 |

Chyby MZPico, kterým se vyhnout:
- LEAVE zavře spojení dřív, než odešle `leave`;
- souběh LEAVE a CREATE;
- žádný časový limit po otevření;
- fronty SPSC čištěné z nesprávného jádra;
- staré řádky po resetu;
- příchozí fronta jen 10 řádků (ztracený `input` = zaseknutá hra).

V obou implementacích: JOIN nechá starou délku nastavení. CREATE si slots a bytes nepamatuje, spoléhá na relay.

## Pro DPI (návrh)

- Odchozí frontu (včetně `leave`) odeslat před zavřením. Otevření a zavření řadit za sebou. Časový limit asi 10 s
  i po otevření.
- Příchozí řádky zpracovávat průběžně na jádru 0, frontu po zavření a resetu vyčistit.
- Slots a bytes z CREATE si pamatovat, hodnoty od relay omezit, RECV a nastavení doplňovat nulami.
- INFO bajt 3 bit 08h.
- **REVD zůstává „D“ (rozhodnuto 2026-10-15):** aktuální BomberNet (Martinův PR #1, `bb29481`) kontroluje u REVD jen
  platnou stavovou sekvenci `02 06 04` a NET pozná podle **INFO (95h) bajt 3 bit 08h**. „M“ jen rozlišuje MZPico
  od Unicardu. Rozbor výše z `netdev_card.c` vycházel ze starší verze.
- BomberNet (2026-10-15) má platformy MZ-800 (MZPico, Unicard), ZX Spectrum (Spectranet, WebSocket přímo v Z80,
  `c/common/ws.c`), Amstrad CPC (deska M4) a PC, všechny v jedné síťové místnosti. Port pro SAPI bude další platforma
  ve vlastním repu (vychází z `..\SAPI-Bomberman`, zatím bez sítě). Do repa BomberNet nic nedáváme.
- Testy NET proti produkční relay `ws://api.mzpico.com/net`: Martin souhlasil (2026-10-15).

## Implementace na DPI (krok 14c, `common/netgame.c`)

- Vše běží na **jádře 0**. Příkazy přicházejí přes `repo_service()` → `repo_fs_execute()` → `repo_netgame_execute()`
  a berou zámek lwIP (`cyw43_arch_lwip_begin`). Řádky od relay se zpracují rovnou v callbacku lwIP (žádná fronta,
  která by mohla přetéct).
- **CREATE a JOIN** vrátí `pending`, `repo.c` nastaví fázi PROGRESS (stavový bit 6). Callback jen uloží výsledek,
  `netgame_poll()` v hlavní smyčce ho předá přes `repo_complete()` mimo zámek lwIP (`repo_complete` bere zámek
  repozitáře). Limit 10 s platí i po otevření spojení.
- Nový příkaz během CREATE/JOIN čekání zruší (jako Unicard). Každý příkaz NET navíc na začátku zahodí starý příznak
  zrušení i hotový starý výsledek, aby nedokončil příkaz zadaný teď.
- **LEAVE** odešle `leave` a pak zavře spojení. Totéž dělá RESET 00h (jako MZPico) a pád SAPI z běhu
  (`dpi_bus_sapi_running`, reset nebo vypnutí). LEAVE nuluje členy a masku ready (jako oba vzory).
- Ztráta spojení nastaví chybu 9 jen ve hře nebo při čekání. Po `error` od relay (relay pak spojení zavře) zůstane
  její kód.
- `avail` se počítá jen ve hře (bez místnosti by nulová maska udělala „kompletní“ z každého snímku).
- Výchozí relay `api.mzpico.com:80`, WebSocket. Konzole: `ngame` (stav), `ngame relay <host> [port] [ws|tcp]`.
  Krok 15 to bude číst z `[net]` v `/DPI/DPI.INI`.
- Test: `tools/net_peer.py create|join` je druhý hráč na PC (WebSocket bez knihoven). Měření v `mereni.md`.

**Zjištění o produkční relay (2026-10-15):** hru spustí, jakmile jsou připravení všichni přítomní, i když je
v místnosti jen jeden člen. Zakladatel má s READY počkat na další hráče (STATUS bajt 2).
