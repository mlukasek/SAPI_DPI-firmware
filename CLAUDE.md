# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

# SAPI_DPI-firmware – kontext

Firmware pro karty DPI-1L a DPI-1 (Raspberry Pi Pico 2 W na sběrnici SAPI-1, Z80; deska se volí při překladu). Autor Martin Lukášek
(mlukasek), komunikace **česky**. **Všechno v kódu anglicky**: identifikátory, komentáře, výpisy, CMakeLists,
skripty, testovací ROM. Česky jen dokumentace (README, docs/). Licence GPLv3. Repo `github.com/mlukasek/SAPI_DPI-firmware`
(soukromé). Commity lokálně průběžně, **push jen na výslovný pokyn**.

## Způsob práce (důležité)

- Martin se na projektu **učí vývoj pro Pico**. Malé kroky, každý krok vysvětlit, po kroku shrnout a počkat na Martina.
- **Od 2026-10-14 večer Claude sám překládá, nahrává (picotool), spouští testy, ovládá PicoROM a Saleae**, Martin dělá
  jen fyzické zásahy (propojky, karty, vypínání, klávesnice SAPI). V odpovědi upozornit na zajímavá místa v kódu.
- Před hardwarovými akcemi (upload do PicoROM, reset SAPI, buzení sběrnice) říct, co se stane.
- **SAPI je Claudovi plně k dispozici** (Martin 2026-10-18): resetovat, bootovat, spouštět programy smí kdykoli,
  dokud Martin neřekne „nesahej“. Fyzicky (vypnout, zapnout, přepojit, zapojit sondy) udělá Martin na požádání.
  Saleae kanály 11–15 jsou teď volné (`docs/pracoviste.md`), zapojí je podle potřeby.
- **Všechna měření zapisovat** do `docs/mereni.md`, časy souhrnně do `docs/casovani.md`, poučení do `docs/funkce/` nebo `docs/karty/`.
- Ptát se na nejasnosti, doporučení dávat jako první možnost. Chyby přiznat a opravit i v dokumentaci.

## Stav (2026-10-19) a další krok

- **2026-10-19:** noční zátěžový test DPI-1 (7,5 h): DPI bez chyby, ale CP/M 30× „R/W err!“ v `DIR D:`, když jádro 0
  dělalo dlouhou práci (`bench check`, `ramdisk save`). **Opraveno:** protokol PMD32-SD běží v přerušení časovače
  (`tick()` v `common/pmd32.c`, 20 µs), práce se SD v hlavní smyčce až po ACK (`SD()`, `reply()`, `store()`).
  **V přerušení nikdy FatFs** ani nic, co ho volá (`config_log`, `ini_set`, `pmd32_mount`). Popis `docs/karty/dpp1.md`,
  měření `docs/mereni.md`. Vektor IM 2 hotový (`bus int0 <n> <vektor>`). Nápady do budoucna (DMA řadiče, destruktivní
  test karet, MCP server, přidělování paměti) v `docs/plan.md`. Bus master z konzole a `bench check` přes
  `bm_begin_retry` (obslouží WAIT Z80, `bm_hold_refused` v `main.c`), relace čeká na tichou linku DSM-1V
  (`bm_uart_quiet`, `common/bm_wait.c`, `docs/funkce/zrd_bm.md`). **Pozor:** `sed -i` v Git Bash dělá z CRLF LF, repo
  má oboje (`git ls-files --eol`); upravovat Python skriptem, který konce řádků zachová.
- **DPI-1 (plná karta) běží v SAPI s vlastním firmwarem** (noc 17./18. 10., [docs/dpi1.md](docs/dpi1.md) = plán a
  stav po krocích, měření v [docs/mereni.md](docs/mereni.md) od „první oživení DPI-1“). Hotovo:
  - krok 1: `-DDPI_BOARD=DPI1L|DPI1`, `common/board.h` (jméno, kontrola desky podle odporů, `400F00` = DPI-1),
    `dpi_bus.h` + `dpi_bus_dpi1l.{h,c}` / `dpi_bus_dpi1.{h,c}`, slovo cyklu `dpi_cycle_*`, `dpi_clock.c`;
  - krok 2: U6 (`dpi1_status`), U9 (`dpi1_latch_write`), LED D3, /RTL přes latch, monitor /RES 1× za ms,
    sniffer `common/sniff1.pio` (ověřen proti kódu ECMON v RAM);
  - krok 3: emulace portů `common/devio1.pio` + `common/sniffer_dpi1.c` (blok PIO sběrnice, kruh DMA, tabulka
    náš/cizí v DMA, `out pc`), `devio.c` větev DPI-1. Ze Z80 ověřené IDE-1 (B:, C:) a Repository API
    (`DPI.COM` INFO, PUT bajt po bajtu). Cizí IN bez čekacího taktu, OUT 1 čekací takt (`casovani.md`).
  - krok 4: bus master `common/bm_dpi1.c` (I/O i paměť), `bus peek`, `bus poke`, `ramdisk save` na ZRMD-1;
    NMI (`dpi_bus_nmi`, `bus nmi`) a `bus run <soubor.COM> [parametry]` (program CP/M ze SD do TPA, spuštění
    přes NMI a můstek, jen když CCP čeká na příkaz).
  - z PC `tools/sapimem.py` (`load` .HEX/.COM/.BIN, `run`, `go`, `dump`, `say`; USB i `--web`), `bus load`,
    `bus go`, `bus say`, `firmware/sapimem.c`, popis `docs/funkce/sapimem.md`.
  - **Zprávy pro Martina na AND-1V (dohoda 2026-10-18):** když beru SAPI pro sebe (testy, resety, NMI), napsat
    to na obrazovku: `python tools/sapimem.py say "Claude: …"` (česky, nejvýš 58 znaků); po skončení nebo když potřebuji
    Martina (přepojit, zapnout, podívat se), napsat to tam taky. `say` bez textu vrátí řádek.
  - Příkazy jen pro DPI-1: `bus cycles [all]`, `bus trace <addr|any|out <port>> [n]`, `bus led on|off`, `pins`
    ukazuje U6 a U9.
- **Okno paměti DPI-1** (`docs/funkce/okno.md`): `bus win on`, Z80 `OUT 63h,40h` = 16 KB DPI na C000h **bez čekacích
  taktů** (`mem1.pio`: čtení z PIO + DMA, I/O obsluhuje jádro 1 přes exec; `memwin.c` z cache RAM disku), MAP1/MAP2
  a /RES v U6 1× za ms synchronně s /M1. Ověřeno `tests/z80/wint.asm`, `winx.asm` (kód v okně), reset uprostřed
  okna. Rezerva pro M1 asi 80 ns.
- **Emulace RAM-1V** (`docs/funkce/ram1v.md`, 2026-10-18 večer): `bus ram1v on` + `dpi restart`, karta RAM-1V
  musí být venku (vypnuté SAPI). 64 KB, díry podle MAP, MAP1/MAP2 budí DPI z latche, `mem1` běží pořád. Ověřeno bez
  karty: boot CP/M, programy v C, RAMT, MEMIO, IORDT, IOOUT, MEMST, INT0T, ZRMD-1 save. Restart DPI smaže paměť SAPI.
  Testy bez CP/M (`tests/z80/README.md`): před každým `go` dát `sapi reset`, spadlý předchozí běh jinak přepisuje.
- **Jádro 1 v režimu `mem1` (okno, RAM-1V): nic z flash a žádné `time_us_32()`** (TIMER na APB čeká, když jádro 0
  čte AON časovač v POWMAN: až 1 µs). Časy na cestě Z80 přes `dpi_cyc()` (DWT, `common/dpi_cyc.h`). Zápisy Z80
  ukládá jádro 1 z kruhu (`win_ring`), DMA čte obraz bez něj: zaostat smí nejvýš asi 1 µs (POP po CALL).
  `mem1` zastavovat jen v klidové smyčce hned po sestupu /M1 (`m1_falls`, `mem1_idle`).
- Saleae teď (od 26. 10. večer): 1 RDY, 2 /HLDA, 3 /INTA, 4 /RES (DPI-1 lišta J5, DPI-1L J3/J4), 6 /MR, 8 /HOLD,
  11 /INT0, 13 /M1 (`docs/pracoviste.md`, ověřovat `tools/hwtest/wire_l.py`). `tools/logic_capture.py`
  nejvýš 250 MS/s; záznamy jsou velké (CLK), zpracovávat bisectem.
- **Další kroky DPI-1** (dpi1.md): /INT0 hotové (`bus int0`, IM 1); MAP1/MAP2 s kartou RAM-1V jen číst, při emulaci
  RAM-1V je budí DPI (boot ROM na JPR-1V je lokální, ze sběrnice ji nevidíme ani nezměníme, potvrdil Martin).
  Režim s kartou RAM-1V (devio1, okno) po emulaci RAM-1V prověřen celou regresí (mereni.md, 18. 10. večer).
  Bus master ZRMD-1 po relacích 512 B (Z80 stojí nejvýš ~0,6 ms, dřív 4,6 ms a ztrácely se znaky DSM-1V).
  **`bench check`** (`common/benchcheck.c`, `docs/konfigurace.md`): jsou karty z `[bench]` v rámu? Bus master čte jen
  registry bez vedlejších účinků, každý s D0–D7 nabitou na 00h a FFh (`bm_in_charged`, `bus in <port> <nabití>`:
  prázdný port vrátí nabití). Web: fajfky pod kartami v rámu, sloupec na stránce Rack. Na DPI-1 i paměťové karty
  (RAM-1V, AND-1V, CGA-1V: `sapimem_probe`, `bus map … probe`; prázdná paměť podrží nabití i s pomalým strobe).
  Hodiny 72421 fyzické ZRMD-1 nastavené 18. 10. 19:36:55 (stály ve
  STOP/TEST): superkapacitor ověřen 20. 10. ráno, 9,7 h bez napájení, data (0 rozdílů) i hodiny přesně (mereni.md).
- **Rám 2026-10-20 odpoledne:** DPI-1, ZRMD-1 zpět místo MPH-1V (MPH-1V zůstává v `[bench]`, Martin; `bench check`
  ji hlásí missing), Martinovo `DPI.INI`, v něm teď **MFC-1A zapnutá a FDC-1 vypnutá** (Martin). DSM-1V kanál B (14h) 9600 Bd. Pomocné skripty (`webcon.py`, `popcheck.py`)
  jsou jen v dočasné složce sezení.
- **2026-10-21 dopoledne:** ZRMD-1 zpět (hodiny nastavené, data ok), **DSM-1V a RAM-1V venku**, MPH-1V v rámu. DPI-1
  emuluje DSM-1V (10h `usb,telnet:2323`, 14h `raw:2324`) a RAM-1V; konzole CP/M přes telnet (`dpi1.local:2323`, COM17
  nikam nevede). Martinovo ranní `DPI.INI` v `/DPI/DPI_1021_ORIG.INI`. Pak zkouška pojistky s kartou RAM-1V a návrat
  na fyzickou RAM-1V (`bus ram1v off`, `dpi restart`, SAPI vypnout, karta zpět).
- **2026-10-21 odpoledne a večer:** RAM-1V zase fyzická v rámu, DSM-1V venku (emulovaná, 10h `usb,telnet:2323`,
  14h `telnet:2324`, `charset=none` kvůli XMODEM). Nové: terminál na webu a MCP `cpm` (`docs/funkce/terminal.md`), LED
  D3 a tlačítko BTN (`docs/funkce/led_tlacitko.md`), telnet „nové spojení vyhrává“ + keepalive. **Zaseknutí CP/M
  v `IsPresent` (PMD32-SD)** = reset karet z hlavní smyčky po vzorku monitoru „SAPI neběží“ (8255 DPP-1 do módu 0):
  monitor věří až 3 ms, událost delší než 3 ms (17:56) se sleduje `bus monitor` (`docs/mereni.md`). BIOS BI-3K bere
  klávesy z DSM-1V jen s terminálem (DCD) připojeným při startu CP/M. Diagnostická větev `diag-monitor` jen lokálně.
- **2026-10-21 22–23 h: regrese DPI-1L prošla** (disky, souběh, XMODEM DSM-1V i DSP-1, tiskárna, RMD-1 `RMDT`, terminál,
  MCP `cpm`, telnet, 10× reset, nahrání za běhu; `docs/mereni.md`). V `DPI.INI` DPI-1L je teď emulovaná DSM-1V
  (původní `/DPI/DPI_1L_1021_ORIG.INI`). RMDT na DPI-1 shodí CP/M: DPI-1 RMD-1 neemuluje.
