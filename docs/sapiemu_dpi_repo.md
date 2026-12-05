# Záznamy Repository API ze skutečné DPI-1L pro SAPIemu (2026-10-16)

Odpověď na zadání ze session SAPIemu („Pro session firmwaru DPI“, 2026-10-16): referenční bajty pro soubory
a adresáře, GETCONFIG/SETCONFIG, RTC, BOOT, SDCARD, TCP a DNS. Formát jako [sapiemu_dpi.md](sapiemu_dpi.md) §6:

    příkaz parametry → stav (4 bajty po STSR) | výstup (čtení B1h podle bajtu 2)

- Parametry `"text"` jsou v KOI-8čs2 a končí 00h (konzole převádí UTF-8). U surových přístupů (`rout`/`rin`) je
  každý bajt a stav po něm.
- Pořídil `tools/repo_record.py` přes konzoli DPI (COM14).
- **Commity firmwaru:**
  - A–E, G a úklid: `9b70c4f`;
  - F (TCP a DNS): `8e50b5f`, po opravách níže. A–E se oprav netýkají.
- Pracovní složka `/EMUTEST` je na konci smazaná. Sekci `[emutest]`, kterou nechal SETCONFIG, jsem z `DPI.INI`
  odstranil ručně (SETCONFIG s prázdnou hodnotou smaže jen klíč).

## Odpovědi na otázky zadání

- **RTC a NTP:** RTCSETD/RTCSETT nastavují AON timer RP2350, stejné hodiny jako NTP. NTP se zeptá do 5 s po
  připojení Wi-Fi a pak jednou za hodinu (lwIP SNTP) a čas přepíše. Pevný čas 16. 10. 2026 12:00:00 tedy vydrží
  nejdéle do další synchronizace. Tady vydržel celé nahrávání (RTCGETT na začátku E: 12:05:38).
- **Čas souborů:** FatFs `get_fattime` (no-OS-FatFS `my_rtc.c`) čte AON timer a převádí ho `localtime_r` na místní
  čas (pásmo z `[time] tz`). STAT tu ukazuje datum 5D50h = 16. 10. 2026 a čas kolem 6000h = 12:00.
- **Karta:** FAT32, cluster 32 KB, svazek 31 902 400 512 B (62 333 952 sektorů po 512 B), jmenovka `SAPI_DPI-1L`.
  GETFREE (A.1) dává celkem 03B6C400h a volno 03B09A40h sektorů.
  - FatFs počítá celkovou velikost z počtu clusterů, proto je o něco menší než svazek ve Windows.
  - Výrobce karty přes USB disk DPI vidět není (hlásí se jako „DPI-1L SD card“).
- **BOOT 07:**
  - nastaví požadavek, hlavní smyčka DPI pak stáhne /RTL na **100 ms** (`rtl_pulse`), jen když SAPI běží
    (`dpi_bus_sapi_running`, /RES v 1);
  - stav po BOOT `00 07 00 00`;
  - /RES spadne asi 20,7 ms po stažení /RTL, pulz /RES asi 5 µs (měření 2026-10-14, `mereni.md`).
- **/RES a otevřený soubor (B.3):** reset SAPI soubor nezavře. Stránka 4 KB v paměti zůstává, SIZE ukazuje 100, STAT
  na kartě 0. Zapíše ji až CLOSE (pak STAT 100). Stav repozitáře přežije reset jako na Unicardu.

## Nálezy

**Opravené ve firmwaru (`8e50b5f`), SAPIemu ať se chová podle opraveného:**
1. **DNSRES po neúspěšném dotazu** vracel stav 03 a k tomu IP z předchozího úspěšného dotazu. Teď `03 00 00 00 00`.
2. **RESET 00 nezavřel otevřené TCP spojení** (TCPSTATUS po něm `01 02 …`). Teď ho zavře a zapomene odpověď DNS,
   stejně jako opouští místnost NET (TCPSTATUS `00 00 …`).
3. **Odmítnuté parametry přepsala chyba 4.** TCPSEND s délkou 253 firmware odmítl s chybou 2, ale zbylých 253 bajtů
   dat pak každý nastavil chybu 4 (zápis bez souboru). Teď zůstává první chyba (`80 85 02 00`). Obecně: bajt na
   B1h, který nic nepřijme, chybu nastaví jen tehdy, když ještě žádná není.

**Chování, které je záměr (pro emulaci):**
- Soubor otevřený v režimu 0Ah (FA_WRITE | FA_CREATE_ALWAYS) je **jen pro zápis**. Čtení v něm dá ERROR 4 a 00h
  (B.2). Čtení a zápis v jednom souboru je v režimu 0Bh (dodatek G).
- CHMOD 32 a UTIME 33 vrací ERROR 1, protože FatFs je přeložené bez `FF_USE_CHMOD`.
- Jména bez diakritiky: `ZABA.TXT` s dvěma kandidáty (`žába.txt`, `žaba.txt`) → FatFs 6. `UNICODE.TXT` najde
  `Ünïcødé.txt`, protože jediná shoda.
