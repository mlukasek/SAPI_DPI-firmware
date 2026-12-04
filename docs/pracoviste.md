# Laboratorní pracoviště (SAPI-1 u autora)

Stav 2026-10-14. Karty v rámu se mění, před měřením ověřit.

## Sestava

- **Noc 2026-10-19/20:** fyzická **ZRMD-1 je venku** (test superkapacitoru), místo ní emulovaná ZRMD-1 na 60h
  (`/RAMDISK/RD60N.BIN` = kopie karty, CRC32 `7B7C5578`, vzor `/ZRMD/NOC1019.BIN`) a emulované hodiny na 70h.
  **MPH-1V je zase v rámu** (50h–57h). Ráno: ZRMD-1 zpět, původní `DPI.INI`, `ramdisk verify /ZRMD/NOC1019.BIN`
  a hodiny proti NTP (`mereni.md`).
- **2026-10-20 dopoledne:** ZRMD-1 přežila noc (0 rozdílů proti `NOC1019.BIN`, hodiny přesně) a je zpět v rámu
  **místo MPH-1V**. MPH-1V zůstává v `[bench]` DPI-1 (Martin), `bench check` ji hlásí missing. Původní `DPI.INI`
  (emulovaná ZRD-1V a RTC vypnuté). DSM-1V kanál B (14h) má 9600 Bd. `bench test` ověřený na všech kartách
  (`funkce/benchtest.md`).
- **2026-10-20 odpoledne:** v `DPI.INI` **MFC-1A zapnutá, FDC-1 vypnutá** (Martin; stejné porty 04h–0Fh, obě sekce
  zůstaly). MCP DPI-1 v Claude Code jako `dpi1`.
- **2026-10-22 ráno:** v rámu dál **DPI-1**, od 7:49 firmware s opravou přetečení času (`d8c307b`, nahráno přes
  `dpi keep`, CP/M běží dál). Noční test linek 23:13–7:43 v `docs/mereni.md` (22. 10.); `vcom/wrap_check.py`
  (scratchpad) ověřil, že po 71,6 min od nahrání (8:59) žádný reset karet nepřišel. Vydání **0.4.1** (22. 10.);
  DPI-1 v rámu má tentýž kód s číslem 0.4.0, DPI-1L ještě 0.4.0 bez opravy, nahrát při další výměně.
- **2026-10-22 17:00:** po regresi okna C000h (9:05) a dni testu linek (9:10–17:00, bez zaseknutí) je DPI-1 dál v rámu,
  okno C000h zase vypnuté (`bus win off`), CP/M běží. Na SD DPI-1 nové `/WINT.COM`, `/WINX.COM`, `/WINLOOP.COM`,
  `/WINXC.BIN` (regrese okna, mohou zůstat). Větev `web-retry` (opakování GET na webu, uvolnění slotů) jen lokálně,
  worktree ve scratchpadu sezení `fw-web-retry`; na DPI nenahraná. Skripty dne: `vcom/win_regr.py`, `vcom/wrap_check.py`,
  `mon_sample.py` umí jednou za hodinu `mem`.
- **2026-10-22 večer:** na DPI-1 od 17:31 kód z `main` (0.4.1 + web s opakováním GET a uvolňováním slotů + reset karet
  při resetu s namapovaným oknem), přes `dpi keep`, CP/M běží. Testovací programy okna jsou v kořeni SD
  (`/WINT.COM` …).
- **SD DPI-1 uklizená 22. 10. večer** (Martin: „ukliď, co myslíš“; nic smazáno, jen přesunuto, `sd_tidy.py` ve
  scratchpadu): testovací zbytky do **`/_KOS`** (smaže Martin): `/A1–A4.COM`, `/B1–B9.COM`, `/D1–D2.COM`,
  `/DPI_TEST.BIN`, `/SDSTRESS.BIN` (`sd stress` si ho založí znovu), z `/ZRMD` testovací výpisy a zálohy (DPIBM, HEX,
  REG*, NSOAK*, GAPT*, PRED*, PO*, TT, BTEST, NOC1019, PRED1020, PO_RMDT_1021 …), staré úlohy `/PRINT`. Testovací
  programy z kořene do **`/DPITEST`** (`ZRDT60.COM`, `ZRDT60P.COM`, `ZRDBENCH.COM`, `RAMT.COM`, `MEMIO.COM`, `CHB.COM`,
  `WINT.COM`, `WINX.COM`, `WINLOOP.COM`, `WINXC.BIN`: `DPI GET /DPITEST/…`, `bus win load /DPITEST/WINXC.BIN`).
  V `/ZRMD` zůstaly Martinovy zálohy, `ZRD000.BIN` a poslední `RANO1021.BIN`; vše z `DPI.INI` na místě.
  Na SD DPI-1 navíc `/PMD32/DEMO.2MB` (demo disk vzorové karty, `sd/README.md`), D: zůstává `1614.2MB`.
- **2026-10-22 ~19 h: na SD DPI-1 je vzorová karta** (Martin: „dej bokem všechny věci, nahraj tam demo obsah“).
  **Původní obsah je v `/_PUVODNI`** (včetně Martinova `DPI.INI`, `/DPI/ZPS`, obrazů, záloh a `/_KOS`; zpět: `sd pc`
  a přesunout). `DPI.INI` = varianta A: web **`dpi.local`** (ne `dpi1.local`, MCP `dpi1` do návratu INI nedosáhne;
  IP 192.168.1.173), D: `DEMO.2MB`, E: `SLUZEB_A.8SD`, B:/C: nové prázdné IDE, DSM-1V 10h `usb,telnet:2323` UTF-8.
  Martinova ZRMD-1 má zase jeho data (záloha `/ZRMD/MARTIN_1022.HEX`, CRC32 `3AD67FE0`).
- **20. 11. ~01:50: v rámu nová DPI-1 rev 1.2 č. 1** (THT, Pico `0F8B9233990EF2F1`, micro USB: **COM27 konzole,
  COM28 DSM-1V A**; SD „DPI1R12“ s kopií obsahu staré DPI-1, Wi-Fi: web `dpi.local`, 192.168.1.173). Hardwarový test
  prošel (`docs/mereni.md`). DPI-1S č. 1 venku (svoje SD „DPI1S1“), stará DPI-1 rev 1.0 i DPI-1L venku.
  Na její SD (~02:20): `DPI.COM` na D: (`DEMO.2MB`) i A: (ZRMD-1) přepsaný sestavením z `cpm/dpi.c` (`84a5c59`,
  13 309 B, ověřeno `DPI PUT`); stará kopie na A: byla s ním shodná (záloha ZRMD-1 před zápisem `/ZRMD/PRED1120.BIN`,
  CRC32 `1192B2CC`). Konzole CP/M na konci na COM28 (DSM), zpět na AND-1V: reset SAPI a 3.