- **2026-10-22 ráno: zaseknutí CP/M po 80 min vyřešené.** `dpi_bus_sapi_running()` počítalo 32bitový rozdíl µs,
  2^32 µs (71,6 min) po resetu SAPI vrátilo na 200 ms „neběží“ → `cards_reset()` → 8255 PMD32-SD v módu 0 → CP/M
  visí v `IsPresent`. Oprava příznakem `stable` (DPI-1 i DPI-1L), na DPI-1 od 7:49 (`docs/mereni.md` 22. 10.).
  Chyba je i v 0.4.0. Rozdíly `time_us_32()` neužívat pro „trvá aspoň“ u neomezeně dlouhých stavů.
  **Vydáno 0.4.1** (22. 10., `v0.4.1`). Den 22. 10. 9:10–17:00 test linek s opravou: XMODEM B 22/22, žádné zaseknutí,
  halda nejvýš 2160 B; regrese okna C000h v pořádku; rozbor Bluetooth gamepadu `docs/bt_gamepad.md` (v DPI teď
  nedělat). **Večer 22. 10.:** web s opakováním GET a uvolňováním slotů ověřený na DPI-1 a sloučený, reset SAPI
  s namapovaným oknem C000h resetuje karty, SAPIemu hlásí 0.4.1, SD uklizená; na DPI-1 kód z `main` od 17:31.
  **Vzorová SD karta** (`sd/`, `tools/make_demo_sd.py`, zip 16,8 MB): ECMON pro DPP-1, fyzický RAM disk, emulovaná
  DSM-1V, licence jako SAPIemu bez PoP; RAM disky v Intel HEX; E: musí být 8" disk; monitory v `/ROM`. **Všechny
  varianty A–F ověřené na DPI-1** (B a F s výměnou karet: SAPI vypnout, INI, karty, zapnout). **Na SD DPI-1 je
  vzorová karta, původní obsah v `/_PUVODNI`, web `dpi.local`** (`docs/pracoviste.md`, `sd/README.md`).
  Volba ECMONu z PC: `bus poke F792 00 00 00`, reset, číslice telnetem. DPI-1L s firmwarem z `main` prošla (regrese,
  web, varianty A, C, E, 76 min bez resetu karet). **Vydáno 0.4.2** (22. 10. ~23 h, `v0.4.2` s `.uf2` a
  `DPI_SD_DEMO-0.4.2.zip`). **Od ~23:30 zase DPI-1 v rámu s 0.4.2 a Martinovým původním obsahem SD** (vzorový
  v `/_DEMO`, `dpi1.local`); DPI-1L venku s 0.4.2 a vzorovou kartou (původní v `/_PUVODNI`). Dál `docs/plan.md` bod 12/9.
- **Noc 22./23. 10.:** pád `ZRDT S` = **vada karty RAM-1V**, chycená snifferem (`bus trace low 256 60`, nové čekání až
  120 s): čtení 049Ch občas vrátí FF místo F7 (D3 = 1). S emulací RAM-1V chodí; WAIT po `dpi restart` s emulací se
  neopakuje (15/15). Na DPI-1 firmware 0.4.2 + tato změna `bus trace` (nevydáno). ZRMD-1 vrácená ze zálohy.
- **Pojistka RAM-1V (2026-10-21, `firmware/sapimem.c`, `docs/funkce/ram1v.md`):** emulace a karta RAM-1V v rámu
  zároveň = Z80 čte AND obou pamětí; CP/M běží, ale bus master píše jen do obrazu, takže NMI, `bus run`, `debug stop`
  „nefungují“. Pojistka čte 0000h–BFFFh bus masterem (PIO stojí, `sapimem_ram_card`), při ≥ 8 z 12 vypne emulaci.
- **Od 2026-10-20 ~22 h je v rámu zase DPI-1 s 0.4.0** (COM8, 192.168.1.173, `dpi1.local`, MCP `dpi1`), DPI-1L venku.
  **ZRMD-1 je venku**, místo ní emulovaná ZRD-1V na 60h s obrazem PoP (`/RAMDISK/POPN1020.BIN`); Martinovo `DPI.INI`
  je v `/DPI/DPI_NIGHT_ORIG.INI` (vrátit, až bude ZRMD-1 zpět). V rámu JPR-1V, RAM-1V, AND-1V, CGA-1V, MPH-1V, DSM-1V.
  Noc 20./21. 10.: PoP z emulované ZRD-1V na DPI-1 s rychlou cestou jádra 1 (`docs/mereni.md`).
- **2026-10-20 večer byla v rámu DPI-1L** (regrese s firmwarem po 0.3.0 prošla, `docs/mereni.md`; potom číslo
  verze **0.4.0**, na DPI-1L nahrané 21:06); DPI-1L COM14, **`dpi1l.local`** (`[web] name=dpi1l` od 2026-10-20) 192.168.1.184. COM17 (DSM-1V A) je na **115200 Bd**,
  `load.py`, `cpm_run.py`, `xmodem_send.py` to mají výchozí. Na DPI-1L chybí bus master do paměti, takže ECMON po
  zapnutí může vzít rozpadlou volbu (volba 3 a reset).
- **Pracoviště dřív** (`docs/pracoviste.md`): **od 2026-10-18 noci zase DPI-1L v rámu** (COM14, sériové
  `A2B45BF3FCC5DE2A`, `http://dpi1l.local/` 192.168.1.184 (do 28. 10. `dpi.local`, ten má vzorová karta), `load.py` platí beze změny; `DPI.INI` s PMD32-SD na DPP-1),
  DPI-1 venku. **MPH-1V v rámu není** (`bench check`), z `[bench]` DPI-1L odebraná; na SD DPI-1 ji Martin v `[bench]`
  **nechal schválně**, ať je vidět test, který neprojde (✗). **Od 2026-10-18 v noci je v rámu zase DPI-1.** Pro DPI-1
  platí: v rámu DPI-1 (DPI-1L venku),
  DSM-1V zpět (COM17), SAPI startuje
  ze ZRMD-1 (ECMON volba 3), konzole CP/M na COM17 (rtl_watch / `load.py --reset serial --com COM17 --port COM8
  --boot 3`). DPI-1: USB COM8 (+COM19), sériové `DA5F6BF6147BD3F7`, web `http://dpi1.local/` (192.168.1.173),
  SD „DPI1PAT16GB“ (`[card.dsm] enable=0`, `[web] name=dpi1`). Debug Probe (COM15) je na DPI-1.
  SD DPI-1 uklizená 2026-10-22: testovací zbytky v `/_KOS` (smaže Martin), testovací programy v `/DPITEST`
  (`docs/pracoviste.md`).
- **Překlad a nahrání DPI-1:** `cmake -S . -B build-dpi1 -G Ninja -DDPI_BOARD=DPI1 && cmake --build build-dpi1`,
  před nahráním `python tools/dpi_console.py --port COM8 "dpi keep"` (jinak emulovaný 8255 IDE-1 ztratí mód
  a CP/M visí: pak reset SAPI), pak `picotool load -x build-dpi1/dpi.elf --ser DA5F6BF6147BD3F7 -f`.
  `tools/load.py` má sériové číslo DPI-1L napevno. Konzole `dpi_console.py --port COM8`, příkazy přes web
  `POST http://dpi1.local/api/v1/cmd?expert=1` (když USB není). Kód DPI-1L se změnami nemění (kontrola:
  strojový kód `devio_core1_loop`, `commands_cycle`, `zrd_track_pins` shodný).
- **2026-10-18 dopoledne:** U6 otevřený v klidu (monitor a jádro 1 ho čtou z pinů, Z80 nestojí, pulz /RES
  zachycen), opravené dva pády SAPI (viz pasti), cache RAM disku 44 bloků (halda DPI-1 20 KB). Saleae kanály
  11–15 teď nezapojené (`pracoviste.md`).
- **Pasti DPI-1:** **nikdy `pio_sm_init()` pro programy s povinným side-set na branách**: jeho `jmp` má side-set 0,
  otevře U1–U3 a U3 budí datovou sběrnici SAPI (pády ECMON); vlastní inicializace v `devio1.pio`/`sniff1.pio`.
  `dma_channel_abort` na řetězených kanálech může viset (`dma_stop`). Přepínání do režimu „vše“ a zpět dělat jen
  krátce. ARM smí na PB jen přes `sniffer_pb_take/give` (drží WAIT, cyklus čekající na jádro 1 nikdy
  nepřerušit); automat startuje až s jádrem 1 (`sniffer_start`); `mov isr` na začátku cyklu; zámek odpovědí
  na jádru 0 jen s vypnutými přerušeními. Brána bufferu otevřená 16 ns před čtením PB je málo (40–48 ns ano).
  Část souborů je v repu s CRLF: Python s `newline=''` je přepíše na LF (zkontrolovat `git ls-files --eol`).

- **Další krok:** sledovat SD kartu (nová Patriot 16 GB; při poruše nevypínat, `sd`, `sd probe`, analyzátor),
  joystick z gamepadu až později. CP/M R. Peřiny a ELIS s RMD-1 ověřené 2026-10-20 večer (`docs/karty/rmd1.md`):
  přepínání `DPI.INI` z `/DPI/ZPS/*.INI` přes `PUT /api/v1/file`, monitor `rom.py perina-rpd|perina-fdc|elis`,
  zpět `rom.py ecmon` a `DPI_ORIG.INI`. Konzoli na DSM-1 (COM17 otevřený při resetu = /DCD) dá jen MOR62Z.
  Obraz otevřený emulovanou kartou web nestáhne (409): porovnávat až po vypnutí karty. Oprava příjmu DSM-1 ověřená (klávesa po 37 min
  klidu došla za 0,31 s).
- **2026-10-17 noc:** RMD-1 (`[card.rmd]`, 40h, 1 MB, `common/ramdisk.c`: bloky za ZRD v jedné cache,
  `docs/karty/rmd1.md`, `tests/z80/rmdt.c`) ověřená ze Z80 a CP/M J. Bíby (MON271111 z PicoROM `rom.py jb-rpd`,
  boot z RPD-1, `IRMD40`, C:). SanDisk Ultra 32 GB potřetí zamrzla (MISO stále 1, napájení OK), teď Patriot VX V30
  16 GB. Oprava DSM-1/DSP-1: znak z PC čekal po 35,8 min klidu až 36 min. `rom.py`: nejdřív nahrát, pak reset
  (/RTL je jen pulz). `bus log port XX in` zaznamená čtení. z88dk (sccz80): inline asm součet a `?:` s `&&`
  v `printf` dávaly špatné výsledky, v testech psát jednoduše.

- **2026-10-16 večer, konzole** ([docs/funkce/konzole.md](docs/funkce/konzole.md)): `common/shell` +
  `firmware/commands.c`. Výzva `DPI>` / `DPI#` (`expert`), nápověda z tabulky, `?`, Tab, historie, barvy
  (šedá 256barevná 247). Jednotný vzhled výpisů (`sh_head`, `sh_line`, detaily jen `sh_detail()`), příkaz
  skupiny samotný končí šedým `also: …`. `status` a `sd`: jmenovka, systém souborů, velikost, volné místo SD.
  `usb`: k čemu je druhý COM port. `bm` zrušeno: `ramdisk save|load|verify|stop` (běžné) a `bus in|out`
  (expert). Nové `bench [add|remove]` (fyzické karty, `DPI.INI [bench]`, klíč `other=` pro karty bez portů,
  u autora CGA-1V) a `dpi [restart]` (soubory zavře, watchdog reboot jen DPI, SAPI běží, CP/M po něm ověřené).
  Hlášky na pozadí rozepsaný řádek nerozbijí (vlastní ovladač stdio před `stdio_usb` v `common/shell.c`).
