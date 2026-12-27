# Síť: Wi-Fi, TCP/DNS a NET pro Repository API

Wi-Fi a dvě skupiny síťových příkazů Repository API pro Z80: TCP/DNS (80h–89h) a NET (A0h–A9h, síťová hra).
Wi-Fi a Repository API běží současně, takt 250 MHz. Návrh NET je v [net.md](../net.md).

## Wi-Fi spolu s Repository API (`common/wifi`, `common/ini`)

- Wi-Fi se připojí při startu na pozadí. SSID a heslo načte z `/DPI/SECRET.INI`,
  `[wifi] ssid, password`. Heslo se nikde nevypisuje a buffer se po použití smaže.
- **Víc sítí** (Martin 2026-12-04: kdo se často stěhuje, nemusí měnit konfiguraci): v `[wifi]` vedle `ssid`,
  `password` i `ssid0`, `password0` až `ssid9`, `password9`, mezery v číslování nevadí (Martin 2026-12-05: platí
  bez čísla i s čísly, zkoušet všechny). Klíče i jméno sekce bez ohledu na velikost písmen (`SSID2` = `ssid2`).
  - Pořadí: napřed `ssid` bez čísla, pak `ssid0` … `ssid9`. Síť bez hesla se stejným číslem se přeskočí.
  - Seznam se načte jedním průchodem sekcí (`ini_each`, ~4 ms), heslo pak jedním průchodem pro tu síť, kterou DPI
    zrovna zkouší. `wifi` ukáže pořadí s klíči: „Doma (ssid), Chata (ssid2)“.
  - DPI je zkouší v tomto pořadí a zůstane u první, ke které se připojí. Na lepší síť později sama nepřechází.
  - Síť, která není v dosahu („access point not found“), střídá další hned. Odmítnutá dostane druhý pokus (po tvrdém
    restartu Pico se první pokus vždy odmítne, přístupový bod ještě zná staré spojení).
  - Odpojení („down“) se bere jako ztráta spojení, a tedy start od první sítě, jen když předtím spojení bylo. Některé
    přístupové body po špatném heslu odpojí a ovladač pak hlásí „down“; to se počítá k odmítnutí, jinak by se na
    další sítě nikdy nedostalo. Když čip odmítne samotný pokus o připojení, počítá se jako nepovedený (kontrola kódu
    2026-12-04).
  - Po ztrátě spojení a po `wifi connect` začne zase od první. Kolo přes všechny sítě se opakuje 3× po 2 s, pak jednou
    za minutu.
  - Seznam se čte znovu na začátku každého kola (změna `SECRET.INI` se projeví bez restartu), hesla zůstávají jen
    v souboru.
  - Log: u připojení jméno sítě, v prvních kolech i proč se přešlo na další. `wifi` ukáže pořadí sítí.
  - Test (expert): `wifi fake <ssid> [heslo]` dá před seznam zkušební síť (do restartu, `wifi fake off`), pak
    `wifi connect`. Ověřeno 2026-12-04 na DPI-1: síť mimo dosah před skutečnou (za 3 s další, připojeno za 7 s),
    skutečná síť se špatným heslem (2× odmítnutá, pak další, 13 s).
- **Po výpadku se připojí znovu samo:** 3× po 2 s, pak jednou za minutu. Pokus blokuje jádro 0 až 41 ms
  (podrobnosti a měření v [karty/rtc.md](../karty/rtc.md)). Test: `wifi drop <s>`.
- **CYW43 při 250 MHz:** výchozí dělič hodin PIO 2 by dal SPI asi 62 MHz, čip zvládne 50. Proto
  `CYW43_PIO_CLOCK_DIV_INT=3` (asi 42 MHz) v knihovně `dpi_net`.
- **Úsporný režim vypnutý** (`CYW43_NONE_PM`, nastavit znovu po každém připojení): ping z PC průměr 2 ms místo 71 ms.
- Repository API: WIFISTATUS 93h (číslování MZPico), INFO 95h bajt 3 bit 01h.
- Konzole: `wifi`, `wifi scan`, `wifi connect`, `wifi add`, `wifi forget`, po `expert` i `wifi drop <s>`,
  `wifi watch` a `wifi fake`.
