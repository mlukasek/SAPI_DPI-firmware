# Repository API: originál Unicard × větev net-bombernet × MZPico

Rozbor 2026-10-15 po `git fetch` všech repozitářů. Specifikace pro DPI je v [unicard.md](unicard.md).

| Projekt | Autor | Stav | Licence |
|---|---|---|---|
| `unicard-mk3b` větev `main` | Bohumil Novacek (NOBOMI), Michal Hucik | fw v3.0.26, STM32F4 | GPLv2+ |
| `unicard-mk3b` větev `net-bombernet` | Martin Lukášek (NET), nobomi (SEEK) | 2026-09-26/27 | GPLv2+ |
| `MZPico-firmware` | Martin Matyáš | v0.4.0, poslední commit 2026-09-15, RP2040/RP2350 | Apache-2.0 (bez hlaviček v souborech); `sharpmz_ascii.c` je GPLv3+ (M. Hucik, z mz800emu) |

Repa MZPico (firmware, `MZPico-800-Deluxe-board`, `MZPico-800-Frugal-Board`) jsou aktuální, nic k pullu. Větve
MZPico: `main` = `unicard` (v0.4.0), `wifi-backoff` (2026-08-12).

## Jak vznikla implementace v MZPico

- MZPico v0.4.0 přešlo z vlastního protokolu `pico_mgr` (porty 40h/41h/44h) na protokol Unicardu na 50h/51h.
  Popis: `docs/unicard-migration-plan.md`, `CHANGELOG.md`.
- **Je to přepis, ne kopie.** `src/mz_devices/unicard.cpp` (1172 řádků, C++) podle `emu_MZFREPO.c` a `unimgr.c`
  z mz800emu (`unicard.hpp:5-7`).
- Vše běží na **jádru 1** ve smyčce `listen_loop` (`device.cpp:156-270`) s EXWAIT, bez přerušení. Na jádru 0 běží
  Wi-Fi, cloud a síť. Výsledek z jádra 0 se hlásí bitem 6 IN_PROGRESS.
- **Bez cache.** Plánované 2× 4 KB předčítání (`unicard-migration-plan.md:121-124`) nebylo dodělané. Každý bajt
  souboru je `f_read`/`f_write` po jednom bajtu nad sektorovým bufferem FatFs, vše pod WAIT. Originál má
  2× 4 KB s předčítáním a rychlou cestu v přerušení.

## Rozdíly MZPico proti originálu

Důvody jsou citované z dokumentů MZPico, kde nějaké uvádějí.