- **2026-10-16 večer, telnet a web** ([docs/funkce/web.md](docs/funkce/web.md)): shell s více terminály, telnet
  port 23, web `http://dpi/` (stránka `firmware/web/index.html`, `tools/web_embed.py`, API `/api/v1`, server
  `common/web.c`). Heslo `[web] password` v SECRET.INI, hlavička `X-DPI` proti CSRF. Po pádu Windows drží USB port v chybě
  („Device Descriptor Request Failed“): nahrávat přes Debug Probe, USB kabel znovu připojit.
  Noc: konzole webu barevně (`POST /api/v1/cmd?color=1`, převod ANSI na stránce), příkazy po jednom, `cls`/Ctrl+L;
  logo = karta DPI-1L (`SAPI_DPI-1L/docs/DPI-1L_ikona.svg`); Overview kreslí rám jako čelní panely (jako SAPIemu,
  `rackPanels` v `index.html`). Náhled stránky bez nahrání firmwaru: lokální server, který `/api` přeposílá do DPI.
  **Web je česky i anglicky (2026-10-20):** nový text na stránce přidat do slovníku `CS` v `index.html` (přesně jak
  se zobrazí; `{}` libovolná část), složené texty přes `T()`, množné číslo `plural()`; výpisy firmwaru (`.kv`,
  `.fw`, `<pre>`, konzole) se nepřekládají. Popis `docs/funkce/web.md`, „Jazyk“.
  Restart DPI za běhu SAPI dřív smazal stav emulovaných karet (8255 IDE-1 → CP/M visel); od 2026-10-17 se ho
  `common/warm.c` snaží udržet (viz níže). **Je to snaha, ne záruka: v dokumentaci vždy uvádět, že jistý je reset
  SAPI** (Martin 17. 10.).
- **2026-10-17, soubory a mDNS** ([docs/funkce/web.md](docs/funkce/web.md)): stránka Files (procházení, stažení
  přes `GET /api/v1/file`, proud kruhem 8 KB v `common/web.c`). `dpi.local` funguje: pád z 16. byl
  `LWIP_ASSERT` (chybělo `LWIP_NUM_NETIF_CLIENT_DATA`), ne zásobník. Ale mDNS má rámce do 2 KB (první měření
  jádra 0 3840 B ze 4 KB): jádro 1 má zásobník ve spodních 2 KB scratch X, jádro 0 6 KB; hloubku ukazuje `dpi`
  v režimu expert (`common/stackmon.c`). Opraveno: čas spojení bez znaménka zavíral stažení (a asi 1/300 dotazů),
  `SECRET.INI` šel stáhnout přes `/DPI/./SECRET.INI` (teď `clean_path` a porovnání položky adresáře).
  Pak značka „in use“ (zkouší se jen jména, která mají karty otevřená: otevřít 22 souborů drželo smyčku 46 ms)
  a nahrávání `PUT /api/v1/file` (tělo kruhem 16 KB, okno TCP až po zápisu, dočasný `~DPIUPL.TMP`). Pak
  mazání, přejmenování, nová složka a editor `DPI.INI` (záloha `DPI.BAK`). **`PICO_MALLOC_PANIC=0`:** FatFs
  `f_mkdir` chce 32 KB a čeká NULL, SDK místo toho volalo `panic("Out of memory")` a DPI stálo.
  Obsazené jméno mDNS (druhé DPI se stejným `[web] name`): DPI přejde na `dpi-2`, `dpi-3` ... (lwIP to samo
  neumí), test `tools/mdns_claim.py dpi`.
- **2026-10-17 dopoledne, linky a problémy:** `common/serline.c` (PC strana linek DSM-1 a DSP-1, `usb,telnet:N`
  obojí naráz), `lines` (kdo je na lince, DCD), telnet převádí CR LF na CR (PuTTY: `DIR` končil po první položce),
  `config_problem` + `config_tcp_port` (kolize a chyby `DPI.INI` drží firmware do dalšího startu: červený pruh na
  webu, `status`, `config`), editor `DPI.INI` kontroluje porty před uložením, „loading …“ u nadpisu webu, důvod
  startu v logu (`start (power on|restart …)`; restart Debug Probe se hlásí jako power on). VSYS přes ADC
  (`common/vsys.c`, GPIO29 sdílený s CYW43: měřit jen pod `cyw43_thread_enter`, 1× za s, prvních 20 s 5× za s;
  `dpi`, dlaždice DPI na webu, log po 25 s). Ráno 17. 10. ~12 startů DPI bez zjevné příčiny, bez USB napájení:
  podezření na podpětí ze sběrnice, ověřit podle `start (brown-out …)` a VSYS.
- **2026-10-17, stav karet přes restart DPI** (`common/warm.c`): karty předají registry (`warm_keep(tag, len,
  save, restore)`: 8255 DPP-1, IDE-1, RTC-1 přes `i8255_save/restore`; RPD-1 stopy hlav, výběr, čítače; adresa
  RAM disku; RTC 72421 řídicí registry a posun; DSM-1 UART; DSP-1 8251 mode/command), hlavní
  smyčka je 10× za s kopíruje do `__uninitialized_ram` s CRC, start je vrátí kartě se stejným tagem (jméno a
  port). **Při změně toho, co karta předává, zvýšit `WARM_VERSION`.** Nahrání přes picotool (BOOTSEL) RAM
  přepíše: `load.py` posílá napřed `dpi keep` (flush + `/DPI/WARM.BIN`), start bere RAM, jinak soubor, a soubor maže. Test: scratchpad `warm_test.py` (CP/M
  přes telnet, DIR před a po `dpi restart` nebo `--flash`).
- **2026-10-17 poledne, SD do PC:** „Vysunout“ ve Windows zablokuje celé USB DPI (kód 47, COM14 i COM18 pryč, další
  půjčení hned skončí); restart DPI ani nové připojení z DPI nepomůže, jen kabel. Web, `DPI.COM` i dokumentace
  teď říkají vracet tlačítkem / `sd sapi`. Pojistka: vrácení do 3 s po zápisu z PC odpoví busy. `DPI.COM` nově
  přeložený (z88dk), poslaný XMODEMem na A: (`dpi.com` je v `.gitignore`).
- **2026-10-17, vypínání karet:** `enable=0` v sekci karty kontroluje jedno místo (`common/cards.c`, tabulka
  `card_list`: jméno, sekce, zkratka, klíč a výchozí port); vypnutá karta se nespustí, `cards_off*()` ji dají webu
  (`status` → `off`) a `cards`. `card on|off` zapíše `enable=1|0` (SETCONFIG). Web: zašedlý panel v rámu, tlačítka
  na Cards, dialog s restartem DPI. Náhled stránky bez hesla: scratchpad `mock.py` (falešné API).
  **`dpi restart` restartuje až 1 s po odpovědi** (`commands_poll`): restart uvnitř HTTP požadavku nechal
  prohlížeč bez odpovědi a Chrome posílal stejný POST znovu po každém naběhnutí DPI (17. 10.: tucet restartů).
- **2026-10-17 odpoledne, bod 4 (napájení SD):** Saleae na J4 (kanály 15 SCK, 14 MOSI, 13 MISO, 12 3V3, 11 VSYS;
  Martin zapojil zezadu). 3V3 při zátěži nejníž 3,24 V, VSYS 4,73 V, napájení jako příčina poruchy karty vyloučené
  (`docs/mereni.md`). Skripty ve scratchpadu: `sd_check.py` (ověření zapojení, dekódování SPI), `power_cap.py`.
  Screenshoty ze skutečného DPI přes proxy, která v odpovědích nahradí název Wi-Fi (`shotproxy.py`).
- **2026-10-17 večer, tiskárna LST:** (`common/printer.c`, `docs/funkce/tiskarna.md`): ECMON tiskne `OUT 03h` na
  fyzickou JPR-1V, DPI jen poslouchá (hook cyklů jádra 1 → kruh 1 KB → úlohy `/PRINT/LST-*.TXT`, `[printer]
  line=raw:9100` živě). Ověřeno ^P DIR: soubor a TCP shodné. `bus log port <hex>` pro libovolný port. Martinův
  `DPI.INI` má teď `[printer] port=03h, line=raw:9100` (předchozí verze v `DPI.BAK`).
- **2026-10-17 večer, RAM disk v HEXu** (`common/rdhex.c`, `docs/funkce/ramdisk_hex.md`): `GET|PUT /api/v1/ramdisk`
  (HEX, `format=bin`), tlačítka na Disks & tape, `ramdisk save|load|verify` pro emulovaný RAM disk, když sedí na
  portu fyzické (jinak jako dřív bus master). Čte a píše přes cache (`ramdisk_read/write`). Formát shodný se
  vzorem (10 093 645 B). Fyzická karta přes web ověřená týž den (Download HEX, verify 0 rozdílů). `bus log` 1 KB.
  JS stránky zkoušet před předáním: headless Chrome s `--remote-debugging-port` a `tools/web_eval.mjs` (chyba
  `const url` zastínila parametr a Download HEX hned spadl; Martin ji našel první). Výsledek úloh RAM disku:
  `last job` zeleně/červeně, toast po doběhnutí (červený zůstane), `LOG.TXT`; mezisoubor v `/ZRMD` zůstává.
  CRC32 celého přenosu webem (`web_crc32`, `X-Stream`, `/api/v1/xfer`, `"crc"` v odpovědi nahrání).
- **Screenshoty webu** pro README jsou v `docs/img/` (`web_*`). Headless Chrome dává ostré PNG
  (`chrome --headless=new --window-size=1440,900 --virtual-time-budget=6000 --screenshot=... http://IP/#files`,
  `--force-device-scale-factor=2` pro detail). Název Wi-Fi na obrázku vadit nevadí (Martin 2026-10-17, síť není
  skrytá); tajné je jen heslo, to web nikdy neukáže. Repa jsou soukromá: obrázky z druhého repa přes raw URL se
  v README nezobrazí, kopírovat.

- **2026-10-16, BomberNet na SAPI** (`docs/plan_faze2.md` nahoře): **skutečné SAPI s DPI-1L hraje proti SAPIemu
  přes `ws://api.mzpico.com/net`**. Zadání pro SAPIemu `docs/sapiemu_dpi.md` (SAPIemu 0.6.0 ho má, odpovědi na jeho
  otázky v §9). Hra v repu `..\SAPI-BomberNet`. Opravy NET: zrušené CREATE/JOIN zavře spojení, reset SAPI ukončí
  IN_PROGRESS, kód JOIN nejvýš 7 znaků, **zpráva relay jedním `tcp_write`, halda lwIP 16 KB** (dřív READY hostitele
  nedošlo), počítadla v `ngame`. **Otevřené:** SD karta dvakrát za běhu selhala (FatFs 1, CS na zemi, SPI 25 MHz):
  zotavení po chybě a 12,5 MHz; `sdput.py` od 2026-10-17 přes USB disk (`sd pc`, kopie, `sd sapi`; i SECRET.INI) nebo `--web`; v Git Bashi
  `MSYS_NO_PATHCONV=1`, jinak se cesta `/…` změní na `C:/Program Files/Git/…`.
  **2026-10-16 odpoledne:** diagnostika SD (`common/sdhealth`, `sd`, `sd probe`, `sd stress`, `tools/sd_soak.py`,
  [docs/funkce/sd.md](docs/funkce/sd.md)) a USB (`usb`, SOF hlídání, `usb reconnect`). Poruchu SD se vyvolat
  nepodařilo (zátěž, Wi-Fi, XMODEM: 0 chyb); zaseknutá karta (jen FFh) se vrátí jen vypnutím. **Další postup:
  Saleae na lišty DPI-1L, měření 3V3 při zápisu a Wi-Fi** (`docs/plan_faze2.md`, konec). Záznamy zbytku Repository
  API pro SAPIemu: `docs/sapiemu_dpi_repo.md` (opravy `8e50b5f`).
  **COM18 (druhý CDC) jednou po hodinách přestal přenášet** bez přepojení USB (DSM-1 `received` stálo, DCD
  neaktivní): pomohl restart DPI. Podezření uspání USB, úkol SOF i po `tud_resume_cb` (`docs/mereni.md`).
  Repo hry je veřejné: `github.com/mlukasek/SAPI-BomberNet`.

- **Fáze 1 (oživení) hotová**, kroky `01_hello` až `08_int`, tabulka v `docs/plan.md`. Všechny signály DPI-1L ověřené.
- **Fáze 2** (`docs/plan_faze2.md`, tabulka stavu nahoře): hotové `common/`, `09_bm_io` (bus master), `10_zrd_read`
  (záloha ZRD-1V na SD a do PC, obsah = `SAPIemu/media/zrmd-1/ba-ramdisk.bin`), `11_zrd_write` (zápis ze SD i z PC).
- Vedlejší krok `12_wifi` hotový (Wi-Fi se připojí, heslo za běhu nebo z `DPI.INI` na SD).
- **Rozbor 2026-10-15:** `docs/unicard.md` (specifikace Repository API pro DPI), `docs/unicard_mzpico.md` (srovnání),
  `docs/emulace_karet.md` (karty SAPI, propojky v BM stačí), návrh `docs/konfigurace.md` (k domluvě).
