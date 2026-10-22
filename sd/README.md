# Vzorová SD karta DPI

Obsah microSD karty pro DPI-1 i DPI-1L: kartu vložit, SAPI zapnout a vyzkoušet hlavní funkce. Skládá ji
`python tools/make_demo_sd.py` do `sd/out/card/` a `sd/out/DPI_SD_DEMO-<verze>.zip` (zip jako příloha vydání
firmwaru). `sd/out/` není v gitu.

## Rozhodnutí (Martin, 2026-10-22)

- **ECMON pro DPP-1** (PMD32-SD na 2Ch, volba 3); ECMON pro IDE-1 je varianta C.
- **Fyzický RAM disk ZRD-1V/ZRMD-1 na 60h zůstává v rámu** (A:), **DSM-1V emuluje DPI** (fyzická ven): bez DSM na
  10h ECMON čte FFh jako znaky. Emulovaný RAM disk je varianta B.
- **Licence úplně jako SAPIemu** (`..\SAPIemu\docs\vydani\souhlasy.md`): CP/M a systémy J. Bíby s poděkováním,
  komerční programy 80. let ponechat, **bez Prince of Persia**; BomberNet až se souhlasem M. Matyáše.
- Jedna karta pro obě desky; skript a texty tady v `sd/`, binárky se skládají ze sousedních rep.

## Co je na kartě

| Cesta | Co | Odkud |
|---|---|---|
| `README.TXT` | návod pro PC (UTF-8) | `sd/card/README.TXT` |
| `CTIMNE.TXT` | krátký návod pro `TYPE` na SAPI, bez diakritiky (BIOS posílá konzoli na DSM se 7 bity) | `sd/card/CTIMNE.TXT` |
| `DPI/DPI.INI` | varianta A (výše) | `sd/card/DPI/DPI.INI` |
| `DPI/VARIANTY/` | B emulovaný RAM disk, C ECMON pro IDE-1, D diskety (RPD-1, na DPI-1 MFC-1A), E ZPS-4 Peřina (PicoROM), F DPI-1 s emulací RAM-1V | `DPI.INI` + změny `VARIANTS` ve skriptu |
| `PMD32/DEMO.2MB` | **nový** disk D:: `DPI.COM`, `HELLO.COM`, `CTIMNE.TXT`, hry a dema (bez Bad Apple) | skript, seznam her z `SAPIemu\tools\make_hry_disk.py` |
| `PMD32/*.2MB`, `*.8SD`, `*.sap`, `images.cfg` | disky PMD32-SD ze SAPIemu (E: `VZOR_2M`), 8" diskety RPD-1 přejmenované na `.8SD` (Peřina, ELIS, IMA, MIKOS/D) | `SAPIemu\media\pmd32sd`, `rpd-1` |
| `RAMDISK/HRY.BIN` | RAM disk: CP/M, hry, Bad Apple!!, `DPI.COM` (systém ze `_fixMFC`, jinak `hry-a-dema.bin`) | `SAPIemu\media\zrmd-1` |
| `RAMDISK/CPM.BIN` | čistý CP/M Martin 2019 (`_fixMFC`) s `DPI.COM` | totéž |
| `HRY/*.COM` | programy jako soubory (`DPI GET`, na DPI-1 `bus run`) | jako `DEMO.2MB` |
| `FDC/` | Peřina 48AF, 62AF, 62ZF, prázdné diskety 8", 3,5" HD, 5,25" HD (FDC-1, MFC-1A, jen DPI-1) | `SAPIemu\media\fdc-1` |
| `SAPIMAN/` | diskety a systémy J. Bíby, knihovna (monitory v PicoROM) | `SAPIemu\media\sapiman` |
| `IDE/`, `ZRMD/`, `PRINT/`, `RMD/` | prázdné, obrazy a zálohy vzniknou samy | |

Skript na konci kontroluje, že na kartě není `SECRET.INI`, logy, osobní zálohy ani Prince of Persia
(`NOT_ON_CARD`). Disk PMD32-SD 2 MB: SPT 64, bloky 2 KB, DSM 1019, DRM 255, adresář v blocích 0–3, OFF 0
(`SAPIemu\docs\desky\PMD32-SD.md`).

## Ověřeno (2026-10-22, DPI-1 v rámu s fyzickou ZRMD-1)

`DEMO.2MB` jako D: (`disk mount pmd A DEMO.2MB`): `DIR D:` všech 61 položek, `TYPE D:CTIMNE.TXT`,
`D:DPI INFO` („DPI-1 v0.4.1“), `D:HELLO`; `FLAPPY.COM` (3 extenty) a `BKP.COM` přečtené CP/M z D: a vrácené na SD
(`DPI PUT`) shodné bajt po bajtu. **Zbývá:** celá karta naostro (výchozí `DPI.INI` po zapnutí, IDE obraz vznikne,
hry na CGA-1V a MPH-1V), `HRY.BIN` (emulovaný nebo `ramdisk load` do fyzické karty po záloze), varianty, DPI-1L.
