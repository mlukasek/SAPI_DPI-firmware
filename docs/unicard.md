# Repository API Unicardu na DPI (specifikace)

Rozbor 2026-10-15. Popisuje protokol repozitáře **MZFREPO** z originální Unicard mk3 (Bohumil Novacek, NOBOMI)
jako podklad pro DPI-1 a DPI-1L. Rozdíly proti MZPico jsou v [unicard_mzpico.md](unicard_mzpico.md).

**Zásady (Martin 2026-10-15):**
- DPI drží **kompatibilitu rozhraní** Repository API, ale **neklonuje firmware Unicardu**. Je to jiný počítač a jiný
  hardware. Vnitřek se navrhne podle Pico, chyby originálu se nepřebírají (opravy se pak přenesou do Unicardu
  s NOBOMIM).
- Co se nezdá, navrhnout jinak a zeptat se.
- Rozhodnuto:
  - porty jen **B0h/B1h** bez zrcadel;
  - chybové kódy ve stavu bajtu 2 **podle MZPico**;
  - převzít rozšíření MZPico **90–9Ah a A0–A9h** (NET i přes `api.mzpico.com`, hraní napříč platformami).

Chyby originálu byly nalezeny **rozborem zdrojového kódu** `emu_MZFREPO.c` (celý soubor; nejvážnější místa ověřena
ručně), ne zkouškou na skutečném Unicardu. SEEK potvrzuje i oprava NOBOMIHO ve větvi `net-bombernet`.

**Zdroj pravdy:** `E:\SAPI_GIT\unicard-mk3b` (fork `github.com/mlukasek/unicard-mk3b`, fw v3.0.26).
- Větev `main`: `c4a6e22 Initial copy commit` (2026-09-26). Čísla řádků v tomto dokumentu jsou z ní, pokud není
  uvedeno jinak. `C:` = `src/emu_MZFREPO.c`.
- Větev **`origin/net-bombernet`**, **základ pro DPI** (rozhodnutí Martina 2026-10-15):
  - `d00afe3` (Martin Lukášek, 2026-09-26): NET A0–A9, INFO 95h, stavový bit 6 IN_PROGRESS, chybový kód v bajtu 2
    (`src/emu_NET.c/.h`);
  - `22db28b` (nobomi, 2026-09-27): oprava SEEK a TELL.
- Hlavička protokolu v kódu: `C:54-460` (česky). Kde se kód s hlavičkou rozchází, platí kód. Takové místo je
  označené **[kód ≠ popis]**.
- Licence: **GPLv2 nebo pozdější** (`C:1-18`, © 2009 Michal Hucik, © 2012 Bohumil Novacek). Lze převzít do
  firmwaru DPI pod GPLv3 s uvedením autorů.

## 1. Porty a WAIT

| Unicard (MZ-700/800/1500) | DPI | Zápis (OUT) | Čtení (IN) |
|---|---|---|---|
| 50h | **B0h** | příkaz (CMD) | stav (STATUS) |
| 51h | **B1h** | data (parametry, zápis do souboru) | data (výstup příkazu, adresář, čtení souboru) |
| 52h | — | zrcadlo 50h | zrcadlo 50h |
| 53h | — | zrcadlo 51h | zrcadlo 51h |

- Originál dekóduje blok 4 portů a rozlišuje jen A0 (`interrupt.c:751`, `C:1746`, `C:2312`). **DPI jen B0h/B1h**
  (rozhodnuto 2026-10-15, stejně jako MZPico), nastavitelné. B2h/B3h zůstávají volné v okně DPI B0–BFh
  ([porty.md](porty.md)).
- ZX Spectrum má 16bitové porty FF3Bh/FF7Bh. Na SAPI nemá smysl.
- **Každý přístup na port drží Z80 ve WAIT**, dokud ARM operaci nedokončí (`irq_700.s:185-224`, `main.c:930-942`,
  `main.c:1064-1065`). Platí to i pro příkazy s prací na SD (OPEN přečte hned 4 KB, MKDIR, SYNC…). Z80 tedy nikdy
  nevidí stav „pracuji“. Po dokončení OUT je příkaz hotový (kromě síťových operací, ty běží na pozadí).