- **Rozhodnutí Martina (2026-10-15):**
  - Repository API **kompatibilní** s Unicardem NOBOMI (`..\unicard-mk3b` včetně větve `origin/net-bombernet`),
    **ne klon**: vlastní návrh pro Pico, chyby originálu nepřebírat (opravy pak do Unicardu s NOBOMIM). Porty jen
    **B0h/B1h**.
  - Chybové kódy a rozšíření **MZPico 90–9Ah, A0–A9h** převzít jako rozhraní (NET přes `api.mzpico.com`, hraní
    napříč platformami), kód MZPico ne.
  - Klient: `DPI.COM` pod CP/M (z88dk) + příkazy konzole DPI pro test bez SAPI. Jména souborů v KOI-8čs2.
  - Konfigurace v `/DPI` (`DPI.INI`, `SECRET.INI` skrytý před Repository API, `LOG.TXT`).
  - DSM-1 i přes druhý virtuální COM port (2× CDC). Propojky trvale v BM.
- **Hotovo 2026-10-15:**
  - `13a_rdy_timing`: RDY musí být v L do 320 ns po sestupu /IOR;
  - `13b_devio`: rámec portů **`common/devio`** (knihovna `dpi_devio`). PIO + řetězené DMA hledá v tabulce 256 portů,
    RDY je dole 136–160 ns po /IOR, jádro 1 odpoví do 0,66 µs, watchdog na jádru 0 odpoví FFh po 50 ms.
  - `13c_repo_core`, `13d_repo_files`: **Repository API na B0h/B1h** (`common/repo` jádro 1, `common/repo_fs` jádro 0
    s FatFs, `common/koi8`), adresáře i soubory, ověřeno ze Z80 (`z80/repotest.asm`). Testovací soubory na SD:
    `/DPITEST` (`fixture`).
  - `devio`: WAIT i v OUT pro porty s `DEVIO_WRITE_WAIT` (Martin, jako Unicard a MZPico), takt **250 MHz**
    (`dpi_clock_init`, **víc než 250 MHz Martin nechce**), lehký zámek `dpi_lock.h`. Repository API 2 čekací takty,
    jednoduché zařízení 1. Návrh, ceny a **odložená varianta fronta + `devio_hold` (commit `1f19bba`)**: `docs/devio.md`.
  - `13e`: **`DPI.COM`** pod CP/M (`cpm/dpi.c`, z88dk `zcc +cpm`), do CP/M přes XMODEM (`tools/xmodem_send.py`,
    `DOCPM10.COM` z obrazu `ZRMD/SAPI_CPM_Martin_2019-10-07.bin`, ten je teď v ZRD-1V), příkazy CP/M z PC
    `tools/cpm_run.py` (konzole na COM17: `tools/load.py --reset serial`). Návod `cpm/README.md`.
  - `14_net`: Wi-Fi s Repository API při 250 MHz (`common/wifi`, `common/ini`), **TCP/DNS 80–89h** (`common/net.c`)
    a **NET A0–A9h** (`common/netgame.c`, WebSocket na `api.mzpico.com`, druhý hráč na PC `tools/net_peer.py`).
    Specifikace a implementace `docs/net.md`. Ověřeno i proti lokální `relay.py` (TCP řádky i WebSocket).
  - `15_config`: **`common/config`**: `/DPI/DPI.INI` (výchozí se vytvoří, `[bus] [repo] [net]`), `/DPI/LOG.TXT`,
    heslo k Wi-Fi je teď v `/DPI/SECRET.INI` (přejmenováno firmwarem), GETCONFIG 92h / SETCONFIG 99h. Konzole
    `config [file|log]`. Popis `15_config/README.md`.
  - `16_usb`: **`common/usb`**: SD karta jako USB disk pro PC (`sd pc/sapi`, `DPI SDCARD [PC|SAPI]`, SDCARD B0h).
    „Vysunout“ ve Windows odpojí celé DPI z USB i s konzolí (nutné přepojit kabel), DPI si kartu vezme po 5 s ticha.
    Popis `16_usb/README.md`.
  - `17_dpp1`: **první emulovaná karta** DPP-1 s PMD32-SD (`common/i8255`, `pmd32`, `dpp1`, převod ze SAPIemu),
    obrazy v `/PMD32`. **Po nahrání firmwaru vždy resetovat i SAPI** (8255 ztratí mód).
  - `18_ide1`: IDE-1 (`common/ide_disk`, `ide1`, `cards`): B: a C: z `/IDE/SAPI_HDD.IMG`, PMD32-SD na DPP-1 nebo
    IDE-1. `DPI.INI`: `[card.dpp]`, `[card.ide]`, `[pmd32]`. Popis `18_ide1/README.md`.
  - `19_dsm1` (19a): DSM-1 / DSM-1V (`common/dsm1`, `tcpser`), PC strana na **COM18** (druhý CDC) nebo telnet
    `192.168.1.184:2323`. Na pracovišti 18h/1Ch (fyzická DSM-1V je na 10h/14h). Test `work/dsmtest/dsmt.c`.
  - `19_dsm1` (19b): kazeta DSM-1 (`common/tape`, `.DTP`, `/TAPE`), převod `tools/tape.py`, test `work/tapetest`.
    MIKOS otestovat, až Martin vyndá DSM-1V (pak `[card.dsm] base=10h`).
  - `20_ramdisk`: ZRD-1V / ZRMD-1 (`common/ramdisk`, cache 48 × 4 KB, předčítání), na pracovišti 68h, obraz
    `/RAMDISK/RD68.BIN`. Test `work/zrdtest/zrdt.c`. Konzole `zrd`, `loop`. **`stats` zastaví hlavní smyčku na 1 s.**
  - `21_rtc`: RTC 72421 ze ZRMD-1 na 70h (`common/rtc72421`), systémový čas (`common/systime`, AON timer v UTC,
    `[time] tz`) z NTP (`common/ntp`, knihovna `dpi_ntp`, SNTP v `lwipopts.h` kroku). Konzole `time [set|sync|rtc]`.
    Test `work/rtctest/rtct.c`, `RTC421.COM` z `SAPIemu/media/pmd32sd/b_rtc_zdp_zrmd.8sd`.
    Wi-Fi se připojuje znovu samo (3× po 2 s, pak po minutě; pokus blokuje jádro 0 až 41 ms, watchdog `devio`
    to nespustí); test `wifi drop <s>`.
- **2026-10-15 sloučeno:** jediný firmware ve `firmware/` (verze 0.2, z `21_rtc`). Kroky 01–21 jen pod git tagem
  `kroky-01-21` a lokálně v `archiv/kroky/` (v `.gitignore`, na GitHub ne). README kroků přesunuté do
  `docs/funkce/` (devio, repository, sit, konfigurace, usb) a `docs/karty/` (dpp1, ide1, dsm1, ramdisk, rtc), testy
  pro Z80 do `tests/z80/` (dřív `work/*test`). README.md je klasické GitHub README (Martin: o učení tam nic).
- **2026-10-15 RPD-1** (`common/rpd1`, `docs/karty/rpd1.md`): řadič 8" disket bez DMA, obrazy `.8SD` v `/PMD32`,
  ECMON volba 1 (`tools/load.py --reset serial --boot 1`, zpět `--boot 3`). Ověřeno čtení i zápis. Na SD pracovní
  obraz `/PMD32/RPDTEST.8SD` (kopie `b_sluzebniCPM.8sd`).
- **2026-10-15 RTC-1 a DSP-1** (`common/rtc1`, `common/dsp1`, `docs/karty/rtc1.md`, `dsp1.md`): `RTCZ.COM` a XMODEM
  programy J. Bíby ověřené, `tools/xmodem_tcp.py`. Pracovní data (disk A:, obrazy na SD)
  smím při testech přepsat, Martin: „jen si řekni, obnovím to“. Vždy říct, co se změnilo.
- **2026-10-15 bus master v hlavním firmwaru** (`common/zrdhw`, `docs/funkce/zrd_bm.md`): `zrdsave`/`zrdload`/
  `zrdverify` `.bin` i `.hex` (04 po 64 KB), `zrddump`/`zrdput` pro `tools/zrd.py`, `bmin`/`bmout` (load.py je
  zase používá na DCD). `devio` půjčuje D0–D7 přes slabé funkce `bm_bus_taken`/`bm_bus_giving_back`.
  Záloha disku A: na SD `/ZRMD/DPIBM.BIN` a `.HEX` (2026-10-15).
- **2026-10-15 kolize portů:** `[bench]` v `DPI.INI` (na pracovišti JPR-1V 00-02, DSM-1V 10-17, ZRD-1V 60-63,
  RAM-1V 63 zápis), kontrola v `devio_map` (`devio_card`/`cards_port_check`), konzole `ports`. Porty v `[bench]`
  vždy hex. **Nová karta: v `cards_init` přes `card("jméno", init)`, ať se kontroluje.**
- **2026-10-15 večer, Martin u SAPI:** DSM-1V i ZRD-1V jsou venku, přibyly CGA-1V a MPH-1V. Na 10h emulovaná DSM-1
  (konzole COM18: nástroje s `--com COM18` / `--port COM18`), na 60h emulovaná ZRD-1V (`/RAMDISK/RD68.BIN` = Bad
  Apple, `RD60.BIN` = záloha disku A:). Bad Apple z emulace plynule, hudba sedí. `[bench] ports=JPR-1V:00-02,
  MPH-1V:50-57`, `write=RAM-1V:63`. Po krátkém vypnutí ECMON zavádí smetí z 003Bh: `load.py --boot 3` (nebo 1).
  BDOS 2.2 maskuje příkazový řádek na 7 bitů: **hotovo** hledání bez diakritiky (`look_up`, jen ASCII jména) a texty
  chyb v `DPI.COM`. Opraveno: zaseknutí jádra 1 v `ramdisk.c slot_of` po chybě SD; druhý CDC (COM18) mrtvý po
  připojení USB k běžícímu DPI (SOF znovu v `usb_poll`). Ověřeno přepojením USB: COM18 jede dál.
  Emulovaný A: je teď `/RAMDISK/RD60.BIN` (kopie disku A:, s novým `DPI.COM`). Zásah Debug Probe (halt) může
  nechat USB mrtvé: pak USB odpojit, SAPI vypnout, zapnout, zapojit.
- **Další** (pořadí v `docs/plan_faze2.md`): `[bench]`, `[bus] dram`, karty na skutečných adresách, bus master
  v hlavním firmwaru. z88dk: **`E:\SAPI_GIT\Tools\z88dk-nightly`** (od 2026-10-25; staré `Tools\z88dk` 2.4 mělo
  chyby a je smazané).
- **Vyřešeno:** „zatuhnutí“ nad portem 11h po resetu = konzole CP/M na DSM-1V, když je COM17 otevřený (DCD).
  Skripty musí COM17 zavřít před resetem SAPI. COM17 na asi 4 s otevře i neznámý program na PC, když se Pico
  znovu připojí k USB (ovladač serenum, po nahrání firmwaru). Nahrávat proto přes `tools/load.py`
  (`--reset and|serial` počká na neaktivní DCD, nebo konzoli CP/M schválně dá na COM17).
- Chyba snifferu v `common/io_cycle.pio` (část čtení se počítala jako zápisy) **opravena** 2026-10-15, `bmtest` prošel.
- DRAM (RAM-1, RAM-1Z) potřebuje omezený WAIT: nastavení `dram` (návrh v `docs/unicard.md` §1).
- **Bezpečnost:** Repository API zpřístupní SAPI celou SD. Hesla proto patří do `/DPI/SECRET.INI`, který Repository
  API nepřečte, nevypíše, nepřejmenuje ani nesmaže (`docs/konfigurace.md`). Hlídat od prvního kroku s Repository API.

## Kde co je

