DPI pro SAPI-1: vzorová SD karta
================================

Karta pro DPI-1 i DPI-1L (https://github.com/mlukasek/SAPI_DPI-firmware). Obsah zkopírujte do kořene
microSD karty (FAT32), vložte ji do DPI a zapněte SAPI. Karta patří k firmwaru stejné verze.

Co je v rámu (výchozí /DPI/DPI.INI, varianta A)
-----------------------------------------------
- JPR-1V s ECMONem pro DPP-1, RAM-1V, AND-1V s klávesnicí; pro hry CGA-1V a MPH-1V.
- Fyzický RAM disk ZRD-1V nebo ZRMD-1 na 60h zůstává v rámu: z něj ECMON (volba 3) zavede CP/M jako A:.
- Kartu DSM-1V z rámu vyndejte: DPI ji emuluje (10h a 14h). Konzole CP/M je pak i na PC.

Co DPI emuluje (zapnuté ve výchozím DPI.INI):
- DPP-1 s PMD32-SD (28h): D: demo disk 2 MB s hrami a programy, E: 8" disk s PIP, STAT, ED, M80 ...
- IDE-1 (58h): B: s hrami a programy (stejné jako na D:), C: prázdný; obraz /IDE/SAPI_HDD.IMG, 128 MB.
- DSM-1V (10h, 14h): linka A je konzole CP/M i na druhém COM portu USB, přes telnet dpi.local 2323 a na webu
  (Terminal), linka B přes telnet 2324.
- Repository API (B0h): soubory SD karty z CP/M programem DPI.COM.
- Tiskárna LST: (OUT 03h na JPR-1V): úlohy do /PRINT a živě na TCP 9100.
- Síť: web, FTP, čas z internetu (NTP), síťové hry (BomberNet).
Vypnuté: emulovaný RAM disk (varianta B), hodiny 72421 na 70h, RPD-1 (varianta D).
Jiná sestava: /DPI/VARIANTY, soubor zkopírujte přes /DPI/DPI.INI (popis níže).

První start
-----------
1. Zapněte SAPI, v ECMONu zvolte 3 (CP/M). Na AND-1V je A>.
2. DIR D:  ukáže demo disk, TYPE D:CTIMNE.TXT  krátký návod přímo na SAPI, D:DPI INFO  verzi DPI a Wi-Fi.
3. Hry, dema a programy jsou na D: i na B: (hry potřebují CGA-1V a MPH-1V, joystick v K4 na MPH-1V nebo
   klávesnici):
   FLAPPY, BOMBER, JETPAC, FXS4 (hudba), BKP (textová hra, stačí AND-1V), Y1STDEMO, SNDDEMON,
   SPLAY BUBBLE.VGM (a další .VGM), RAT HUBBARD.RAD (a další .RAD), CASTLE, REMBRAN1, CGATEST, MPHTEST.
   BOMBNET: síťový BomberNet přes DPI a Wi-Fi (relay api.mzpico.com, [net] v DPI.INI), hraje se s MZ-800,
   ZX Spectrem, SAPIemu a dalšími počítači.
   SAPITERM: terminál pro internetové BBS přes DPI a Wi-Fi (ANSI na CGA-1V, nebo na AND-1V).
   WCLOCK: světové hodiny na CGA-1V, čas bere z DPI.
   RAMTEST: důkladný test paměti SAPI pod CP/M (DPI nepotřebuje), kola běží do stisku klávesy.
   ZRDBENCH: pro vývojáře her rychlost RAM disku (fyzického i emulovaného) a paměti CGA-1V v taktech Z80 na bajt
   a skutečný takt CPU; potřebuje MPH-1V (stopky) a CGA-1V, na RAM disku nic nezmění.
4. Bad Apple!! a všechny hry najednou jsou na RAM disku /RAMDISK/HRY.HEX (Intel HEX se součty, jako zálohy
   RAM disku). DPI ho nahraje do fyzické karty, nejdřív zálohu, v konzoli DPI:
       ramdisk save /ZRMD/MOJE.HEX
       ramdisk load /RAMDISK/HRY.HEX
   pak reset SAPI a volba 3; BADAPPLE spustí video. Zpět: reset SAPI a volba 3 (program, který RAM disk
   pořád čte, jako Bad Apple, musí stát, jinak DPI nahrávání zastaví), pak ramdisk load /ZRMD/MOJE.HEX,
   ramdisk verify /ZRMD/MOJE.HEX (0 differ) a reset.
   S emulovaným RAM diskem (varianta B) stejně: ramdisk load /RAMDISK/HRY.HEX a reset.

Konzole DPI
-----------
Pico připojte USB kabelem k PC a otevřete jeho první COM port v terminálu (Tera Term, PuTTY). Výzva DPI>,
nápověda help. Po připojení k Wi-Fi také telnet dpi.local a na webu stránka Console.

Wi-Fi (síť 2,4 GHz s heslem)
----------------------------
V konzoli na USB napište  wifi add . DPI do 10 s vypíše sítě v dosahu; napište číslo sítě (skrytou zadejte
jménem), pak heslo (místo znaků se ukazují hvězdičky). DPI síť uloží do /DPI/SECRET.INI a připojí se.
Další sítě přidáte stejně, wifi forget <jméno> síť smaže, wifi ukáže stav, IP adresu a uložené sítě.
Jde to jen na konzoli na USB: po síti DPI soubor SECRET.INI nikdy nezapisuje.
Když se nepřipojí: wifi scan ukáže sítě v dosahu, config log proč ("access point not found", "refused" =
špatné heslo).

Na kartě je /DPI/SECRET.INI s ukázkovou sítí MojeSit: po  wifi add  ji smažte příkazem  wifi forget MojeSit .
Ručně: v /DPI/SECRET.INI přepište MojeSit a MojeHeslo (SAPI ani web soubor neuvidí); víc sítí se zkouší
v pořadí ssid, ssid0 až ssid9:

    [wifi]
    ssid=MojeSit
    password="MojeHeslo"
    ssid2=Chalupa
    password2="heslo2"

    [web]
    password="heslo pro web"

Kartu k tomu dáte do PC čtečkou, nebo ji DPI PC půjčí jako disk: v konzoli sd pc, zpět sd sapi (ne
"Vysunout" ve Windows); na SAPI DPI SDCARD PC a DPI SDCARD SAPI; na DPI-1 dlouhý stisk tlačítka.

Web a FTP
---------
Po připojení je DPI na http://dpi.local/ (adresu ukáže konzole, D:DPI INFO a na DPI-1 krátký stisk tlačítka).
Na webu: stav, karty v rámu, soubory na SD, disky, terminál CP/M, aktualizace firmwaru, na DPI-1 paměť SAPI
a obrazovky. Soubory SD karty i přes FTP: ftp://dpi.local/ (Total Commander, FileZilla; heslo jako web).

Aktualizace firmwaru
--------------------
Na webu dlaždice DPI, tlačítko Update firmware: vyberte soubor .uf2 z vydání (SAPI_DPI-1L_v... pro DPI-1L,
SAPI_DPI-1_v... pro DPI-1 a DPI-1S). DPI ho zkontroluje, zapíše a spustí; firmware, který nenaběhne, vymění
zavaděč zpět za starý. SAPI přitom běží dál.
Nouzově bez sítě: soubor uložte na kartu jako /DPI/UPDATE/DPI-1L.UF2 (DPI-1: DPI-1.UF2); DPI ho zapíše při
startu a přejmenuje na .OLD.
Poprvé (nová karta nebo firmware 0.5.3 a starší) kabelem: SAPI vypnout, podržet BOOTSEL na Pico, připojit USB,
na disk RP2350 přetáhnout SAPI_DPI_partitions.uf2 a pak firmware .uf2.

DPI-1L a krátké vypnutí SAPI
----------------------------
Po krátkém vypnutí si ECMON v RAM pamatuje, že má bootovat sám, ale uložená volba se může rozpadnout. Zavede
pak volbu 0, 1 nebo 2 a zasekne se za "LST: CENTRONIX": tyto volby čekají na řadič disket (FDC-1, RPD-1,
MFC-1A), který sestava nemá. Pomůže stisknout 3 hned po resetu (RESET), nebo SAPI nechat vypnuté déle.
DPI-1 tomu brání sama (po zapnutí smaže podpis ECMONu), DPI-1L do paměti SAPI nevidí.

Varianty /DPI/VARIANTY
----------------------
B_RAMDISK_EMUL.INI   RAM disk emuluje DPI (/RAMDISK/RD.BIN, nahrát HRY.HEX), fyzickou ZRD-1V vyndat
C_ECMON_IDE.INI      ECMON pro IDE-1: PMD32-SD na 5Ch, DPP-1 vypnutá
D_DISKETY.INI        8" diskety: RPD-1 (ECMON volba 1), na DPI-1 i MFC-1A (volba 2)
E_ZPS4_PERINA.INI    systém ZPS-4 R. Peřiny z RPD-1 s RMD-1 (monitor MOR62Z v PicoROM nebo EPROM)
F_RAM1V_DPI1.INI     jen DPI-1: DPI emuluje i RAM-1V (kartu RAM-1V vyndat)
Po zkopírování: v konzoli dpi restart, nebo SAPI vypnout a zapnout. Když se mění karty v rámu: SAPI vypnout,
INI zkopírovat a dpi restart, karty vyměnit, SAPI zapnout (na jednom portu nesmí odpovídat dvě karty).

ROM /ROM (do PicoROM v patici JPR-1V, do EPROM 2716, nebo celá EEPROM 28C64 JPR-1V)
-------------------------------------------------------------------------------
ECMON_DPP.BIN  ECMON 2k pro DPP-1 (PMD32-SD na 2Ch): varianty A, B, D, F
ECMON_IDE.BIN  ECMON 2k pro IDE-1 (PMD32-SD na 5Ch): varianta C
JPR1V_EE.BIN   EEPROM 28C64 JPR-1V: banka 0 MikroBIOS 3.0 (L. Lasota), banka 1 ECMON pro IDE-1
MOR62Z.BIN     ZPS-4 R. Peřiny, CP/M z RPD-1 (/PMD32/PERINA62.8SD): varianta E
MOR62ZF.BIN    totéž z FDC-1 (/FDC/PERIN62F.IMG, jen DPI-1)
ELIS701.BIN    ELIS 61k, CP/M z RPD-1 (/PMD32/ELIS61K.8SD), RMD-1 jako C:
JB_RPD.BIN, JB_FDC.BIN, JB_MFC.BIN   monitory J. Bíby: CP/M z 8" diskety (/SAPIMAN) na RPD-1, FDC-1, MFC-1A
S PicoROM a PC: python tools/rom.py <obraz> (repo SAPI_DPI-firmware), pak reset SAPI.

Co je kde
---------
/DPI        DPI.INI, varianty, UPDATE (nouzová aktualizace firmwaru); LOG.TXT a další si DPI zakládá sama
/PMD32      obrazy PMD32-SD: D: jen .2MB (2 MB), E: jen .8SD (8" disketa), images.cfg
/IDE        disk IDE-1: B: s hrami a programy, C: prázdný (bez obrazu vznikne sám, prázdný)
/RAMDISK    RAM disky (4 MB) v Intel HEX: HRY.HEX (CP/M + hry a dema), CPM.HEX (čistý systém)
/HRY        hry, dema a programy jako soubory .COM (DPI GET /HRY/FLAPPY.COM, na DPI-1 i bus run /HRY/FLAPPY.COM)
/FDC        8" a 3,5" diskety pro FDC-1 a MFC-1A (jen DPI-1)
/SAPIMAN    diskety a systémy J. Bíby (monitory /ROM/JB_*.BIN v PicoROM nebo EPROM, pro pokročilé)
/ROM        monitory a EEPROM JPR-1V (výše)
/ZRMD       zálohy fyzického RAM disku (ramdisk save)
/PRINT      tiskové úlohy

Zálohy: obrazy na kartě se při práci mění. Originály jsou v zipu vydání.

Autoři a poděkování
-------------------
DPI, firmware, porty Flappy (CGA-1V), Bomberman, FXS4, Bad Apple!! a JetPac, SAPI-Term, WorldClock, RAMTEST, ZRDBENCH:
Martin Lukášek (8bity.cz).
Libor Lasota: desky "V", programy pro CGA-1V a MPH-1V (CGATEST, CASTLE, REMBRAN, MPHTEST, SPLAY, RAT, Y1STDEMO,
SNDDEMON), Flappy pro DGD-1V, BKP pro SAPI (původně R. Bořík), převody skladeb VGM.
Jiří Bíba (SAPIMAN): ECMON, BIOS a systémy CP/M, diskety; historický archiv, s poděkováním.
Petr Všijanský (sapi.cz, EC1045): archiv software SAPI-1.
Fuxoft Soundtrack IV: František Fuka a autoři skladeb. Flappy: dB-SOFT 1984. Bomberman: Hudson Soft 1983.
JetPac: Chris a Tim Stamperovi, 1983 Ultimate Play The Game (dnes Rare / Microsoft).
WorldClock: port MZ-WorldClock (demo z inzerátů na Sharp MZ-700), písmo z ROM Sharp MZ-800, mapa Natural Earth.
BomberNet: Martin Matyáš (MZPico); port pro SAPI-1 Martin Lukášek, https://github.com/mlukasek/SAPI-BomberNet.
Bad Apple!!: hudba ZUN (Team Shanghai Alice). Moduly RAD: 3eality.com. Skladby VGM: autoři her.
CP/M: Digital Research. ZPS-4: R. Peřina (1988), ELIS. Programy 80. let na disketách patří jejich autorům.
Obsah vychází z médií emulátoru SAPIemu (https://github.com/mlukasek/SAPIemu).