- Čtení dat ze souboru má rychlou cestu v přerušení přímo z cache (`C:515-542`, `interrupt.c:1808-1817`).
- STSR (03h) a GDGSYNC (0Bh) se vykonávají přímo v přerušení (`interrupt.c:752-757`).

**Pro DPI:** WAIT přes RDY (krok 05). Z80 během WAIT neobčerstvuje DRAM (refresh je v T4 cyklu M1).
- RAM-1V a ostatní moderní karty mají SRAM, dlouhý WAIT jim nevadí (Martin 2026-10-15).
- Původní RAM-1 a RAM-1Z mají DRAM s refreshem ze Z80 (`SAPIemu/docs/desky/RAM-1.md:23`: „Není zajištěný při
  dlouhém HALT nebo WAIT“; `RAM-1Z.md:14`). RMD-1 má vlastní čítač refreshe z FI2 a nevadí mu to.
- **Návrh: nastavení `dram` (výchozí vypnuto).** Se zapnutým `dram` firmware drží WAIT nejvýš asi 1 ms (řádově
  desetina doby uchování DRAM 2 ms), aby Z80 stihl mezi přístupy dost cyklů M1 na refresh. Operace, které trvají déle
  (OPEN, READDIR, SYNC, MKDIR na SD), pak:
  1. obslouží rychle z cache, kde to jde (předčítání jako originál);
  2. jinak WAIT uvolní a operaci dokončí na pozadí. Z80 v tu chvíli uvidí stavový bit 6 IN_PROGRESS (zavedený ve
     větvi `net-bombernet`). Klient, který ho nečte (napsaný pro originál), by ale vzal neúplný výsledek. Proto je
     to volba pro sestavy s DRAM a v dokumentaci musí být varování.
  Bez `dram` se DPI chová jako originál (WAIT do dokončení). Konkrétní mez a chování určit měřením v kroku 13.

## 2. Stav (čtení portu B0h)

Čtyři bajty za sebou. Ukazatel `sts_pos` nuluje každý zápis příkazu (i STSR) a každý přístup na data pomalou cestou.
Rychlá cesta (čtení souboru v přerušení) ho **nenuluje**. Pátý a další bajt je 00h. Kdo si není jistý, pošle STSR.

| Bajt | Obsah |
|---|---|
| 0 | bit 0 čeká na parametry (PARAMRQ), bit 1 připraven výstup (DOUTRQ), bit 2 otevřený adresář, bit 3 otevřený soubor pro čtení, bit 4 pro zápis, bit 5 EOF (velikost ≤ pozice), **bit 6 IN_PROGRESS** (jen `net-bombernet`: NETCREATE/NETJOIN čeká na relay), bit 7 ERROR |
| 1 | poslední příkaz; F0h po čtení ze souboru, F1h po zápisu. Po NEXT ukazuje 41h nebo 42h. |
| 2 | při ERROR chybový kód (`main`: vždy 00h; `net-bombernet`: kód NET 6–11, jinak 00h); jinak při PARAMRQ volné místo v bufferu parametrů, při DOUTRQ zbývající bajty výstupu; jinak u otevřeného adresáře zbytek záznamu; jinak 0 |
| 3 | FRESULT posledního volání FatFs (0 OK, 4 NO_FILE, 5 NO_PATH, 7 DENIED, 8 EXIST, 9 INVALID_OBJECT…, `ff.h:217-236`) |

- **DPI: bajt 2 při chybě podle MZPico** (rozhodnuto 2026-10-15): 1 NOT_IMPLEMENTED, 2 BAD_PARAM, 3 OVERFLOW,
  4 NO_FILE, 5 BUSY, 6 FATFS (FRESULT v bajtu 3), 7 CLOUD. U příkazů NET A0–A9 platí kódy NET 6–11 (§7), význam
  tedy závisí na příkazu stejně jako v MZPico. Klient originálu čte jen bit 7, nic nepozná.