- **2026-12-03: v rámu DPI-1 rev 1.2 č. 1** (Debug Probe na ní; web **`dpi1.local`** (od 3. 12. odpoledne, `[web] name=dpi1`,
  dřív `dpi.local`; MCP `dpi1` v Claude Code míří sem), 192.168.1.173; USB k PC
  nepřipojené, nahrávat přes Debug Probe a `openocd`, napřed `dpi keep` přes web). Fyzické karty JPR-1V, ZRD-1V na 60h,
  RAM-1V, AND-1V. Firmware `main` + `bench check` ZRD-1V a popisky webu (2026-12-03). Po `dpi restart cold` (~12:15)
  zpět v CP/M přes telnet 2323 (reset, volba 3; Martin: SAPI je pro Claude, telnet smí). Konzole CP/M teď AND-1V
  i DSM-1V 10h.
  Odpoledne PMD32-SD zpět podle BIOSu (Martin: SD karta byla v PC kamaráda, nastavená jinak): v `DPI.INI` DPP-1 zase
  `enable=1` (`card on DPP-1`, PMD32-SD na kanálu 2, 2Ch), `[card.ide] pmd=0`. Že BIOS (ECMON varianta DPP v PicoROM)
  chce DPP-1, ukázal `bus log port 2F` během bootu (BBh, pak C4 09 0C), na 5Fh (IDE-1) nic. Boot „PMD32-SD OK“,
  D: `DEMO.2MB`, E: `SLUZEB_A.8SD`.
  **Večer (Martin): fyzicky v rámu JPR-1V, RAM-1V, CGA-1V, AND-1V, ZRMD-1, MPH-1V a DPI-1.**
  - `[bench]` opravený: `ports=JPR-1V:00-02,ZRMD-1:60-63,ZRMD-1:70-7F,MPH-1V:50-57`, `write=RAM-1V:63`,
    `other=AND-1V,CGA-1V`. Dřív tam byla ZRD-1V a chyběly CGA-1V a MPH-1V.
  - `bench check`: všech šest karet ok. Hodiny 72421 ZRMD-1 na 70h mají ale STOP a TEST a nastavený nesmysl
    (rok 20012), takže stojí.
  - Na SAPI běží FLAPPY (`bus run /HRY/FLAPPY.COM`), zpět do CP/M `sapi reset`.
- **2026-12-04: DPI-1 rev 1.2 č. 1 má tabulku oddílů flash** (A, B, data; `docs/funkce/aktualizace.md`):
  - **nahrávat přes Debug Probe jen `python tools/probe_load.py dpi1`** (do A), ne `openocd … program dpi.elf`;
  - nebo po síti `dpi update` / web / MCP `firmware_update`;
  - `dpi flash` ukáže, z kterého oddílu běží;
  - SAPI zase v CP/M u `A>` (FLAPPY skončil resetem).
- **20. 11. v noci: v rámu DPI-1S č. 1** (FRB zapájený, Pico `CF38E8E7DE03ECEA`, USB-C: **COM25 konzole, COM24
  DSM-1V A**; od ~1:35 Wi-Fi, `SECRET.INI` doplnil Martin: web **`dpi.local`**, 192.168.1.226; MCP `dpi1` míří na `dpi1.local`, ne sem). Karty v rámu JPR-1V, RAM-1V, CGA-1V,
  AND-1V, ZRMD-1, MPH-1V. Na SD vzorová karta „DPI1S1“ (B: = IDE-1 `/IDE/SAPI_HDD.IMG`, Martin na něj nakopíroval
  `D:*.*`; D: `DEMO.2MB`, E: `SLUZEB_A.8SD`). DPI-1 (rev 1.0) i DPI-1L venku; **nová DPI-1 rev 1.2 čeká na oživení**
  (Martin chystá SD). Hardwarový test: `python tools/hwtest/board_test.py --con COM25 --line COM24` (vše PASS,
  `docs/mereni.md`), postup pro další karty v SAPI_DPI-1 `docs/oziveni.md`. Po testu zůstává konzole CP/M na COM24
  (DSM), zpět na AND-1V: reset SAPI se zavřeným COM24 a 3 v menu zavaděče.
- **19. 11.: DPI-1L rev 1.2 vypnutá** (Martin: Debug Probe potřebuje jinde a v SAPI zkouší DPI-1S). Na ní firmware
  z `main` (hlídání Wi-Fi, soubory po síti, FTP), na SD karta Patriot se vzorovou kartou 0.5.3 (`name=dpi1l`).
  Hlídání skupinových rámců na PC zastavené: 9:26–20:57 346 zkoušek, vše zodpovězené (`docs/mereni.md`). Zbývá:
  noc s hlídáním spojení, zkouška webu a FTP se zapnutým SAPI (Edge, Firefox, Total Commander, Salamander, přenos
  za běhu CP/M). Regrese: `tools/hwtest/l_full053.py`, `l_regr053.py`, `webfiles_test.py`, `ftptest_dpi.py`.
- **18. 11. dopoledne:** na DPI-1L rev 1.2 firmware z `main` po 0.5.3 s hlídáním Wi-Fi, soubory na webu (kopie, přesun,
  prohlížeč) a **FTP na portu 21** (`[ftp]` v `DPI.INI` vzorové karty není, platí výchozí 21). SAPI vypnuté (Martin
  remote), večer zkouška se zapnutým SAPI (přetahování v Edge a Firefoxu, Total Commander, Salamander, přenos za běhu
  CP/M). Na PC v sezení běží `wifi/bcast_watch.py` (scratchpad), každé 2 min dotaz na DPI unicastem, broadcastem
  a multicastem; do 11:12 vše zodpovězené.
