# Vzorová SD karta DPI

Obsah microSD karty pro DPI-1 i DPI-1L: kartu vložit, SAPI zapnout a vyzkoušet hlavní funkce. Skládá ji
`python tools/make_demo_sd.py` do `sd/out/card/` a `sd/out/DPI_SD_DEMO-<verze>.zip` (zip jako příloha vydání
firmwaru). `sd/out/` není v gitu.

## Rozhodnutí (Martin, 2026-10-22)

- **ECMON pro DPP-1** (PMD32-SD na 2Ch, volba 3); ECMON pro IDE-1 je varianta C.
- **Fyzický RAM disk ZRD-1V/ZRMD-1 na 60h zůstává v rámu** (A:), **DSM-1V emuluje DPI** (fyzická ven): bez DSM na
  10h ECMON čte FFh jako znaky. Emulovaný RAM disk je varianta B.
- **Licence úplně jako SAPIemu** (`..\SAPIemu\docs\vydani\souhlasy.md`): CP/M a systémy J. Bíby s poděkováním,
  komerční programy 80. let ponechat, **bez Prince of Persia**. **BomberNet 0.3.0 od 2026-10-28 na kartě** (Martin:
  „Martin Matyáš s tím nebude mít problém“; souhlas autora i v `souhlasy.md` SAPIemu) na D:, v `HRY/` i v `HRY.HEX`.
  PoP zatím ne (Martin váhá).
- Jedna karta pro obě desky; skript a texty tady v `sd/`, binárky se skládají ze sousedních rep.

## Rozhodnutí (Martin, 2026-12-05, karta pro 0.6.0)

- **Nové programy:** SAPI-Term (`SAPITERM.COM`, terminál pro BBS přes DPI), WorldClock (`WCLOCK.COM`), JetPac
  (`JETPAC.COM`, Martin: „drobnost na minoritní platformě, je to v pohodě“) a `RAMTEST.COM` (test paměti);
  Ampér ne (rozdělaný). `RDBENCH.COM` ne (jen měření Repository API pro vývoj), místo něj `ZRDBENCH.COM`
  (rychlost RAM disku a CGA-1V pro vývojáře her, z repa PoP, zdroj teď v `tests/z80/zrdbench.asm`).
- **Nový `DPI.COM`** všude (D:, B:, `HRY.HEX`, `CPM.HEX`).
- **Hry, dema a programy i na disku IDE** `/IDE/SAPI_HDD.IMG` (B:, 128 MB obraz, C: prázdný).
- **`README.TXT` zrevidovaný:** co je zapnuté, konzole, Wi-Fi přes `wifi add`, web a FTP, aktualizace firmwaru
  (web, nouzově `/DPI/UPDATE`, poprvé BOOTSEL), krátké vypnutí u DPI-1L. `CTIMNE.TXT` v 64 sloupcích AND-1V.

## Co je na kartě