- READDIR i FILELIST nemají záznamy `.` a `..` (ani v podadresáři, ani v kořeni).
- `/DPI/SECRET.INI` pro Z80 neexistuje (STAT a OPEN → FatFs 4). `/DPI` nejde přejmenovat ani smazat (FatFs 7).
- Záznam GETCONFIG má 80 B. Konzolový `rin` čte nejvýš 64 B najednou, proto je v záznamu rozdělený na 64 + 16 B
  (stav mezi nimi ukazuje zbývajících 16).

## Hodiny na pevný čas (před A)

```
00 RESET → 00 00 00 00
60 RTCSETD 10 0A 2E → 00 60 00 00
61 RTCSETT 0C 00 00 → 00 61 00 00
62 RTCGETD → 02 62 03 00 | 10 0A 2E
63 RTCGETT → 02 63 03 00 | 0C 00 00
```

## A. Základ

```
00 RESET → 00 00 00 00
22 GETCWD → 02 22 02 00 | 2F 0D
20 GETFREE → 02 20 08 00 | 00 C4 B6 03 40 9A B0 03   "....@..."
40 MKDIR "/EMUTEST" → 00 40 00 00
40 MKDIR "/EMUTEST" → 80 40 06 08
21 CHDIR "/EMUTEST" → 00 21 00 00
22 GETCWD → 02 22 09 00 | 2F 45 4D 55 54 45 53 54 0D   "/EMUTEST."
21 CHDIR "NENI" → 80 21 06 05
21 CHDIR ".." → 00 21 00 00
22 GETCWD → 02 22 02 00 | 2F 0D
21 CHDIR "/EMUTEST/.." → 00 21 00 00
22 GETCWD → 02 22 02 00 | 2F 0D
21 CHDIR "/EMUTEST" → 00 21 00 00
```

## B. Soubor a stránka 4 KB

### B.1

```
21 CHDIR "/EMUTEST" → 00 21 00 00
50 OPEN 0A "A.TXT" → 30 50 00 00
  B1h ← 48 → 30 F1 00 00
  B1h ← 45 → 30 F1 00 00
  B1h ← 4C → 30 F1 00 00
  B1h ← 4C → 30 F1 00 00
  B1h ← 4F → 30 F1 00 00
  B1h ← 0D → 30 F1 00 00
  B1h ← 0A → 30 F1 00 00
55 TELL → 32 55 04 00 | 07 00 00 00
56 SIZE → 32 56 04 00 | 07 00 00 00
54 CLOSE → 00 54 00 00
30 STAT "A.TXT" → 02 30 37 00 | 07 00 00 00 50 5D 01 60 20 00 00 00 00 00 00 00 00 00 00 00 00 00 05 41 2E 54 58 54 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00   "....P].` ..............A.TXT..........................."
30 STAT "a.txt" → 02 30 37 00 | 07 00 00 00 50 5D 01 60 20 00 00 00 00 00 00 00 00 00 00 00 00 00 05 41 2E 54 58 54 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00   "....P].` ..............A.TXT..........................."
50 OPEN 01 "A.TXT" → 08 50 00 00
  B1h → 48, then 08 F0 00 00
  B1h → 45, then 08 F0 00 00
  B1h → 4C, then 08 F0 00 00
  B1h → 4C, then 08 F0 00 00
  B1h → 4F, then 08 F0 00 00
  B1h → 0D, then 08 F0 00 00
  B1h → 0A, then 28 F0 00 00
  B1h → 00, then 28 F0 00 00
  B1h → 00, then 28 F0 00 00
51 SEEK 00 02 00 00 00 → 08 51 00 00
55 TELL → 0A 55 04 00 | 02 00 00 00
51 SEEK 01 02 00 00 00 → 08 51 00 00
55 TELL → 0A 55 04 00 | 05 00 00 00
51 SEEK 02 01 00 00 00 → 08 51 00 00
55 TELL → 0A 55 04 00 | 06 00 00 00
51 SEEK 03 02 00 00 00 → 08 51 00 00
55 TELL → 0A 55 04 00 | 04 00 00 00
51 SEEK 04 01 00 00 00 → 88 51 02 00
54 CLOSE → 00 54 00 00
```

### B.2

```
50 OPEN 0A "B.BIN" → 30 50 00 00
  B1h ← 4094 bytes i & FFh (0-4093) → 30 F1 00 00
  B1h ← FE → 30 F1 00 00
  B1h ← FF → 30 F1 00 00
  B1h ← 00 → 30 F1 00 00
  B1h ← 01 → 30 F1 00 00
  B1h ← 902 bytes i & FFh (4098-4999) → 30 F1 00 00
56 SIZE → 32 56 04 00 | 88 13 00 00
55 TELL → 32 55 04 00 | 88 13 00 00
51 SEEK 01 0A 00 00 00 → 10 51 00 00
55 TELL → 12 55 04 00 | 7E 13 00 00
  B1h → 00, then 90 55 04 00
  B1h → 00, then 90 55 04 00
  B1h → 00, then 90 55 04 00
  B1h → 00, then 90 55 04 00
  B1h → 00, then 90 55 04 00
  B1h → 00, then 90 55 04 00
  B1h → 00, then 90 55 04 00
  B1h → 00, then 90 55 04 00
  B1h → 00, then 90 55 04 00
  B1h → 00, then 90 55 04 00
  read 00 00 00 00 00 00 00 00 00 00 (expected 7E 7F 80 81 82 83 84 85 86 87)
