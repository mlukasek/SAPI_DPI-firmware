# Zadání: síťová část DPI-1L v SAPIemu (Repository API + NET)

Předávací zadání pro vývoj SAPIemu (2026-10-16). Cílem je síťový **BomberNet** na SAPI-1. Hrát se má:
- v SAPIemu i na skutečném SAPI s DPI-1L;
- proti webu `mzpico.com/play/bombernet` (MZ-800), ZX Spectru, CPC, PC a dalším SAPIemu;
- vše přes produkční relay `ws://api.mzpico.com/net`.

Hra pro SAPI vzniká zvlášť v repu `SAPI-BomberNet` z C jádra BomberNetu a v emulátoru pozná kartu stejně jako na
skutečném železe.

**Rozsah (Martin 2026-10-16):** do SAPIemu jen **síťová část DPI-1L**, tedy Repository API s příkazy NET.
- Emulaci karet, kterou DPI dělá na skutečné sběrnici (DPP-1, IDE-1, RAM disk…), do SAPIemu **nedávat**. Ty karty
  SAPIemu umí samo.
- Soubory nad složkou PC jsou volitelná druhá část (níže).

**Vzor je ověřený firmware DPI** (tohle repo, GPLv3 jako SAPIemu, stejný autor, kód jde převzít). Chování musí
souhlasit **bajt po bajtu**, aby jeden program běžel stejně v emulátoru i na kartě. Referenční záznamy ze skutečné
DPI-1L jsou v §6.

| Co | Kde |
|---|---|
| protokol Repository API (stav, fáze, parametry, výstup) | `common/repo.c`, `common/repo.h` |
| NET A0–A9, relay, WebSocket, JSON | `common/netgame.c` |
| specifikace Repository API | [unicard.md](unicard.md) (§2 stav, §3 parametry, §7 NET, §8 detekce) |
| protokol relay, chyby MZPico, kterým se vyhnout | [net.md](net.md) |
| klient na Z80, který to bude volat | `..\BomberNet\c\common\netdev_card.c`, `uc.h`; `cpm/dpi.c` (z88dk) |
| druhý hráč pro ruční testy | `tools/net_peer.py create|join` (WebSocket, bez knihoven) |
| relay pro LAN a testy | `..\BomberNet\relay\relay.py` (WebSocket 8765, TCP řádky 8766, jen 127.0.0.1) |

## 1. Karta

- **Typ `DPI-1L`**, jen I/O porty, bez přerušení a bez DMA.
- **Báze nastavitelná, výchozí B0h.** B0h = příkaz (OUT) a stav (IN), B1h = data (OUT parametry, IN výstup).
  - Zrcadla B2h/B3h nejsou (rozhodnuto 2026-10-15, [porty.md](porty.md)).
  - V mapě portů SAPIemu je B0–BFh volné. Kódy A0–A9 jsou příkazy zapsané na B0h, ne porty, s RTC-1 na A0h tedy
    nekolidují.
- Na skutečné kartě drží každý přístup Z80 ve WAIT, dokud operace neskončí. V emulátoru odpovídá karta hned, žádný
  WAIT. Jediné, co trvá, je CREATE a JOIN. Ty běží na pozadí (stavový bit 6, §4).
- **Parametry v katalogu (návrh):**
  - `base` (PK_HEX, B0h);
  - `net.transport` (`ws` | `tcp`, výchozí `ws`);
  - `net.host` (výchozí `api.mzpico.com`);
  - `net.port` (80; pro `relay.py` 8766 s `tcp`, 8765 s `ws`);
  - později `repo.folder` (§7).
- `probe`: žádné sokety ani vlákna.
- `state()`: síťové spojení uložit nejde. Po načtení stavu se karta chová jako po RESET (bez místnosti, stav
  `00 00 00 00`).
- `/RES` (reset sběrnice) i příkaz RESET 00h **opustí místnost** (pošlou `leave`, zavřou spojení).

## 2. Protokol Repository API (podle `common/repo.c`)

Fáze `PH_DONE`, `PH_PARAMRQ`, `PH_DOUTRQ`, `PH_PROGRESS` (`repo.c:26`).

**Stav, čtení B0h** (`status()`, `repo.c:493`). Čtyři bajty za sebou, pátý a další 00h:

