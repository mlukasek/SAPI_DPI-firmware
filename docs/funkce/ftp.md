# FTP: soubory SD karty po síti (2026-11-18)

FTP server pro soubory na SD kartě DPI, pro Total Commander, Altap Salamander, FileZillu, Průzkumník Windows
(`ftp://dpi.local/`) i `curl`. Kód: `common/ftpd.c`, převzatý z FTP serveru Unicardu mk4 (`unicard-mk4 fw/src/ftpd.c`
a `vfs.c`; Florian Schulze, Philipp Tölke, Mikeš, Martin Lukášek; licence BSD, hlavička zůstala) a upravený pro Pico.

## Nastavení

```ini
[ftp]
port=21                 ; 0 = vypnuto
```

- **Heslo** je heslo webu (`[web] password` v `/DPI/SECRET.INI`), jméno může být jakékoli. Bez hesla se přihlásí
  kdokoli, stejně jako na web a telnet. Po špatném hesle se spojení zavře (a zapíše do logu).
- **Pasivní režim** (PASV, EPSV) na portech 50000–50019, aktivní (PORT) jen na adresu klienta (ochrana proti „FTP
  bounce“). Ve Windows Firewallu nic povolovat netřeba, PC se jen připojuje.
- **Nejvýš 2 relace** najednou (Total Commander si občas otevře druhou na přenos na pozadí), třetí dostane `421`.
- Názvy jsou **UTF-8** (`OPTS UTF8 ON`, FatFs má `FF_LFN_UNICODE 2`): české názvy fungují v Total Commanderu
  i v Salamanderu.
- Konzole: `ftp` ukáže port, relace (adresa, složka, přenos) a počty od startu.

## Příkazy

USER, PASS, QUIT, SYST, FEAT, OPTS UTF8, NOOP, HELP, PWD, CWD, CDUP, TYPE (A, I, L 8; přenáší se vždy binárně:
textové soubory CP/M by převod konců řádků poškodil), MODE S, STRU F, ALLO, PORT, PASV, EPSV, LIST a NLST (i s cestou
a volbami `-la`), RETR, STOR, APPE, REST (pro RETR i STOR), SIZE, MDTM, DELE, MKD, RMD, RNFR, RNTO, ABOR. Výpis LIST
je ve tvaru `ls -l` (rok místo času u starších souborů, místní čas), jako u Unicardu.

Od 2026-12-03 (podle vylepšení Unicardu mk3b a mk4, viz níže):

- **MLSD, MLST** (RFC 3659): výpis s fakty `type`, `size`, `modify` (přesný čas v UTC). Total Commander a FileZilla
  ho použijí samy, když ho FEAT nabízí (`MLST type*;size*;modify*;`), a mají pak přesné časy (synchronizace adresářů).
- **MFMT** `YYYYMMDDHHMMSS cesta` (UTC): čas souboru, který Total Commander a FileZilla nastaví po nahrání, aby soubor
  na kartě měl svůj původní čas. FatFs má `f_utime` vypnuté (submodul), proto MFMT soubor otevře, „změní“ ho zápisem
  0 bajtů a zavře s vlastním časem: firmware obaluje `get_fattime` (`--wrap` ve `firmware/CMakeLists.txt`). FAT drží
  čas po 2 s (lichá sekunda o 1 níž). Rok 1980 až 2107.
- **MDTM v UTC**: dřív vracel místní čas z FAT, Total Commander a FileZilla ho brali jako UTC a ukazovaly soubory
  o hodinu (v létě o dvě) posunuté. LIST zůstává v místním čase, jako u jiných serverů.