- `firmware/`: jediný firmware, CMake projekt `dpi` (Pico SDK 2.3.1, `PICO_BOARD pico2_w`), výstup
  `firmware/build/dpi.elf`. Verze (0.5.3 od 2026-10-28, vydaná týž večer; 0.5.2 od 2026-10-27 večer, vydaná; 0.5.1 od 2026-10-26 večer; 0.5.0 od 2026-10-25 večer; 0.4.3 od 2026-10-24 večer, 0.4.2 od 2026-10-22 večer, 0.4.1 od 2026-10-22, 0.4.0 od 2026-10-20, 0.3.0 od 2026-10-18) v `firmware/CMakeLists.txt` (`DPI_VERSION`) a `common/repo.h`
  (`DPI_VERSION_MAJOR/MINOR/PATCH`, text `DPI_VERSION_TEXT` pro REV, konzoli a web; REVD nese jen major a minor).
  Historie verzí v `docs/historie.md` (Verze), v README jen řádek Stav (README rozdělené 2026-12-05: `docs/funkce.md`,
  `docs/prvni-spusteni.md`, `docs/stavba.md`, `docs/historie.md`).
  `.vscode/` pro rozšíření Pico. Moduly v `common/` (knihovny CMake v `common/CMakeLists.txt`):
  - `dpi_common`: `dpi_bus` (piny, `dpi_bus_sapi_running()`, monitor /RES, takt 250 MHz), `sniffer`, `shell` (konzole),
    `bm` (bus master), `zrd` (ZRD-1V);
  - `dpi_devio`: rámec portů `devio` (PIO + DMA tabulka, jádro 1), `dpi_lock.h`;
  - `dpi_repo`: Repository API `repo` (jádro 1); `dpi_repo_fs`: `repo_fs` (FatFs na jádru 0), `koi8`;
  - `dpi_net`: `ini`, `wifi`, `net` (TCP/DNS 80–89h), `netgame` (NET A0–A9h), `config` (`/DPI/DPI.INI`);
  - `dpi_usb`: `usb` (konzole + SD karta jako USB disk + reset, vlastní `usb/tusb_config.h`);
  - `dpi_cards`: emulované karty, `i8255`, `pmd32`, `dpp1`, `ide_disk`, `ide1`, `dsm1`, `tcpser`, `tape`, `ramdisk`,
    `systime`, `rtc72421`, `rpd1`, `rtc1`, `dsp1`, `zrdhw`, `cards`; `dpi_ntp`: `ntp`.
  Nové funkce přímo do `firmware/` a `common/` (žádné nové složky kroků), popis do `docs/funkce/` nebo
  `docs/karty/`, testy pro Z80 do `tests/z80/`. Staré kroky: `archiv/kroky/` (lokálně) nebo tag `kroky-01-21`.
  Archivní kroky se na místě nepřeloží (`../common` ukazuje jinam): `git worktree add ../dpi-kroky kroky-01-21`.
- `lib/no-OS-FatFS`: git submodul (microSD, FatFs). Po klonování `git submodule update --init`.
- `z80/`: testovací ROM (pasmo, `z80/README.md`). `tests/z80/`: testy pro CP/M (z88dk). `tools/`: skripty na PC.
- `docs/`: rejstřík `docs/README.md`, `funkce/`, `karty/`, `plan.md` (fáze 1), `plan_faze2.md`, `mereni.md`, `casovani.md`, `pracoviste.md`, `porty.md` (mapa portů
  všech karet SAPI-1), `unicard.md`, `unicard_mzpico.md`, `devio.md`, `net.md`, `emulace_karet.md`, `konfigurace.md`.
- `cpm/`: `DPI.COM` (z88dk) a návod, jak programy dostat do CP/M.
- Nástroje mimo repo: `E:\SAPI_GIT\Tools` (pasmo, z88dk-nightly, debugprobe). Reference: `..\unicard-mk3b` (originál
  Unicardu, větev `origin/net-bombernet`), `..\MZPico-firmware`, `..\BomberNet` (relay a spec NET), `..\SAPIemu`.
- Hardware a pravidla pro firmware: `..\SAPI_DPI-1L\docs\navrh.md`. **DPI-1** (plná karta, `..\SAPI_DPI-1`):
  rozdíly, rizika a postup v `docs/dpi1.md` (deska se volí při překladu `DPI_BOARD`, při startu kontrola desky). Emulátor: `..\SAPIemu` (dokumentace, modely karet),
  spouštět jen release `..\SAPIemu-release\` (alpha 0.5.0).

## Překlad, nahrání, testy

Nástroje jsou v `~/.pico-sdk` (nejsou v PATH). Git Bash, ve složce `firmware/`:

```sh
P=~/.pico-sdk
export PATH="$P/cmake/v4.3.4/bin:$P/ninja/v1.13.2:$P/toolchain/15_2_Rel1/bin:$PATH"
cmake -S . -B build -G Ninja && cmake --build build
~/.pico-sdk/picotool/2.3.1/picotool/picotool.exe load -x build/dpi.elf --ser A2B45BF3FCC5DE2A -f
```

- `--ser`: na USB je i PicoROM (RP2040), bez něj picotool odmítne. Volby výběru zařízení až za jménem souboru.
- Soubory pro vydání: každý překlad udělá i `build/SAPI_DPI-1L_v<verze>.uf2` a `.elf` (DPI-1:
  `build-dpi1/SAPI_DPI-1_v…`), `firmware/release_name.cmake`. Čisté jméno jen na tagu `v<verze>` bez změn, jinak s commitem
  a `-dirty`. Postup vydání: zvýšit `DPI_VERSION` (`firmware/CMakeLists.txt`), `common/repo.h` a `DPI_COM_VERSION`
  (`cpm/dpi.c`, pak zcc), commit, tag `v<verze>`, přeložit obě desky a `python tools/release.py <verze>` (kontrola verzí,
  `work/release/v<verze>/`: `.uf2` obou desek, `SAPI_DPI_partitions.uf2`, `.COM` s `.HEX`, `SHA256SUMS.txt`, vzorová
  karta jen s `--demo`). Jméno `.uf2` bez commitu = správný překlad.
  Když Pico zamrzne (lockup), nahrát přes Debug Probe: `openocd -s scripts -f interface/cmsis-dap.cfg
  -f target/rp2350.cfg -c "adapter speed 5000" -c "program x.elf verify reset exit"` (`~/.pico-sdk/openocd/0.12.0+dev`).
- **Karta s tabulkou oddílů** (DPI-1 rev 1.2 č. 1 od 2026-12-04, `firmware/partitions.json`): přes Debug Probe
  **jen `python tools/probe_load.py dpi1`** (napřed `dpi keep`, firmware do oddílu A). `program x.elf` by psal od
  10000000h přes tabulku oddílů. Po síti: `dpi update` / web / MCP `firmware_update` (`docs/funkce/aktualizace.md`).
  Převod karty: `tools/probe_load.py … --pt` (jednou).
- Konzole Pico je COM14: `python tools/dpi_console.py "cmd1" "cmd2"` (Tera Term na COM14 nesmí být připojený).
  Od 2026-10-16 výzva `DPI>` / `DPI#`, vývojářské příkazy jen po `expert` (`dpi_console.py` ho posílá sám),
  stará jména jako skryté aliasy, tabulka příkazů ve `firmware/commands.c` ([docs/funkce/konzole.md](docs/funkce/konzole.md)).
  Nový příkaz = řádek v `cmds[]`. Výpisy přes `sh_head`/`sh_line` (název, pod ním „popisek hodnota“), registry
  a čítače jen při `sh_detail()` (režim expert). **Ne `printf`**: web dostává výpisy jako JSON jen z `sh_line`.
- Hledání zaseknutí bez zastavení jádra: DWT PCSR `0xE000101C` přes openocd `mdw` za běhu, `addr2line`;
  `0xFFFFFFFF` = jádro stojí (bkpt po HardFault). Postup v [docs/funkce/web.md](docs/funkce/web.md).
 Na Picu nepoužívat `fwrite` na stdout (zůstane v bufferu newlibu), jen `printf`.
  Dlouhé příkazy spouštět s `--timeout` a raději v pozadí. Pozor: když Pico zamrzne s otevřeným COM14, Windows
  port odmítá (chyba 31) až do odpojení USB.
- PicoROM, ECMON, kanály Saleae, COM porty: `docs/pracoviste.md`. **Do PicoROM jen přes `tools/rom.py`** (nejdřív
  nahraje, pak reset přes /RTL), **po testech `python tools/rom.py ecmon`**. ECMON v menu (01h asi 60 000/s): volba 3 přes COM17.
  Saleae: `tools/logic_capture.py` (Logic 2 musí běžet, automation port 10430), rozbory `tools/*_timing.py`.
- Po nahrání firmwaru s `zrd` dát `rtl`, aby Pico vidělo nastavení 61h–63h při bootu CP/M. **Ale přes `tools/load.py
  --reset and`, ne hned:** po připojení Pico k USB ovladač serenum na asi 4 s aktivuje DTR na COM17. DCD je pak aktivní a ECMON po
  resetu spustí konzoli CP/M na COM17 místo AND-1V (`docs/mereni.md`).
- Nahrání a reset SAPI: `python tools/load.py firmware --reset and|serial`. Import projektu přes rozšíření Pico
  padá na ne-ASCII znacích v `CMakeLists.txt` (blok „DO NOT EDIT“ nechat beze změny).

## Pasti (ověřené)

- GDB z 15_2_Rel1 občas odpoví až po 3–10 s, Cortex-Debug to po 5 s vzdá: `launch.json` má GDB ze 14_2_Rel1.
- Pico má RP2350 **A2** (DPI-1L i DPI-1 rev 1.2 č. 1): erratum E9, nepoužívat interní pull-down; E10 (UF2 s blokem
  `absolute`) ověřená přes BOOTSEL na DPI-1 2026-12-04.
- **/RES při vypnutém SAPI plave a čte 1**, při vypínání zakmitá. „SAPI běží“ jen přes `dpi_bus_sapi_running()`
  (/RES, pull-upy 1k na GP19 nebo RDY, strobe, ustálení 200 ms, přerušení na sestupnou hranu /RES).
- SDK má jednu obsluhu přerušení GPIO na jádro: v `common/` ji vlastní monitor /RES, ostatní přes `dpi_bus_set_res_listener()`.
- Časově kritický kód (bus master) z RAM (`__not_in_flash_func`), bez volání funkcí z flash, s vypnutými přerušeními.
- `devio`: obsluhy portů běží na jádru 1. Musí být krátké, z RAM, bez printf, SD a USB. `devio` si bere D0–D7 a RDY
  do PIO, s bus masterem (`bm`) zatím běžet nemůže. FIFO automatu se nesmí spojit (`JOIN_RX`), když ARM potřebuje TX
  (nastavení Y): `pull` by čekal navždy (13a).
- **Zásobník jádra 0 má jen 2 KB a pod ním leží zásobník jádra 1.** Velké buffery (cesty 512 B…) dávat statické,
  ne na zásobník (13d: přetečení shodilo jádro 1 do HardFault). Diagnostika: OpenOCD `targets rp2350.cm1`, `halt`,
  `reg pc`, `mdw <sp> 16`, adresy přes `arm-none-eabi-addr2line`.
- Časy v `uint32_t` (`time_us_32`) porovnávat jen rozdílem od uloženého začátku. Žádné triky jako `since = now | 1`
  (13b: falešné zásahy watchdogu).
- **Uložený čas „v budoucnosti“ (konec znaku, termín) po 2^31 µs = 35,8 min zestárne a znaménkový rozdíl ho ukáže
  zase jako budoucnost.** Taková hodnota musí mít horní mez (např. nejvýš jeden znak dopředu), jinak se čeká až na
  přetečení `time_us_32` (DSM-1/DSP-1 2026-10-17: klávesa z PC čekala až 36 min, `mereni.md`).
- Sniffer vidí i vlastní cykly bus mastera: před `bm_end()` `sniffer_flush()`.
- Port 63h je i MAP registr RAM-1V: zapisovat vždy s MAP bity, které tam nechal Z80 (neznámé = 00).
- PIO port s FIFO: když je FIFO prázdná, vystavit poslední hodnotu (ARM nestíhá doplňovat při výpisu přes USB).
- Na PC: `pyserial` `s.read(n)` blokuje celý timeout portu, na „čekání na ticho“ používat `in_waiting`.
  Souvislý proud výpisu přes USB stdio občas ztratí znaky: přenos po úsecích s kontrolním součtem a opakováním.
- **Zámek `dpi_lock` (2026-10-20, `common/dpi_lock.h`):** test and test-and-set, v přerušení jen `dpi_trylock`.
  Točení přímo na test-and-set (STREXB jádra 1) rušilo výhradní rezervaci jádra 0: livelock po 35 min nočního
  testu (tick PMD32 nad hlavní smyčkou se zámkem DPP-1), nalezeno přes Debug Probe (SWD, `openocd`, `gdb`).
