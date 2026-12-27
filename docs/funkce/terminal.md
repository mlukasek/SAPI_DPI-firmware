# Terminál DPI na sériové lince (web Terminal, MCP `cpm`)

Od 2026-10-21 (plán bod 12, body 4 a 5). DPI umí být sama terminálem na emulované sériové lince SAPI (DSM-1,
DSM-1V, DSP-1, tiskárna): na webu stránka **Terminal** a pro AI asistenta nástroj MCP **`cpm`**. Jde to vedle
telnetu a USB té linky: co SAPI pošle, dostanou všichni, klávesy ze všech stran jdou do SAPI. Hlavní použití je
konzole CP/M na kanálu A DSM-1V (10h) bez PuTTY.

**Stav:** napsané a přeložené pro DPI-1 i DPI-1L. Na PC ověřené: odbočka a převody testem
`tests/host/term_test.c` (MSVC, náhradní USB, TCP a pool; našel chybu v escapování `\u00XX`, opraveno), stránka
proti napodobenému API se snímkem z Edge. **Na DPI ověřené 21. 10. večer** (kontrolní skript, Martin na webu); večer přibylo písmo AND-1V na canvasu
(znakový generátor ze stránky Memory, čeština přes KOI-8, kurzor inverzně, historie kolečkem, okno 1:1) a barva
jako propojky S1 AND-1V. **Uložit PNG** (2026-12-27) uloží 24 řádků, které jsou vidět (i odrolovaných zpět), písmem
AND-1V ve zvolené barvě, 832 × 608 s okrajem, soubor `SAPI-terminal-RRRRMMDD-HHMMSS.png`. Pozor: BIOS BI-3K bere klávesy z DSM-1V jen s terminálem připojeným při startu CP/M
(otevřená stránka Terminal se počítá).

## Jak to funguje

- **Odbočka v `common/serline.c`** (`serline_tap*`): terminál je vždy jen na jedné lince. Co karta pošle
  (`serline_write`), jde do kruhu 4 KB s průběžným počtem bajtů. Každý čtenář si pamatuje svůj počet a dostane, co
  přišlo od něj. Klávesy (fronta 128 B) dostane SAPI dřív než bajty z telnetu a USB. Linka přitom ztrátu nezná:
  další znak se bere, až Z80 přečte předchozí (`dsm1.c`).
- **Paměť:** kruh je stránka půjčená z poolu (`pool_lend`), jen dokud se terminál používá. Po 60 s bez dotazu se
  vrátí cache RAM disku (`serline_tap_poll` v hlavní smyčce). Vypnutý terminál nestojí nic.
- **DCD:** linka má „terminál“ (DCD aktivní), dokud se klient ptal v posledních 15 s.
- **Znaky:** SAPI posílá KOI-8čs2, web a MCP dostanou UTF-8. Klávesy z UTF-8 se převedou do KOI-8čs2. Semigrafika
  80h–BFh je `_`. Binární přenosy (XMODEM) tudy nejdou, ty přes telnet s `charset=none`, raw nebo USB.

## Web: stránka Terminal a `/api/v1/term`

- `GET /api/v1/term?line=N&from=F`: linka (číslo od 1 v pořadí `lines`, nebo část jména, např. `10h`, `line B`;
  prázdné = ta, na které terminál je, jinak první), co SAPI poslalo od počtu `F` (bez `from` celý kruh). `POST`
  totéž, tělo jsou klávesy. Odpověď: `{"lines":[…],"line":1,"text":"…","from":1234,"lost":false,"keys":4}`.
  `text` je UTF-8, řídicí znaky jako `\u00XX`, `lost` = starší bajty už kruh zahodil, `keys` = kolik kláves se vešlo.
- Stránka se ptá každých 200 ms (s rozepsanými klávesami po 60 ms), jen dokud je otevřená. Obrazovka 80 sloupců
  a 400 řádků historie: CR, LF, BS, TAB, FF a escape sekvence ANSI (`ESC[H`, `J`, `K`) a VT52 (`ESC H J K E Y`).
- Klávesy: písmena a čeština, Enter = CR, Backspace = BS, Ctrl+písmeno = řídicí znak, šipky jako WordStar
  (^E ^X ^S ^D), PgUp ^R, PgDn ^C, Esc, Delete 7Fh, vložení ze schránky (konce řádků jako CR). Ctrl+C s označeným
  textem kopíruje, bez něj posílá ^C. Výběr linky si stránka pamatuje.

## MCP: nástroj `cpm`

Argumenty: `text` (napíše se), `enter` (připojí CR, výchozí ano), `line` (jako u webu), `wait_ms` (výchozí 3000,
nejvýš 25 000), `quiet_ms` (výchozí 1000), `until` (text, na který se čeká). Odpověď je to, co SAPI poslalo od
napsání (i ozvěna), jako prostý text (CR pryč, BS umaže znak, ostatní řídicí znaky pryč) a na konci
`[N ms, ended by …]`. Konec nastane:

- výzvou CP/M (`A>` … `P>` na začátku řádku) a 150 ms ticha,
- `quiet_ms` ticha po prvním výstupu,
- objevením `until`,
- uplynutím `wait_ms`.

Program, který čeká na klávesu (`TYPE` po 22 řádcích), potřebuje další volání. `text` prázdný a `enter: false`
jen dočte, co přišlo.

**Odložená odpověď (`common/web.c`, `web_resp_t.later`):** web má jeden buffer odpovědi a obsluhu v hlavní
smyčce, čekat se v ní nesmí (linku obsluhuje táž smyčka). `cpm` napíše klávesy a nechá spojení ve stavu `C_WAIT`.
`web_poll` volá `cpm_later`, dokud nemá odpověď, a jiné dotazy webu jdou mezitím normálně. Najednou čeká jen jedna
odpověď (druhá dostane 503), nejvýš 30 s.

## Co ověřit na DPI

- Web: `DIR`, `TYPE` se stránkováním, Ctrl+C, čeština, přepnutí na linku B, souběh s PuTTY na 2323, DCD
  (`lines`), vrácení stránky poolu po 60 s (`mem`).
- MCP: `cpm` s `DIR`, s `until`, s programem bez výzvy, druhé volání během čekání (503), klient, který odejde.
- Že odbočka nezpomalí linku ani při 115200 Bd (kruh se plní na jádru 0 v `dsm1_poll`).
