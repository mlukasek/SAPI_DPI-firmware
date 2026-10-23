# MCP server (2026-10-20)

DPI má na webu endpoint **`POST /mcp`** podle Model Context Protocolu. AI asistent (Claude Code) se k DPI připojí
přímo přes Wi-Fi a dostane popsané nástroje: stav DPI a SAPI, karty, log, soubory na SD, obsah obrazovky AND-1V,
paměť SAPI, reset, restart DPI a obecnou konzoli. Odpadnou skripty na PC přes COM porty (`dpi_console.py`,
`sapimem.py`). Rozsah rozhodl Martin 2026-10-19 v noci (`docs/plan.md`, bod 3). Kód: `firmware/mcp.c`.

## Připojení

```
claude mcp add --transport http dpi http://dpi1.local/mcp --header "Authorization: Bearer <heslo>"
```

- **Heslo** je `[web] password` z `/DPI/SECRET.INI` (stejné jako web a telnet). Bez hesla v SECRET.INI se neptá.
  Místo `Authorization: Bearer` jde poslat i `X-Password`.
- Vypnout: `DPI.INI [mcp] enable=0` (pak `/mcp` vrací 404). Výchozí je zapnuto.
- Jen místní síť a Claude Code. Claude Desktop a claude.ai chtějí HTTPS, to DPI nemá.
- **Heslo je volitelné** (`config_password_ok`: bez `[web] password` v SECRET.INI pustí každého, s ním ho chce web,
  telnet i MCP). Teď je vypnuté (Martin 2026-10-20).
- **U Martina připojeno 2026-10-20** (PC autora, rozsah uživatele, tedy ze všech rep), bez hlavičky s heslem:
  `claude mcp add --transport http --scope user dpi1 http://dpi1.local/mcp`. Až se heslo zapne, Martin sám:
  `claude mcp remove dpi1 -s user` a znovu `add` s `--header "Authorization: Bearer <heslo>"` (Claude heslo nečte
  ani nezapisuje). `claude mcp get dpi1`: Connected. Nástroje se objeví v novém sezení Claude Code (nebo po
  `/mcp`), jako `mcp__dpi1__show`, `mcp__dpi1__screen` atd. Ověřeno `claude -p` s povoleným `mcp__dpi1__show`:
  vrátil výpis `status` DPI. DPI-1L by šla přidat vedle jako `dpi` (`http://dpi.local/mcp`).

## Protokol

- JSON-RPC 2.0 přes „streamable HTTP“, ale **jen s odpověďmi JSON** (bez SSE proudu a bez relace): `GET /mcp`
  a `DELETE /mcp` vrací 405, což klient chápe jako „server nemá proud“.
- Metody: `initialize` (verze protokolu 2025-06-18, 2025-03-26, 2024-11-05 podle klienta), `ping`, `tools/list`,
  `tools/call`. Notifikace (bez `id`, např. `notifications/initialized`) dostanou 202 bez těla. Dávky (pole) ne.
- Ochrana jako `/api`: heslo a **`Content-Type: application/json`** (stránka cizího webu ho bez dotazu poslat
  nemůže, takže přes prohlížeč někoho v síti nic neudělá; `/api` k tomu používá hlavičku `X-DPI`).
- Žádná halda: požadavek se čte tam, kde ho má web (`WEB_REQ_MAX` 2 KB včetně hlaviček), odpověď vzniká v bufferu
  webu (16 KB). Text nástroje se na místě převede na řetězec JSON (escapování od konce, ne-UTF-8 bajty jako `?`),
  delší výstup se ořízne s poznámkou.

## Nástroje

Každý má v `annotations` `readOnlyHint` a `destructiveHint`. Claude Code se před nástrojem, který mění stav, zeptá.

| Nástroj | Co dělá | Mění stav |
|---|---|---|
| `show` | výpis konzole: `status`, `cards`, `ports`, `bench`, `disk`, `tape`, `ramdisk`, `time`, `wifi`, `net`, `sd`, `config`, `usb`, `sapi`, `dpi`, `lines`, `mem` (`detail`: jako expert) | ne |
| `bench_check` | jsou karty z `[bench]` v rámu (bus master, jen čte) | ne |
| `log` | konec `/DPI/LOG.TXT`, celé řádky (`lines` 1–300) | ne |
| `ini` | `/DPI/DPI.INI` ze SD | ne |
| `files` | složka SD karty jako JSON (jako `GET /api/v1/files`) | ne |
| `read_file` | textový soubor (do 12 KB, `from`, záporné od konce), `hex`: výpis 2 KB | ne |
| `screen` | text obrazovky AND-1V (F800h, 64 sloupců, KOI-8čs2), bus master po řádcích (DPI-1) | ne |
| `peek` | paměť SAPI hex, do 256 B (DPI-1) | ne |
| `poke`, `load`, `go`, `run` | zápis do paměti, soubor do paměti, start přes NMI, program CP/M jako z `A>` (DPI-1) | ano |
| `debug` | lehký debugger (DPI-1): `stop` (NMI, registry), `regs`, `set` (`reg`, `value` hex), `go`, `step`, `over` (CALL, RST i celá smyčka), `to` (běh na adresu `value`), `break` (`value` adresa, `cond` např. `A=03`, `(HL)<>FF`, `every` n-tý průchod) a `clear` (`value` adresa nebo `all`) ([debug.md](debug.md)) | ano |
| `port_in` | jedno čtení portu bus masterem (čtení může kartu změnit, např. UART) | ano |
| `reset_sapi` | reset přes /RTL | ano |
| `card` | `list`, `on`, `off`, `add` (s `base`), `remove` | ano |
| `delete_file` | smazat soubor nebo prázdnou složku na SD | ano |
| `dpi_restart` | restart DPI za 1 s (`cold`: jako po zapnutí) | ano |
| `console` | libovolný příkaz konzole v režimu expert | ano |
| `cpm` | **konzole CP/M** (od 2026-10-21): napíše `text` (+ CR) na emulovanou sériovou linku a vrátí, co SAPI odpoví, až po výzvu `A>`, ticho nebo `until` ([terminal.md](terminal.md)) | ano |

Nic z toho neobchází pravidla webu: SECRET.INI se nečte ani nemaže, obraz otevřený emulovanou kartou ne.

## Co zatím není

- Konzole CP/M s fyzickou DSM-1V: tu DPI nevidí. S emulovanou DSM-1/DSM-1V je nástroj `cpm` (2026-10-21).
- Nahrání souboru přes MCP (požadavek má nejvýš 2 KB): soubory přes web (`PUT /api/v1/file`, `tools/sdput.py`).
- Prostředky (resources) a výzvy (prompts): log, INI a obrazovka jsou nástroje.

## Ověření

- **2026-10-20 v noci, na PC:** `firmware/mcp.c` přeložený MSVC s náhradními funkcemi (konzole, SD, bus master);
  23 požadavků (initialize, notifikace, tools/list 18 nástrojů 6,9 KB, každý nástroj, neznámý nástroj a metoda,
  rozbitý JSON, escapované argumenty), všechny odpovědi platný JSON, výstup s uvozovkami, tabulátory, řídicími
  znaky, češtinou a neplatnými bajty UTF-8 správně, dlouhý výstup oříznutý s poznámkou, `log` přesně posledních N
  řádků. Na DPI zatím ne (běžel noční test).