- **`bench test` (2026-10-20, `firmware/benchtest.c`, `docs/funkce/benchtest.md`, jen DPI-1):** skutečný test karet
  z `[bench]`, Z80 v `DI; HALT` (NMI) mezi relacemi, otázky `bench yes/no` (konzole, web Rack, MCP), ZRMD-1 přes
  úlohy `zrdhw` (záloha `/ZRMD/BTEST.BIN`), na konci reset SAPI. **Ověřeno 2026-10-20 s Martinem na všech kartách**
  (obrazec AND-1V s čísly po obvodu, monoskop CGA-1V, melodie MPH-1V podle něj); zbývá tlačítko K4 joysticku.
  Paměti: 4 průchody, **March C-** dvakrát a totéž **na Z80** (`tests/z80/memz80.asm` → `firmware/memz80.h`,
  `tools/gen_memz80.py`; program na 8000h/0100h mimo testovaný rozsah, výsledek v bloku na +2).
  Otázky s akcí čekají 60 s (přes chat 20 s nestačilo). DSM-1V kanál A smyčku přes PC: COM17 vrací, co přijme.
- **DPI-1 rychlá cesta jádra 1 (2026-10-21, `docs/devio.md`):** čekání na naše porty určuje počet instrukcí
  jádra 1, ne přístupy (PIO, DMA, SRAM 0–2 takty, zámek ~10). `dpi1_bus_poll`/`dpi1_bus_answer` mají krátkou cestu
  pro běžný případ, vzácné věci jsou v `__noinline` `poll_slow`, `poll_idle`, `poll_write`, `answer_slow`.
  Do rychlé cesty nepřidávat statistiky ani volání. **`DEVIO_WRITE_ORDER`** (jen porty RAM disku): obsluha zápisu až
  po odpovědi; nepoužívat, když obsluha mění něco, co Z80 vidí jinudy než přes naše porty. Měřit čítačem `dpi_cyc()`.
- **RAM disk a SD (2026-10-20):** blok jde na SD **jen z kopie** (`bounce` z poolu). Ovladač SD počítá CRC16 během
  DMA z téhož bufferu; zápis Z80 do stránky cache mezitím = karta blok odmítne („Block Write not accepted“, token
  EBh), 60/h při Prince of Persia. Platí pro každý buffer, do kterého píše jádro 1. Změněný blok na SD
  `write_delay_ms` (4 s) po **první** změně, `f_sync` jednou za prodlevu; `sd` ukáže zapsané sektory
  (`/DPI/SDWEAR.TXT`, `-Wl,--wrap=disk_write`). Cache vyhazuje napřed nezměněný blok z nejstarší čtvrtiny
  (`ramdisk evict clean N|lru`; měřeno `tests/z80/zrdload.asm` na emulované ZRD-1V 64h, plán bod 8).
- **Paměť SAPI na webu (2026-10-20, `firmware/memweb.c`, `docs/funkce/sapimem.md`, jen DPI-1):** `/api/v1/mem`,
  stránka Memory (výpis s KOI-8, zápis, stažení, nahrání a start), karta Screen (AND-1V fontem karty z
  `tools/gen_and1v_font.py`, CGA-1V s paletou volbou: Bt476 nejde číst, /RD nezapojen; CONFIG a COLMASK ze SRAM
  pod registry). Do PIO se kvůli odposlechu registrů nesahá (Martin: `devio1` zůstává, jak je).
- **Lehký debugger, etapa 1 (2026-10-20, `firmware/debug.c`, `docs/funkce/debug.md`, jen DPI-1):** NMI do obsluhy
  v půjčené RAM 0066h–00D1h (`tests/z80/dbgstub.asm` → `firmware/dbgstub.h` přes `tools/gen_dbgstub.py`; obsah
  se odloží, výpis paměti ho během zastavení ukazuje z kopie), registry, `debug set`, pokračování RETN. Web Debug
  s disassemblerem `z80dis()` (Zilog / Intel 8080, test `node tests/web/z80dis_test.js`), `/api/v1/debug`, MCP
  `debug`. Při zastavení odmítnou `bus nmi/go/run` a `bench test`.
- **Debugger etapa 2 (2026-10-20):** body přerušení RST 30h (na 0030h–0037h `LD (0036h),SP; JR $`, `debug_poll`
  čte 0036h každých 10 ms a zastaví NMI; PC = slovo na zásobníku − 1), krok = dočasný bod na místě, kam instrukce
  jde (`firmware/z80next.c`, podmínky z příznaků; host test `tests/host/z80next_test.c` MSVC), pokračování z bodu
  přes krok. Reset SAPI: bajty debuggeru zpět až 300 ms po běhu SAPI (při resetu zápis neprošel). Vše ověřeno na
  `tests/z80/dbgstep.asm` přes MCP a na CP/M přes web.
  Zkoušení: `dbgstep.asm` přeložit pasmem, `bus poke 9000 …` (39 B) a `bus go 9000` (CP/M tím skončí, potom
  reboot SAPI do CP/M). Nové akce nástroje MCP `debug` vidí Claude Code až po svém restartu. Host test na PC:
  `cmd /c "\"C:\Program Files\Microsoft Visual Studio\18\Professional\VC\Auxiliary\Build\vcvars64.bat\" && cl /nologo
  /I firmware tests\host\z80next_test.c firmware\z80next.c"` ve složce scratchpadu, exe spouštět plnou cestou
  (z PowerShellu `Set-Location` pro `cmd /c` neplatí). Psaní do CP/M na COM17: po znacích s ~50 ms mezerou.
- **Debugger etapa 3 (2026-10-23):** podmíněné body (`cond_t` v `bp_t`, `parse_cond`, `bp_stops`; `after_stop` vrací
  STOP_REAL / SKIP / INTERNAL a SKIP znamená hned `debug_go`), `every n` s počtem splnění, F_RUN body pro krok
  uživatele a `debug to` (padají jen při skutečném zastavení), `over` na skoku zpět s druhou cestou = celá smyčka.
  **Obsluha NMI odolná proti druhému NMI:** `halt()` drží /INT1 dole (`dpi_bus_nmi_hold`) až do STATE = 1, pak
  zapíše RETN na 0066h a /INT1 pustí; proměnné obsluhy o 2 B níž (00B4h–00B8h, mezera 00BAh–00BBh), `resume()`
  zapíše EI/NOP na EIOP podle IFF2. Zkoušení bez resetu SAPI: `tests/z80/dbgcond.asm` jako `DBGCOND.COM` pod CP/M
  (`bus run`), zpět `debug set PC 0000` + `debug go`. Pozor: `bus nmi` je při zastavení odmítnuté, test vnořeného
  NMI chtěl dočasný příkaz.
- **`bus run` proti dvojitému NMI (2026-10-23, `sapimem_cpm_start`):** můstek pod CCP 46 B (`SAPIMEM_CPM_STUB`) s HERE/GO,
  DPI drží /INT1 do HERE, RETN na 0066h, pustí /INT1, za 200 µs GO; přerušení CCP z `LD A,I` (EI podle P/V). `bus go`
  a `bench test` zůstávají s pulsem (`docs/funkce/sapimem.md`). Při zastavení debuggerem ukazuje `bus peek` v 0066h–00D1h
  obsluhu, bajty programu dává `/api/v1/mem`.
- **Fyzická karta na portech emulované karty (2026-10-24, `common/benchcheck.c` `emu_check`, jen DPI-1):** hned po
  rozběhnutí SAPI (`emu_pending`, i po resetu) a v `bench check` bus master s nabitou sběrnicí (00h, FFh) na bezpečné
  registry emulovaných karet. DPI-1 si při bus masteru sám neodpovídá (`dpi1_bus_lend` zastaví stavový automat),
  proto tu neplatí `bm_port_emulated`. Nález: `devio_mute` (čtení té karty pryč, zápisy zůstanou), `config_problem`
  „<karta> muted: …“, `muted` v `/api/v1/status` (vana na webu červeně); bez fyzické karty `devio_mute(…, false)`
  a `config_problem_drop`. Nic do `DPI.INI` (první verze s `enable=0` + restartem se neosvědčila).
  **Vydáno 0.4.3** (24. 10. ~22:30, `v0.4.3` s `.uf2` a `RAMTEST.COM`) po regresi DPI-1L (`docs/mereni.md`). V rámu
  DPI-1L s 0.4.3 a vzorovou kartou; DPI-1 venku s kódem před vydáním (hlásí 0.4.2), 0.4.3 nahrát při návratu.
  **~22:45 zase DPI-1 v rámu s 0.4.3** (záloha ZRMD-1 `/ZRMD/NOW_1024.BIN` i na její SD), DPI-1L venku.
  V noci /INT1 (NMI) změřené Saleae (`docs/mereni.md`, zapojení v `docs/pracoviste.md`): hrany v pořádku, špičky
  4–6 ns jen při WAIT od DPI, 100× `debug stop` bez dvojitého NMI. Noc 24./25. 10. `RAMTEST L` přes celou TPA
  s 22 pF na /CS A: 2 kola, 0 chyb. Po každé změně zapojení sond napřed ověřit kanály.
  **25. 10. odpoledne:** zásobník jádra 0 přesunut do horních 16 KB hlavní SRAM (MSPLIM, `firmware/ld/section_end.incl`,
  `docs/funkce/pamet.md`), příkaz `bus perf`; na DPI-1 nahráno (nevydáno), regrese v pořádku (`docs/mereni.md`).
  Týž den `DPI.COM` 7–8× rychlejší (bloky `INIR`/`OTIR` místo `fputc` po bajtu; `cpm/README.md`), z88dk-nightly.
  **Vydáno 0.5.0** (25. 10. ~23:40, REVD 00 05, `v0.5.0` s `.uf2`, `DPI_SD_DEMO-0.5.0.zip`, `DPI.COM`, `RAMTEST.COM`, `RDBENCH.COM`)
  po regresi DPI-1L (75 zkoušek) a ověření vypnutých karet; SAPIemu hlásí 0.5.0. V rámu DPI-1L, DPI-1 venku (obě 0.5.0). Zkoušet bez
  sahání do rámu: emulovaná RTC 72421 na 70h proti hodinám ZRMD-1 (ZRMD-1:70-7F dočasně z `[bench]`).
  **26. 10. (0.5.1, REVD 00 05, vydáno `v0.5.1` týž večer po regresi DPI-1L; obě desky 0.5.1, v rámu DPI-1L):** oprava `bus stats`/`bus cycles` (obsluha karet během měření; noc s PoP
  dostávala FFh od hlídače), den s PoP 8 h bez zaseknutí; kontrola emulovaných karet i pro RAM disk (256 čtení 60h,
  ztlumený nezapisuje data; `docs/konfigurace.md`), cena kontrol změřená (`docs/mereni.md`). ZRMD-1 v rámu.
  **26./27. 10. (po 0.5.1, nevydáno): brána při startu SAPI** (`docs/plan.md` 9f, `docs/mereni.md`): po zapnutí a
  studeném startu WAIT, /HOLD, kontrola karet a ztlumení, na DPI-1 i podpis ECMONu, pak první instrukce; po resetu bez
  držení; ztlumení přes `dpi restart` (warm); zapnutí i podle /RES ≥ 150 ms; `bus holdtest`, `dpi boot`. Rozbory a
  kontroly kódu agenty (workflow), měření Saleae s Martinem. DPI-1 ověřena a v rámu s tímto firmwarem (ZRMD-1 v rámu);
  **DPI-1L má starší zkušební firmware: nahrát, zkoušky a regrese podle plánu 9f, pak 0.5.2.** Saleae kanál 4 je na
  /RES (DPI-1: J5, DPI-1L: J3/J4). Zkušební skripty z 26./27. 10. (záznam zapnutí, regrese po etapách s počitadlem
  hlídače, `holdtest`, ztlumení přes `dpi restart`, regrese DPI-1L) jsou v `tools/hwtest/` (README tamtéž).
  **27. 10. dopoledne (Martin remote):** kontrola kódu agenty, kde jádro 0 stojí přes 50 ms při čekajícím Z80:
  latch U9 jedním pokusem (`bm_begin`, LED), čekání příkazů a webu přes `dpi_serve_ms`, zásah hlídače do logu;
  nalezené menší body v `docs/plan.md` 12.2. Dvě odpovědi hlídače ve dvou nočních regresích, potom 0 v 5
  regresích po etapách. Nahráno a ověřeno na DPI-1 (firmware z `main`).
  **27. 10. večer: zkoušky DPI-1L (plán 9f) a vydání 0.5.2** (REVD 00 05, `v0.5.2` s `.uf2`; SAPIemu hlásí 0.5.2).
  Při zkouškách nalezena chyba `off_since = now | 1u` (o 1 ms napřed, `gate_ok` se mazal po každém druhém resetu),
  opraveno i u `ok_since_us` a `busy_since`; další nálezy téže třídy (agenti) v `docs/plan.md` 12.3. Od ~20:40
  v rámu zase DPI-1 s 0.5.2 (ZRMD-1 v rámu), DPI-1L venku s 0.5.2. Při zapnutí DPI-1 jedna odpověď hlídače na
  fantomový cyklus z rampy napájení (neškodná, oprava na 0.5.3 v `docs/plan.md` 12.4).
  **27. 10. ~21–23 h: rychlost PoP (DOS build)** na skutečné a emulované sestavě (`docs/mereni.md`, skripty
  `tools/hwtest/pop/`): s emulovanou RAM-1V a ZRD-1V Z80 na 67 % (cache RAM disku jen 80–92 KB, bloky ze SD);
  nápad víc RAM pro cache v `docs/plan.md` 12.5. Kód beze změny. Pozor: `card remove` maže sekci z `DPI.INI`.
  **28. 10.: verze 0.5.3 (nevydaná, REVD 00 05; SAPIemu hlásí 0.5.3).** XMODEM s Tera Termem přes telnet: DPI pozná
  přenos (hlavička paketu, NAK od SAPI), vypne převod a do PC pouští jen protokol, konec paketu podle součtu nebo
  CRC (rozbor TCP prostředníkem `tools/hwtest/tproxy.py`, `docs/karty/dsm1.md`, `docs/mereni.md`); bez klíčů linka
  jako skutečná karta, vzorová karta a konfigurace autora na 10h `charset=utf-8`, `xmodem=1`; u DOCPM10 Send až po
  „Cekam paket #01“. Nastavení linek za běhu (`lines set`, web „Emulované karty“, panel místo K3/K2), rychlost do
  460800 (INI 921600; CP/M stihne ~1,8 KB/s). Hlídač při zapnutí a vypnutí SAPI zvlášť (12.4), opravy časových razítek
  (12.3, RTC-1 v 64 bitech). DPI-1L s 0.5.3 v rámu (`dpi1l.local`), zkoušky prošly; DPI-1 venku (0.5.3 bez opravy
  délky paketu). Vydání 0.5.3 a nová vzorová karta čekají, až se na kartu Martin podívá.
  **28. 10. večer:** DPI-1 zpět v rámu s finální 0.5.3 (`dpi1.local`); DSP-1 má stejné nastavení linek za běhu jako
  DSM-1V (`lines set` na 48h/4Ah, rychlost SA3/SA4 9600–200 Bd, web, panel; Martin DOPCP/DOCPMP tam i zpět OK), na
  DPI-1 teď zapnutá (raw 2325/2326). BomberNet 0.3.0 na A: (ZRMD-1, `bus run` + `DPI.COM GET`), v kořeni SD a v
  `/RAMDISK/RD60.BIN` (`..\SAPI-Prince-of-Persia\tools\cpmdisk.py`); záloha A: `/ZRMD/A_1028.BIN`.
  **28. 10. ~21 h:** na SD DPI-1 **vzorová karta 0.5.3** (Martin: „za mně dobrý“), původní obsah v `/_PUVODNI`
  (`docs/pracoviste.md`); web teď `dpi.local`, **MCP `dpi1` nedosáhne** (hledá `dpi1.local`), pracovat přes IP
  192.168.1.173 (`/api/v1/cmd?expert=1`). Na vzorové kartě i **BomberNet 0.3.0** (Martin: „Martin Matyáš s tím
  nebude mít problém“; D:, `/HRY`, `HRY.HEX`), **PoP dál ne** (Martin váhá). Repository API `DIR` nevypisuje skryté
  a systémové položky (`System Volume Information`, jako web a PMD32-SD; `5a4c27f`), na DPI-1 nahráno a ověřeno
  (`DPI DIR /` přes `bus run`). **~21:45 v rámu DPI-1L** s finální 0.5.3 a BomberNetem 0.3.0 na SD
  (`docs/pracoviste.md`), v kořeni její SD vzorová karta 0.5.3 s `name=dpi1l`. **~22 h vydáno 0.5.3** (`v0.5.3`:
  `.uf2` obou desek, `DPI_SD_DEMO-0.5.3.zip`, `DPI.COM`, `RAMTEST.COM`, `RDBENCH.COM`, `SHA256SUMS.txt`; plán 12.7).