- ERROR popisuje vždy jen poslední operaci: nastaví se na začátku každého zápisu příkazu i dat a každého čtení dat
  pomalou cestou, smaže se při úspěchu. STSR a GDGSYNC ho nemění.
- Po zapnutí: 00 00 00 00.

## 3. Parametry a výstup

Fáze (`C:462-470`): DONE 0, PARAMRQ 1, DOUTRQ 2, interní START/PARAM/PARAMOK/WORK 3–6, `net-bombernet` přidává
NETWAIT 7.

**Parametry** (`InputParams`, `C:775-833`) se posílají za příkazem na datový port podle formátu příkazu:

| Písmeno | Význam |
|---|---|
| `B` | jeden bajt bez převodu |
| `S` | řetězec. Ukončí ho **libovolný bajt < 20h** (00h, 0Dh…). Prázdný řetězec = jen ukončovací bajt. V režimu SHASCII se znaky převádějí (viz Q4). |
| `X` | jen TCPSEND: délka WORD (little endian, bit 15 = odeslat hned) a data |

- Buffer má 255 B. Volné místo na začátku = 255 − počet `S`, takže stav bajt 2 ukazuje FFh, FEh nebo FDh. Když
  dojde na 0, příkaz se zahodí s chybou (přetečení).
- Vícebajtová čísla jsou little endian, IP adresa po bajtech od prvního oktetu.

**Výstup** (`OutputData`, `C:737-762`): čtení datového portu vrací bajty výstupu, po posledním přejde fáze na DONE.
Textové výstupy (REV, GETCWD) mají místo 00h na konci 0Dh a v režimu SHASCII se převádějí.

**Přerušení příkazu:** každý známý příkaz přepíše rozpracovaný. STORNO (04h) jen nastaví DONE, soubory nezavírá.
Neznámý příkaz nastaví ERROR, ale fázi nezmění [kód ≠ popis].

## 4. Příkazy

`str` = řetězec ukončený bajtem < 20h. Odkazy jsou do `C:` (větev `main`).