52 TRUNC → 30 52 00 00
56 SIZE → 32 56 04 00 | 7E 13 00 00
54 CLOSE → 00 54 00 00
30 STAT "B.BIN" → 02 30 37 00 | 7E 13 00 00 50 5D A7 60 20 00 00 00 00 00 00 00 00 00 00 00 00 00 05 42 2E 42 49 4E 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00   "~...P].` ..............B.BIN..........................."
```

### B.3 zápis a /RES

```
50 OPEN 0A "C.BIN" → 30 50 00 00
  B1h ← 100 bytes 00-63h → 30 F1 00 00
rtl (reset SAPI): ['SAPI reset']
status after the reset: 30 F1 00 00
30 STAT "C.BIN" → 32 30 37 00 | 00 00 00 00 50 5D A7 60 20 00 00 00 00 00 00 00 00 00 00 00 00 00 05 43 2E 42 49 4E 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00   "....P].` ..............C.BIN..........................."
56 SIZE → 32 56 04 00 | 64 00 00 00
54 CLOSE → 00 54 00 00
30 STAT "C.BIN" → 02 30 37 00 | 64 00 00 00 50 5D AC 60 20 00 00 00 00 00 00 00 00 00 00 00 00 00 05 43 2E 42 49 4E 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00   "d...P].` ..............C.BIN..........................."
```

### B.4 chyby

```
50 OPEN 01 "A.TXT" → 08 50 00 00
write to a file opened for reading:
  B1h ← 58 → 88 50 04 00
54 CLOSE → 00 54 00 00
read without an open file:
  B1h → 00, then 80 54 04 00
52 TRUNC → 80 52 04 00
53 SYNC → 80 53 04 00
54 CLOSE → 00 54 00 00
50 OPEN 04 "A.TXT" → 80 50 06 08
50 OPEN 01 "NENI.TXT" → 80 50 06 04
```

## C. Adresáře a jména

### C.1 soubory

```
21 CHDIR "/EMUTEST" → 00 21 00 00
50 OPEN 0A "Dlouhé jméno souboru číslo 1234567.txt" → 30 50 00 00
54 CLOSE → 00 54 00 00
50 OPEN 0A "žába.txt" → 30 50 00 00
54 CLOSE → 00 54 00 00
50 OPEN 0A "žaba.txt" → 30 50 00 00
54 CLOSE → 00 54 00 00
50 OPEN 0A "Ünïcødé.txt" → 30 50 00 00
54 CLOSE → 00 54 00 00
40 MKDIR "SUB" → 00 40 00 00
```

### C.2 výpisy

```
41 READDIR "." → 04 41 37 00
  status 04 41 37 00 | record 55 B: 07 00 00 00 50 5D 01 60 20 00 00 00 00 00 00 00 00 00 00 00 00 00 05 41 2E 54 58 54 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00   "....P].` ..............A.TXT..........................."
  status 04 41 37 00 | record 55 B: 7E 13 00 00 50 5D A7 60 20 00 00 00 00 00 00 00 00 00 00 00 00 00 05 42 2E 42 49 4E 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00   "~...P].` ..............B.BIN..........................."
  status 04 41 37 00 | record 55 B: 64 00 00 00 50 5D AC 60 20 00 00 00 00 00 00 00 00 00 00 00 00 00 05 43 2E 42 49 4E 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00   "d...P].` ..............C.BIN..........................."
  status 04 41 37 00 | record 55 B: 00 00 00 00 50 5D AC 60 20 44 4C 4F 55 48 45 7E 31 2E 54 58 54 00 1F 44 6C 6F 75 68 D7 20 6A 6D D7 6E 6F 20 73 6F 75 62 6F 72 75 20 C3 C9 73 6C 6F 20 31 32 33 34 00   "....P].` DLOUHE~1.TXT..Dlouh. jm.no souboru ..slo 1234."
  status 04 41 37 00 | record 55 B: 00 00 00 00 50 5D AC 60 20 5F 41 42 41 7E 31 2E 54 58 54 00 00 00 08 DA C1 62 61 2E 74 78 74 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00   "....P].` _ABA~1.TXT......ba.txt........................"
  status 04 41 37 00 | record 55 B: 00 00 00 00 50 5D AC 60 20 5F 41 42 41 7E 32 2E 54 58 54 00 00 00 08 DA 61 62 61 2E 74 78 74 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00   "....P].` _ABA~2.TXT.....aba.txt........................"
  status 04 41 37 00 | record 55 B: 00 00 00 00 50 5D AC 60 20 E8 4E 49 43 4F 44 45 2E 54 58 54 00 00 0B E8 6E 69 63 6F 64 D7 2E 74 78 74 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00   "....P].` .NICODE.TXT....nicod..txt....................."
  status 04 41 37 00 | record 55 B: 00 00 00 00 50 5D AC 60 10 00 00 00 00 00 00 00 00 00 00 00 00 00 03 53 55 42 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00   "....P].`...............SUB............................."
  end of READDIR .: status 00 41 00 00