| Cesta | Co | Odkud |
|---|---|---|
| `README.TXT` | návod pro PC (UTF-8) | `sd/card/README.TXT` |
| `CTIMNE.TXT` | krátký návod pro `TYPE` na SAPI, bez diakritiky (BIOS posílá konzoli na DSM se 7 bity) | `sd/card/CTIMNE.TXT` |
| `DPI/DPI.INI` | varianta A (výše) | `sd/card/DPI/DPI.INI` |
| `DPI/SECRET.INI` | **ukázka** (od 0.6.0, Martin: snazší přepsat než zjišťovat tvar): síť `MojeSit`, heslo `MojeHeslo`, `[web] password` zakomentované; skript pustí na kartu jen tuhle ukázku | `sd/card/DPI/SECRET.INI` |
| `DPI/VARIANTY/` | B emulovaný RAM disk, C ECMON pro IDE-1, D diskety (RPD-1, na DPI-1 MFC-1A), E ZPS-4 Peřina (PicoROM), F DPI-1 s emulací RAM-1V | `DPI.INI` + změny `VARIANTS` ve skriptu |
| `PMD32/DEMO.2MB` | **nový** disk D:: `DPI.COM`, `HELLO.COM`, `CTIMNE.TXT`, hry a dema (bez Bad Apple) | skript, seznam her z `SAPIemu\tools\make_hry_disk.py` |
| `PMD32/*.2MB`, `*.8SD`, `*.sap`, `images.cfg` | disky PMD32-SD ze SAPIemu; **E: musí být 8" disk** (BIOS ECMONu má pro D: DPB 2 MB, pro E: 8"): `SLUZEB_A.8SD` (= `a_sluzebni CPM.8sd`: PIP, STAT, ED, M80 …); 8" diskety RPD-1 přejmenované na `.8SD` (Peřina, ELIS, IMA, MIKOS/D) | `SAPIemu\media\pmd32sd`, `rpd-1` |
| `RAMDISK/HRY.HEX` | RAM disk v Intel HEX (Martin: na skutečný hardware se nahrává lépe a má součty): CP/M, hry, Bad Apple!!, `DPI.COM` (systém ze `_fixMFC`, jinak `hry-a-dema.bin`); `ramdisk load` do fyzické karty nebo do emulované (`RD.BIN` vznikne prázdný) | `SAPIemu\media\zrmd-1` |
| `RAMDISK/CPM.HEX` | čistý CP/M Martin 2019 (`_fixMFC`) s `DPI.COM`, Intel HEX | totéž |
| `HRY/*.COM` | programy jako soubory (`DPI GET`, na DPI-1 `bus run`) | jako `DEMO.2MB` |
| `IDE/SAPI_HDD.IMG` | **disk IDE-1** (od 0.6.0): B: s `DPI.COM`, `HELLO.COM`, `CTIMNE.TXT`, hrami, demy a programy, C: a ostatní sloty prázdné (16 slotů po 8 MB, DPB podle `SAPIemu\docs\desky\IDE-1.md`) | skript |
| nové programy (od 0.6.0) | `SAPITERM.COM`, `WCLOCK.COM`, `JETPAC.COM`, `RAMTEST.COM`: na D:, B:, v `HRY/` a `HRY.HEX` | `..\SAPI-Term`, `..\SAPI-WorldClock`, `..\SAPI-JetPac` (`build/`), `tests/z80/RAMTEST.COM` |
| `FDC/` | Peřina 48AF, 62AF, 62ZF, prázdné diskety 8", 3,5" HD, 5,25" HD (FDC-1, MFC-1A, jen DPI-1) | `SAPIemu\media\fdc-1` |
| `SAPIMAN/` | diskety a systémy J. Bíby, knihovna (monitory v PicoROM) | `SAPIemu\media\sapiman` |
| `ROM/` | monitory pro varianty (Martin: „součástí vzorové karty mají být i potřebné ROM“): `ECMON_DPP.BIN` (A, B, D, F), `ECMON_IDE.BIN` (C), `JPR1V_EE.BIN` (EEPROM 28C64 JPR-1V: MikroBIOS 3.0 + ECMON IDE-1), `MOR62Z.BIN` (E), `MOR62ZF.BIN`, `ELIS701.BIN`, `JB_RPD/FDC/MFC.BIN` (J. Bíba) | `SAPIemu
oms` (`ROMS` ve skriptu) |
| `ZRMD/`, `PRINT/`, `RMD/`, `DPI/UPDATE/` | prázdné, zálohy a soubory vzniknou samy | |

Skript na konci kontroluje, že na kartě není `SECRET.INI`, logy, osobní zálohy ani Prince of Persia
(`NOT_ON_CARD`). Disk PMD32-SD 2 MB: SPT 64, bloky 2 KB, DSM 1019, DRM 255, adresář v blocích 0–3, OFF 0
(`SAPIemu\docs\desky\PMD32-SD.md`).

## Ověřeno (2026-10-22, DPI-1 v rámu s fyzickou ZRMD-1)

- `DEMO.2MB` jako D: (`disk mount pmd A DEMO.2MB`): `DIR D:` všech 61 položek, `TYPE D:CTIMNE.TXT`,
  `D:DPI INFO` („DPI-1 v0.4.1“), `D:HELLO`; `FLAPPY.COM` (3 extenty) a `BKP.COM` přečtené CP/M z D: a vrácené na SD
  (`DPI PUT`) shodné bajt po bajtu.