| Kód | Název | Parametry | Výstup | Poznámky |
|---|---|---|---|---|
| 00 | RESET | – | – | SHASCII vypnout, `f_chdir("/")`, zavřít adresář i soubor (se zápisem cache) (`C:1526-1540`). **Klient ho má poslat na začátku**, stav repozitáře přežije reset počítače. |
| 01 | ASCII | – | – | převody vypnuty (výchozí) |
| 02 | SHASCII | – | – | převody Sharp ASCII zapnuty |
| 03 | STSR | – | – | jen vynuluje ukazatel stavu |
| 04 | STORNO | – | – | DONE, chyba smazána, soubory zůstanou otevřené |
| 05 | REV | – | text, např. `MZ800 v0.26` + 0Dh | chyba Q6 |
| 06 | REVD | – | 4 B: verze 0, revize 26 (1Ah), podtyp 3, typ počítače (0 MZ-800, 3 MZ-1500, 4 MZ-700, 5 MZ-2500, 6 ZX) | `version.h:22-27` |
| 07 | BOOT | – | – | HW reset počítače (`main.c:803-829`). Klíč 55h/AAh plánovaný, neimplementovaný. |
| 0B | GDGSYNC | hodnota v registru B (A8–A15), 4× | – | jen Sharp (videorežimy, synchronizace) |
| 10 | MOUNT | B jednotka (0–3 FDD, 4 RAMdisk, 5 QD, 6 EMM, 7 SASI), str cesta | – | uloží cestu do `/unicard/fd0..3.cfg` apod. a obraz načte. Prázdná cesta = odpojit (vždy hlásí chybu, quirk). |
| 11 | INTCALLER | – | 1 B: bit 0 FDC, bit 1 SIO RX, bit 2 SIO TX | zdroj přerušení Unicardu |
| 20 | GETFREE | – | 8 B: DWORD sektorů celkem, DWORD volných | |
| 21 | CHDIR | str | – | |
| 22 | GETCWD | – | text, např. `/GAMES` + 0Dh, bez `0:` | |
| 30 | STAT | str | záznam FILINFO 55 B | chyba Q2 |
| 31 | UNLINK | str | – | neprázdný adresář = DENIED |
| 32 | CHMOD | B atributy, B maska, str | – | 01 RDO, 02 HID, 04 SYS, 20 ARC |
| 33 | UTIME | 6 B (ignorováno), str | – | [kód ≠ popis] datum a čas se berou z řetězce: `d.m.yyyy h:m:s jméno` nebo `yyyy-m-d h:m:s jméno`, rok 2000–2099 (`utils.c:78-118`) |
| 34 | RENAME | str staré, str nové | – | umí přesun mezi adresáři |
| 40 | MKDIR | str | – | |
| 41 | READDIR | str adresář | proud záznamů FILINFO 55 B | zavře otevřený soubor; `.` vynechá, `..` vrací; konec = adresář se zavře (bit 2 zhasne) |
| 42 | FILELIST | str adresář | text: `jméno[/]` 0Dh `velikost` 0Dh | velikosti ≥ 10⁸ chybně (Q8) |
| 43 | NEXT | – | – | přeskočí zbytek záznamu a načte další |
| 50 | OPEN | B režim, str cesta | – | režim FatFs: 01 READ, 02 WRITE, 04 CREATE_NEW, 08 CREATE_ALWAYS, 10 OPEN_ALWAYS, **20h = převod SharpASCII pro čtení/zápis dat**. Zavře adresář, přečte první 4 KB. |
| 51 | SEEK | B režim (0 od začátku, 1 od konce, 2 vpřed, 3 vzad), DWORD | – | v `main` nefunkční (Q1), opraveno v `net-bombernet` |
| 52 | TRUNC | – | – | zkrátí na aktuální pozici |
| 53 | SYNC | – | – | zapíše cache |
| 54 | CLOSE | – | – | zapíše cache a zavře; bez souboru OK |
| 55 | TELL | – | DWORD pozice | |
| 56 | SIZE | – | DWORD velikost | |
| 60 | RTCSETD | B den, B měsíc, B rok−1980 | – | |
| 61 | RTCSETT | B hod, B min, B s | – | |
| 62 | RTCGETD | – | 3 B: D, M, R−1980 | |
| 63 | RTCGETT | – | 3 B: H, M, S | |
| 70–72 | USHELLON / USHELLOFF / USARTBPS | –/–/DWORD | – | sériový shell Unicardu |
| 80 | TCPSTATUS | – | 10 B: připojeno (0/1), 0, WORD bajtů k přečtení (≤ 1024), IP (4 B), port (WORD) | jedno spojení, jen klient |
| 81 | TCPIP | 4 B IP | – | |
| 82 | TCPPORT | WORD | – | |
| 83 | TCPOPEN | – | – | na pozadí; **vypne SHASCII** |
| 84 | TCPCLOSE | – | – | **vypne SHASCII** |
| 85 | TCPSEND | `X`: WORD délka (bit 15 = hned), data | – | funkční jen 1–252 B (Q9) |
| 86 | TCPRECV | WORD max | WORD n, n bajtů (n ≤ 253) | |
| 88 | DNSREQ | str jméno | – | na pozadí |
| 89 | DNSRES | – | 5 B: stav (0 IDLE, 1 RESOLVING, 2 RESOLVED, 3 UNKNOWN_HOST, 4 BAD_ARGS), IP | |
| **95** | **INFO** | – | 16 B: [0] = 1 revize rozšíření, [1] typ počítače, [2] = 0, [3] příznaky (bit 3 = NET), zbytek 0 | jen `net-bombernet`, kompatibilní s MZPico |
| **A0–A9** | **NET** | viz §7 | | jen `net-bombernet` |
| F0/F1 | INTGETC/INTPUTC | | | interní, objeví se jen ve stavu bajt 1 |

