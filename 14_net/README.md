# Krok 14: síť pro Repository API (Wi-Fi, TCP/DNS, NET)

Všechno z kroku 13d (Repository API na B0h/B1h se soubory na microSD), k tomu Wi-Fi a dvě skupiny síťových příkazů
pro Z80. Takt 250 MHz, Wi-Fi a Repository API běží současně. Krok má tři části.

## 14a: Wi-Fi spolu s Repository API (`common/wifi`, `common/ini`)

- Wi-Fi se připojí při startu na pozadí. SSID a heslo načte z `/DPI/SECRET.INI` (od kroku 15, dřív z `/DPI.INI`),
  `[wifi] ssid, password`. Heslo se nikde nevypisuje a buffer se po použití smaže.
- **CYW43 při 250 MHz:** výchozí dělič hodin PIO 2 by dal SPI asi 62 MHz, čip zvládne 50. Proto
  `CYW43_PIO_CLOCK_DIV_INT=3` (asi 42 MHz) v knihovně `dpi_net`.
- **Úsporný režim vypnutý** (`CYW43_NONE_PM`, nastavit znovu po každém připojení): ping z PC průměr 2 ms místo 71 ms.
- Repository API: WIFISTATUS 93h (číslování MZPico), INFO 95h bajt 3 bit 01h.
- Konzole: `wifi`, `scan`, `auto`.

## 14b: TCP a DNS 80h–89h (`common/net.c`)

Jedno spojení TCP a DNS jako v Unicardu ([docs/unicard.md](../docs/unicard.md) §4), s opravenými chybami:

- TCPSTATUS bajt 1 říká stav: 0 nečinné, 1 připojuje, 2 připojeno, 3 selhalo, 4 zavřela protistrana. Bajt 0 zůstává
  0/1 jako v originálu, starý program rozdíl nepozná.
- Příjem 16 KB s řízením toku přes okno TCP: nic se neztratí, i když Z80 čte pomalu.
- DNS to vzdá po 5 s, spojení po 10 s (originál čekal donekonečna).
- TCPSEND nad 252 B je chyba. Když lwIP nemá místo, vrátí chybu 5 (BUSY) a Z80 pošle znovu.
- Konzole: `tget host [cesta]` stáhne stránku přes HTTP stejnými příkazy jako program na Z80.

## 14c: NET A0h–A9h, síťová hra přes relay (`common/netgame.c`)

Rozhraní MZPico a Unicardu (větev `net-bombernet`) pro hry jako BomberNet. Specifikace a implementace jsou
v [docs/net.md](../docs/net.md).

- Relay: WebSocket `ws://api.mzpico.com/net` (výchozí, jako MZPico), nebo TCP s řádky JSON (`relay.py`, jako Unicard).
  Od kroku 15 nastavitelné v `[net]` v `DPI.INI`.
- CREATE a JOIN jsou asynchronní (stavový bit 6 IN_PROGRESS). Dokončí je `netgame_poll()` v hlavní smyčce.
- Opravené chyby MZPico:
  - LEAVE nejdřív odešle `leave` a teprve pak zavře spojení;
  - limit 10 s platí i po otevření spojení;
  - řádky od relay se zpracují hned, fronta nepřeteče;
  - RESET 00h a reset SAPI místnost opustí.
- INFO bajt 3 bit 08h. REVD zůstává „D“, BomberNet pozná NET podle INFO.
- Konzole: `ngame`, `ngame relay <host> [port] [ws|tcp]`. `repo a1 …` počká na dokončení CREATE/JOIN.
- Druhý hráč pro testy: `tools/net_peer.py create|join`.

## Zajímavá místa v kódu

- `netgame_poll()`: callback lwIP výsledek CREATE/JOIN jen uloží. `repo_complete()` se volá až z hlavní smyčky,
  mimo zámek lwIP, protože bere zámek repozitáře.
- Začátek `repo_netgame_execute()`: každý příkaz NET zahodí starý příznak zrušení i starý hotový výsledek.
- `net.c`, `on_recv`: když není místo, vrátí `ERR_MEM` a lwIP data nabídne znovu. Okno TCP se otevře až příkazem
  TCPRECV.

## Výsledky (2026-10-15, `docs/mereni.md`)

| Zkouška | Výsledek |
|---|---|
| Wi-Fi + Repository API při 250 MHz, CP/M `DPI` během pingu | v pořádku, watchdog 0× |
| `tget www.sapi.cz` | 5 326 B za 57–77 ms. PDF 51 KB bez ztráty. |
| NET proti `api.mzpico.com` s druhým hráčem na PC | CREATE, JOIN, READY, SEND/POLL, MSG/RECV, LEAVE, reset SAPI |
| NET proti lokální `relay.py` | TCP řádky i WebSocket |
| limit 10 s | CREATE na nedosažitelnou relay → chyba 9 po 10,6 s |