- **Celá karta naostro na DPI-1** (večer, původní obsah karty v `/_PUVODNI`): výchozí `DPI.INI` bez chyb v konfiguraci,
  karty podle něj (DSM-1V UTF-8, DPP-1 + PMD32-SD, IDE-1 s novým prázdným obrazem, Repository), Wi-Fi z `SECRET.INI`,
  web `dpi.local`; CP/M (ECMON 3) z fyzické ZRMD-1, `DIR B:` prázdný, `D:DPI GET /HRY/BOMBER.COM B:BOMBER.COM`,
  `DIR D:`, `TYPE D:CTIMNE.TXT`, `D:DPI DIR /HRY`, `D:HELLO`; `D:CASTLE` a `D:FLAPPY` kreslí na CGA-1V (stránka CGA
  plná dat).
- **E: musí být 8" disk:** s `VZOR_2M.2MB` na E: byl `DIR E:` nesmyslný (BIOS ECMONu má pro E: DPB 8"), proto
  `SLUZEB_A.8SD`; `DIR E:` a `E:STAT D:*.*` (1378 KB volných) v pořádku.
- **`HRY.HEX` ve fyzické ZRMD-1:** záloha Martinových dat `ramdisk save /ZRMD/MARTIN_1022.HEX` (15 s, CRC32
  `3AD67FE0`) a `verify` 0 rozdílů, `ramdisk load /RAMDISK/HRY.HEX` 24,6 s, `verify` 0 rozdílů; CP/M z něj naběhla,
  `DIR A:` hry, `DPI.COM`, `CTIMNE.TXT`; `BADAPPLE` se rozběhl (čte RAM disk pořád, takže `ramdisk load` zálohy za
  běhu DPI po minutě zastavila u 008000h). Po resetu SAPI a bootu záloha zpět, `verify` 0 rozdílů, `DIR A:` Martinovy
  soubory. Poučení v `README.TXT`: před nahráním zálohy reset (program, který RAM disk čte, musí stát).
- **Martin naživo (večer):** hry z D: na CGA-1V a MPH-1V z klávesnice, Bad Apple z `HRY.HEX` v ZRMD-1, „chodilo to
  všechno skvěle“; PoP (`build/ramdisk.hex` repa PoP) stejnou cestou. Pokaždé záloha `/ZRMD/MARTIN_1022.HEX`
  ověřená před nahráním a po návratu (0 rozdílů, CRC32 `3AD67FE0`).
- **Varianta D** (`D_DISKETY.INI` jako `DPI.INI`, `dpi restart`): volba 1 „B,C: RPD1; 8" SS,SD“, `DIR B:`
  (`uzivat_prog.8sd`) a `DIR C:` (`b_rtc_zdp_zrmd.8sd`); volba 2 „B,C: MFC1“, `DIR B:` (Peřina 48AF), C: prázdná,
  `E:PIP C:=D:HELLO.COM[V]` a `C:HELLO` v pořádku. Volba systému z PC: smazat podpis ECMONu (`bus poke F792 00 00 00`,
  jako DPI-1 po zapnutí), reset a číslice přes telnet; s platným podpisem ECMON zavede poslední volbu hned.
  Pak zpět varianta A (volba 3), `PRAZDNA8.IMG` na kartě zase prázdná.
- **Varianta C** (`tools/rom.py ecmon-ide` do PicoROM): „PMD32-SD on IDE-1 5Ch“, DPP-1 vypnutá; boot volba 3,
  `DIR B:`, `DIR D:`, `DIR E:`, `D:DPI INFO` v pořádku.
- **Varianta E** (`tools/rom.py perina-rpd`): „SAPI-1 ZPS4-62K“, „CPM V2.2 V/P1“, konzole na DSM-1V (telnet
  připojený při startu), `DIR A:` (MOR*, RSYS*, RTEST, SYSGEN, W*), `RTEST` „RAM DISK READY“, `SAVE 4 E:TEST.COM`,
  `DIR E:`. Peřina píše `A>` i uvnitř výpisu `DIR`, skript čekající na výzvu se tím splete. Pak `rom.py ecmon`
  a varianta A zpět.