## 5. Soubory, adresáře, cesty, znaky

- **Jeden soubor a jeden adresář**, bez čísel handle. READDIR/FILELIST zavře soubor, OPEN zavře adresář.
- **Datový port bez příkazu:**
  - čtení: z otevřeného adresáře další bajt záznamu, jinak z otevřeného souboru další bajt (za EOF 00h bez chyby,
    EOF ukazuje stavový bit 5), jinak 00h a ERROR;
  - zápis: do otevřeného souboru, jinak ERROR.
- **Cache:** 2× 4 KB s předčítáním další stránky (`C:48-52`, `C:529-552`). Zapsaná data jdou na SD až při změně
  stránky, SYNC, CLOSE, TRUNC, RESET nebo READDIR. Ne při resetu počítače.
- **Cesty:** FatFs R0.13a, `FF_FS_RPATH=2`: `/` i `\`, `.` a `..`, relativní od aktuálního adresáře, volitelně `0:`.
  Délka omezená bufferem parametrů (u jednoho řetězce 253 znaků). Velká a malá písmena se nerozlišují.
- **Jména:** LFN do 32 znaků (`FF_MAX_LFN=32`), kódová stránka **CP852** (`ffconf.h`, `FF_LFN_UNICODE=0`).
- **Sharp ASCII** (`C:653-700`): tabulka 90h–C0h ↔ malá písmena a znaky, 80h ↔ `}`, 00h–5Dh beze změny, ostatní
  na mezeru. `ToSHASCII` = ASCII → Sharp, `FromSHASCII` = Sharp → ASCII. **Na DPI není** (specifikum Sharpu, §8a).

## 6. Záznam FILINFO (READDIR, STAT), 55 B

| Posun | Délka | Obsah |
|---|---|---|
| 0 | 4 | velikost (LE) |
| 4 | 2 | datum: bity 15–9 rok−1980, 8–5 měsíc, 4–0 den |
| 6 | 2 | čas: bity 15–11 hodina, 10–5 minuta, 4–0 sekunda/2 |
| 8 | 1 | atributy: 01 RDO, 02 HID, 04 SYS, 10 DIR, 20 ARC |
| 9 | 13 | krátké jméno 8.3 ukončené 00h (`altname`). **Prázdné**, pokud položka nemá LFN a jméno je čisté velké 8.3. |
| 22 | 1 | délka hlavního jména |
| 23 | 32 | hlavní jméno (LFN) ukončené 00h, podle popisu. V originálu se nezapisuje (Q2). |

Záznam je `memcpy` prvních 22 B struktury `FILINFO` (`C:1120-1123`, `C:1320-1322`).

## 7. NET (větev `net-bombernet`, kompatibilní s MZPico a BomberNet)

Síťová hra přes relay: místnosti, sloty, vstupy pro snímky, zprávy. Spec: `BomberNet/docs/net-protocol.md`.
- Unicard: spojení s relay přes **čisté TCP, JSON řádky, port 8766** (`network.cfg`: `NETRELAYADDR`,
  `NETRELAYPORT`). MZPico: **WebSocket** `ws://<relay>/net?game=…`. Pro Z80 je API stejné.
- CREATE a JOIN čekají na relay: fáze NETWAIT, stavový bit 6. Dokončí se při čtení stavu bajtu 0. Nový příkaz
  čekání zruší. Reset počítače opustí místnost.

| Kód | Název | Parametry | Výstup |
|---|---|---|---|
| A0 | STATUS | – | 8 B: stav, slot, členové, maska ready, rtt (MZPico 0), dostupné snímky, čekající zprávy, poslední chyba |
| A1 | CREATE | 23 B: hra W, build W, sloty 1–4, bajty 1–4, délka, 16 B nastavení | kód místnosti (4 znaky) + 0Dh, slot |
| A2 | JOIN | hra W, build W, str kód | 20 B: slot, sloty, bajty, délka nastavení, 16 B nastavení |
| A3 | LEAVE | – | – |
| A4 | READY | B | seed W, startovní snímek W (FFFFh/FFFFh = čeká se) |
| A5 | SEND | snímek W + 4 B | – |
| A6 | POLL | snímek W | dostupnost W + sloty × bajty |
| A7 | HASH | snímek W, hash W | – |
| A8 | MSG | komu, délka, 32 B | – |
| A9 | RECV | – | 34 B: od koho (FFh = nic), délka, 32 B |