| Bajt | Obsah |
|---|---|
| 0 | 01h PARAMRQ, 02h DOUTRQ, 40h IN_PROGRESS, 80h ERROR (bez souborové části jsou 04h DIR, 08h/10h soubor a 20h EOF vždy 0) |
| 1 | poslední příkaz |
| 2 | při ERROR chybový kód; jinak v PARAMRQ volné místo pro parametry, v DOUTRQ zbývající bajty výstupu; jinak 0 |
| 3 | výsledek FatFs, bez souborové části vždy 0 |

- **Ukazatel stavu se vrací na bajt 0:** každým zápisem na B0h (i STSR 03h, který nic jiného nedělá) a každým
  přístupem na B1h.
- **Zápis příkazu** (`command()`, `repo.c:247`):
  - nuluje ERROR i chybový kód a nastaví fázi DONE;
  - příkaz s parametry přejde do PARAMRQ;
  - příkaz s výstupem přejde do DOUTRQ.
  - Byla-li fáze PROGRESS (CREATE nebo JOIN čeká), nový příkaz čekání zruší a pozdější odpověď relay se zahodí.
- **Parametry** (`data_out()`, `repo.c:398`, formáty `repo.c:79-88`):
  - `B` = jeden bajt; `S` = řetězec ukončený **libovolným bajtem < 20h**.
  - Volné místo na začátku je `255 − počet S` (`want_params`, `repo.c:143`).
  - Po posledním parametru se příkaz hned vykoná.
  - Zápis na B1h mimo PARAMRQ (a bez otevřeného souboru) = ERROR 4.
- **Výstup** (`data_in()`, `repo.c:445`): čtení B1h dává bajty výstupu, po posledním je fáze DONE. Čtení, když
  není co číst, = ERROR 4, hodnota 00h.
- **Chyba** (`fail()`, `repo.c:130`): ERROR, kód v bajtu 2, fáze DONE.
- **Chybové kódy (bajt 2):**
  - obecné: 1 NOT_IMPLEMENTED (i neznámý příkaz), 2 BAD_PARAM, 3 OVERFLOW, 4 NO_FILE, 5 BUSY, 6 FATFS;
  - u příkazů A0–A9 kódy NET: 6 BUILD, 7 ROOM, 8 NOROOM, 9 NOLINK, 10 PARAM, 11 FULL.

**Příkazy povinné části:**

| Kód | Název | Parametry | Výstup / chování |
|---|---|---|---|
| 00 | RESET | – | opustí místnost NET (bez souborové části nic dalšího), stav `00 00 00 00` |
| 01 | ASCII | – | nic (OK) |
| 02 | SHASCII | – | ERROR 1 (jen Sharp) |
| 03 | STSR | – | jen vrátí ukazatel stavu, ERROR ani fázi nemění |
| 04 | STORNO | – | fáze DONE |
| 05 | REV | – | text `DPI-1L v0.5.0` + 0Dh (14 B; DPI-1: `DPI-1 v0.5.0`, 13 B) |
| 06 | REVD | – | `00 05 44 01` (od 0.5.0; do 0.4.3 `00 04 …`): major, minor, `D`, deska (bit 0 = DPI-1L); třetí číslo verze REVD nenese |
| 11 | INTCALLER | – | `00` (1 B) |
| 93 | WIFISTATUS | – | `03` = připojeno (číslování MZPico) |
| 95 | INFO | – | 16 B: `01 01 04 09`, pak 12× 00 (revize, deska, flash MB, příznaky 01h Wi-Fi + 08h NET) |
| A0–A9 | NET | §3 | §3 |
| jiný | | | ERROR 1 |

REV a REVD mají odpovídat skutečné kartě: od 2026-10-28 0.5.3 (SAPIemu `5d7b3ae`), 0.5.2 od 2026-10-27 večer
(SAPIemu `17bea44`), 0.5.1 od 2026-10-26 večer
(SAPIemu `0712c1c`), REVD **00 05** od 0.5.0
z 2026-10-25 večer (SAPIemu `a10c280`); 0.4.3 od 2026-10-24 večer (REVD 00 04; 22. 10. večer 0.4.2, ráno 0.4.1, 2026-10-20 0.4.0, 2026-10-18 0.3.0, do té doby 0.2, záznamy v §6
jsou z ní). Protokol Repository API a NET se mezi 0.2 a 0.4.0 nezměnil, jen text a číslo verze. SAPIemu
(`src/cards/dpi1l.cpp`) odpovídá od 2026-10-22 večer jako 0.4.2 (ráno 0.4.1, od 2026-10-20 0.4.0, do té doby 0.2; `test_dpi1l` v pořádku).