- **Varianta B** (s Martinem: SAPI vypnout, INI přepnout a `dpi restart`, ZRMD-1 ven, zapnout; tak na 60h nikdy
  neodpovídají dva): `RD.BIN` vznikl prázdný, `ramdisk load /RAMDISK/HRY.HEX` se SAPI vypnutým 30,9 s, `verify`
  „the same“; po zapnutí CP/M z emulovaného RAM disku (hry, `DPI.COM`, `CTIMNE.TXT` na A:), `DPI INFO`, D:, E:;
  **Bad Apple** z emulovaného RAM disku: Martin „obraz a zvuk v pohodě“, Z80 čekal na disk 4× (nejdéle 5,7 ms).
- **Varianta F** (SAPI vypnout, INI, ZRMD-1 zpět, RAM-1V ven, zapnout): CP/M ze ZRMD-1 s RAM-1V v DPI, `DIR A:`,
  `D:DPI INFO`, `E:STAT D:*.*`; `RAMT` (TPA 4 vzory a díra pod CGA-1V) 0 rozdílů. Pak SAPI vypnout, varianta A,
  RAM-1V zpět.
- **Všechny varianty A–F ověřené na DPI-1.**
- **DPI-1L** (21:30, firmware z `main`): výchozí `DPI.INI` beze změny, varianty A, C, E v pořádku (D s MFC-1A a F jsou
  jen pro DPI-1, B vyžaduje vytáhnout ZRMD-1). Jedna karta pro obě desky tedy platí.
- **`/ROM`** (večer): obrazy shodné s těmi, které jely v PicoROM (`ECMON_DPP.BIN` = `ECMON_2k_Martin.bin`,
  `ECMON_IDE.BIN` = obraz ze zipu JPR-1ZI, `MOR62Z.BIN` = SAPIemu); `/ROM/ECMON_DPP.BIN` stažený z karty DPI
  a nahraný `tools/rom.py` do PicoROM: CP/M naběhla na AND-1V s klávesnicí.

## Aktualizace používané karty na novou vzorovou kartu (2026-12-05, DPI-1)

- Nahrát jen soubory, které se mezi zipy staré a nové vzorové karty změnily (porovnat obsah, ne velikost: obrazy mají
  pevnou velikost). Nikdy `DPI/DPI.INI` (sestava majitele) a `DPI/SECRET.INI` (ukázka by přepsala skutečnou Wi-Fi).
- Obrazy disků napřed porovnat po souborech CP/M s obrazem staré vzorové karty: když nesou jen její soubory, jdou
  nahradit celé, jinak soubory jen doplnit.
- Otevřený obraz web ani FTP nepřepíše (409): PMD32 `disk eject` a `disk mount`, IDE-1 `card off ide`, `dpi restart`,
  nahrání, `card on ide`, `dpi restart` (`card off/on` mění tvar `DPI.INI`: předem si ho stáhnout a pak vrátit).
- Fyzický RAM disk jen se SAPI v menu ECMONu: `ramdisk save` (záloha), soubory na PC do kopie, `ramdisk load`,
  `ramdisk verify`. Podrobně `docs/mereni.md` (2026-12-05 večer).

## Ověřeno (2026-12-05, DPI-1L, karta pro 0.6.0)

- Sestavení: 120 souborů, 199 MB, zip 17,6 MB; volné místo `HRY.HEX` 60 KB, `CPM.HEX` 2,4 MB, D: 1,2 MB, B: 7,2 MB.
- **Disk IDE** nahraný přes FTP (128 MB za 143 s; web soubor této velikosti odmítá „too large“) a dočasně jako
  disk IDE-1: `DIR B:` 48 souborů, `B:HELLO`, `B:DPI INFO` (nový `DPI.COM`, řádek Wi-Fi), `DIR C:` „No File“;
  `FLAPPY.COM` (48 KB, EX 2) a `WCLOCK.COM` přes `DPI PUT` zpět na SD shodné s originálem (doplněné 1Ah do celého
  záznamu). Pak zpět původní obraz DPI-1L.