42 FILELIST "." → 04 42 08 00
  status 04 42 08 00 | record 8 B: 41 2E 54 58 54 0D 37 0D   "A.TXT.7."
  status 04 42 0B 00 | record 11 B: 42 2E 42 49 4E 0D 34 39 39 30 0D   "B.BIN.4990."
  status 04 42 0A 00 | record 10 B: 43 2E 42 49 4E 0D 31 30 30 0D   "C.BIN.100."
  status 04 42 29 00 | record 41 B: 44 6C 6F 75 68 D7 20 6A 6D D7 6E 6F 20 73 6F 75 62 6F 72 75 20 C3 C9 73 6C 6F 20 31 32 33 34 35 36 37 2E 74 78 74 0D 30 0D   "Dlouh. jm.no souboru ..slo 1234567.txt.0."
  status 04 42 0B 00 | record 11 B: DA C1 62 61 2E 74 78 74 0D 30 0D   "..ba.txt.0."
  status 04 42 0B 00 | record 11 B: DA 61 62 61 2E 74 78 74 0D 30 0D   ".aba.txt.0."
  status 04 42 0E 00 | record 14 B: E8 6E 69 63 6F 64 D7 2E 74 78 74 0D 30 0D   ".nicod..txt.0."
  status 04 42 07 00 | record 7 B: 53 55 42 2F 0D 30 0D   "SUB/.0."
  end of FILELIST .: status 00 42 00 00
42 FILELIST "." → 04 42 08 00
  status 04 42 08 00
  B1h → 41, then 04 42 07 00
43 NEXT → 04 42 0B 00
  status 04 42 0B 00 | record 11 B: 42 2E 42 49 4E 0D 34 39 39 30 0D   "B.BIN.4990."
  status 04 42 0A 00 | record 10 B: 43 2E 42 49 4E 0D 31 30 30 0D   "C.BIN.100."
  status 04 42 29 00 | record 41 B: 44 6C 6F 75 68 D7 20 6A 6D D7 6E 6F 20 73 6F 75 62 6F 72 75 20 C3 C9 73 6C 6F 20 31 32 33 34 35 36 37 2E 74 78 74 0D 30 0D   "Dlouh. jm.no souboru ..slo 1234567.txt.0."
  status 04 42 0B 00 | record 11 B: DA C1 62 61 2E 74 78 74 0D 30 0D   "..ba.txt.0."
  status 04 42 0B 00 | record 11 B: DA 61 62 61 2E 74 78 74 0D 30 0D   ".aba.txt.0."
  status 04 42 0E 00 | record 14 B: E8 6E 69 63 6F 64 D7 2E 74 78 74 0D 30 0D   ".nicod..txt.0."
  status 04 42 07 00 | record 7 B: 53 55 42 2F 0D 30 0D   "SUB/.0."
  end of after NEXT: status 00 42 00 00
00 RESET → 00 00 00 00
43 NEXT → 80 43 02 00
41 READDIR "/" → 04 41 37 00
  status 04 41 37 00 | record 55 B: 00 00 00 00 4F 5D 03 05 16 53 59 53 54 45 4D 7E 31 00 00 00 00 00 19 53 79 73 74 65 6D 20 56 6F 6C 75 6D 65 20 49 6E 66 6F 72 6D 61 74 69 6F 6E 00 00 00 00 00 00 00   "....O]...SYSTEM~1......System Volume Information......."
  status 04 41 37 00 | record 55 B: 00 00 20 00 00 00 00 00 20 00 00 00 00 00 00 00 00 00 00 00 00 00 0C 44 50 49 5F 54 45 53 54 2E 42 49 4E 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00   ".. ..... ..............DPI_TEST.BIN...................."
  status 04 41 37 00 | record 55 B: 00 00 00 00 4F 5D 0F 86 10 00 00 00 00 00 00 00 00 00 00 00 00 00 03 49 44 45 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00   "....O].................IDE............................."
  status 04 41 37 00 | record 55 B: 00 00 00 00 4F 5D EC 65 10 00 00 00 00 00 00 00 00 00 00 00 00 00 07 44 50 49 54 45 53 54 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00   "....O].e...............DPITEST........................."
  status 04 41 37 00 | record 55 B: 00 00 00 00 4F 5D EC 65 10 00 00 00 00 00 00 00 00 00 00 00 00 00 03 44 50 49 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00   "....O].e...............DPI............................."
  status 04 41 37 00 | record 55 B: 00 00 40 00 4F 5D 9A B1 20 4D 2D 5A 52 44 2D 31 2E 42 49 4E 00 00 0B 6D 2D 7A 72 64 2D 31 2E 62 69 6E 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00   "..@.O].. M-ZRD-1.BIN...m-zrd-1.bin....................."
  status 04 41 37 00 | record 55 B: 00 92 00 00 50 5D 15 0D 20 00 00 00 00 00 00 00 00 00 00 00 00 00 0B 42 4F 4D 42 4E 45 54 2E 43 4F 4D 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00   "....P].. ..............BOMBNET.COM....................."
  status 04 41 37 00 | record 55 B: 00 00 00 00 50 5D 00 60 10 00 00 00 00 00 00 00 00 00 00 00 00 00 07 45 4D 55 54 45 53 54 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00   "....P].`...............EMUTEST........................."
  status 04 41 37 00 | record 55 B: 00 00 00 00 4F 5D 53 05 10 00 00 00 00 00 00 00 00 00 00 00 00 00 04 5A 52 4D 44 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00   "....O]S................ZRMD............................"
  status 04 41 37 00 | record 55 B: 00 00 00 00 4F 5D A9 81 10 00 00 00 00 00 00 00 00 00 00 00 00 00 05 50 4D 44 33 32 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00   "....O].................PMD32..........................."
  status 04 41 37 00 | record 55 B: 00 00 00 00 4F 5D 63 8A 10 00 00 00 00 00 00 00 00 00 00 00 00 00 04 54 41 50 45 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00   "....O]c................TAPE............................"
  status 04 41 37 00 | record 55 B: 00 00 00 00 4F 5D 64 8F 10 00 00 00 00 00 00 00 00 00 00 00 00 00 07 52 41 4D 44 49 53 4B 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00   "....O]d................RAMDISK........................."
  end of READDIR /: status 00 41 00 00