- **18. 11. noc: v rámu DPI-1L rev 1.2** (první kus z výroby, Pico RP2350 A2, sériové číslo A9349EB97ED566C7)
  místo rev 1.1: **192.168.1.173**, `dpi1l.local` (mDNS na ní funguje), USB konzole **COM22**, linka DSM-1 **COM23**,
  Debug Probe COM15 na ní. Firmware z `main` po 0.5.3 (oprava hlídání /RES `15bb761`). SD karta Patriot přehozená
  z rev 1.1 (stejný `DPI.INI`, vzorová karta 0.5.3 s `name=dpi1l`). CP/M ze ZRMD-1 (A: = `/ZRMD/A_1116C.BIN`).
  **Rev 1.1 venku** bez SD karty, s 0.5.3 bez opravy (nahrát při další výměně). Regresní skripty pro rev 1.2
  (adresa, COM, verze) ve scratchpadu sezení `r12/`.
- **16. 11. večer: ZRMD-1 po ~2 týdnech vypnutí bez dat** (superkapacitor nevydržel, Martin). V rámu DPI-1L s 0.5.3
  (192.168.1.184; `dpi1l.local` chvíli nešlo přeložit, IP ano). Nejnovější záloha A: na SD DPI-1L byla
  `/ZRMD/NOW_1024B.BIN` (24. 10., CRC32 96E704AD); novější `A_1025.BIN` a `A_1028.BIN` jsou jen na SD DPI-1
  (`/_PUVODNI/ZRMD/`), po 28. 10. záloha není. Martin: „dej tam cokoli relativně nového … aby šlo SAPI spustit“.
  Do kopie `NOW_1024B.BIN` přidán `cpmdisk.py` nový `DPI.COM` (13 309 B, `cpm/dpi.com`) a BomberNet 0.3.0
  (`SAPI-BomberNet/build/bombnet.com`, MD5 800a0d8f) → **`/ZRMD/A_1116.BIN`** (CRC32 7ABA421D, systémová oblast
  beze změny), `ramdisk load` 16,7 s, `ramdisk verify` 0 rozdílů. Hodiny 72421 ukazovaly 11. 11. 17:21:03 a běžely
  (CF 4); nastavené bus masterem podle PC (NTP), po 5 s shodné s PC (16. 11. 22:57:13, pondělí W 1). Po `sapi reset`
  ECMON v menu (bez podpisu v RAM po vypnutí), CP/M volbou 3 na klávesnici SAPI.
  Pak na A: přidán `MPH.COM` (MPH-test 0.99 L. Lasoty, `..\SAPI-karty\MPH-1V\MPH-test\mph.com`, i na SD
  `/MPH.COM`) → `/ZRMD/A_1116C.BIN` (CRC32 1192B2CC), load + verify 0 rozdílů; `A_1116B.BIN` = stav před tím.
- **4. 11. večer: na DPI-1L (rev 1.1) připájený 4k7 z /RES na GND** (zkouška pull-downu pro rev 1.2, prošla,
  `docs/mereni.md`). Zůstává tam: /RES při vypnutém SAPI čte 0.
- **28. 10. ~21:45: v rámu DPI-1L** (`dpi1l.local`, 192.168.1.184) s **finální 0.5.3** (`build/dpi.elf` ze 21:22, se
  změnou DSP-1 a `DIR` bez skrytých položek; `dpi keep`, CP/M běží), `bench check` v pořádku. Na její SD BomberNet
  0.3.0: `/_PUVODNI/BOMBNET.COM` (stará 0.2.0 jako `/_PUVODNI/BOMBN020.COM`) a v `/_PUVODNI/RAMDISK/RD60.BIN`
  (`cpmdisk.py`, CRC32 B6C722D3, stejný obraz jako na DPI-1; starý ve scratchpadu `rd1l/`). V kořeni SD DPI-1L je dál
  vzorová karta z 22. 10., ve ~22 h nahrazená **vzorovou kartou 0.5.3** (12 změněných souborů přes `sd pc`, vč.
  BomberNetu v `/HRY`, D: a `HRY.HEX`); `DPI.INI` = nový vzorový s `name=dpi1l` a `[bench]` DPI-1L (MPH-1V, CGA-1V),
  kopie `dpi1l_ini_1028e.ini` ve scratchpadu. Zůstaly zálohy a data mimo vzorovou kartu (`/ZRMD/MARTIN_1022.HEX`,
  `NOW_1024B.BIN`, `/IDE/SAPI_HDD.IMG`, `/RMD/RMDZPS.BIN`, `/PRINT`, `/HELLO.COM`). `dpi restart` bez problémů.
  Martin: `DPI DIR /` bez `System Volume Information`. DPI-1 venku se vzorovou kartou 0.5.3.
- **28. 10. ~21 h: na SD DPI-1 vzorová karta 0.5.3** (Martin ji chce prohlédnout před vydáním; `make_demo_sd.py`,
  113 souborů, 64,5 MB, zkopírováno přes `sd pc` a porovnáno, 0 rozdílů). **Původní obsah je v `/_PUVODNI`** (celý kořen
  včetně `/_DEMO` se starou vzorovou kartou a `/_KOS`, z `/DPI` vše kromě `SECRET.INI`, `LOG.*` a `SDWEAR.TXT`, které
  zůstaly na místě). `dpi restart` bez chyb v konfiguraci, web **`dpi.local`** (IP 192.168.1.173, MCP `dpi1` dosáhne),
  D: `DEMO.2MB`, E: `SLUZEB_A.8SD`, B:/C: nový prázdný `/IDE/SAPI_HDD.IMG`, DSP-1 vypnutá. A: je dál Martinova ZRMD-1.
  Zpět: `sd pc`, obsah kořene (kromě `/DPI/SECRET.INI`, logů) do `/_DEMO`, `/_PUVODNI/*` do kořene, `sd sapi`,
  `dpi restart`.
  Týž večer na kartě i **BomberNet 0.3.0** (Martin: „Martin Matyáš s tím nebude mít problém“; D:, `/HRY`, `HRY.HEX`,
  6 souborů vyměněno přes `sd pc`); PoP ne. Firmware s `DIR` bez skrytých položek nahraný (`dpi keep`), `DPI DIR /`
  (`bus run /_PUVODNI/DPITEST/DPI.COM DIR /`, výpis z AND-1V `bus dump F800 800`): 2 soubory, 12 adresářů, bez
  `System Volume Information`. DPI-1 jde ven se vzorovou kartou na SD.