**Detekce v BomberNetu** (`netdev_card.c:16-29`):
1. REVD musí dát stav `02 06 04`.
2. INFO musí být bez ERROR, s OUTPUT a alespoň 16 B.
3. Bajt 3 výstupu INFO musí mít bit 08h.

Porty 50h/51h v `uc.h` jsou pro MZ. Verze pro SAPI má vlastní `uc_sapi.c` na B0h/B1h.

## 3. NET A0–A9 (podle `common/netgame.c`)

Stavy (bajt 0 výstupu STATUS): 0 NOLINK, 1 READY, 2 IN_ROOM, 3 RUNNING, 4 DESYNC, 5 DROPPED, 6 SPECTATOR. WORD
jsou little endian.

| Kód | Parametry | Výstup | Chování (`netgame.c`) |
|---|---|---|---|
| A0 STATUS | – | 8 B: stav, slot, členové, maska ready, rtt (0), snímků k dispozici, zpráv ve frontě, poslední chyba | `:566`. Bez místnosti stav 1 (síť je), slot FFh. Snímků k dispozici = `avail + 1 − start`, jinak 0. |
| A1 CREATE | 23× B: hra W, build W, sloty 1–4, bajty 1–4, délka nastavení, 16 B nastavení | 6 B: kód (4 znaky), 0Dh, slot | `:574`. Sloty nebo bajty mimo 1–4 = chyba 10. Nejdřív opustí starou místnost. Sloty a bajty si pamatuje. **Asynchronní.** |
| A2 JOIN | B B B B S: hra W, build W, kód | 20 B: slot (FFh divák), sloty, bajty, délka nastavení, 16 B nastavení | `:593`. Kód jen písmena a číslice, 1–7 znaků, převod na velká, jinak chyba 10. **Asynchronní.** |
| A3 LEAVE | – | – | `:616`, `leave()` `:535`. Mimo místnost chyba 8. Pošle `leave`, **pak** zavře spojení, nuluje členy, ready, frontu. |
| A4 READY | B (0/1) | 4 B: seed W, startovní snímek W; `FF FF FF FF` = ještě neběží | `:620`. Jen v IN_ROOM a RUNNING, jinak chyba 8. Pošle `ready` při každém volání. |
| A5 SEND | B×6: snímek W, 4 B vstupu | – | `:634`. Jen RUNNING, jinak 8. Pošle `bytes` bajtů. Vlastní vstup uloží i lokálně (relay ho zpět neposílá). Když nejde odeslat: chyba 11. |
| A6 POLL | B B: snímek W | avail W + sloty × bajty | `:644`. Jen RUNNING nebo SPECTATOR, jinak 8. Data jen pro snímek ≤ avail v okně, jinak nuly. |
| A7 HASH | B×4: snímek W, hash W | – | `:657`. Jen RUNNING. |
| A8 MSG | B×34: komu (FFh = všem), délka (≤ 32), 32 B | – | `:662`. Jen v místnosti. `to` FFh se posílá jako −1. |
| A9 RECV | – | 34 B: od koho (FFh = nic), délka, 32 B | `:670`. Fronta 4 zpráv, zbytek doplněný nulami. |

**Každý příkaz A0–A9 na začátku** zahodí staré zrušení i starý hotový výsledek CREATE/JOIN (`netgame.c:560-564`).
Jinak by odpověď na zrušený příkaz dokončila příkaz zadaný teď.

**Okno snímků** (`netgame.c:145-168`):
- 128 snímků, pro každý snímek bitová maska slotů s daty.
- `avail` = poslední snímek kompletní pro všechny sloty z masky `start` (bez masky `(1 << slots) − 1`), FFFFh =
  žádný.
- **Počítá se jen ve hře.** Bez `start` by nulová maska udělala kompletní každý snímek.
- `start` vynuluje okno od startovního snímku.

## 4. CREATE a JOIN na pozadí

1. Příkaz otevře nové spojení s relay a hned po otevření pošle první řádek `create` nebo `join`.
2. Repository API přejde do fáze PROGRESS: stav bajt 0 = **40h** a Z80 čte stav, dokud bit 6 nezmizí.
3. **Úspěch:** relay pošle `room`. Výstup CREATE nebo JOIN se připraví jako DOUTRQ (stav `02 A1 06` nebo `02 A2 14`).
4. **Chyba:** ERROR s kódem:
   - `error` od relay = její kód (6 build, 7 místnost);
   - spojení se nepodařilo nebo se ztratilo = 9.