Chybové kódy v bajtu 2: 6 jiná verze hry, 7 místnost neexistuje nebo je plná, 8 nejsme v místnosti, 9 není spojení,
10 chybný parametr, 11 plný buffer (`emu_NET.h` ve větvi).

## 8. Detekce karty

- **REVD:** `OUT (B0h),06h`, stav musí být bajt 0 = 02h, bajt 1 = 06h, bajt 2 = 4, pátý bajt 00h. Pak 4 B dat.
  Na SAPI nestačí test na FFh: JPR-1V u neobsazeného portu vrací poslední bajt sběrnice ([porty.md](porty.md)).
- **INFO (95h):** rozšíření a příznak NET. Na Unicardu bez `net-bombernet` dá ERROR (neznámý příkaz).
- **DPI (rozhodnuto 2026-10-15):** REVD = `major, minor, 44h ('D'), deska` (bit 0: 1 = DPI-1L, 0 = DPI-1), obdobně
  jako MZPico (`major, minor, 4Dh 'M', deska`). Podle bajtu 2 klient pozná DPI. REV = text `DPI-1L vX.Y` + 0Dh.
  INFO 95h podle MZPico (bajt 1 deska, bajt 3 příznaky: 01 Wi-Fi, 08 NET). Typ počítače SAPI-1 v Unicardu domluvit
  s NOBOMIM.

## 8a. Další rozhodnutí pro DPI (2026-10-15)

- **SDCARD B0h** (krok 16, předběžně z rozsahu B0–BFh pro rozšíření DPI): parametr 1 = půjčit SD kartu PC jako USB
  disk, 0 = vrátit pro SAPI, FFh = stav; výstup 1 B (0 = DPI, 1 = PC). Během půjčení vrací souborové příkazy chybu 6 s FatFs 12.
  Podrobně [16_usb/README.md](../16_usb/README.md).
- **WIFIINFO B1h** (2026-12-04, plán bod 17, z rozsahu B0–BFh; 94h nejde, MZPico ho má pro WIFICONNECT): bez
  parametrů, výstup 32 B: stav jako WIFISTATUS 93h (3 = připojeno), IP adresa (4 B, 0 bez spojení), signál v dBm
  (bajt se znaménkem, 0 bez spojení), jméno v síti bez `.local` (bajty 6–31, doplněné nulami). Starší firmware
  a SAPIemu vrátí chybu 1 (neimplementováno), `DPI INFO` pak řádek Wi-Fi vynechá. SSID se neposílá.