- **28. 10. večer: na A: (ZRMD-1) BomberNet 0.3.0** (`BOMBNET.COM`, MD5 800a0d8f…, `bus run` s `DPI.COM GET`,
  ověřeno zpětným `PUT`; Martin: „funguje to jako víno“). Záloha A: před tím `/ZRMD/A_1028.BIN` (CRC32 B3F54227);
  `/ZRMD/A_1025.BIN` je tedy starší stav. Na SD DPI-1 v kořeni `BOMBNET.COM` 0.3.0, předchozí `BOMBN020.COM`.
  Na SD DPI-1 i `/RAMDISK/RD60.BIN` (emulovaná ZRD-1V, vypnutá) s BomberNetem 0.3.0 (CRC32 obrazu B6C722D3, původní
  s 0.2.0 ve scratchpadu `rd60/`). DPI-1L: BomberNet na SD vyměnit, až bude v rámu.
- **28. 10. odpoledne: na DPI-1 zapnutá DSP-1** (Martin: `[card.dsp] enable=1`, X2 a X3 raw TCP 2325 a 2326,
  `xmodem_x2=0`; DOPCP a DOCPMP tam i zpět v pořádku). Kopie `dpi1_ini_1028c.ini` ve scratchpadu `pop/`.
- **28. 10. ~14 h: v rámu zase DPI-1 s finální 0.5.3** (`dpi1.local`; v `DPI.INI` opravený komentář u `name=dpi1`,
  kopie `dpi1_ini_1028b.ini` ve scratchpadu `pop/`), ZRMD-1 v rámu. DPI-1L venku s 0.5.3 (`dpi1l.local`).
- **28. 10. odpoledne: v rámu DPI-1L s 0.5.3** (zkoušky prošly, `docs/mereni.md`), na webu a v mDNS teď
  **`dpi1l.local`** (`[web] name=dpi1l`, Martin: jeho sestavy dpi1 a dpi1l, vzorová karta vždy dpi), na lince 10h
  `charset=utf-8` a `xmodem=1`; kopie `dpi1l_ini_1028b.ini` ve scratchpadu. DPI-1 venku s 0.5.3 bez opravy délky
  paketu (nahrát finální) a v jejím `DPI.INI` opravit komentář u `name=dpi1` („the DPI-1L is dpi“ → dpi1l).
- **28. 10.: `DPI.INI` DPI-1 na lince 10h `charset=utf-8` a `xmodem=1`** (Martin: bez klíčů jako skutečná karta,
  vzorová karta a jeho konfigurace zapnuté; jinak beze změny, kopie `dpi1_ini_1028.ini` ve scratchpadu `pop/`).
  DPI-1 s firmwarem z `main` po 0.5.2 (XMODEM s Tera Termem, nastavení linek na webu).
- **27. 10. ~20:40: v rámu zase DPI-1 s 0.5.2**, **ZRMD-1 v rámu**, původní `DPI.INI`, CP/M běží (volba 3),
  `bench check` zelený. DPI-1L venku s 0.5.2 (`DPI.INI` beze změny, kopie `dpi1l_ini_1027.ini` ve scratchpadu).
  Saleae kanál 4 na /RES lišty J5 DPI-1. Zkoušky DPI-1L (plán 9f) prošly týž večer.
  ~21–23 h měření rychlosti PoP (`docs/mereni.md`): ZRMD-1 dočasně s PoP, RAM-1V a ZRMD-1 dočasně venku; potom
  vše zpět: A: z `/ZRMD/A_1025.BIN` (load + verify 0 rozdílů), `DPI.INI` původní (bajt po bajtu), pomocné obrazy
  `POPFPS*.BIN` smazané. `/DPI/DPI.BAK` = `DPI.INI` z měření (po omylem `card remove`), neškodí.
- **27. 10. dopoledne: v rámu DPI-1** s firmwarem z `main` (0.5.1 + brána při startu + opravy čekání jádra 0,
  nevydáno), **ZRMD-1 v rámu**, původní `DPI.INI` (lokální kopie skriptů `../dpi1_ini_1025.ini`), CP/M běží (volba
  3). A: shodné s `/ZRMD/A_1025.BIN`. DPI-1L venku se **starším** zkušebním firmwarem (brána etapy 1, 26. 10. ~21:30):
  před zkouškami nahrát z `main`. Saleae: 1 RDY, 2 /HLDA, 3 /INTA, 4 /RES (lišta J5 DPI-1; u DPI-1L J3/J4),
  6 /MR, 8 /HOLD, 11 /INT0, 13 /M1; ověřeno 26. 10. večer. Zkušební skripty `tools/hwtest/`.
- **26. 10. ~18:40: v rámu DPI-1** (0.5.0 s opravou `bus stats`, nevydanou), **ZRMD-1 zpět v rámu**, původní
  `DPI.INI` (bajt po bajtu jako před nocí), `dpi restart`, `bench check` v pořádku. A: proti `/ZRMD/A_1025.BIN`:
  0 rozdílů; hodiny ZRMD-1 po ~19 h venku na superkapacitoru ~2 s od PC. `POPNIGHT.BIN` a
  `DPI_NIGHT1025_ORIG.INI` smazané. Den 26. 10. předtím: PoP z emulované ZRD-1V 8 h bez zaseknutí (`docs/mereni.md`).
- **Noc 25./26. 10. (od 23:40): v rámu DPI-1 (0.5.0), fyzická ZRMD-1 VENKU.** `DPI.INI` na noc: emulovaná ZRD-1V na
  60h s `/RAMDISK/POPNIGHT.BIN` (kopie aktuálního buildu PoP, CRC32 11E6B5B3; PoP do něj zapisuje), emulované hodiny
  ZRMD-1 na 70h, `[bench]` bez ZRMD-1. Původní `DPI.INI` v `/DPI/DPI_NIGHT1025_ORIG.INI`. CP/M z emulovaného A:,
  běží úvod PoP; hlídání `vcom/night_mon.py` (scratchpad) do rána (bod 12.2 plánu, a zaseknutí 10c: Saleae + `dpi
  restart`). Saleae kanál 4 zase na DPI-1 U10 pin 13 (ověřeno). **Ráno:** vrátit `DPI.INI`, ZRMD-1 do rámu,
  `dpi restart`, ověřit A: proti `/ZRMD/A_1025.BIN`.
- **25. 10. ~21:30: v rámu DPI-1L** (COM14 a COM18, 192.168.1.184, `dpi.local`) s **0.5.0**, vzorová karta (původní
  obsah v `/_PUVODNI`), nový `DPI.COM` i na D: (`/PMD32/DEMO.2MB`). DPI-1 venku (0.5.0). Saleae kanál 4 (DPI-1 U10
  pin 13) odpojený, ostatní podle `docs/mereni.md` (25. 10. večer: 2 /HLDA, 3 /INTA, 8 /HOLD, 11 /INT0).
