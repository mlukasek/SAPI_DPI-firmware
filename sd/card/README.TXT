DPI pro SAPI-1: vzorová SD karta
================================

Karta pro DPI-1 i DPI-1L (https://github.com/mlukasek/SAPI_DPI-firmware). Obsah zkopírujte do kořene
microSD karty (FAT32), vložte ji do DPI a zapněte SAPI.

Co je v rámu (výchozí /DPI/DPI.INI, varianta A)
-----------------------------------------------
- JPR-1V s ECMONem pro DPP-1, RAM-1V, AND-1V s klávesnicí; pro hry CGA-1V a MPH-1V.
- Fyzický RAM disk ZRD-1V nebo ZRMD-1 na 60h zůstává v rámu: z něj ECMON (volba 3) zavede CP/M jako A:.
- Kartu DSM-1V z rámu vyndejte: DPI ji emuluje (10h a 14h). Konzole CP/M je pak i na PC.
- DPI emuluje: DPP-1 s PMD32-SD (D: demo disk 2 MB, E: 8" disk s PIP, STAT, ED, M80 ...),
  IDE-1 (B:, C:, obraz se vytvoří při prvním startu),
  DSM-1V, Repository API (DPI.COM), tiskárnu (LST: do /PRINT).
- Jiná sestava: /DPI/VARIANTY, soubor zkopírujte přes /DPI/DPI.INI (popis níže).

První start
-----------
1. Zapněte SAPI, v ECMONu zvolte 3 (CP/M). Na AND-1V je A>.
2. DIR D:  ukáže demo disk, TYPE D:CTIMNE.TXT  krátký návod přímo na SAPI, D:DPI INFO  verzi DPI.
3. Hry a dema na D: (potřebují CGA-1V a MPH-1V, joystick v K4 na MPH-1V nebo klávesnici):
   FLAPPY, BOMBER, FXS4 (hudba), BKP (textová hra, stačí AND-1V), Y1STDEMO, SNDDEMON,
   SPLAY BUBBLE.VGM (a další .VGM), RAT HUBBARD.RAD (a další .RAD), CASTLE, REMBRAN1, CGATEST, MPHTEST.
   BOMBNET: síťový BomberNet přes DPI a Wi-Fi (relay api.mzpico.com, [net] v DPI.INI), hraje se s MZ-800,
   ZX Spectrem, SAPIemu a dalšími počítači.
4. Bad Apple!! a všechny hry najednou jsou na RAM disku /RAMDISK/HRY.HEX (Intel HEX se součty, jako zálohy
   RAM disku). DPI ho nahraje do fyzické karty, nejdřív zálohu, v konzoli DPI:
       ramdisk save /ZRMD/MOJE.HEX
       ramdisk load /RAMDISK/HRY.HEX
   pak reset SAPI a volba 3; BADAPPLE spustí video. Zpět: reset SAPI a volba 3 (program, který RAM disk
   pořád čte, jako Bad Apple, musí stát, jinak DPI nahrávání zastaví), pak ramdisk load /ZRMD/MOJE.HEX,
   ramdisk verify /ZRMD/MOJE.HEX (0 differ) a reset.
   S emulovaným RAM diskem (varianta B) stejně: ramdisk load /RAMDISK/HRY.HEX a reset.

Wi-Fi a web
-----------
Založte na kartě soubor /DPI/SECRET.INI (je skrytý před SAPI i před webem):

    [wifi]
    ssid=JmenoSite
    password="heslo"

    [web]
    password="heslo pro web"

Po zapnutí je DPI na http://dpi.local/ (adresu ukáže i krátký stisk tlačítka na DPI-1 a konzole).
Na webu: stav, karty v rámu, soubory na SD, disky, terminál CP/M, na DPI-1 paměť SAPI a obrazovky.
Konzole DPI: USB (sériový port), telnet dpi.local, web Console. Příkaz help.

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
/DPI        DPI.INI, varianty; LOG.TXT a další si DPI zakládá sama
/PMD32      obrazy PMD32-SD: D: jen .2MB (2 MB), E: jen .8SD (8" disketa), images.cfg
/RAMDISK    RAM disky (4 MB) v Intel HEX: HRY.HEX (CP/M + hry a dema), CPM.HEX (čistý systém)
/HRY        hry a dema jako soubory .COM (DPI GET /HRY/FLAPPY.COM, na DPI-1 i bus run /HRY/FLAPPY.COM)
/FDC        8" a 3,5" diskety pro FDC-1 a MFC-1A (jen DPI-1)
/SAPIMAN    diskety a systémy J. Bíby (monitory /ROM/JB_*.BIN v PicoROM nebo EPROM, pro pokročilé)
/ROM        monitory a EEPROM JPR-1V (výše)
/IDE        disk IDE-1 (vznikne sám)
/ZRMD       zálohy fyzického RAM disku (ramdisk save)
/PRINT      tiskové úlohy

Zálohy: obrazy na kartě se při práci mění. Originály jsou v zipu vydání.

Autoři a poděkování
-------------------
DPI, firmware, porty Flappy (CGA-1V), Bomberman, FXS4 a Bad Apple!!: Martin Lukášek (8bity.cz).
Libor Lasota: programy pro CGA-1V a MPH-1V (CGATEST, CASTLE, REMBRAN, MPHTEST, SPLAY, RAT, Y1STDEMO, SNDDEMON),
Flappy pro DGD-1V, BKP pro SAPI (původně R. Bořík), převody skladeb VGM.
Jiří Bíba (SAPIMAN): ECMON, BIOS a systémy CP/M, diskety; historický archiv, s poděkováním.
Petr Všijanský (sapi.cz, EC1045): archiv software SAPI-1.
Fuxoft Soundtrack IV: František Fuka a autoři skladeb. Flappy: dB-SOFT 1984. Bomberman: Hudson Soft 1983.
BomberNet: Martin Matyáš (MZPico); port pro SAPI-1 Martin Lukášek, https://github.com/mlukasek/SAPI-BomberNet.
Bad Apple!!: hudba ZUN (Team Shanghai Alice). Moduly RAD: 3eality.com. Skladby VGM: autoři her.
CP/M: Digital Research. ZPS-4: R. Peřina (1988), ELIS. Programy 80. let na disketách patří jejich autorům.
Obsah je stejný jako média emulátoru SAPIemu (https://github.com/mlukasek/SAPIemu).