| Oblast | Originál | MZPico | Důvod / poznámka |
|---|---|---|---|
| Porty | blok 50–53h, zrcadla | jen 50h/51h, posunutelné `base_port` | — |
| Chybový kód v bajtu 2 | vždy 0 | 1 NOT_IMPLEMENTED, 2 BAD_PARAM, 3 OVERFLOW, 4 NO_FILE, 5 BUSY, 6 FATFS, 7 CLOUD | „MZPico extension; the Unicard returns 0“. NET kódy 6/7 **kolidují** s 6 FATFS a 7 CLOUD, význam podle příkazu. |
| Stavový bit 6 | nepoužitý | IN_PROGRESS pro cloud a NET; do dokončení každý příkaz kromě STSR (i RESET a STORNO) dostane ERROR 5 | „core 0 owns the buffers“ |
| REVD | `00 1A 03 typ` | `major minor 4Dh('M') deska` | identifikace MZPico; „MZIX still detects“ |
| REV | `MZ800 v0.26` | `MZPico <ver> Deluxe/Frugal` | — |
| Svazky a cesty | jeden svazek, GETCWD `/…` | `sd:`, `flash:`, `cloud:`; GETCWD `sd:/…`; CHDIR mění svazek; `0:` = flash | klienti čekající `/` uvidí `sd:` |
| Kódování jmen | CP852 | CP437 + UTF-8 | — (DPI: KOI-8čs2, sada SAPI) |
| SharpASCII | převody (s chybou směru, Q4) | převod Sharp → ASCII z mz800emu na vstupu (opačně než originál), zápis do souboru bez převodu | — |
| FILINFO | LFN se nezapíše (Q2) | LFN max. 31 znaků, 8.3 z `altname` nebo jména | oprava |
| READDIR | vše, `..` od FatFs | skrývá HID/SYS, vlastní `..` v podadresářích, filtr SETSORT | „so the explorer's Back entry is present“. SETSORT platí do RESET, program spuštěný z exploreru dostane filtrované READDIR. |
| MOUNT 10h | 0–7, trvale v `/unicard/*.cfg` | 0–3 a 5, jen do resetu | „session state that a Z80 reset reverts“ |
| OPEN | nezavře předchozí soubor (Q5) | zavře soubor i adresář; pseudo-soubory `@menu`, `@explorer`, `@basic`; `cloud:` jen čtení MZF | — |
| Zápis do souboru jen pro čtení | projde do cache | ERROR 4 | oprava |
| SEEK | nefunkční (Q1) | funkční, záporný výsledek = 0 | oprava |
| TELL/SIZE/TRUNC/SYNC bez souboru | nedefinováno / chyba FatFs | ERROR 4 | — |
| GETFREE | vždy `0:` | aktuální svazek; chyba: CWD delší než 15 znaků selže (`cwd[16]`) | — |
| CHMOD, UTIME | funkční | parametry přijme, ERROR 1 | `FF_USE_CHMOD 0` |
| BOOT, GDGSYNC, USART 70–72 | ano | ERROR 1 | — |
| **TCP/DNS 80–89** | ano | **ne**, ERROR 1 | |
| Formát `X` (TCPSEND) | ano | ne | |
| Reset počítače | stav repozitáře zůstává | `softReset()` = RESET | — |

## Rozšíření MZPico (příkazy 90h a výš)

| Kód | Název | Popis |
|---|---|---|
| 90 | LISTVOL | `sd:` 0Dh `flash:` 0Dh [`cloud:` 0Dh] |
| 91, 94 | QDMOUNT, WIFICONNECT | plánované, neimplementované (ERROR 1) |
| 92 | GETCONFIG | str sekce → záznamy 80 B (klíč 16 + hodnota 64) |
| 93 | WIFISTATUS | 1 B stav Wi-Fi 0–6 |
| 95 | INFO | 16 B: [0] = 1, [1] deska, [2] flash MB, [3] příznaky (01 Wi-Fi, 02 zvuk, 04 adresářové diskety, 08 NET), [4..7] volná halda v bajtech |
| 96 | SETSORT | B: bit 1 jen spustitelné soubory, bit 0 řazení (jen cloud) |
| 97 | SERVEDSUM | WORD součet bajtů přečtených od OPEN |
| 98 | MOUNTS | `1:<cesta>` 0Dh … `Q:<cesta>` 0Dh |
| 99 | SETCONFIG | str sekce, str klíč, str hodnota → přepíše INI |
| 9A | COPY | str zdroj, str cíl |
| A0–A9 | NET | hra přes relay, viz [unicard.md](unicard.md) §7 |

Větev `net-bombernet` Unicardu převzala z toho **INFO 95h** (jen bajty 0, 1, 3) a **NET A0–A9**.

## NET a „WebSocket“

- V MZPico **není obecné WebSocket API pro Z80**. NET A0–A9 je klient herního relé (místnosti, sloty, vstupy po
  snímcích, kontrolní součty, zprávy) pro hry typu BomberNet. Spojení s relay je WebSocket
  (`ws://api.mzpico.com:80/net?game=…`, bez TLS, `net_relay.cpp`). Data jdou JSON řádky přes frontu mezi jádry.