```

### C.3 hledání jmen

```
21 CHDIR "/EMUTEST" → 00 21 00 00
30 STAT "ZABA.TXT" → 80 30 06 06
50 OPEN 01 "ZABA.TXT" → 80 50 06 06
54 CLOSE → 00 54 00 00
30 STAT "Dlouhé jméno souboru číslo 12" → 80 30 06 04
30 STAT "Dlouhé jméno souboru číslo 1234567.txt" → 02 30 37 00 | 00 00 00 00 50 5D AC 60 20 44 4C 4F 55 48 45 7E 31 2E 54 58 54 00 1F 44 6C 6F 75 68 D7 20 6A 6D D7 6E 6F 20 73 6F 75 62 6F 72 75 20 C3 C9 73 6C 6F 20 31 32 33 34 00   "....P].` DLOUHE~1.TXT..Dlouh. jm.no souboru ..slo 1234."
30 STAT "UNICODE.TXT" → 02 30 37 00 | 00 00 00 00 50 5D AC 60 20 E8 4E 49 43 4F 44 45 2E 54 58 54 00 00 0B E8 6E 69 63 6F 64 D7 2E 74 78 74 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00   "....P].` .NICODE.TXT....nicod..txt....................."
30 STAT "Ünïcødé.txt" → 02 30 37 00 | 00 00 00 00 50 5D AC 60 20 E8 4E 49 43 4F 44 45 2E 54 58 54 00 00 0B E8 6E 69 63 6F 64 D7 2E 74 78 74 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00   "....P].` .NICODE.TXT....nicod..txt....................."
```

### C.4 mazání, přejmenování, atributy

```
34 RENAME "A.TXT" "SUB/A2.TXT" → 00 34 00 00
34 RENAME "B.BIN" "C.BIN" → 80 34 06 08
34 RENAME "NENI.TXT" "X.TXT" → 80 34 06 04
31 UNLINK "SUB" → 80 31 06 07
31 UNLINK "NENI.TXT" → 80 31 06 04
40 MKDIR "SUB" → 80 40 06 08
32 CHMOD 01 01 "C.BIN" → 80 32 01 00
30 STAT "C.BIN" → 02 30 37 00 | 64 00 00 00 50 5D AC 60 20 00 00 00 00 00 00 00 00 00 00 00 00 00 05 43 2E 42 49 4E 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00   "d...P].` ..............C.BIN..........................."
32 CHMOD 00 01 "C.BIN" → 80 32 01 00
33 UTIME 00 00 00 00 00 00 "2026-10-16 12:34:56" → 80 33 01 00
33 UTIME 01 02 03 04 05 06 "C.BIN" → 80 33 01 00
30 STAT "C.BIN" → 02 30 37 00 | 64 00 00 00 50 5D AC 60 20 00 00 00 00 00 00 00 00 00 00 00 00 00 05 43 2E 42 49 4E 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00   "d...P].` ..............C.BIN..........................."
```

## D. Složka /DPI a nastavení

```
41 READDIR "/DPI" → 04 41 37 00
  status 04 41 37 00 | record 55 B: 5C 07 00 00 4F 5D E4 BC 20 00 00 00 00 00 00 00 00 00 00 00 00 00 07 44 50 49 2E 49 4E 49 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00   "\...O].. ..............DPI.INI........................."
  status 04 41 37 00 | record 55 B: 2E BE 00 00 50 5D 24 59 20 00 00 00 00 00 00 00 00 00 00 00 00 00 07 4C 4F 47 2E 54 58 54 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00   "....P]$Y ..............LOG.TXT........................."
  end of READDIR /DPI: status 00 41 00 00
30 STAT "/DPI/SECRET.INI" → 80 30 06 04
34 RENAME "/DPI" "/DPI2" → 80 34 06 07
31 UNLINK "/DPI" → 80 31 06 07
50 OPEN 01 "/DPI/SECRET.INI" → 80 50 06 04
54 CLOSE → 00 54 00 00
92 GETCONFIG "net" → 04 92 50 00
  status 04 92 50 00 | record 64 B: 72 65 6C 61 79 00 00 00 00 00 00 00 00 00 00 00 61 70 69 2E 6D 7A 70 69 63 6F 2E 63 6F 6D 3A 38 30 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00   "relay...........api.mzpico.com:80..............................."
  status 04 92 10 00 | record 16 B: 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00   "................"
  status 04 92 50 00 | record 64 B: 74 72 61 6E 73 70 6F 72 74 00 00 00 00 00 00 00 77 73 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00   "transport.......ws.............................................."
  status 04 92 10 00 | record 16 B: 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00   "................"
  status 04 92 50 00 | record 64 B: 74 63 70 5F 64 65 66 61 75 6C 74 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00   "tcp_default....................................................."
  status 04 92 10 00 | record 16 B: 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00   "................"
  end of GETCONFIG net: status 00 92 00 00