- **Jména souborů v KOI-8čs2** (změněno Martinem 2026-10-15, původně UTF-8). Tuto znakovou sadu má SAPI-1 na C0–FFh
  (AND-1V, AND-1Z, DBS-1A, tiskárny; `SAPIemu/docs/desky/AND-1V.md:28`), česká jména jsou tedy na SAPI hned správně.
  - DPI převádí KOI-8čs2 ↔ Unicode (FatFs ukládá LFN stejně v UTF-16). Program na SAPI nic nepřevádí.
  - Převodní tabulka se převezme z `SAPIemu/src/core/charset.cpp` (C0–FFh podle znakového generátoru).
  - **Znaky, které v KOI-8čs2 nejsou** (Martin 2026-10-15: jména nezkracovat ani nenahrazovat krátkým jménem):
    1. rozumný převod: písmeno s diakritikou bez obdoby v KOI-8čs2 → základní písmeno (ü→u, ö→o, ñ→n, ł→l,
       ß→ss), typografické uvozovky a pomlčky → ASCII;
    2. co převést nejde (emoji, jiná písma), nahradí **`_`**. Je platný na FAT i v CP/M. (Původně navržený `?`
       nejde: soubor s ním na SD nevznikne a v CP/M je to zástupný znak.)
  - **Zpětné dohledání:** když program na SAPI pošle takové jméno zpět (OPEN, STAT, RENAME, UNLINK, CHDIR…) a DPI ho
    přesně nenajde, projde adresář a porovná jména po stejném převodu. **Přesná shoda má vždy přednost**, takže
    skutečný soubor s `_` se nesplete. Při shodě dvou převedených jmen platí první. Zápis pod převedeným jménem
    vytvoří nový soubor, originál zůstane.
  - **CP/M:** jména v CP/M nesmějí mít znaky nad 7Fh (7. bit znaků jména jsou příznaky R/O, SYS). `DPI.COM` proto
    při kopírování do CP/M převede KOI-8čs2 na ASCII a zkrátí na 8.3 (`žába.txt` → `ZABA.TXT`). Na SD a ve výpisech
    zůstanou jména česky.
  - **Délka:** FILELIST (42h, text) vrací celé jméno. READDIR a STAT mají v záznamu FILINFO pevné pole 32 B, tedy
    nejvýš 31 bajtů. Delší jméno se tam zkrátí a zpětné dohledání najde soubor i podle zkráceného jména.
  - **SHASCII je specifikum Sharpu, na DPI není:** 02h SHASCII vrátí NOT_IMPLEMENTED, 01h ASCII se přijme bez
    účinku, bit 20h v režimu OPEN se ignoruje. Jména jsou vždy v KOI-8čs2, obsah souborů se nepřevádí.
- **Architektura:**
  - **jádro 1** jen obsluhuje porty: rychlá smyčka, RDY, odpovědi z připravených dat a z cache;
  - **jádro 0** je jediný vlastník FatFs (SD), sítě, USB a konzole. Jádro 1 mu pošle požadavek a drží WAIT,
    dokud nepřijde odpověď. Příkazy konzole (`ls`, zálohy ZRD) a Repository API se tak o SD nepřetahují.

## 9. Chyby a zvláštnosti originálu a rozhodnutí pro DPI

Zásada (Martin 2026-10-15): chyby originálu do DPI nezanášet. Kompatibilní je rozhraní, ne chyby. Opravy pak přenést
do Unicardu s NOBOMIM. Sloupec „DPI“ je návrh, kde rozhraní rozhodnutí potřebuje.

