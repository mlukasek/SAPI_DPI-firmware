# Zkušební skripty z 26.–27. 10. 2026 (brána při startu, 0.5.1, regrese)

Skripty, se kterými se měřila a zkoušela brána při startu SAPI (`docs/plan.md` 9f, `docs/mereni.md`) a regrese
0.5.1. Vznikly v pracovní složce relace (scratchpad), tady jsou kvůli práci z jiného PC a pro zkoušky DPI-1L před
vydáním 0.5.2 a 0.5.3. Jsou to pracovní nástroje, ne hotový test: adresy a cesty jsou natvrdo.

- **Adresy:** DPI-1 `192.168.1.173` (USB COM8/COM19), DPI-1L `192.168.1.184` (COM14/COM18). DPI-1L rev 1.2
  (2026-11-18): `192.168.1.173`, COM22/COM23; `l_full051.py` čeká u `DPI GET /CTIMNE.TXT` 768 B, vzorová karta 0.5.3
  má 896 B (FAIL navíc), výpis s češtinou spouštět s `PYTHONIOENCODING=utf-8`. Pro DPI-1L u skriptů
  s `.173` změnit adresu (`xm_l.py` je `xm_matrix.py` s HOST a USB DPI-1L).
- **Saleae** (Logic 2, automatizace na portu 10430, `tools/logic_capture.py`): kanály 1 RDY, 2 /HLDA, 3 /INTA,
  4 /RES (DPI-1: lišta J5, DPI-1L: lišta J3/J4), 6 /MR, 8 /HOLD, 11 /INT0, 13 /M1. Výstup záznamů jde do proměnné
  `LA` ve skriptech (cesta ve scratchpadu, upravit). **Před měřením ověřit kanály** (`wire_l.py`).
- `regr_stack.py` **spouští etapy podle `sys.argv` už při importu**; ostatní skripty ho importují jen pro `cmd`
  a `cpm` (proto `regr_wd.py` volá `regr_gate.py` jako podproces).

| Skript | Co dělá |
|---|---|
| `dpi_con.py <COM> "příkaz" …` | příkazy do USB konzole DPI a výpis odpovědí; za příkazem `\|s` = jak dlouho čekat (výchozí 1,5 s), např. `"sd stress 20\|26"`; výstup s barvami ANSI |
| `btn_watch.py <COM> <s>` | sledování ~BTN v U6 DPI-1 / DPI-1S přes `bus pins` (stisky a podržení), oživení DPI-1S 2026-11-18 |
| `u6_watch.py <COM> <s>` | sledování všech bitů U6 bez SAPI (CFG1/CFG2 při sundání propojek JP1/JP2, ~BTN, /RES) a restartu Pico tlačítkem RESET (port zmizí a vrátí se, `dpi` up); oživení DPI-1 rev 1.2 2026-11-20 |
| `board_test.py [--con COM] [--line COM] [etapy]` | **hardwarový test nově osazené DPI-1 / DPI-1S** (2026-11-20): každá cesta desky (U1–U12, signály FRB) přes USB, PASS/FAIL a tabulka po signálech, log `board_test_<datum>.log`; etapy desk, idle, reset, hold, master, sniff (`tests/z80/hwbus.asm` pod `bus trace`), data, irq, win, disks, sd, wifi, ručně led a btn. Postup: SAPI_DPI-1 `docs/oziveni.md` |
| `wire_l.py` | ověření kanálů Saleae (`bench check`: /HOLD, /HLDA; `sapi reset`: /RES) |
| `pon_l.py <jméno> cap <s>` | záznam zapnutí, studeného startu, resetu (Martin vypne a zapne po „teď“; napřed se zeptat) a rozbor: /RES, RDY, /HOLD, /HLDA, mezery /M1 |
| `holdtest_l.py` | `bus holdtest` (WAIT, /HOLD, puštění WAIT → /HLDA) se Saleae a s delšími WAIT |
| `rd_bench_addr.py [--host] [--port 60] [--checks 5]` | zůstane adresa fyzického RAM disku (ZRD-1V, ZRMD-1) po `bench check`, kde byla? Jen čtení datového portu přes web, na konci do násobku 256; SAPI musí být v klidu (2026-12-03) |
| `hold_cost.py <tag>` | jak dlouho drží kontroly Z80 (/HLDA) po `sapi reset` a při `bench check` |
| `warm_mute.py` | ztlumení přes `dpi restart`: hodiny 72421 na 70h vedle ZRMD-1 (ZRMD-1:70-7F z `[bench]`), pak `DPI.INI` zpět; potřebuje kopii aktuálního `DPI.INI` jako `../dpi1_ini_1025.ini` |
| `regr_gate.py <etapy>` | regrese DPI-1: base, cpm, win, dbg, xm, load, end (A: jen porovnává s `/ZRMD/A_1025.BIN`) |
| `regr_wd.py` | regrese po etapách s počitadlem odpovědí hlídače |
| `l_full051.py`, `l_regr051.py` | úplný test funkcí (75 zkoušek, 3 FAIL záměrně) a regrese CP/M na DPI-1L |
| `xm_matrix.py`, `xm_l.py` | XMODEM přes emulovanou DSM-1V (telnet, USB) |
| `stats_fix.py`, `day_mon.py` | `bus stats` s PoP z emulované ZRD-1V; celodenní hlídání |
| `tproxy.py` | TCP prostředník `localhost:2323` → DPI s časovým záznamem obou směrů (Tera Term se připojí na localhost): rozbor XMODEM s Tera Termem 28. 10. |
| `type_stats.py` | `TYPE` 40 KB (řádky jen s CR, bez stránkování CP/M) při 115200 a 921600 Bd s `bus stats` během výpisu: brzdí Z80, nebo linka? |
| `xm_reg.py` | matice XMODEM (`xm_matrix.py`) s UTF-8, binary a bez rozpoznávání, linky přepíná `lines set`, na konci `DPI.INI` zpět |
| `pop/` | rychlost Prince of Persia (27. 10.): `mkpopfps.py` obraz RAM disku, který počítá snímky (`OUT (0BFh)` při přepnutí stránky), `runpop.py` (reset s telnetem, `POP`) + `fps2.py` (snímky z čítače `bus log`), `man.py` (ruční `POP`), `attr2.py` (Saleae: čekání podle druhu cyklu), `ramsum.py` (statická RAM podle modulů z mapy linkeru); výsledky v `docs/mereni.md` |