92 GETCONFIG "repo" → 04 92 50 00
  status 04 92 50 00 | record 64 B: 65 6E 61 62 6C 65 00 00 00 00 00 00 00 00 00 00 31 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00   "enable..........1..............................................."
  status 04 92 10 00 | record 16 B: 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00   "................"
  status 04 92 50 00 | record 64 B: 70 6F 72 74 00 00 00 00 00 00 00 00 00 00 00 00 42 30 68 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00   "port............B0h............................................."
  status 04 92 10 00 | record 16 B: 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00   "................"
  end of GETCONFIG repo: status 00 92 00 00
92 GETCONFIG "neni" → 00 92 00 00
  end of GETCONFIG neni: status 00 92 00 00
99 SETCONFIG "emutest" "klic" "hodnota" → 00 99 00 00
92 GETCONFIG "emutest" → 04 92 50 00
  status 04 92 50 00 | record 64 B: 6B 6C 69 63 00 00 00 00 00 00 00 00 00 00 00 00 68 6F 64 6E 6F 74 61 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00   "klic............hodnota........................................."
  status 04 92 10 00 | record 16 B: 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00   "................"
  end of GETCONFIG emutest: status 00 92 00 00
99 SETCONFIG "emutest" "klic" "" → 00 99 00 00
92 GETCONFIG "emutest" → 00 92 00 00
  end of GETCONFIG emutest: status 00 92 00 00