5. **Limit 10 s celkem**, i když je spojení otevřené (`netgame.c:701`). Potom chyba 9 a spojení zavřít. Měřit
   časem PC, ne takty emulace: relay běží v reálném čase.
6. Na skutečné DPI výsledek předá hlavní smyčka (`netgame_poll`, `:695`). V emulátoru stačí vyzvednout ho z fronty
   síťového vlákna v `advance()` nebo při čtení stavu.

## 5. Spojení s relay

- **Zařízení → relay** (jeden JSON objekt na zprávu, bez mezer jako firmware):
  - `{"op":"create","game":16974,"build":B,"slots":S,"bytes":N,"settings":"hex"}`
  - `{"op":"join","game":16974,"build":B,"code":"ABCD"}`
  - `{"op":"ready","ready":1}`
  - `{"op":"input","frame":F,"data":"hex"}`
  - `{"op":"hash","frame":F,"hash":H}`
  - `{"op":"msg","to":-1,"data":"hex"}`
  - `{"op":"leave"}`
- **Relay → zařízení:**
  - `room` {code, slot, slots, bytes, settings[, spectator]}. Slot < 0 nebo `spectator:true` = divák.
  - `members` {count, ready}, `start` {seed, frame, mask}, `input` {frame, slot, data}.
  - `desync`, `dropped`, `msg` {from, data}, `error` {code, text}.
  - Parser musí snést mezery kolem `:`, protože `relay.py` je píše a Cloudflare ne (`json_val`, `netgame.c:108`).
  - Hodnoty od relay omezit: sloty a bajty 1–4, nastavení nejvýš 16 B, zpráva nejvýš 32 B.
- **WebSocket (`ws`, výchozí):**
  - Cesta `/net?game=16974&create=1`, nebo `/net?game=16974&code=ABCD`.
  - Hlavička `Host` bez portu.
  - Rámce klienta maskované, server posílá nemaskované, ping → pong se stejným obsahem.
  - Jedna textová zpráva = jeden JSON.
  - `wss://` nejde (SAPIemu nemá TLS), produkce má proto i `ws://api.mzpico.com/net`.
  - Firmware má vlastní implementaci (`on_connected` `:449`, `ws_byte` `:323`). V SAPIemu se nabízí WebSocket
    klient z `third_party/httplib`.
- **TCP řádky (`tcp`):** řádky JSON ukončené `\n`, `relay.py` port 8766 (`RELAY_TCP_HOST=0.0.0.0`, jinak jen
  127.0.0.1). Tak to dělá Unicard ve větvi `net-bombernet`.
- **Ztráta spojení:**
  - ve hře nebo při čekání: stav 5 DROPPED a poslední chyba 9;
  - po `error` od relay (relay pak spojení zavře) zůstane její kód.
- **Vlákna:** síť ve vlastním vlákně, emulace jednovláknová. Řádky od relay se zpracují hned po přijetí, fronta
  nesmí přetéct. U MZPico přetečení fronty 10 řádků zaseklo hru.

**Chyby MZPico, kterým se vyhnout** ([net.md](net.md)):
- LEAVE zavřel spojení dřív, než odeslal `leave`;
- souběh LEAVE a CREATE;
- žádný limit po otevření spojení;
- staré řádky po resetu;
- přetečení příchozí fronty.

**Zjištění o produkční relay:**
- Hru spustí, jakmile jsou připravení všichni přítomní, i když je v místnosti jen jeden člen. BomberNet proto čeká
  na hráče (STATUS bajt 2) a READY pošle až pak.
- Build musí souhlasit, jinak `error` 6 „build mismatch“ (v §6 zachyceno).
- CREATE trval 0,5 s, jednou 5 s.

## 6. Referenční záznamy ze skutečné DPI-1L (2026-10-16, firmware v0.2)

Pořízeno konzolí DPI (`repo <cmd> [bajty]`):
1. konzole zapíše příkaz na B0h a parametry na B1h;
2. přečte stav (STSR + 4 bajty);
3. při IN_PROGRESS čte stav znovu, dokud bit 6 nezmizí;
4. při DOUTRQ přečte výstup.

Relay `ws://api.mzpico.com/net`. Formát: `příkaz parametry → stav | výstup`.

**Bez místnosti:**