- **`wifi add` a `wifi forget`** (Martin 2026-12-05: pohodlně z konzole, bez úprav souborů; jen konzole na USB):
  - `wifi add` vypíše sítě v dosahu (do 10 s, každé jméno jednou, nejsilnější napřed, otevřené označené, ty firmware
    zatím neumí), zeptá se na číslo, nebo jméno skryté sítě, pak na heslo. Totéž `wifi add <jméno>` bez hledání.
  - Heslo: místo znaků hvězdičky, do historie nejde, buffer konzole se smaže (`shell_ask` v `common/shell.c`,
    Ctrl+C a prázdná odpověď zruší), v logu jen jméno sítě. `ini_set` maže i buffery FatFs.
  - Uložení do `SECRET.INI` (`wifi_save`): síť stejného jména dostane nové heslo; nová klíč za posledním použitým
    (zkouší se poslední), když je `ssid9` obsazené, první volný. Jméno i heslo v uvozovkách. Pak `wifi connect`.
  - `wifi forget <jméno>|<klíč>` smaže `ssidN` i `passwordN`; spojení drží až do dalšího připojení.
  - Telnet, web a MCP odmítnou („only on the USB console“): po síti se `SECRET.INI` nikdy nezapisuje.
  - `wifi` ukazuje uložené sítě vždy, i jednu, s klíči.
- **`wifi scan`** (2026-12-05, Martin: „mám 3 AP, proč moje sítě listuje každou 2x?“): čip hlásí každý beacon
  a odpověď na dotaz, takže jeden AP i několikrát, a síť s víc AP jednou za každý. Teď každá síť jednou: nejsilnější
  signál, počet AP (podle BSSID) a jejich kanály („3 AP, ch 1, 6, 11“), skryté AP jedním řádkem. Stejný seznam
  ukazuje `wifi add` (s čísly).

## Hlídání spojení (2026-11-18, `common/wifi.c`)

Spojení může viset, i když Wi-Fi hlásí připojení. DPI-1L byla podle UniFi k AP připojená celou noc (7 h 31 min),
a ráno přesto nešla dosáhnout; 16. 11. stará deska přijímala unicast, ale žádný broadcast ani multicast (ARP z PC
a mDNS pak nefungují). Firmware proto při připojení hlídá dvě věci:

- **Skupinové rámce** (broadcast, multicast; ARP, mDNS): počítá je na vstupu lwIP (`count_input` před
  `ethernet_input`, bit I/G cílové MAC). Hlídání se zapne jen v síti, kde chodí (aspoň 20 za jedno připojení).
  Ticho delší než 10 min **a** než desetinásobek obvyklé mezery v té síti = DPI je nedostává. V síti u autora chodí
  kolem pěti za sekundu (obvyklá mezera 170 ms), hranice je tedy 10 min; v tiché síti s jedním za 5 min by byla 50 min.
- **Ping na bránu** jednou za minutu (vlastní ICMP echo přes raw pcb, identifikátor D1A1h): 5 nezodpovězených za
  sebou = nic neprojde.

Při zjištění DPI zapíše důvod do logu, odpojí se od AP a připojí znovu (nové klíče, obvykle za 4 s). Každé další
připojení bez zlepšení zdvojnásobí čekání (až osmkrát). Jen ping smí DPI restartovat (jako `dpi restart`, karty si
drží stav): po třech marných připojeních a jen při vypnutém SAPI; při běžícím SAPI se jen znovu připojuje. Ticho
DPI nikdy nerestartuje: zbytečné nové připojení stojí jen pár sekund bez Wi-Fi.

Log: řádek při ztrátě spojení, při návratu (za jak dlouho, kolik pokusů, signál, IP), při změně IP a jednou za hodinu,
dokud spojení není. `wifi` ukazuje ping (odezva, před kolika s), skupinové rámce (počet, poslední), ztráty a návraty;
po `expert` i počitadla a hranici ticha. Test (expert): `wifi watch <ip> [s]` pinguje jinou adresu (třeba nepoužitou,
mimo DHCP), `wifi watch deaf [s]` nepočítá skupinové rámce, `wifi watch` vrátí normál (stejně jako restart DPI).