99 SETCONFIG "emutest" "kl=ic" "x" → 80 99 02 00
```

## E. RTC, BOOT, SDCARD

```
62 RTCGETD → 02 62 03 00 | 10 0A 2E
63 RTCGETT → 02 63 03 00 | 0C 05 26
60 RTCSETD 1F 02 2E → 80 60 02 00
61 RTCSETT 18 00 00 → 80 61 02 00
62 RTCGETD → 02 62 03 00 | 10 0A 2E
63 RTCGETT → 02 63 03 00 | 0C 05 27
B0 SDCARD FF → 02 B0 01 00 | 00
07 BOOT → 00 07 00 00
status after BOOT: 00 07 00 00
```

## F. TCP a DNS

```
00 RESET → 00 00 00 00
89 DNSRES → 02 89 05 00 | 00 00 00 00 00
88 DNSREQ "example.com" → 00 88 00 00
89 DNSRES → 02 89 05 00 | 02 68 14 17 9A   ".h..."
88 DNSREQ "neexistuje.invalid" → 00 88 00 00
89 DNSRES → 02 89 05 00 | 03 00 00 00 00
80 TCPSTATUS → 02 80 0A 00 | 00 00 00 00 00 00 00 00 00 00
81 TCPIP 68 14 17 9A → 00 81 00 00
82 TCPPORT 50 00 → 00 82 00 00
80 TCPSTATUS → 02 80 0A 00 | 00 00 00 00 68 14 17 9A 50 00   "....h...P."
83 TCPOPEN → 00 83 00 00
80 TCPSTATUS → 02 80 0A 00 | 01 02 00 00 68 14 17 9A 50 00   "....h...P."
85 TCPSEND 25 80 47 45 54 20 2F 20 48 54 54 50 2F 31 2E 30 0D 0A 48 6F 73 74 3A 20 65 78 61 6D 70 6C 65 2E 63 6F 6D 0D 0A 0D 0A → 00 85 00 00
80 TCPSTATUS → 02 80 0A 00 | 00 04 7B 03 68 14 17 9A 50 00   "..{.h...P."
86 TCPRECV 20 00 → 02 86 22 00 | 20 00 48 54 54 50 2F 31 2E 31 20 32 30 30 20 4F 4B 0D 0A 44 61 74 65 3A 20 46 72 69 2C 20 31 36 20 4F   " .HTTP/1.1 200 OK..Date: Fri, 16 O"
86 TCPRECV 2C 01 → 02 86 FF 00 | FD 00 63 74 20 32 30 32 36 20 30 39 3A 32 36 3A 35 36 20 47 4D 54 0D 0A 43 6F 6E 74 65 6E 74 2D 54 79 70 65 3A 20 74 65 78 74 2F 68 74 6D 6C 3B 20 63 68 61 72 73 65 74 3D 75 74 66 2D 38 0D 0A 43 6F 6E 6E 65 63 74 69 6F 6E 3A 20 63 6C 6F 73 65 0D 0A 53 65 72 76 65 72 3A 20 63 6C 6F 75 64 66 6C 61 72 65 0D 0A 4C 61 73 74 2D 4D 6F 64 69 66 69 65 64 3A 20 54 75 65 2C 20 31 33 20 4F 63 74 20 32 30 32 36 20 32 32 3A 30 35 3A 34 38 20 47 4D 54 0D 0A 41 6C 6C 6F 77 3A 20 47 45 54 2C 20 48 45 41 44 0D 0A 41 63 63 65 70 74 2D 52 61 6E 67 65 73 3A 20 62 79 74 65 73 0D 0A 41 67 65 3A 20 32 34 30 35 0D 0A 63 66 2D 63 61 63 68 65 2D 73 74 61 74 75 73 3A 20 48 49 54 0D 0A 43 46 2D 52 41 59 3A 20 61 34 62 36 30 36 35 39 65 39 63 63 33 36 66 35 2D 50 52 47 0D 0A 61 6C 74   "..ct 2026 09:26:56 GMT..Content-Type: text/html; charset=utf-8..Connection: close..Server: cloudflare..Last-Modified: Tue, 13 Oct 2026 22:05:48 GMT..Allow: GET, HEAD..Accept-Ranges: bytes..Age: 2405..cf-cache-status: HIT..CF-RAY: a4b60659e9cc36f5-PRG..alt"
86 TCPRECV 2C 01 → 02 86 FF 00 | FD 00 2D 73 76 63 3A 20 68 33 3D 22 3A 34 34 33 22 3B 20 6D 61 3D 38 36 34 30 30 0D 0A 0D 0A 3C 21 64 6F 63 74 79 70 65 20 68 74 6D 6C 3E 3C 68 74 6D 6C 20 6C 61 6E 67 3D 65 6E 3E 3C 68 65 61 64 3E 3C 6D 65 74 61 20 63 68 61 72 73 65 74 3D 75 74 66 2D 38 3E 3C 6C 69 6E 6B 20 72 65 6C 3D 69 63 6F 6E 20 68 72 65 66 3D 64 61 74 61 3A 2C 3E 3C 6D 65 74 61 20 6E 61 6D 65 3D 76 69 65 77 70 6F 72 74 20 63 6F 6E 74 65 6E 74 3D 22 77 69 64 74 68 3D 64 65 76 69 63 65 2D 77 69 64 74 68 2C 69 6E 69 74 69 61 6C 2D 73 63 61 6C 65 3D 31 22 3E 3C 74 69 74 6C 65 3E 45 78 61 6D 70 6C 65 20 44 6F 6D 61 69 6E 3C 2F 74 69 74 6C 65 3E 3C 73 74 79 6C 65 3E 68 74 6D 6C 7B 63 6F 6C 6F 72 2D 73 63 68 65 6D 65 3A 6C 69 67 68 74 20 64 61 72 6B 3B 62 61 63 6B 67 72 6F 75 6E 64 3A 6C   "..-svc: h3=":443"; ma=86400....<!doctype html><html lang=en><head><meta charset=utf-8><link rel=icon href=data:,><meta name=viewport content="width=device-width,initial-scale=1"><title>Example Domain</title><style>html{color-scheme:light dark;background:l"
86 TCPRECV 2C 01 → 02 86 FF 00 | FD 00 69 67 68 74 2D 64 61 72 6B 28 23 65 65 65 2C 23 32 32 32 29 7D 62 6F 64 79 7B 66 6F 6E 74 3A 31 36 70 78 2F 31 2E 36 20 73 79 73 74 65 6D 2D 75 69 2C 73 61 6E 73 2D 73 65 72 69 66 3B 6D 61 78 2D 77 69 64 74 68 3A 32 36 65 6D 3B 6D 61 72 67 69 6E 3A 61 75 74 6F 3B 70 61 64 64 69 6E 67 3A 32 35 76 68 20 32 65 6D 20 32 65 6D 3B 74 65 78 74 2D 61 6C 69 67 6E 3A 63 65 6E 74 65 72 7D 3C 2F 73 74 79 6C 65 3E 3C 2F 68 65 61 64 3E 3C 62 6F 64 79 3E 3C 70 3E 54 68 69 73 20 64 6F 6D 61 69 6E 20 69 73 20 66 6F 72 20 75 73 65 20 69 6E 20 64 6F 63 75 6D 65 6E 74 61 74 69 6F 6E 20 65 78 61 6D 70 6C 65 73 20 77 69 74 68 6F 75 74 20 6E 65 65 64 69 6E 67 20 70 65 72 6D 69 73 73 69 6F 6E 2E 20 54 68 69 73 20 69 73 20 6E 6F 74 20 61 20 73 65 72 76 69 63 65 3B 20 61 76   "..ight-dark(#eee,#222)}body{font:16px/1.6 system-ui,sans-serif;max-width:26em;margin:auto;padding:25vh 2em 2em;text-align:center}</style></head><body><p>This domain is for use in documentation examples without needing permission. This is not a service; av"
86 TCPRECV 2C 01 → 02 86 66 00 | 64 00 6F 69 64 20 72 65 6C 79 69 6E 67 20 6F 6E 20 69 74 20 66 6F 72 20 74 65 73 74 69 6E 67 20 61 6E 64 20 6D 6F 6E 69 74 6F 72 69 6E 67 20 70 75 72 70 6F 73 65 73 2E 3C 2F 70 3E 3C 73 63 72 69 70 74 20 73 72 63 3D 2F 73 2E 6A 73 3E 3C 2F 73 63 72 69 70 74 3E 3C 2F 62 6F 64 79 3E 3C 2F 68 74 6D 6C 3E 0A   "d.oid relying on it for testing and monitoring purposes.</p><script src=/s.js></script></body></html>."
86 TCPRECV 2C 01 → 02 86 02 00 | 00 00
80 TCPSTATUS → 02 80 0A 00 | 00 04 00 00 68 14 17 9A 50 00   "....h...P."
80 TCPSTATUS → 02 80 0A 00 | 00 04 00 00 68 14 17 9A 50 00   "....h...P."
84 TCPCLOSE → 00 84 00 00
80 TCPSTATUS → 02 80 0A 00 | 00 00 00 00 68 14 17 9A 50 00   "....h...P."
81 TCPIP 7F 00 00 01 → 00 81 00 00
82 TCPPORT 09 00 → 00 82 00 00
83 TCPOPEN → 00 83 00 00
80 TCPSTATUS → 02 80 0A 00 | 00 03 00 00 7F 00 00 01 09 00
84 TCPCLOSE → 00 84 00 00
85 TCPSEND FD 80 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 41 → 80 85 02 00
86 TCPRECV 20 00 → 02 86 02 00 | 00 00
85 TCPSEND 03 80 41 42 43 → 00 85 00 00
81 TCPIP 68 14 17 9A → 00 81 00 00
82 TCPPORT 50 00 → 00 82 00 00
83 TCPOPEN → 00 83 00 00
80 TCPSTATUS → 02 80 0A 00 | 01 02 00 00 68 14 17 9A 50 00   "....h...P."
00 RESET → 00 00 00 00
80 TCPSTATUS → 02 80 0A 00 | 00 00 00 00 68 14 17 9A 50 00   "....h...P."
```

## G. Dodatek k B.2: čtení a zápis v jednom souboru (režim 0Bh)

```
40 MKDIR "/EMUTEST" → 00 40 00 00
21 CHDIR "/EMUTEST" → 00 21 00 00
50 OPEN 0B "D.BIN" → 38 50 00 00
  B1h ← 4094 bytes i & FFh (0-4093) → 38 F1 00 00
  B1h ← FE → 38 F1 00 00
  B1h ← FF → 38 F1 00 00
  B1h ← 00 → 38 F1 00 00
  B1h ← 01 → 38 F1 00 00
  B1h ← 902 bytes i & FFh (4098-4999) → 38 F1 00 00