- **25. 10. večer: v rámu DPI-1** (COM8, 192.168.1.173, `dpi1.local`, MCP `dpi1`, k PC připojený i Debug Probe na SWD)
  s **0.5.0** (nevydaná, zásobník jádra 0 v hlavní SRAM). **Nový `DPI.COM`** (13 309 B) na A:, B: a na SD
  (`/DPITEST/DPI.COM`, `/DPI/LOAD/DPI.COM`); D: a E: ho nemají. **Záloha A: teď `/ZRMD/A_1025.BIN`** (CRC32
  `A7223D86`, s novým `DPI.COM`); `PRED1025.BIN` (`96E704AD`) je stav před výměnou `DPI.COM`, `PO_PROBE1025.BIN`
  zapomenutý testovací zápis. Hodiny 72421 ZRMD-1 nastavené 17:31 (stály po vypnutí, Martin prověří jumpery
  superkapacitoru). Na RAM-1V drát IC10 pin 14 – IC7 pin 8 a 22 pF u IC7. Saleae zapojený podle oddílu níže.
  Konzole CP/M je na DSM-1V (telnet 2323) jen když je při startu/resetu připojený telnet (DCD). DPI-1L venku s 0.4.3.
- **24. 10. ~22:45: v rámu zase DPI-1** (COM8, 192.168.1.173, `dpi1.local`, MCP `dpi1`) s **0.4.3** (nahráno přes
  `dpi keep`), Martinův původní obsah SD. Po startu bez problémů, kontrola emulovaných karet: žádná fyzická na
  jejich portech. Záloha ZRMD-1 `/ZRMD/NOW_1024.BIN` uložená i na SD DPI-1 (CRC32 `96E704AD`, shodná s
  `NOW_1024B.BIN` na DPI-1L). DPI-1L venku s 0.4.3 a vzorovou kartou.
- **24. 10. ~22 h: v rámu DPI-1L** (COM14, 192.168.1.184, `dpi.local`) s **0.4.3** a vzorovou kartou na SD (původní
  obsah v `/_PUVODNI`), USB připojené. Regrese prošla, vydáno 0.4.3. ECMON na DPI-1L bootuje poslední volbu (teď
  CP/M z ZRMD-1, `3`); po vypnutí a zapnutí SAPI ukáže menu. Na SD DPI-1L nová záloha ZRMD-1
  `/ZRMD/NOW_1024B.BIN` (CRC32 `96E704AD`, s `RAMTEST.COM` na A:), i `MARTIN_1022.HEX` a `HELLO.COM`. **DPI-1 je venku**
  s kódem před vydáním (hlásí 0.4.2): při návratu nahrát 0.4.3 a zálohu `NOW_1024B.BIN` zkopírovat na její SD.
- **22. 10. ~23:30: v rámu zase DPI-1** (COM8, 192.168.1.173, **`dpi1.local`**, MCP `dpi1`) s **0.4.2**. Na její SD
  **vrácený Martinův původní obsah** (`DPI.INI` z 21. 10. s emulovanou DSM-1V, MFC-1A, D: `1614.2MB`, E: `1618_1.8SD`),
  vzorový obsah stranou v **`/_DEMO`**, navíc `/ZRMD/MARTIN_1022.HEX` (záloha ZRMD-1, CRC32 `3AD67FE0`)
  a `/RAMDISK/POP1022.HEX`. DPI-1L (venku) má 0.4.2 a na SD vzorovou kartu (původní v `/_PUVODNI`), web `dpi.local`.
- **22. 10. ~23 h: v rámu DPI-1L** (COM14, 192.168.1.184, web teď **`dpi.local`**) s **0.4.2** a vzorovou kartou na své
  SD (původní obsah SD DPI-1L v `/_PUVODNI`, `SECRET.INI` a logy na místě). DPI-1 je venku, na její SD také vzorová
  karta (původní v `/_PUVODNI`), firmware z `main` před 0.4.2 (hlásí 0.4.1). Karty v rámu: JPR-1V (PicoROM s ECMONem
  pro DPP-1), RAM-1V, CGA-1V, AND-1V, ZRMD-1 (Martinova data), MPH-1V.
- **22. 10. pozdě večer:** všechny varianty A–F vzorové karty prošly (karty v rámu zase původní: ZRMD-1, RAM-1V),
  `DPI.INI` varianta A, v PicoROM ECMON (`/ROM/ECMON_DPP.BIN` z karty = `ECMON_2k_Martin.bin`). Na SD navíc
  `/ROM`, `/RAMDISK/POP1022.HEX` (PoP pro Martina), `/RMD/RMDZPS.BIN` (varianta E), `/_PUVODNI/_DEMO_OLD`.
- **Konec 21. 10. (~23 h):** Martin vrací do rámu **DPI-1** na noční test (COM8, 192.168.1.173; firmware z `main`
  19:56–21:13 se vším z 21. 10.). Na DPI-1 je `DPI.INI` z odpoledne (emulovaná DSM-1V: 10h `usb,telnet:2323`
  115200, 14h `telnet:2324` 38400, `charset=none`), v rámu JPR-1V, RAM-1V, CGA-1V, AND-1V, ZRMD-1, MPH-1V.
  **CP/M bootovat s připojeným telnetem nebo otevřenou stránkou Terminal** (BIOS BI-3K jinak klávesy z DSM nebere):
  telnet 2323 připojit, `sapi reset`, poslat „3“, po ~9 s `A>`.
- **Testovací skripty z 21. 10.** jsou jen v dočasné složce sezení (`scratchpad`): `vcom/vcom_day.py <h> <s>` (celodenní
  test linek, log `vcom/vcom_day.log`), `vcom/mon_sample.py <h>` (`bus monitor` a USB, `vcom/mon_sample.log`),
  `vcom/xm_matrix.py` (XMODEM DOCPM/DOPC, `HOST` přepsat pro DPI-1L), `vcom/docpm_loop.py`, `vcom/dsp_xm.py`
  (DSP-1), `evening_check.py` (terminál, MCP `cpm`, LED, tlačítko), `l_disks.py` (data přes disky DPI-1L),
  `takeover_test.py` (převzetí telnetu), `mock_term.py` a `proxy_measure.py` (web na PC).