| # | Chyba v originálu (`main`) | DPI |
|---|---|---|
| Q1 | SEEK posune jen ukazatel FatFs, ne pozici proudu; režimy 2/3 počítají od `f_tell` (`C:965-1005`) | **převzít opravu z `net-bombernet`** (`emu_REPODISC_seek`, od logické pozice) |
| Q1b | TRUNC zkracuje na ukazateli FatFs (`C:2143-2153`) | opravit: zkrátit na logické pozici |
| Q2 | LFN se do záznamu FILINFO nezapíše (pozůstatek starého API FatFs, `C:1091`, `C:1313`); bajty 23–54 obsahují starý obsah bufferu | opravit: hlavní jméno ukončené 00h, doplnit nulami, max. 31 znaků |
| Q3 | rychlá cesta čtení souboru nepřevádí SharpASCII, nenuluje ukazatel stavu (`C:515-542`) | ukazatel stavu nulovat i na rychlé cestě; převod SharpASCII na DPI není (§8a) |
| Q4 | parametry řetězců a zápis do souboru se v režimu SHASCII převádějí `ToSHASCII` místo `FromSHASCII` (`C:811`, `C:1852`) | na DPI odpadá, SHASCII není (§8a); pro Unicard opravit |
| Q5 | OPEN nezavře předchozí soubor (data v cache se ztratí) (`C:1011-1050`) | opravit: nejdřív CLOSE |
| Q6 | REV zapisuje text na ukazatel `buf` místo do `buf_byte`; jako první příkaz po startu vrátí obsah flash (`C:2022`) | opravit: vždy `buf_byte` |
| Q7 | zápis nekontroluje režim; zápis za 4 KB bez FA_READ selže (`C:1844-1880`, `C:594`) | opravit: zápis do souboru bez FA_WRITE = ERROR; cache nenačítat stránku, kterou zápis celou přepíše |
| Q8 | velikost ≥ 100 000 000 ve FILELIST vypíše nesmysl (`long2dec`, `C:710-730`) | opravit |
| Q9 | TCPSEND s délkou ≥ 253 skončí po 1 bajtu a pošle paměť za bufferem (`C:796-807`) | opravit: délka > 252 = ERROR |
| Q10 | chyba `f_readdir` uprostřed adresáře nechá prázdný záznam a čtení jde za buffer (`C:1097-1101`) | opravit: zavřít adresář, ERROR |
| Q11 | chybové kódy Unicardu jsou TODO, bajt 2 = 0 | **kódy MZPico** (rozhodnuto), viz §2 |
| Q12 | komentář USARTBPS v `USARTshell.c` neodpovídá kódu | nepodstatné (USART na DPI není) |
| Q13 | UTIME ignoruje binární bajty a parsuje řetězec | zachovat chování kódu (je to jediné funkční) |
| Q14 | RTCSETD s rokem < 2000 přeteče | DPI: rok 1980–2099 bez přetečení |
| — | TCP: neúspěšné spojení se neohlásí, přijatá data nad 1 KB se zahodí, `dns_tmr()` se nevolá (DNS bez timeoutu) | **hotovo (14b):** TCPSTATUS bajt 1 = stav (0 nečinné, 1 připojuje, 2 připojeno, 3 selhalo, 4 zavřela protistrana), bajt 0 dál 0/1; příjem 16 KB s řízením toku okna TCP; DNS limit 5 s, spojení 10 s; TCPSEND bez místa v lwIP → chyba 5 |
| — | reset počítače nezavře TCP | zachovat (shoda), NET místnost se opouští podle větve |

**Co na DPI nebude** (vrací ERROR jako neznámý příkaz): GDGSYNC 0Bh, USART 70–72h, MOUNT 10h pro mechaniky Sharpu
(později možná pro emulované karty SAPI, po domluvě s NOBOMIM). INTCALLER vrátí 00h.
**BOOT 07h** provede reset SAPI přes /RTL.

## 10. Klient a testy pro DPI (rozhodnuto 2026-10-15)

1. **Program pod CP/M** (z88dk `zcc +cpm`, **`DPI.COM`** podle karty: `dir`, `cd`, `get`, `put`, `del`, `ren`, `md`, `info`…),
   ovladatelný z konzole CP/M na AND-1V i na sériové konzoli COM17 (`tools/load.py --reset serial`).
2. **Příkazy v konzoli DPI (USB)**, které pošlou stejné sekvence do obsluhy Repository API uvnitř Pico. Slouží
   k testu bez SAPI a k ladění.

## 11. Referenční klient originálu

`unicard_manager_real/unicard_manager/unicard.asm`: ZX Unicard Manager v0.1 (c) 2013 NOBOMI, porty FF3Bh/FF7Bh.
Používá RESET, ASCII, CHDIR, GETCWD, FILELIST, NEXT, OPEN, CLOSE. Postup:
1. RESET, ASCII, CHDIR `/` + 00h;
2. po posledním bajtu parametrů přečíst stav bajt 0 a otestovat bit 7;
3. GETCWD: přečíst stav bajty 0–2, bajt 2 = počet, pak tolik bajtů dat (poslední 0Dh);
4. FILELIST `.`: číst do bajtu < 20h, u adresářů poslat NEXT místo čtení velikosti;
5. OPEN režim 01h, cesta + 0Dh, kontrola bitu 7, pak čtení po 512 B smyčkou `IN A,(C)`.