- **Obraz v použití jde stáhnout** (RETR): emulovaná karta (disk IDE, disketa, RAM disk, kazeta) ho má otevřený a FatFs
  by ho znovu neotevřela ani pro čtení. Karta napřed zapíše, co drží v RAM (cache RAM disku, stopy RPD-1, buffer
  souboru), a čte se přes kopii jejího popisovače souboru (`sdg_open_read`, `common/sdguard.c`). Stáhne se obraz,
  jak je v tu chvíli; co karta zapíše během stahování, v něm může a nemusí být (pro jistou zálohu ať SAPI s diskem
  nepracuje). Vysunutý během stahování: `426`. Odpověď `150` to řekne („in use by an emulated card: as it is now“),
  do logu jde řádek. Smazat, přejmenovat, přepsat ani MFMT ho dál nejde (`450`). Unicard to dělá stejně (mk3b
  `a0e0a1f`, mk4 `fe64d1f`: číst jde).
- **QUIT, odpovědi klient nebere:** relace po 10 s skončí resetem (dřív visela, mk3b `c118a7b`).
- **Příkazy delší než 256 B v jednom segmentu** (víc příkazů naráz): kruh příkazů má 256 B a lwIP předá celý segment.
  Dřív takový segment server odmítal pořád dokola a řídicí spojení stálo (našla to zkouška QUIT, běžní klienti
  posílají příkaz po příkazu). Teď si ho server podrží a bere z něj, co se vejde (`take_input`), okno TCP se otevírá
  o přečtené.

## Pravidla (stejná jako web, `common/sdguard.c`)

- `SECRET.INI` a staré `/DPI.INI` nikdy (ani výpis, ani stažení, ani zápis, ani pod jiným zápisem cesty, třeba
  `/dpi/./secret.ini`); skryté a systémové položky (`System Volume Information`) se nevypisují.
- Obraz, který má emulovaná karta otevřený (vložená disketa, disk IDE, RAM disk, kazeta), odpoví `450`; jeho složku
  nejde přesunout ani přejmenovat. Složka `/DPI` zůstává na místě.
- **STOR** jde do `~DPIFTP0.TMP` (nebo `1` pro druhou relaci) ve stejné složce a přejmenuje se až po celém souboru:
  přerušený přenos (ABOR, odpojení, plná karta, karta do PC) nechá starý soubor, jak byl. APPE a REST + STOR píšou
  rovnou do souboru.
- Karta půjčená do PC (`sd pc`): přenosy skončí (`426`), soubory se napřed zavřou, příkazy odpovídají `450`.

## Jak je to uděláno

- **Kontext lwIP:** na Pico běží callbacky lwIP v přerušení jádra 0 (threadsafe background). Callbacky FTP jen
  kopírují bajty (příkazy do kruhu 256 B, data STOR do kruhu přenosu) a nastavují příznaky. Příkazy, práce se SD
  a odpovědi jsou v `ftpd_poll()` z hlavní smyčky; každé volání `tcp_*` tam je pod `cyw43_arch_lwip_begin/end`, SD
  karta mimo zámek (jako `web.c`). U Unicardu běžely příkazy (i FatFs) přímo v callbacku příjmu.
- **Paměť:** relace jsou statické (2 × 1,3 KB). Buffery přenosu jsou stránky půjčené z poolu jen po dobu přenosu:
  RETR a LIST 4 stránky (16 KB, do 2026-12-03 8 KB), STOR 4 stránky (16 KB, víc než okno TCP 11,7 KB). Když je pool
  nedá, odpověď `451`. Na DPI-1 má pool 40 stránek, cache RAM disku si nechá nejméně 8.
  Data jdou do TCP bez kopie (halda lwIP 16 KB je sdílená s telnetem a NET): bajt kruhu se přepíše až po potvrzení
  od klienta a stránky se vrátí, až v lwIP nic z nich není. U STOR se okno TCP otevře (`tcp_recved`) až po zápisu
  na kartu, takže pomalá karta odesílatele přibrzdí.