```
00                         → 00 00 00 00
06 (REVD)                  → 02 06 04 00 | 00 02 44 01
05 (REV)                   → 02 05 0C 00 | 44 50 49 2D 31 4C 20 76 30 2E 32 0D   "DPI-1L v0.2"
95 (INFO)                  → 02 95 10 00 | 01 01 04 09 00 00 00 00 00 00 00 00 00 00 00 00
93 (WIFISTATUS)            → 02 93 01 00 | 03
77 (neznámý)               → 80 77 01 00
03 (STSR po chybě)         → 80 77 01 00            (STSR chybu nemaže)
A0                         → 02 A0 08 00 | 01 FF 00 00 00 00 00 00
A6 00 00                   → 80 A6 08 00            (NOROOM)
A9                         → 02 A9 22 00 | FF + 33× 00
A3                         → 80 A3 08 00
A4 01                      → 80 A4 08 00
A5 00 00 01 02 03 04       → 80 A5 08 00
A1 4E 42 04 06 00 01 …     → 80 A1 0A 00            (slots 0 = PARAM)
A2 4E 42 04 06 "A-B"       → 80 A2 0A 00            (kód s pomlčkou = PARAM)
```

**Hra se dvěma hráči.** DPI založí místnost (sloty 2, bajty 2, nastavení `01 02`, build 1). Druhý hráč je
`net_peer.py join KÓD --frames 4 --msg HI`: po `start` pošle vstupy snímků 0–3 s daty `(snímek + 10h × slot)`
a zprávu „HI“.

```
00                         → 00 00 00 00
A1 4E 42 01 00 02 02 02 01 02 + 14× 00
                           → (během čekání 40 A1 00 00, podle kódu)
                             02 A1 06 00 | 53 59 54 4E 0D 00           kód "SYTN", slot 0
A0                         → 02 A0 08 00 | 02 00 01 00 00 00 00 00     IN_ROOM, slot 0, 1 člen
   (druhý hráč přišel a dal ready)
A0                         → 02 A0 08 00 | 02 00 02 02 00 00 00 00     2 členové, ready maska 02
A4 01                      → 02 A4 04 00 | FF FF FF FF                 start ještě nepřišel
A0                         → 02 A0 08 00 | 03 00 02 03 00 00 01 00     RUNNING, ready 03, 1 zpráva ve frontě
A4 01                      → 02 A4 04 00 | 27 F8 00 00                 seed F827h, start snímek 0
A6 00 00                   → 02 A6 06 00 | FF FF 00 00 00 00           avail FFFFh: náš vstup chybí
A5 00 00 0A 0B 00 00       → 00 A5 00 00
A6 00 00                   → 02 A6 06 00 | 00 00 0A 0B 10 10           avail 0, slot 0 = 0A 0B, slot 1 = 10 10
A5 01 00 1A 1B 00 00       → 00 A5 00 00
A6 01 00                   → 02 A6 06 00 | 01 00 1A 1B 11 11
A6 05 00                   → 02 A6 06 00 | 01 00 00 00 00 00           snímek 5 > avail: nuly
A0                         → 02 A0 08 00 | 03 00 02 03 00 02 01 00     2 snímky k dispozici, 1 zpráva
A9                         → 02 A9 22 00 | 01 02 48 49 + 30× 00        od slotu 1, "HI"
A9                         → 02 A9 22 00 | FF + 33× 00
A7 10 00 34 12             → 00 A7 00 00
A8 FF 02 41 42 + 30× 00    → 00 A8 00 00
A3                         → 00 A3 00 00
A0                         → 02 A0 08 00 | 01 FF 00 00 00 00 00 00
```

Co viděl druhý hráč (relay → `net_peer.py`):

```
{"op":"room","code":"SYTN","slot":1,"slots":2,"bytes":2,"settings":"0102"}
{"op":"members","count":2,"ready":0}
{"op":"members","count":2,"ready":2}
{"op":"members","count":2,"ready":3}
{"op":"start","seed":63527,"frame":0,"mask":3}
{"op":"input","frame":0,"slot":0,"data":"0a0b"}
{"op":"input","frame":1,"slot":0,"data":"1a1b"}
{"op":"msg","from":0,"data":"4142"}
{"op":"dropped","slot":0}
```

S buildem, který nesouhlasí, relay odpoví JOINu `{"op":"error","code":6,"text":"build mismatch"}`.

## 7. Volitelná druhá část: soubory nad složkou PC

Aby v emulátoru fungoval `DPI.COM` (`cpm/`) a programy pro Repository API, stejně jako se SD kartou na DPI.
- Příkazy 20–56h podle `common/repo_fs.c` a [funkce/repository.md](funkce/repository.md). Patří k nim GETCWD,
  CHDIR, READDIR a FILELIST (záznam 55 B, [unicard.md](unicard.md) §6), OPEN, čtení, zápis, SEEK, TELL, SIZE,
  CLOSE, MKDIR, UNLINK a RENAME.