**Připojená, ale bez adresy (po 0.6.2, 2026-12-27):** přístupový bod DPI přijme, ale DHCP neodpoví. Dřív DPI čekala bez
konce a bez řádku v logu (LED pomalu bliká, `wifi` ukazovala jen „connecting“). Teď po 30 s bez adresy (nebo po 30 s
přihlašování, které neskončí) od přístupového bodu odejde a připojí se znovu, první tři pokusy zapíše do logu. S víc
sítěmi se to počítá jako neúspěšný pokus: po druhém jde na další síť. `wifi` mezitím ukáže „IP none yet: joined N s ago,
DHCP has not answered“. Test (expert): `wifi watch nodhcp [n]`, dalších n připojení zůstane bez adresy.

## TCP a DNS 80h–89h (`common/net.c`)

Jedno spojení TCP a DNS jako v Unicardu ([docs/unicard.md](../unicard.md) §4), s opravenými chybami:

- TCPSTATUS bajt 1 říká stav: 0 nečinné, 1 připojuje, 2 připojeno, 3 selhalo, 4 zavřela protistrana. Bajt 0 zůstává
  0/1 jako v originálu, starý program rozdíl nepozná.
- Příjem 16 KB s řízením toku přes okno TCP: nic se neztratí, i když Z80 čte pomalu.
- DNS to vzdá po 5 s, spojení po 10 s (originál čekal donekonečna).
- TCPSEND nad 252 B je chyba. Když lwIP nemá místo, vrátí chybu 5 (BUSY) a Z80 pošle znovu.
- Konzole (po `expert`): `net get host [cesta]` stáhne stránku přes HTTP stejnými příkazy jako program na Z80.

## NET A0h–A9h, síťová hra přes relay (`common/netgame.c`)

Rozhraní MZPico a Unicardu (větev `net-bombernet`) pro hry jako BomberNet. Specifikace a implementace jsou
v [docs/net.md](../net.md).

- Relay: WebSocket `ws://api.mzpico.com/net` (výchozí, jako MZPico), nebo TCP s řádky JSON (`relay.py`, jako Unicard).
  Nastavitelné v `[net]` v `DPI.INI`.
- CREATE a JOIN jsou asynchronní (stavový bit 6 IN_PROGRESS). Dokončí je `netgame_poll()` v hlavní smyčce.
- Opravené chyby MZPico:
  - LEAVE nejdřív odešle `leave` a teprve pak zavře spojení;
  - limit 10 s platí i po otevření spojení;
  - řádky od relay se zpracují hned, fronta nepřeteče;
  - RESET 00h a reset SAPI místnost opustí.
- Opravy 2026-10-16 (otázky SAPIemu a první hra na skutečném SAPI):
  - zrušené CREATE/JOIN (nový příkaz během čekání) zavře spojení, pozdější `room` kartu do místnosti nedá;
  - reset SAPI během CREATE/JOIN ukončí i stav IN_PROGRESS;
  - kód JOIN nejvýš 7 znaků, delší = chyba 10;
  - **zpráva relay jedním `tcp_write`** (dřív hlavička a data rámce WebSocketu zvlášť, bez kontroly) a **halda
    lwIP 16 KB** (`MEM_SIZE`, dřív 4000 B). Předtím READY hostitele v lobby BomberNetu nedošlo na relay.
- INFO bajt 3 bit 08h. REVD zůstává „D“, BomberNet pozná NET podle INFO.
- Konzole: `net` (i odeslané a neodeslané zprávy, počty příkazů A0–A9), po `expert` `net relay <host> [port] [ws|tcp]`.
  `repo a1 …` počká na dokončení CREATE/JOIN.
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
| `net get www.sapi.cz` | 5 326 B za 57–77 ms. PDF 51 KB bez ztráty. |
| NET proti `api.mzpico.com` s druhým hráčem na PC | CREATE, JOIN, READY, SEND/POLL, MSG/RECV, LEAVE, reset SAPI |
| NET proti lokální `relay.py` | TCP řádky i WebSocket |
| limit 10 s | CREATE na nedosažitelnou relay → chyba 9 po 10,6 s |