56 SIZE → 3A 56 04 00 | 88 13 00 00
51 SEEK 01 0A 00 00 00 → 18 51 00 00
55 TELL → 1A 55 04 00 | 7E 13 00 00
  B1h → 7E, then 18 F0 00 00
  B1h → 7F, then 18 F0 00 00
  B1h → 80, then 18 F0 00 00
  B1h → 81, then 18 F0 00 00
  B1h → 82, then 18 F0 00 00
  B1h → 83, then 18 F0 00 00
  B1h → 84, then 18 F0 00 00
  B1h → 85, then 18 F0 00 00
  B1h → 86, then 18 F0 00 00
  B1h → 87, then 38 F0 00 00
  read 7E 7F 80 81 82 83 84 85 86 87 (expected 7E 7F 80 81 82 83 84 85 86 87)
51 SEEK 00 FE 0F 00 00 → 18 51 00 00
  B1h → FE, then 18 F0 00 00
  B1h → FF, then 18 F0 00 00
  B1h → 00, then 18 F0 00 00
  B1h → 01, then 18 F0 00 00
  read FE FF 00 01 (expected FE FF 00 01)
51 SEEK 00 88 13 00 00 → 38 51 00 00
  B1h → 00, then 38 F0 00 00
52 TRUNC → 38 52 00 00
56 SIZE → 3A 56 04 00 | 88 13 00 00
54 CLOSE → 00 54 00 00
30 STAT "D.BIN" → 02 30 37 00 | 88 13 00 00 50 5D A6 60 20 00 00 00 00 00 00 00 00 00 00 00 00 00 05 44 2E 42 49 4E 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00   "....P].` ..............D.BIN..........................."
31 UNLINK "D.BIN" → 00 31 00 00
00 RESET → 00 00 00 00
31 UNLINK "/EMUTEST" → 00 31 00 00
```

## Úklid

```
00 RESET → 00 00 00 00
31 UNLINK "/EMUTEST/SUB/A2.TXT" → 00 31 00 00
31 UNLINK "/EMUTEST/SUB" → 00 31 00 00
31 UNLINK "/EMUTEST/C.BIN" → 00 31 00 00
31 UNLINK "/EMUTEST/B.BIN" → 00 31 00 00
31 UNLINK "/EMUTEST/A.TXT" → 80 31 06 04
31 UNLINK "/EMUTEST/Dlouhé jméno souboru číslo 1234567.txt" → 00 31 00 00
31 UNLINK "/EMUTEST/žába.txt" → 00 31 00 00
31 UNLINK "/EMUTEST/žaba.txt" → 00 31 00 00
31 UNLINK "/EMUTEST/Ünïcødé.txt" → 00 31 00 00
31 UNLINK "/EMUTEST" → 00 31 00 00
```