- **Kroky:** nejvýš 4 KB ze SD nebo na SD za průchod hlavní smyčky (do 2026-12-03 2 KB), LIST 16 položek. `ftp`
  v konzoli ukáže nejdelší krok přenosu a nejdelší příkazy („main loop“). Měřeno 2026-12-03 na DPI-1: kroky běžně
  pod 35 ms, občas až 87–99 ms (v kroku se počítají i přerušení Wi-Fi a lwIP a čekání karty SD, stejně při 2 KB);
  příkazy nejvýš 33–50 ms (MKD: FatFs nuluje 32 KB nové složky). Konec STOR (zavření 5–6 ms, smazání starého 4 MB
  2–11 ms, přejmenování 4–5 ms) je v jednom kroku, nejvýš asi 22 ms.
- **Časové limity:** datové spojení, které nepřijde nebo se 30 s nehne, skončí `425`/`426` (u Unicardu viselo
  navždy); relace bez příkazu a přenosu 10 min `421`; klient, který zmizí bez FIN, zmizí díky TCP keepalive.
  Odpověď, která se nevejde do fronty (klient nečte), relaci zavře (Unicard ji tiše zahodil). Obě chyby Unicardu jsou
  zapsané v jeho repech (mk4 `docs/vyvoj.md`, mk3b `CLAUDE.md`).
- **lwIP:** `MEMP_NUM_TCP_PCB_LISTEN` 10 (FTP a pasivní data), `MEMP_NUM_TCP_PCB` 20.

## Ověření 2026-12-03 (DPI-1 rev 1.2, SAPI běží, CP/M; `ftptest_dpi.py`, `ftpspeed.py`)

- `ftptest_dpi.py`: 81 zkoušek, 81 PASS (nové: MLSD, MLST, MFMT v zimě i v létě, MDTM v UTC, obraz v použití
  `/IDE/SAPI_HDD.IMG` začátek a konec proti prohlížeči webu, `450` pro DELE, STOR, MFMT a přejmenování jeho složky,
  QUIT se záplavou odpovědí). Abort po 10 s se ukázal v samostatném běhu (1778 NOOP + QUIT, reset, záznam v logu);
  Windows klientovi zvětšuje okno příjmu, takže si odpovědi nakonec často vezme a relace skončí FIN.
- **Rychlost** (`ftpspeed.py`, 4 MB, 3 kola):

  | Krok, kruh RETR | RETR | STOR |
  |---|---|---|
  | 2 KB, 8 KB (do 2026-12-03) | 707–716 KB/s | 794–942 KB/s |
  | 2 KB, 16 KB | 827–854 KB/s | 887–942 KB/s |
  | **4 KB, 16 KB (teď)** | **1000–1015 KB/s** | **1089–1108 KB/s** |
  | 8 KB, 16 KB | 956–975 KB/s | 1061–1075 KB/s |

- **Souběh s CP/M:** 4× `PIP B:ZZTEST.TMP=B:FLAPPY.COM[V]` (48 KB na emulovaném disku IDE) během 3 kol RETR + STOR
  4 MB: všechny bez chyby (12,6–13,5 s bez FTP, 13,5–15 s s ním), FTP 964–1004 / 992–1051 KB/s, hlídač 0, sniffer
  bez přetečení. `B:ZZTEST.TMP` smazaný.

## Ověření (2026-11-18, DPI-1L rev 1.2, `tools/hwtest/ftptest_dpi.py`)

63 zkoušek, 0 chyb: zkoušky Unicardu (TYPE, EPSV, 12× PASV/EPSV bez přenosu, RETR bez PASV, ABOR během RETR, PASV
a QUIT, 5× odpojení uprostřed RETR, PORT, curl), pravidla DPI (`SECRET.INI`, obraz v použití `450`, `/DPI`, dočasné
jméno), české názvy, RNFR/RNTO do složky i do sebe, APPE, REST u RETR i STOR, přerušený STOR, třetí relace `421`.
**RETR 4 MB za 6,2 s (660 KB/s), STOR 4 MB za 5,0 s (820 KB/s)**, CRC32 shodné. Datové spojení, které nepřijde:
`425` přesně po 30,0 s, relace jede dál.