- **2026-10-21 22:00: v rámu DPI-1L** (COM14, `http://dpi1l.local/`, 192.168.1.184) místo DPI-1, regrese prošla.
  V jejím `DPI.INI` teď emulovaná DSM-1V jako na DPI-1 (původní `/DPI/DPI_1L_1021_ORIG.INI`); bez DSM na 10h ECMON
  čte FFh jako znaky (binec na AND-1V).
- **2026-10-21 večer:** v rámu JPR-1V, RAM-1V (fyzická), CGA-1V, AND-1V, ZRMD-1, MPH-1V (bez joysticku), DPI-1;
  **DSM-1V venku**, emulovaná (10h `usb,telnet:2323` 115200, 14h `telnet:2324` 38400, `charset=none`; původní
  hodnoty v `scratchpad/vcom/ini_before_xm.ini`, Martinovo ranní `DPI.INI` v `/DPI/DPI_1021_ORIG.INI`). Wi-Fi
  `DomaciSit` je mesh UniFi, DPI na kanálu 1 (večer přeplněný). Debug Probe připojená (OpenOCD čte RAM za běhu).
- **2026-10-21 dopoledne:** ZRMD-1 zpět, **DSM-1V a RAM-1V venku**, MPH-1V v rámu. DPI-1 emuluje DSM-1V (10h telnet
  2323 a USB, 14h raw 2324) a RAM-1V, konzole CP/M přes telnet; COM17 nikam nevede. Martinovo ranní `DPI.INI`
  v `/DPI/DPI_1021_ORIG.INI`. Saleae kanál 11 zase na J3 pin 14 (~OE_D). Potom zpět na fyzickou RAM-1V.
- **Od 2026-10-20 ~22 h je v rámu zase DPI-1** s 0.4.0 (COM8, 192.168.1.173, MCP `dpi1`), DPI-1L venku.
  **ZRMD-1 venku**, v `DPI.INI` emulovaná ZRD-1V na 60h (`/RAMDISK/POPN1020.BIN`, obraz PoP) a emulované hodiny na
  70h; Martinovo `DPI.INI` v `/DPI/DPI_NIGHT_ORIG.INI`. V rámu JPR-1V, RAM-1V, AND-1V, CGA-1V, MPH-1V, DSM-1V. Noc
  20./21. 10.: PoP z emulované ZRD-1V (od 21. 10. s rychlou cestou jádra 1). Ráno vrátit `DPI.INI`, ZRMD-1 zpět.
- **2026-10-20 večer byla v rámu DPI-1L** (regrese s firmwarem po 0.3.0, `mereni.md`), DPI-1 venku. MCP `dpi1`
  (dpi1.local) tedy neodpovídá; DPI-1L: COM14, **`http://dpi1l.local/`** (192.168.1.184; od 2026-10-20 v `DPI.INI`
  `[web] name=dpi1l`, dřív výchozí `dpi`), konzole CP/M na COM17.
- **Od 2026-10-18 pozdě v noci je v rámu zase DPI-1L** (COM14, 192.168.1.184, `DPI.INI` s PMD32-SD na DPP-1 jako
  DPI-1), DPI-1 venku. Zbytek odstavce platí pro DPI-1.
- **MPH-1V v rámu není** (2026-10-18, `bench check`: 50h–57h vrací prázdnou sběrnici). Z `[bench]` DPI-1L odebraná,
  v `[bench]` DPI-1 ji Martin nechal schválně (ukázka ✗). V rámu podle `bench check` na DPI-1: JPR-1V, ZRMD-1 (hodiny
  běží), DSM-1V (oba kanály), RAM-1V, CGA-1V, AND-1V.
- **Od 2026-10-18 v noci (po regresi DPI-1L) je v rámu zase DPI-1** (COM8, 192.168.1.173), DPI-1L venku.
- **Od 2026-10-18 v noci:** **DSM-1V je zase v rámu** (10h–17h, `[bench] DSM-1V:10-17`, COM17 zase vede na kanál A),
  **SAPI startuje samo ze ZRMD-1**, jiné karty nepotřebuje. Pozor zase na DCD z COM17 při resetu (níže).
  **Nová DPI-1** (plná karta) je od 2026-10-18 v noci **v rámu** (DPI-1L venku), na USB (COM8 konzole, COM19),
  Debug Probe připojený. Firmware `-DDPI_BOARD=DPI1` (`docs/dpi1.md`), emuluje porty (IDE-1 58h = B:, C:,
  Repository B0h, RPD-1, RMD-1, DSP-1). SD karta **„DPI1PAT16GB“** (kopie obsahu karty DPI-1L), na ní
  `[card.dsm] enable=0` (kolize s DSM-1V) a `[web] name=dpi1` (`http://dpi1.local/`, IP 192.168.1.173).
  Od 2026-10-18 také **DPP-1 zapnutá (28h, PMD32-SD na 2Ch) a `[card.ide] pmd=0`**: BIOS ze ZRMD-1 (ECMON volba 3)
  je varianta DPP a PMD32 hledá na 2Ch (D: = `1614.2MB`, E: = `1618_1.8SD`). Záloha předchozího `DPI.INI` ve
  scratchpadu session. Konzole CP/M na COM17 (DSM-1V), když byl COM17 při resetu otevřený
  (`load.py --reset serial --com COM17 --port COM8 --boot 3`).
- **SAPI-1 „V“:** JPR-1V, AND-1V, DSM-1V, ZRD-1V (rev 1.1, bez zámku zápisu), RAM-1V, DKS-1 a **DPI-1L**.
  **Od 2026-10-15 večer jsou DSM-1V i ZRD-1V venku:** na 10h je emulovaná DSM-1 (DPI), terminál COM18 (druhý USB
  port DPI); na 60h emulovaná ZRD-1V (obraz `/RAMDISK/RD68.BIN` s Bad Apple, nebo `/RAMDISK/RD60.BIN` = kopie
  zálohy disku A: `/ZRMD/DPIBM.BIN`). Nově v rámu CGA-1V a MPH-1V (50h–57h).
  **Od 2026-10-17 večer je v rámu fyzický RAM disk** na 60h, emulace `[card.zrd] enable=0`. Nejdřív ZRD-1V (záloha
  jejího obsahu `/ZRMD/ZRD-20261017-1615.HEX`, s `TAPET.COM`), pak **ZRMD-1** (`[bench] ZRMD-1:60-63`) s obsahem
  `RD60.HEX` (= emulovaný disk A:, ověřeno `verify`, 0 rozdílů). Hodiny ZRMD-1 na 70h–7Fh jsou také v `[bench]`
  (`ZRMD-1:60-63,ZRMD-1:70-7F`), emulace hodin `[card.rtc] enable=0` by se tam nepřipojila.
  Emulovaná **RMD-1** na 40h–45h (`[card.rmd]`, 1 MB, `/RMD/RMD40.BIN`).