- **2026-11-16 až 18:** ZRMD-1 po 2 týdnech vypnutí bez dat, obnovená z `NOW_1024B.BIN` + `DPI.COM` + BomberNet 0.3.0
  + `MPH.COM` (`/ZRMD/A_1116C.BIN`, `cpmdisk.py` na PC, `ramdisk load`; hodiny 72421 bus masterem). DPI-1L rev 1.1
  nepřijímala broadcast ani multicast (mDNS), rev 1.2 ve stejné síti ano (`mereni.md`). **DPI-1L rev 1.2 vyrobená**,
  první kus (RP2350 A2) ověřený na stole i v SAPI (úplný test funkcí, regrese CP/M, XMODEM, bus master, zapnutí
  a krátké vypnutí jako rev 1.1) a teď v rámu: 192.168.1.173, COM22/COM23 (`docs/pracoviste.md`). Na stole R2 držel
  /RES v 0 a hlídání zapnutí se spouštělo každé 3 s: **opraveno** (`res_fired` v `dpi_bus_dpi1l.c` i `dpi_bus_dpi1.c`,
  `fbf1474`, nevydáno). Rev 1.1 venku s 0.5.3 bez opravy.
- **2026-11-18 ráno:** rev 1.2 přes noc nedostupná, UniFi: připojená celou noc (7 h 31 min). **Hlídání spojení**
  (`common/wifi.c`, `docs/funkce/sit.md`): skupinové rámce a ping na bránu, nové připojení, restart jen z pingu
  a při vypnutém SAPI; `LOG.TXT` 256 KB s datem, `config log [all]`, test `wifi watch`. Ověřeno na rev 1.2, na PC
  běžel `tools/hwtest/wifi_bcast_watch.py`: 18. 11. 9:26–20:57 346 zkoušek, vše zodpovězené; noc s hlídáním zbývá.
- **2026-11-18 dopoledne: soubory po síti** (plán bod 13, Martin remote, „rozhoduj se sám“): web Files s výběrem,
  přesunem a kopií (`common/filecopy.c`, `/api/v1/copy`), prohlížeč (`/api/v1/peek`) a adresář CP/M obrazů v JS,
  pravidla cest sdílená (`common/sdguard.c`), FTP server z Unicardu mk4 (`common/ftpd.c`, `[ftp] port=21`,
  `docs/funkce/ftp.md`). Testy `tools/hwtest/webfiles_test.py` (17), `ftptest_dpi.py` (63). Nevydáno, souběh
  s CP/M neověřen (SAPI vypnuté).
- **2026-11-19:** DPI-1L rev 1.2 vypnutá (Martin zkouší DPI-1S, Debug Probe jinde). Další krok: Martinova zkouška
  webu a FTP se zapnutým SAPI, noc s hlídáním Wi-Fi, pak vydání (soubory `SAPI_DPI-1L_v<verze>.uf2`, postup výše).
  Skripty dne jsou v `tools/hwtest/` (README tam), ne ve scratchpadu.
- **2026-12-03:** `bench check` ověří i fyzickou ZRD-1V v `[bench]` (256 čtení 60h, `read_ramdisk` v
  `common/benchcheck.c`, společné s kontrolou emulovaných karet; ZRMD-1 bez rozsahu hodin taky, RMD-1 dál „nejde
  ověřit“). Ověřeno na DPI-1 rev 1.2 (Debug Probe, `tools/hwtest/rd_bench_addr.py`). Čte se jen v bráně při startu
  a na pokyn (`rd_seen` v `benchcheck.c`, v teplém stavu), kontrola sama po resetu bere poslední čtení. Brána ověřená
  `dpi restart cold`; **zbývá Martinovo skutečné vypnutí a zapnutí SAPI (večer 3. 12.)**. DPI-1 rev 1.2 se od
  3. 12. jmenuje `dpi1` (`http://dpi1.local/`, MCP `dpi1` funguje, 192.168.1.173), PMD32-SD na DPP-1 kanál 2. Týž den popisky (tooltipy)
  tlačítek na webu (`docs/funkce/web.md`), na DPI-1 nahrané. Odpoledne FTP podle Unicardu (MLSD, MLST, MFMT přes
  `--wrap=get_fattime`, MDTM v UTC, QUIT 10 s, dlouhé segmenty příkazů), obraz v použití čitelný přes kartu
  (`sdg_open_read`: FTP, web, kopie), krok FTP 4 KB a kruh 16 KB (RETR 1,0 MB/s), `ftp` měří kroky; `ftptest_dpi.py`
  81/81 a souběh s CP/M na DPI-1 (`docs/funkce/ftp.md`). Nahrání firmwaru po síti: `docs/plan.md` bod 18. Pozor
  v Git Bash: cesty `/ZRMD/...` v argumentech skriptů s `MSYS_NO_PATHCONV=1`. MCP má od 3. 12. i `write_file`,
  `ini_set`, `move`, `mkdir`, `copy` (`mcp_files_test.py` 26/26; nové nástroje vidí až nové sezení Claude Code).
  DPI-1 a DPI-1L mají stejný
  firmware (po 0.5.3, s FTP a hlídáním Wi-Fi). Vydání a public počkají na další změny ve firmwaru (Martin).
  Večer **`tools/sapisync.py`** (`docs/funkce/sapisync.md`):
  - SAPIemu podle skutečného SAPI: `config [--images] [--zrmd] [--start]`, profil rámu `tools/sapisync/rack_v.sapi`;
  - stejný program na obou: `run X.COM`, obrazovky vedle sebe, test `cpm/sstest.asm`.

  Martin chtěl jednoduše: velký návrh (testovací port, referenční výsledky, časování) odmítl. Firmware beze změny,
  `run` na železe jen DPI-1. SAPIemu pro zkoušky bez okna: `sapiemu-cli --machine <sapi> --mcp --mcp-port 8581`
  (z release), skript pak s `--emu-port 8581`.
- **2026-12-04: firmware po síti** (plán bod 18, `docs/funkce/aktualizace.md`), nevydáno, ověřeno na DPI-1.
  - **Kód:**
    - `common/flashop.c`: operace s flash za běhu SAPI (Z80 držený přes RDY, jádro 1 zaparkované), oddíly,
      potvrzení po 3 s;
    - `common/fwupdate.c`: UF2 ze SD do druhého oddílu, IMAGE_DEF nakonec s TBYB, značka desky
      `DPI-FIRMWARE;<deska>;<verze>;`;
    - konzole `dpi flash`, `dpi flash test` (expert), `dpi update`; web Update firmware; MCP `firmware_update`.
  - **Rozdělení flash:** tabulka 8 KB, A a B po 1,5 MB, data 1004 KB, 12 KB volných (E10, BT). DPI-1 převedená
    (`tools/probe_load.py --pt`).
  - **Pozor:**
    - jádro 1 z RAM celé neběží (`tools/flashref.py`);
    - dlouhý blok hlavní smyčky zasekl PMD32-SD (příčina nezjištěna);
    - `openocd program dpi.elf` na kartě s oddíly nepoužívat.
  - **Martin:** potvrdit hned po řádném startu (bez Wi-Fi), čip Wi-Fi v obrazu. Později víc sítí Wi-Fi v konfiguraci.
  - S DRAM (`[bus] dram=1`), s namapovaným oknem či RAM-1V na DPI-1, nebo s `hold` SAPI stojí celou aktualizaci;
    nový firmware pak studeným startem resetuje SAPI, po chybě se SAPI pustí a resetuje (Martin).
  - **Nouzově ze SD při startu** (Martin: hlavní cesta je web): `/DPI/UPDATE/<deska>.UF2` (jako `unicard.app`) se
    zapíše, když se liší. Děje se hned při startu DPI před kartami (`fwupdate_boot` v `main.c`), SAPI podržené.
    **Soubor poslouží jednou** (Martin 2026-12-04): když jeho firmware běží (i ruční aktualizace, i stejný firmware),
    přejmenuje se na `.OLD`, takže nic nahraného později kabelem nebo BOOTSEL nepřepíše. Nepovedený pokus → `.BAD`
    (CRC běžícího firmwaru přes DMA proti `AUTO.TXT`, 28 ms). Bez souboru start nic nekontroluje.
    `tools/probe_load.py` čekající soubor pro jistotu přejmenuje. LED DPI-1 bliká při aktualizaci 10 Hz.