- Jména jsou v KOI-8čs2 (znaková sada SAPI), na PC v UTF-8 (`common/koi8.c`). Hledání bez ohledu na velikost
  písmen a bez diakritiky je v `look_up`.
- Složka jako v PMD32-SD (`Pmd32Sd::safe_path`, `working_copy`).
- RTC 60–63h z hodin PC. TCP/DNS 80–89h (`common/net.c`) až později, pokud bude potřeba.

## 8. Testy a hotovo

- **ctest** s malou falešnou relay (TCP řádky) přímo v testu. Pokrýt:
  - detekci a záznamy z §6 bez místnosti;
  - CREATE s bitem 6 a pak výstupem;
  - JOIN jako divák a jako hráč;
  - `error` → chyba 6/7;
  - limit 10 s → chyba 9;
  - READY a seed, SEND a POLL s `avail`;
  - MSG a RECV, LEAVE (`leave` musí dojít relay **před** zavřením), RESET a `/RES` opustí místnost.
- **Ručně:**
  - `relay.py` (TCP i WebSocket) a `api.mzpico.com` s `tools/net_peer.py` jako druhým hráčem;
  - pak BomberNet z repa `SAPI-BomberNet`.
- **Sestava** s kartou DPI-1L. Pro BomberNet je potřeba JPR-1V, RAM-1V, CGA-1V, MPH-1V, klávesnice a CP/M.
  Sestavy `sapi1v*.sapi` mají plných 8 slotů ARB-1C-8, takže je potřeba ARB-1C nebo jinou kartu vyndat.
- **Dokumentace:** `docs/desky/DPI-1L.md` (jen síťová část, odkaz sem), `docs/porty.md`.
- **Release** (např. 0.6.0): ostatní projekty (SAPI-BomberNet) smějí spouštět jen release SAPIemu.
- Co v zadání nesedí, nejasnosti nebo rozdíly proti záznamům v §6: zapsat a zeptat se Martina. Opravy firmwaru
  DPI udělá session firmwaru.

## 9. Odpovědi na otázky SAPIemu (2026-10-16)

Otázky z `SAPIemu/docs/desky/DPI-1L.md` („Rozdíly a otázky k firmwaru“). Body 1–3 byly odchylky firmwaru od zadání,
firmware je opravený (`common/netgame.c`, ověřeno na skutečné DPI-1L, `mereni.md`). Emulátor ať se chová podle zadání:

1. **/RES během CREATE/JOIN:** karta opustí místnost **a stav opustí IN_PROGRESS** (fáze DONE bez chyby, bajt 0
   = 00h). Ostatní stav Repository API (poslední příkaz, chyba) zůstává jako po resetu Unicardu.
   Firmware: `netgame_reset()` volá `repo_complete(0, NULL, 0)`. Na kartě: `rtl` během CREATE → stav `00 A1 00 00`.
2. **Zrušené CREATE/JOIN** (nový příkaz během čekání) **zavře spojení**. Pozdější `room` tedy nepřijde a karta
   v místnosti není. Platí i pro výsledek, který přišel, ale Z80 si ho nepřečetl, protože mezitím zadal jiný
   příkaz. Na kartě: CREATE, hned STATUS → po 6 s STATUS `01 FF …`, `ngame` link 0, nolink.
3. **JOIN s kódem delším než 7 znaků = chyba 10.** Na kartě: `"ABCDEFGH"` → `80 A2 0A`.
4. **RTC 60–63h a BOOT 07h** smí emulátor nechat jako ERROR 1. BomberNet je nepotřebuje. RTC patří k volitelné
   části se soubory (§7), BOOT by v emulátoru znamenal reset stroje (`reset` přes MCP), až bude potřeba.

## 10. Zbytek Repository API (2026-10-16)

Druhé zadání SAPIemu (soubory nad složkou PC, GETCONFIG/SETCONFIG, RTC, BOOT, SDCARD, TCP a DNS): referenční
záznamy, odpovědi a nálezy jsou v [sapiemu_dpi_repo.md](sapiemu_dpi_repo.md). Firmware cestou opravený
(`8e50b5f`): RESET zavře TCP, DNSRES po chybě bez staré IP, odmítnuté parametry si nechají svou chybu.