- **SD karta v DPI-1L:** od 2026-10-17 večer **Patriot VX Series V30 16 GB** („DPI-PAT16GB“, stejná data). Původní
  SanDisk Ultra microSDHC 32 GB potřetí přestala odpovídat (`mereni.md`).
  Nástroje proto s `--port COM18` (`cpm_run.py`, `xmodem_send.py`) a `--com COM18` (`load.py`).
  MPH-1V teď v rámu není.
- **Pasti z 2026-10-15 večer:**
  - Po krátkém vypnutí podpis ECMONu v RAM přežije a na 003Bh zůstane smetí (2, 4…): ECMON neukáže menu a zavede
    jinou variantu (MFC bez karty stojí, „4“ skočí do adresáře z 8000h). Pomůže `load.py --reset serial --boot 3`.
  - Tera Term otevřený na COM18 (nebo COM14) drží port: nástroje pak hlásí „Access is denied“.
  - Na příkazovém řádku CP/M česká písmena nedojdou (BDOS `AND 7FH`), ani z klávesnice AND-1V.
- **Konzole SAPI** je AND-1V s klávesnicí. Když je na COM17 (DSM-1V, 115200 Bd) otevřený terminál a SAPI se resetuje,
  ECMON spustí konzoli CP/M na COM17 místo AND-1V (ECMON se řídí signálem DCD z DSM-1V). Stačí, že port drží
  otevřený **jakýkoli program nebo skript** (DTR). Totéž udělá na asi 4 s ovladač **serenum** (horní filtr portu MOXA),
  když se Pico znovu připojí k USB. Nahrávat a resetovat proto přes `tools/load.py` (`mereni.md`, 2026-10-15).
  Autor nechce `SkipEnumerations` v registru nastavovat.
- Reset z PicoROM (DKS-1) 2026-10-15 odpoledne nefungoval, vypadl vodič /RTL na DKS-1 (vrácen, ověřeno). Když
  `picorom reset` nic neudělá, zkontrolovat ho (`pins` během `low` musí ukázat /RTL=0).
- **ECMON** (`E:\SAPI_GIT\PicoROM\ECMON_2k_Martin.bin`) běží z PicoROM v patici ROM na JPR-1V. Boot CP/M ze ZRD-1V
  je volba 3 (HDD). **Volby 0–2 zamrznou**, protože v sestavě není řadič disket (FDC8, RPD8, MFC8).
  ECMON si volbu pamatuje v RAM na 003Bh a po resetu ji rovnou spustí (`SAPIemu/docs/software/ECMON.md`).
  **Když `stats` po resetu ukazuje desítky tisíc čtení portu 0Ch (nebo 3Ch), ECMON visí na řadiči disket:**
  resetovat a hned stisknout na klávesnici SAPI „3“, nebo SAPI vypnout a zapnout (RAM se smaže, ECMON ukáže menu).
  Stalo se 2026-10-15 po testech přerušení (`inttest.asm` s IM 1 a zásobníkem na 0BF00h).
- **Do PicoROM nahrávat jen se SAPI drženým v resetu** (`python tools/rom.py ecmon|porttest|repotest|…`). Nahrání za
  běhu Z80 přepíše RAM: ECMON pak ukáže menu. Volbu 3 jde zadat i přes COM17 (otevřít port, reset, poslat „3“).
- **DKS-1** je karta pro analyzátor: vede na ni reset z PicoROM na /RTL a je na ní připojený Saleae Logic Pro 16.
- **DPI-1L:** Pico 2 W s RP2350 **A2** (sériové číslo USB = ID desky `A2B45BF3FCC5DE2A`), JP1/JP2 v poloze **BM** (2026-10-15 krátce INT kvůli 08_int),
  osazené RN1 100 Ω, slot microSD (SanDisk 32 GB, FAT32, složka `ZRMD` s obrazy autora), J3/J4. JP3 na ARB-1C v AEN.

## USB a COM porty (PC autora)

| Zařízení | VID:PID | COM | Poznámka |
|---|---|---|---|
| Pico na DPI-1L | 2E8A:0009 | COM14 | konzole firmwaru, autor používá Tera Term. Od kroku 16 i disk (SD karta, když je půjčená, např. F:) a reset rozhraní. „Vysunout“ ve Windows odpojí i COM14 až do přepojení kabelu. Pico je napájené ze sběrnice, přepojení ho nerestartuje. |
| Pico na DPI-1L, druhý port | 2E8A:0009 MI_04 | COM18 | od kroku 19: linka emulované DSM-1 (`[card.dsm] backend=usb`) |
| Pico na DPI-1 | 2E8A:0009 | COM8 | od 2026-10-18, sériové číslo `DA5F6BF6147BD3F7` (RP2350 A2), druhý port COM19; nahrávat `picotool load -x build-dpi1/dpi.elf --ser DA5F6BF6147BD3F7 -f` |
| Pico na DPI-1S č. 1 | 2E8A:0009 | COM25 | od 2026-11-18, sériové číslo `CF38E8E7DE03ECEA` (RP2350 A2), druhý port COM24 (linka DSM-1); nahrávat `picotool load -x build-dpi1/dpi.elf --ser CF38E8E7DE03ECEA -f`; oživení v SAPI_DPI-1 `smd/docs/oziveni.md` |
| Debug Probe | 2E8A:000C | COM15 | firmware 2.3.1, UART Probe na DPI-1L nevyužijeme (GP0/GP1 = D0/D1) |
| PicoROM `SAPI_P28-01` | 2E8A:000A | – | |
| MOXA na DSM-1V kanál A (10h) | – | COM17 | **115200 Bd od 2026-10-19** (dřív 9600; nástroje to mají výchozí; do 2026-10-14 COM13); od 2026-10-15 večer DSM-1V venku, COM17 nikam nevede |
| emulovaná DSM-1 na 10h (DPI, druhý USB port) | – | COM18 | 9600 Bd, DCD = port otevřený; `load.py --com COM18`, `cpm_run.py --port COM18` |