- **2026-12-05: vydání 0.6.0** (první veřejné, tag `v0.6.0`, `docs/vydani-0.6.0.md`): oddíly a aktualizace po síti,
  FTP, správce souborů, víc sítí Wi-Fi a `wifi add` / `wifi forget` (jen USB konzole), WIFIINFO B1h, vzorová karta
  0.6.0 (SAPI-Term, WorldClock, JetPac, RAMTEST, ZRDBENCH, disk IDE s programy). Ověřeno na DPI-1 i DPI-1L rev 1.2.
  Repa SAPI_DPI-1, SAPI_DPI-1L a SAPI_DPI-firmware **veřejná od 2026-12-05**; `unicard-mk3b` soukromé (Martin).
  **Historie přepsaná 2026-12-05** (`git filter-repo --replace-text`, jména domácích sítí Wi-Fi pryč před zveřejněním,
  Martin): všechny commity od 2026-10-15 mají nová čísla, tagy taky. Na jiném počítači repo **znovu naklonovat**
  (nebo bez místních změn `git fetch` a `git reset --hard origin/main`), **ne `git pull`**: sloučil by starou
  historii zpět. Do dokumentů jména sítí nepsat (`DomaciSit` apod.).
  Spolupracovníci z rep vyřazení (osobní účet GitHubu nedovolí jen čtení), repa čtou jako veřejná. Večer DPI-1 zpět
  v rámu na 0.6.0: firmware z vydání po síti, SD karta na vzorovou kartu 0.6.0 (jen změny, bez `DPI.INI`
  a `SECRET.INI`), na fyzickou ZRMD-1 (A:) `DPI.COM` 0.6.0 a nové programy (`docs/mereni.md`, `sd/README.md`).
  **Firmware 0.6.1** (Martin: významná oprava): nahrání přes web bez náhodného 413 po ztraceném prvním segmentu
  (`common/web.c`, test na PC `tests/host/web_test.c`), nástroje na PC s časem na nahrání podle velikosti.
  **Vydáno 0.6.2** (2026-12-27, tag `v0.6.2`, `docs/vydani-0.6.2.md`): oko u obrazů na stránce Disky a kazeta (prohlížeč z Files, u disku adresář
  CP/M), tamtéž disk IDE (sloty B:, C: … i ve Files) a v dlaždici DPI **Zkontrolovat na GitHubu** (ptá se prohlížeč,
  odkaz na `.uf2`, pak Update firmware; přímo do DPI to kvůli CORS na release-assets nejde), `docs/mereni.md`.
  **Po 0.6.2 (2026-12-27, nevydáno, 0.6.3 až na pokyn: Martin ještě zkouší a píše článek na blog):** otazníky
  s vysvětlivkou u „UTF-8 / binary“ a „poznat XMODEM“ (`hint()` na stránce Emulované karty), oprava okna prohlížeče
  obrazu ve Firefoxu (karta UTF-8 ho poslala mimo obrazovku, je to i ve vydané 0.6.2); stránka Ladění už nevypisuje kód
  dvakrát; terminál má **Uložit PNG**; **Wi-Fi: připojená bez adresy z DHCP** se po 30 s sama odpojí a připojí (dřív
  čekala bez konce, je to i v 0.6.2; test `wifi watch nodhcp`). **Změny webu zkoušet v Chrome
  i ve Firefoxu:** `tools/web_eval.mjs`, `tools/web_eval_ff.mjs`, `tools/hwtest/web_viewer_tabs.js`. Na DPI-1 to běží.
  **SD karta v DPI-1 („DPI1R12“) má vadné místo** (2026-12-27): data se kazila uvnitř karty bez hlášení chyby, Martin ji
  má vyměnit. `/IDE/VADNY_SAPI_HDD.IMG` drží vadné místo, nemazat a na novou kartu nekopírovat. Ostatních 449 souborů
  v pořádku (`docs/mereni.md`). Ukázka MCP s debuggerem pro článek: `work/mcp_demo/` (jen na tomto PC, mimo git).
  `DPI.COM` zůstává 0.6.0 (beze změny). **Vydáno 0.6.1** (tag `v0.6.1`, `docs/vydani-0.6.1.md`; ve vydání znovu
  `DPI.COM` 0.6.0 a vzorová karta 0.6.0, `release.py` připustí starší `DPI.COM`). Na DPI-1 v rámu běží 0.6.2.
- **Testy RAM (2026-10-24):** `tools/ramx.py` + `tests/z80/ramx.asm` (přes web DPI, přepíše paměť SAPI, běh
  náhodného kódu ověřený emulátorem) a `tests/z80/RAMTEST.COM` (`tools/gen_ramtest.py`, pod CP/M bez DPI, režimy
  běžný, H, L, rozsah, tečky, past `RST 38h`, `docs/funkce/ramtest.md`). Vadu čipu RAM-1V najde jen režim L.
  Program na B: bez klávesnice SAPI: `bus run /DPITEST/DPI.COM GET /DPITEST/X.COM B:X.COM`.
- **MCP server (2026-10-20, `firmware/mcp.c`, `docs/funkce/mcp.md`):** `POST /mcp` na webu, JSON-RPC 2.0 jen
  s odpověďmi JSON (bez SSE a relace), nástroje obalují `shell_capture` a pomocné funkce `web_api.c`
  (`web_api_read/files/delete/is_view`), text se na místě převede na řetězec JSON v bufferu webu (16 KB), halda
  nic. Heslo Bearer = `[web] password`, ochrana `Content-Type: application/json`. Test na PC: MSVC s náhradními
  funkcemi (scratchpad `mcptest/`), na DPI ověřeno curl (initialize, tools/list, show, screen, log).
  **V Claude Code připojený jako `dpi1`** (2026-10-20, rozsah uživatele): v novém sezení jsou nástroje
  `mcp__dpi1__*` (show, screen, peek, console …), skripty `webcon.py`/`dpi_console.py` pak nejsou potřeba.
- **FDC-1 a MFC-1A (2026-10-19, `common/fdc.c`, `docs/karty/fdc1.md`, jen DPI-1):** 8272 + 8257 na 04h–0Fh, jádro 1
  porty, jádro 0 sektor ze SD a DMA bus masterem najednou. Pokusné obrazy v `/FDC` na SD, ECMON volba 0 (FDC8) a 2
  (MFC8; ZRMD-1 opravená: RET na 583Dh). Od 2026-10-20 odpoledne je v `DPI.INI` MFC-1A zapnutá a FDC-1 vypnutá
  (stejné porty). Na webu obě ověřené z CP/M: v ECBIF8/ECBIM8 je B: = jednotka A, C: = jednotka B.
- **Studený start (2026-10-19, `board_cold_start`, `dpi_bus_hold_wait`, `cold_reset` v `firmware/main.c`):** DPI
  zapnutá spolu se SAPI drží RDY (WAIT) od začátku `main()` přes SIO, `devio_start` předá GP18 PIO (uvolněno), pak
  jeden `sapi_reset_pulse()`. Zapnutí pozná podle značky v POWMAN scratch 0 (přežije každý reset kromě výpadku
  napájení; bity CHIP_RESET hlásí POR i po picotoolu). `dpi restart cold` to vyzkouší. Skutečné zapnutí bez USB
  (2026-10-19 večer): RDY v L za 70 ms od náběhu napájení, power-on reset SAPI trvá 289 ms, Z80 tedy nevykoná nic.
  S kabelem USB zůstává Pico napájené a studený start nenastane.
- **Zapnutí SAPI a menu ECMONu (2026-10-19 večer, `[bus] ecmon_menu`, `power_on_poll` a `ecmon_menu` v `main.c`,
  `dpi_bus_power_on_*`):** podpis ECMONu AA 55 00 na F792h přežije krátké vypnutí, volba na 003Bh ne, ECMON ji
  nekontroluje. DPI-1 po zapnutí SAPI (i na USB: strobe ožijí po 100 ms v L, RDY v L přes pad override GP18) drží
  WAIT, až SAPI běží 200 ms, pak podpis smaže bus masterem. Při studeném startu před resetem.
- **/RTL CPU v resetu nedrží** (Martin 2026-10-17, `mereni.md` 2026-10-14): sestupná hrana vybije 20 µF na JPR-1V
  a asi po 20 ms přijde jediný krátký pulz /RES; pak /RTL uvolnit (z) a nechat kondenzátor nabít (τ ≈ 200 ms,
  další reset až za ~1 s). „Reset low, něco udělat, reset z“ tedy nic nedrží: Z80 běží dál už 20 ms po hraně.
- **RAM od 2026-10-19 (`common/pool.c`, `docs/funkce/pamet.md`):** halda pevně 32 KB (vlastní `_sbrk`, FatFs
  přes `--wrap=ff_memalloc` nejvýš 4 KB), nad ní pool stránek po 4 KB až do konce RAM. Zapnutá karta si bere
  `pool_take` v `*_init` (vypnutá nic), krátká práce `pool_lend`/`pool_return`, zbytek je cache RAM disku (min.
  32 KB). **Nová velká pole nedávat do `.bss`** a do `card_list[]` zapsat `ram`. Karty s více kusy (DPP-1, IDE-1,
  DSM-1, RAM disky; `CARD_MAX` 2, sekce `[card.x.2]`) mají `init_n(section, n)`, stav v struktuře z poolu a obsluha
  na jádře 1 najde kus podle portu (`of_port`, `__force_inline`). Linker hlídá 128 KB nad statickou
  RAM (`PICO_HEAP_SIZE`). Kontrola: `mem`, `dpi` (červený řádek `heap`); mapa `python tools/memmap.py`.
  Do 2026-10-19 měla halda jen ~15 KB a když došla, FatFs vracel 17 (`FR_NOT_ENOUGH_CORE`, „SECRET.INI missing“).
- Pro Clauda: v heredocu Bash se zpětná lomítka v Pythonu kazí (cesty `..\X`), takové úpravy dělat nástrojem Edit.
  Výpisy stavů nefiltrovat grepem podle části řádku (schovalo to náběh /RES a vedlo k mylnému závěru).

## Hesla a tajné údaje

- **`E:\SAPI_GIT\secret.ini` obsahuje hesla autora (Wi-Fi). Nečíst, nevypisovat, nekopírovat do repa ani do chatu.**
  Na microSD je v `/DPI/SECRET.INI` (od kroku 15, přesunuto firmwarem z `/DPI.INI` bez čtení obsahu). Repository API
  ho skrývá. Pozor: když je karta půjčená PC (`DPI SDCARD PC`), je ve Windows vidět, obsah nečíst.
- `.gitignore` vylučuje `*secret*` a `wifi.local`. Heslo nikdy v kódu, v příkazové řádce ani ve výpisu.

## Bezpečnost sběrnice (dodržovat v každém kroku)

- Dokud krok výslovně netestuje výstup, firmware na GP0–22 nesahá nebo je nastaví jako vstupy bez pull rezistorů.
- RDY, /INT0 nebo /HOLD a /RTL jsou open-drain: OUT=0, mění se jen směr. Nikdy je nebudit do H.
- D0–D7 budit jen během vlastního /IOR (nebo /INTA) a jen když SAPI běží. Pojistka na sestupnou hranu /RES.
- **Poloha JP1/JP2 se mění (teď BM), před testem ověřit.** V INT nespouštět `hold`/bus master (stáhl by /INT0),
  v BM nespouštět `int` (stáhl by /HOLD). JP3 na ARB-1C je v AEN.
- Testovací ROM: `OUT (C),A` s B=0 (PicoROM vidí A10), kód pod 0400h, nepsat na 00h a 60h–63h; ROM používající RAM
  zapíše na 003Bh hodnotu 3 (volba ECMON). Na microSD jsou obrazy autora (`ZRMD/`), nemazat.
- ZRD-1V nese data autora: zapisovat jen po záloze (`ZRMD/ZRD000.BIN` na SD = obsah 2026-10-15), po nahrání jiného
  obrazu resetovat SAPI.
