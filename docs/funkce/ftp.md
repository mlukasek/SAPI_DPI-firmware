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
je ve tvaru `ls -l` (rok místo času u starších souborů), jako u Unicardu.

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
  RETR a LIST 2 stránky (8 KB), STOR 4 stránky (16 KB, víc než okno TCP 11,7 KB). Když je pool nedá, odpověď `451`.
  Data jdou do TCP bez kopie (halda lwIP 16 KB je sdílená s telnetem a NET): bajt kruhu se přepíše až po potvrzení
  od klienta a stránky se vrátí, až v lwIP nic z nich není. U STOR se okno TCP otevře (`tcp_recved`) až po zápisu
  na kartu, takže pomalá karta odesílatele přibrzdí.
- **Kroky:** nejvýš 2 KB ze SD nebo na SD za průchod hlavní smyčky, LIST 16 položek. Hlavní smyčka při FTP nejvýš
  15–20 ms (čtení, zápis, výpis), 28 ms při smazání 4 MB souboru a 33 ms u nové složky (FatFs maže 32 KB), stejně
  jako web.
- **Časové limity:** datové spojení, které nepřijde nebo se 30 s nehne, skončí `425`/`426` (u Unicardu viselo
  navždy); relace bez příkazu a přenosu 10 min `421`; klient, který zmizí bez FIN, zmizí díky TCP keepalive.
  Odpověď, která se nevejde do fronty (klient nečte), relaci zavře (Unicard ji tiše zahodil). Obě chyby Unicardu jsou
  zapsané v jeho repech (mk4 `docs/vyvoj.md`, mk3b `CLAUDE.md`).
- **lwIP:** `MEMP_NUM_TCP_PCB_LISTEN` 10 (FTP a pasivní data), `MEMP_NUM_TCP_PCB` 20.

## Ověření (2026-11-18, DPI-1L rev 1.2, `tools/hwtest/ftptest_dpi.py`)

63 zkoušek, 0 chyb: zkoušky Unicardu (TYPE, EPSV, 12× PASV/EPSV bez přenosu, RETR bez PASV, ABOR během RETR, PASV
a QUIT, 5× odpojení uprostřed RETR, PORT, curl), pravidla DPI (`SECRET.INI`, obraz v použití `450`, `/DPI`, dočasné
jméno), české názvy, RNFR/RNTO do složky i do sebe, APPE, REST u RETR i STOR, přerušený STOR, třetí relace `421`.
**RETR 4 MB za 6,2 s (660 KB/s), STOR 4 MB za 5,0 s (820 KB/s)**, CRC32 shodné. Datové spojení, které nepřijde:
`425` přesně po 30,0 s, relace jede dál.