## PicoROM

```sh
E:/SAPI_GIT/PicoROM/picorom.exe list
E:/SAPI_GIT/PicoROM/picorom.exe upload SAPI_P28-01 soubor.bin 16KBit      # jen do RAM, flash drží ECMON
E:/SAPI_GIT/PicoROM/picorom.exe reset SAPI_P28-01 low                     # /RTL přes DKS-1, ~0,3 s, pak:
E:/SAPI_GIT/PicoROM/picorom.exe reset SAPI_P28-01 z                       # nikdy nenechat low
E:/SAPI_GIT/PicoROM/picorom.exe upload SAPI_P28-01 E:/SAPI_GIT/PicoROM/ECMON_2k_Martin.bin 16KBit   # zpět ECMON
```

Reset jde i z DPI-1L příkazem `rtl` (kroky 02 a 03). Vypnutí SAPI vrátí ECMON z flash PicoROM.

## Pravidla pro testovací ROM (z80/)

- Překlad: `E:/SAPI_GIT/Tools/pasmo-0.5.3/pasmo.exe z80/x.asm z80/x.bin` (pasti pasma v globálním CLAUDE.md autora).
- Kód a tabulky pod **0400h**. Okno 0400h–07FFh je komunikační kanál PicoROM.
- I/O s **A10 = 0**: `OUT (C),A` / `IN r,(C)` s B = 0. PicoROM sleduje jen A0–A10, takže při A10 = 1 vidí přístup
  do svého okna a může se zaseknout. Nepoužívat `OUT (n),A`, kde horní bajt adresy je A.
- **Nepsat na 00h** (vypne BOOT ROM na JPR-1V), na 63h (MAP na RAM-1V i ZRD-1V) ani na 60h–62h (ZRD-1V nese
  CP/M disk autora).
- Volné porty v této sestavě: 80h–FFh a další. Karty v rámu používají 00h–02h (JPR-1V), 10h–17h (DSM-1V)
  a 60h–63h (ZRD-1V). ECMON zapisuje také na 2Bh a 2Fh (DPP-1, ta v rámu není).
- DSM-1V: po nastavení UART jednou přečíst RAM, jinak UART zůstane v resetu (zjištěno v SAPIemu).
- **ROM, která používá RAM** (zásobník, proměnné), zapíše na **003Bh hodnotu 3** (volba ECMON = CP/M ze ZRD-1V).
  Po návratu ECMON pak SAPI po resetu nabootuje CP/M a nezamrzne na řadiči disket (doporučení autora).

## Osciloskop Siglent SDS2354X Plus

Martin ho má (zatím ve skladu). Ovládání po LAN přes SCPI (TCP 5025), sonda s malou kapacitou a nákup dílů:
[osciloskop.md](osciloskop.md). Karta RAM-1V má od 25. 10. drát IC10 pin 14 – IC7 pin 8 a 22 pF u IC7
(pin 15 → 8), podezřelý čip dál v patici A ([mereni.md](mereni.md)).

## Saleae Logic Pro 16

Logic 2 (2.4.48) se spouští jen na měření. Automation API je na portu 10430, MCP na `http://127.0.0.1:10530/mcp`.

Kanály **od 2026-10-24 v noci** (měření /INT1, ověřené: CLK 250 ns, /M1 na Z80 = sběrnice, D0/D3/D7 podle
`bus peek` známých bajtů, FI2 500 ns, /HLDA při `bus peek`, /INT1 u DPI = /NMI u Z80; `docs/mereni.md`):

| Kanál | Signál | Kanál | Signál |
|---|---|---|---|
| 0 | FI2 (sběrnice pin 60) | 8 | volný |
| 1 | RDY (sběrnice pin 3) | 9 | volný? (dřív /INT1 na DKS-1) |
| 2 | /HLDA (sběrnice pin 5) | 10 | D3 |
| 3 | Z80 pin 27 /M1 (zem Z80 pin 29) | 11 | Z80 pin 17 /NMI (zem pin 29) |
| 4 | DPI-1 U10 pin 10 /INT1 (zem U10 pin 7) | 12 | CLK CPU (zem Z80 pin 29) |
| 5 | volný? | 13 | /M1 sběrnice |
| 6 | /MR | 14 | D0 |
| 7 | /MW | 15 | D7 |

**Po každé změně zapojení napřed ověřit kanály, pak měřit** (Martin 24. 10.). Sondy na čipech vždy se zemí
(bez ní měl /M1 na Z80 přeslech od CLK). JPR-1V se při zapojování snadno vyklopí našikmo: pak bus master hlásí
„no /HLDA within 2 ms“. S 10 kanály digitálně nejvýš 250 MS/s, analog nejvýš 50 MS/s (krátké špičky nevidí).
Vyhodnocovat jedním průchodem CSV (ne `level_at` ve smyčce, to je kvadratické); skripty `la/*.py` ve scratchpadu.

`tools/logic_capture.py`: s tolika kanály nejvýš 250 MS/s. Záznam se CLK má kolem 300 MB na sekundu (CSV), proto
krátké záznamy a zpracování bisectem.
Postupy a skripty z dřívějších měření jsou v `E:\SAPI_GIT\SAPIemu\tools\hwbench\` (`bench.py`). Před měřením
ověřit, jestli se zapojení nezměnilo. Sondy jdou připojit i přímo na lišty J3/J4 na DPI-1L.

**Plánované zapojení pro SD kartu** (2026-10-16, ještě nezapojeno, [plan_faze2.md](plan_faze2.md) konec): kanály 0–2
digitálně SCK (GP26, pin 31), MOSI (GP27, pin 32), MISO (GP28, pin 34), kanál 3 analogově 3V3 (pin 36), volitelně
kanál 4 analogově VSYS (pin 39), zem pin 33 nebo 38. Před tím sondy z DKS-1 odpojit.

## Emulátor

Na ověřování chování SAPI se spouští release **SAPIemu alpha 0.5.0** z `E:\SAPI_GIT\SAPIemu-release\`. Pracovní
kopie `E:\SAPI_GIT\SAPIemu\` může být rozpracovaná. Z ní se berou jen dokumentace (`docs/desky/`, `docs/software/`)
a modely karet (`src/cards/dsm1.cpp`, `zrmd1.cpp`).