Po vypnutí SAPI s DPI-1L stojí ECMON v menu (podpis nesmaže): na CP/M je potřeba „3“ na klávesnici a reset. S DPI-1
po bráně taky menu, dokud se nevybere volba.
| `webfiles_test.py [IP]` | soubory na webu (2026-11-18): kopie souboru 4 MB a složky (CRC32, přepsání, zastavení), přesuny, `SECRET.INI`, složka s obrazem v použití; pracuje v `/ZRMD/CPT.BIN`, `/CPT1`, `/CPT2`, `/DPICPT` a uklidí |
| `ftptest_dpi.py [IP] [heslo] [velký soubor]` | FTP (2026-11-18, rozšířené 2026-12-03): zkoušky Unicardu mk4 a pravidla DPI, české názvy, MLSD, MLST, MFMT, MDTM v UTC, obraz v použití (najde přes web: čtení proti prohlížeči, `450` pro změny), QUIT se záplavou odpovědí, rychlost; pracuje v `/FTPTEST` a uklidí. `FTPTEST_ONLY=quit` jen QUIT. V Git Bash s `MSYS_NO_PATHCONV=1` |
| `mcp_files_test.py [IP]` | nástroje MCP pro soubory a `DPI.INI` (2026-12-03): `write_file` (text, base64, po kusech), `move`, `mkdir`, `copy`, `ini_set` a co musí odmítnout; JSON-RPC přímo na `/mcp`, výsledky proti webu; pracuje v `/MCPTEST`, `/MCPTEST2` a uklidí, `DPI.INI` po něm bajt po bajtu stejný |
| `ftpspeed.py [IP] [heslo] [velký soubor] [kola]` | rychlost FTP (2026-12-03): RETR a STOR 4 MB po kolech, kontrola zpět, na konci nejdelší krok přenosu a příkazy v hlavní smyčce (`ftp`); pracuje v `/FTPSPEED` a uklidí |
| `l_full053.py`, `l_regr053.py` | úplný test funkcí a regrese CP/M pro DPI-1L rev 1.2 (192.168.1.173, COM22; 2026-11-18): kopie `l_full051.py` a `l_regr051.py` s adresou, COM a verzí 0.5.3, `CTIMNE.TXT` 896 B; 3 FAIL záměrně (`view ports`, `view tape`, MCP 13 nástrojů); části s CP/M potřebují zapnuté SAPI s CP/M ze ZRMD-1 |
| `web_files_ui.js`, `web_viewer_ui.js` | stránka Files v headless Chrome (`tools/web_eval.mjs`, stránka z `tools/web_proxy.py`): přetažení, Kopírovat do, soubory z PC; prohlížeč a adresáře CP/M obrazů |
| `rtc72421_set.py [IP]` | nastaví hodiny 72421 fyzické ZRMD-1 (70h–7Fh) bus masterem podle času PC (2026-11-16, po vybití superkapacitoru); pak 16 registrů zpět a porovnání |
| `wifi_mdns_ask.py`, `wifi_mdns_listen.py`, `wifi_bcast.py`, `wifi_unicast.py` | diagnostika mDNS a skupinových rámců (2026-11-16, 18): dotaz multicastem, poslech 224.0.0.251, dotaz na broadcast 192.168.1.255 a unicastem; adresy DPI a PC natvrdo, upravit |
| `wifi_group_watch.py`, `wifi_bcast_watch.py`, `wifi_watch_test.py` | po `wifi drop` sledovat broadcast a multicast; každé 2 min unicast, broadcast, multicast do `wifi_bcast_watch.txt` (11,5 h, 2026-11-18); test hlídání spojení (`wifi watch <ip> [s]`, `wifi watch deaf [s]`) s výpisem řádků Wi-Fi z `LOG.TXT` |