- Větev `net-bombernet` Unicardu má stejné API pro Z80, ale k relay se připojuje **čistým TCP s JSON řádky** (relay
  `BomberNet/relay/relay.py`, port 8766), protože lwIP 1.4.1 na STM32 WebSocket nemá.
- Možná chyba v MZPico: LEAVE pošle `{"op":"leave"}` a hned zavírá spojení dřív, než se fronta odešle.
- **Rozhodnutí pro DPI (2026-10-15):** NET A0–A9 se stejným API, transport k relay volitelný `tcp` nebo `ws`.
  K tomu TCP/DNS 80–89 z originálu (s opravami).

## Kolize kódů a návrh pro NOBOMIHO

- Originál nemá žádný rozsah kódů vyhrazený pro rozšíření. Nejvyšší kód je 89h (+ interní F0h/F1h).
- MZPico a `net-bombernet` používají 90–9Ah a A0–A9h. Budoucí příkaz Unicardu v tomto rozsahu by kolidoval.
- Chybové kódy v bajtu 2 jsou v MZPico obecné (1–7) a v NET jiné (6–11), význam závisí na příkazu.
- **Návrh k domluvě s NOBOMIM** (zatím nic nerozhodnuto):
  1. vyhradit 90–9Fh pro konfiguraci a informace (INFO 95h už sdílené), A0–AFh pro NET, B0–BFh pro budoucí
     rozšíření DPI/SAPI (např. MOUNT emulovaných karet SAPI);
  2. sjednotit chybové kódy pro souborové příkazy (kompatibilně: 0 = neuvedeno);
  3. přijmout opravy Q1–Q10 z [unicard.md](unicard.md) do originálu;
  4. nový typ počítače v REVD pro SAPI-1.

## Rozhodnutí Martina (2026-10-15)

- **Převzít rozšíření MZPico 90–9Ah a A0–A9h** kvůli kompatibilitě. `api.mzpico.com` využít na hraní napříč
  platformami (např. Bomberman na SAPI proti MZ-800 nebo online emulátoru). Do Unicardu se to pak také
  dopíše.
- Chybové kódy v bajtu 2 podle MZPico. Porty jen B0h/B1h.
- Souhlas s návrhy výše (rezervace rozsahů, opravy pro Unicard).
- K upřesnění při implementaci: příkazy vázané na Sharp (`@menu`, FDDMOUNT 10h pro mechaniky Sharpu, MOUNTS 98h)
  dostanou na SAPI vlastní význam nebo vrátí NOT_IMPLEMENTED. Svazek `cloud:` (soubory z `api.mzpico.com`) je
  možné rozšíření.

## Co z MZPico převezmeme

- **Rozhraní ano** (90–9Ah, A0–A9h, chybové kódy). Kód se nekopíruje. Implementace pro Pico vznikne podle obou
  zdrojů jako vlastní.
- Nápady ano:
  - obsluha portů na vyhrazeném jádru 1 (`listen_loop`), síť a SD mimo cestu sběrnice na jádru 0;
  - WebSocket klient k relay (`net_relay.cpp`) jako vzor pro transport `ws`;
  - host test protokolu (`tests/unicard_sim/sim.cpp`): sekvence a očekávané hodnoty, ale nad naším kódem nebo
    nad skutečným hardwarem. Simulátor volá přímo C++ třídu MZPico a testuje i její odchylky (`..`, `sd:`, kódy
    v bajtu 2), takže ho nelze použít beze změn. Pozor: kontrola přetečení na `sim.cpp:147` je za komentářem
    `//` a nikdy neproběhne.
- Klient `external/manager/mz-comm.c` (z88dk `+mz`) se pro SAPI nehodí: závisí na rozšířeních MZPico a na adresách
  ROM MZ-800. Pro SAPI napíšeme vlastního klienta pod CP/M (z88dk `+cpm`, `E:\SAPI_GIT\Tools\z88dk`).
