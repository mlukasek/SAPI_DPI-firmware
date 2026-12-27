# DSM-1 / DSM-1V: sériová karta a kazeta

**Dvě karty** (2026-10-19, dávaly se dvě DSM-1): `[card.dsm.2]`, kanály obou karet na 10h, 14h, 18h, 1Ch
(jádro 1 je najde podle bitů 3–2 portu), druhá karta `backend=telnet:2324`. Kazeta jen u první DSM-1.

DPI emuluje sériovou kartu **DSM-1** (jeden kanál a kazeta) nebo **DSM-1V** (dva kanály,
bez kazety). Linka vede do PC přes **druhý COM port USB** DPI nebo přes **telnet / TCP** po Wi-Fi.
Kazeta je v souborech `.DTP` (formát „bajty s mezerami“, rozhodl Martin 2026-10-15).

## Registry (jako SAPIemu `src/cards/dsm1.*`, DMR-1)

| Port | Zápis | Čtení |
|---|---|---|
| +0 | modem: b7 IER, b6 IET, b5 relé motoru (DSM-1), b4 KAZ (DSM-1: UART na kazetě), b3 RD, b2 BRK, b1 DTR, b0 RTS | b7 /CTS, b6 /DSR, b5 /DCD (0 = PC připojené), b4 RXD, b3 PE, b2 FE, b1 OE, b0 INTR |
| +1 | UART: b0 bez parity, b1 2 stop bity, b3–2 délka slova, b4 sudá parita | b7 DR, b6 TBRE, b5–0 = 1 |
| +2 | data k odeslání | přijatá data |
| +3 | reset UART | FFh |

- **Časování jako skutečná linka** (podle SAPIemu `mhb1012.cpp`): znak z datového registru jde do posuvného registru,
  až je předchozí venku (TBRE je pak hned zase 1), a odchází jeden čas znaku. Přijatý znak je čas znaku „na lince“,
  než se nastaví DR. Další znak se z PC bere až po přečtení předchozího, takže rychlé PC nezpůsobí přetečení.
- Registry obsluhuje jádro 1 (devio), čas znaků a PC stranu jádro 0 (`dsm1_poll`).
- **Neemulováno:** přerušení INT0 (software se dotazuje, propojky zůstávají v BM; bit INTR ve stavu ano)
  a zámek resetu UARTu DSM-1V, který čeká na čtení paměti (DPI nevidí paměťové cykly).

## PC strana

- **`usb`:** druhý virtuální COM port DPI („DPI serial (DSM-1)“, u autora **COM18**). DCD je aktivní, dokud má
  terminál port otevřený (DTR). Bajty mezi TinyUSB a kartou přesouvá callback SOF každou 1 ms (`common/usb.c`),
  protože TinyUSB běží v přerušení `pico_stdio_usb` a jeho zámek je soukromý. Rychlost portu v terminálu nehraje roli.
  Reset do BOOTSEL přes 1200 Bd zůstal jen na konzoli (rozhraní 0).
- **`telnet:port`, `raw:port`:** TCP server na adrese DPI v Wi-Fi, jeden klient. Nový klient linku převezme a staré spojení DPI ukončí (jako přepojený kabel); nečinného klienta se po 20 s zeptá (TCP keepalive, 4× po 5 s) a mrtvé spojení uvolní (od 2026-10-21: mrtvé spojení po ztrátě paketů ve Wi-Fi drželo linku 16 min a nová spojení DPI odmítala). DCD je aktivní, dokud je připojený.
  Telnet pošle `IAC WILL ECHO` a `IAC WILL SGA` (znakový režim, bez místní ozvěny), z příchozích dat vyřadí příkazy
  IAC, `IAC IAC` je FFh, `CR NUL` i `CR LF` jsou CR (`common/tcpser.c`). Raw posílá bajty, jak jsou.
- **`usb,telnet:port`** (nebo `usb,raw:port`, 2026-10-17): obojí naráz (`common/serline.c`). Co SAPI pošle, jde
  na USB i do TCP, přijímá se z obou, DCD je aktivní, když je připojené aspoň jedno. S USB kabelem tedy COM18,
  bez něj telnet přes Wi-Fi, nic se nepřepíná. DSP-1 umí totéž.
- **Kdo je na lince:** příkaz `lines` (i na webu na stránkách Emulované karty a Síť) ukáže u každé linky TCP port
  s adresou klienta a dobou spojení, stav USB COM portu a DCD.

### Čeština: `charset=utf-8`

SAPI píše česká písmena v KOI-8čs2 (C0h–FFh: jména souborů z `DPI DIR`, texty programů), terminál na PC
(Tera Term, PuTTY) čeká UTF-8 a bez převodu je vynechá. `charset=utf-8` u linky (`charset_b` pro DSM-1V B,
u DSP-1 `charset_x2`, `charset_x3`) převádí na straně **telnetu** oběma směry: písmeno KOI-8čs2 jde do terminálu
jako UTF-8, napsané písmeno z terminálu do SAPI v KOI-8čs2, a které KOI-8čs2 nemá, v ASCII podobě (ß jako ss).
USB COM port a raw zůstávají bajt po bajtu. Semigrafika 80h–BFh přijde jako `_`. V terminálu nastavit
kódování UTF-8 (Tera Term: Setup → General → Language UTF-8 a Terminal → Coding UTF-8).

**Výchozí hodnoty (Martin 2026-10-28):** bez klíčů v `DPI.INI` se linka chová jako skutečná karta: bajty beze
změny (`charset` none) a bez rozpoznávání XMODEMu (`xmodem=0`). Vzorová karta (`sd/card/DPI/DPI.INI`) a konfigurace
autora mají na lince 10h výslovně `charset=utf-8` a `xmodem=1`, aby to fungovalo všem a bylo vidět, že je to
zapnuté.

**XMODEM se pozná sám (2026-10-28, `xmodem=1`, bez klíče vypnuto; `xmodem_b` pro linku B, u DSP-1
`xmodem_x2/_x3`; telnet i USB, s převodem i bez něj):** přenos DPI pozná podle hlavičky paketu (SOH 01h nebo STX 02h, číslo bloku n,
FFh − n; i XMODEM-1K a YMODEM) v kterémkoli směru, nebo podle NAK, který pošle SAPI (přijímač žádá o první paket).
Během přenosu:
- **převod češtiny je vypnutý** (mění bajty od 80h výš);
- **do PC jde jen protokol:** když SAPI posílá, celé pakety, EOT a CAN; když SAPI přijímá, ACK, NAK a CAN. Text,
  který program na SAPI mezi tím píše na tutéž linku (DOPC10 „Vysilam paket NN“, DOCPM10 „Cekam paket #NN“,
  chybové hlášky), DPI zahodí. Proč: Tera Term při čekání na paket bere každý jiný bajt jako smetí a **zahodí celý
  svůj buffer, i paket za ním**, a „C“ z „Cekam“ si při odesílání vyloží jako žádost o CRC. Na skutečné lince
  9600 Bd přicházely text a paket po znacích s odstupem, přes TCP přijdou v jednom kuse (zjištěno 2026-10-28
  prostředníkem mezi Tera Termem a DPI, `docs/mereni.md`). Programy J. Bíby píšou „Vysilam paket NN“ před každým
  paketem, nejen při chybě.

Konec paketu DPI pozná podle kontroly, která sedí: za daty (128 nebo 1024 B) buď součet (1 B), nebo CRC-16 (2 B);
co si přijímač vyžádal (C nebo NAK), rozhodne jen při shodě obou (1 z 256). Dřív se délka brala z posledního C/NAK
od PC a když byl zastaralý, prošel do PC první bajt textu za paketem (Tera Term na DPI-1L po 2 paketech spadl).
Přenos končí potvrzeným EOT, CAN (zrušení), 6 s bez bajtu (víc než 4 s opakování DOPC10/DOCPM10), nebo když po NAK
od SAPI do 10 s nepřijde paket (nebyl to XMODEM). Aby hlavičku viděla včas, podrží DPI první dva bajty možné
hlavičky: na straně PC aspoň 30 ms, na straně SAPI tři znaky linky (Ctrl-A nebo Ctrl-B napsané samotné jdou dál po
té chvilce). ZMODEM se nepozná. `lines` ukáže „XMODEM auto“, během přenosu „XMODEM now“.

**Tera Term a programy J. Bíby (DOCPM10/DOPC10 na 10h, DOCPM/DOPC na 14h):**
- **SAPI → PC (DOPC):** spustit `DOPC10 SOUBOR`, pak v Tera Termu File → Transfer → XMODEM → Receive. Pořadí je
  jedno, ale chvilku počkat: když program skončí chybou (např. „** Soubor nejde otevrit“ při překlepu) a Receive už
  běží, Tera Term hlášku zahodí jako smetí a jen čeká. **Když se přenos nerozběhne, zrušit ho a podívat se na
  terminál.**
- **PC → SAPI (DOCPM):** spustit `DOCPM10 SOUBOR`, **počkat na hlášku „Cekam paket #01“** a teprve pak v Tera
  Termu Send. DOCPM10 tu hlášku vypíše dřív než první NAK; běží-li Send už předtím, Tera Term z jejího „C“ usoudí
  na CRC a přenos se nepovede (DPI ho poznat nemůže, ten text mohl být i v návodu nebo výpisu). Po startu Send si
  Tera Term buffer vyprázdní a čeká na NAK, který DOCPM10 pošle po prvním timeoutu (asi 4 s).
- Během přenosu se v terminálu průběh programu neukazuje (jen dialog Tera Termu), po konci zase ano („Prenos
  kompletni“).
- Ověřeno 2026-10-28 s autorem: Tera Term přes telnet, DPI-1, 9600 i 115200 Bd, binary i UTF-8, oba směry
  (TD.MAC tam a zpět).

**Nastavení za běhu (2026-10-28; DSP-1 totéž, `karty/dsp1.md`):** `lines set <port> baud <50-460800> | charset utf-8|binary | xmodem on|off`
v konzoli (i MCP `console`) a na webu u karty na stránce Emulované karty (Emulated cards) (rychlost, UTF-8 / binary, poznat XMODEM;
co zaškrtávátko dělá, řekne otazník vedle něj, 2026-12-27). Platí
hned bez restartu DPI a zapíše se do `DPI.INI` (`LOG.TXT`: „DPI.INI [card.dsm] … applies now and saved“). Na
panelu emulované DSM-1V v obrázku rámu je u každé linky místo K3/K2 port, rychlost a převod (`UTF-8` nebo `BIN`,
s rozpoznáváním XMODEMu `… XM`; při přenosu oranžově `XMODEM`). Rychlost odpovídá propojkám skutečné karty: jak
rychle Z80 znaky dostává a posílá; na straně PC (telnet, USB) jinak nehraje roli. Skutečná DSM-1 autora má 9600 Bd
(DOPC10 to vypisuje); s filtrem výše chodí Tera Term i na 115200 Bd. **Vyšší rychlosti (2026-10-28):** `lines set`
a web do 460800 Bd jako skutečná karta (Liborova umí 230400 a 460800), `DPI.INI` ručně do 921600. Linka nic
neztratí, ale CP/M přes BDOS stihne jen ~1,8 KB/s (`TYPE` 40 KB za ~23 s při 115200 i 921600 Bd, Z80 čte stav
jen 3× na znak, čeká sám na sebe) a XMODEM s programy J. Bíby se nezrychlí (`docs/mereni.md`). Zrychlit by se
mohl jen vlastní program, který port čte v těsné smyčce.

### Telnet nebo raw

Pro práci v CP/M **telnet**. DPI terminálu řekne, ať neopakuje znaky sám a posílá každou klávesu hned, a Enter
převede na CR. **Raw** je pro přenos souborů (XMODEM, `tools/xmodem_tcp.py`), kde se nesmí měnit žádný bajt.

- **PuTTY:** Connection type **Telnet**. V raw režimu PuTTY sám opakuje psané znaky a posílá celý řádek až po
  Enteru zakončený CR LF: `DIR` se vypíše dvakrát a LF zastaví výpis po první položce (`DIR` v CP/M končí při
  stisku klávesy). Kdo chce raw, nastaví v PuTTY Terminal → Local echo a Local line editing na **Force off**.
- **Tera Term:** Telnet i raw (TCP port, bez telnetu) fungují, Enter posílá CR.
- Do 2026-10-17 předával telnet CR LF beze změny a PuTTY mělo stejný problém jako v raw (oprava v `tcpser.c`).

**XMODEM přes telnet** (DOCPM10/DOPC10 na 10h, DOCPM/DOPC na 14h; ověřeno 2026-10-21 na 1200–115200 Bd, `mereni.md`)
funguje s rozpoznáváním (`xmodem=1`, výše) s převodem i bez něj; bez rozpoznávání jen s `charset=none`. Klient musí
dodržovat telnet: CR posílá jako CR NUL (DPI bere CR NUL i CR LF jako CR a NUL/LF zahodí) a FFh dvakrát (DPI posílá
FFh také dvakrát); Tera Term to dělá. Jinak raw nebo USB. Programy J. Bíby píšou průběh na tutéž linku a mezi pakety
ji nečtou: paket poslat až po chvíli ticha (s rozpoznáváním ten text do PC nedojde).
**Linka z PC je bezztrátová:** další znak jde do přijímače, až Z80 přečte předchozí, nic se nepřepíše. Co PC pošle
dopředu (třeba NAK opakovaný během úvodního textu DOPC10), přijde Z80 celé po jednom; skutečná UART by staré znaky
přetečením ztratila. DOPC10 pak bral staré NAKy jako odpověď na paket. Přijímač na PC má NAK posílat až po tichu.

### CP/M přes Wi-Fi bez USB

1. `DPI.INI` (na webu Configuration → DPI.INI): `[card.dsm] backend=usb,telnet:2324`, Save, Restart DPI.
2. Terminál na `dpi.local`, port 2324, Telnet. Port 23 je konzole DPI, ne linka SAPI.
3. Reset SAPI (web, tlačítko RESET na zdroji v rámu). BIOS při startu uvidí DCD a dá konzoli CP/M na linku.
   ECMON se po zapnutí ptá na systém: `3`.

## `DPI.INI`

```ini
[card.dsm]
type=DSM-1V             ; DSM-1 (kanál a kazeta) nebo DSM-1V (dva kanály)
base=18h                ; kanál A: 10h, 14h, 18h, 1Ch
baud=9600               ; DSM-1 výchozí 600, DSM-1V 115200; 50-921600 (lines set a web do 460800)
backend=usb             ; usb | telnet:2323 | raw:2324 | none | usb,telnet:2323 (obojí)
charset=utf-8           ; telnet strana: KOI-8čs2 <-> UTF-8 (bez klíče, none, binary: bajty, jak jsou)
xmodem=1                ; XMODEM se pozná, převod se vypne a do PC jde jen protokol (bez klíče 0; charset_b, xmodem_b)
base_b=1Ch              ; DSM-1V kanál B (bez něj vypnutý)
baud_b=115200
backend_b=telnet:2323   ; USB má jen jeden kanál; jen DSM-1V, u DSM-1 se nečte
```

**2026-10-15 večer Martin fyzickou DSM-1V vyndal a emulovaná DSM-1 běží na 10h:** konzole ECMONu a CP/M na COM18
(DCD = terminál otevřený), XMODEM přes konzoli, kazeta TOOL 80 30/30 bloků (`docs/mereni.md`). Předtím byla
fyzická DSM-1V na 10h a 14h a emulace na 18h a 1Ch. Při změně stačí
`base=10h` (konzole ECMON, DCD podle terminálu) a `base_b=14h`.

## Kazeta DSM-1 (19b)

- **Formát `.DTP`** („bajty s mezerami“, `tools/tape.py`): hlavička `DPITAPE` + verze 1, pak bloky: mezera
  v µs (čas pásky od konce předchozího bloku), počet bajtů, délka rámce v bitech (11 = 8N2 jako MIKOS) a bajty,
  které jdou těsně za sebou při 2400 Bd. Formát přesně zachytí, co vidí UART: znaky, jejich čas a mezery mezi bloky.
  Na tom závisí čtečka MIKOS (SINC čeká 10 ms bez znaku, mezery mezi bloky aspoň 70 ms).
- **Páska se hýbe** jen při KAZ = 1 a sepnutém relé (bit 5), jako magnetofon s dálkovým ovládáním. RD = 1 přehrává,
  RD = 0 nahrává, tlačítka se nemačkají. Při KAZ běží UART na 2400 Bd a terminál je odpojený (DCD neaktivní).
- **Přehrávání:** bajt jde do přijímače v okamžiku, kdy na pásce skončí jeho znak. Páska nečeká: když ho Z80
  nestihne přečíst, nastane přetečení (OE), stejně jako u skutečné karty.
- **Nahrávání:** znaky z vysílače se ukládají s časem pásky. Znaky těsně za sebou tvoří blok, mezera začne nový
  blok. Nahrávání přepíše pásku od místa pod hlavou do konce (soubor se tam zkrátí). Blok se zapíše a `f_sync` po
  skončení bloku (nejvýš 1024 bajtů najednou), po zastavení motoru nebo po změně režimu.
- **Soubory** jsou ve složce `/TAPE`. V `DPI.INI` `[card.dsm] tape=/TAPE/TOOL80.DTP`, `tape_wp=1` (ochrana proti
  zápisu). Kazetu má jen `type=DSM-1`.
- **`tools/tape.py`:**
  - `wav2dtp` převede nahrávku (WAV, libovolná frekvence) demodulátorem podle SAPIemu (`TapeDeck::demodulate`:
    Schmittův obvod na 25 % obálky, fázové rozhodování bitů, mřížka podle průchodů uprostřed bitů);
  - `dtp2wav` vyrobí WAV 48 kHz, 20 vzorků na bit, mezery jako klidový tón (pro přehrání do skutečného SAPI);
  - `info` vypíše bloky a u bloků MIKOS typ, číslo, jméno a kontrolní součet.
  - MP3 nejdřív převést na WAV, např. v SAPIemu (uložit kazetu jako WAV).

## Konzole

- `cards`: u DSM-1 rychlost, formát, modem, DR, TBRE, DCD, PC strana, počet odeslaných a přijatých znaků; kazeta.
- `tape [load <soubor> [wp] | new <soubor> | eject | rewind | wp on|off]`: magnetofon DSM-1.

## Zajímavá místa v kódu

- `tud_sof_cb` v `common/usb.c`: jediné místo, kde se volá TinyUSB pro druhý CDC. Hlavní smyčka zapisuje a čte
  jen kruhové buffery, oba konce jsou na jádru 0, stačí bariéra překladače.
- `run` v `common/dsm1.c`: vysílač a přijímač s časem znaku z `time_us_32`. Porovnání času jen rozdílem se znaménkem.
- `telnet_byte` v `common/tcpser.c`: malý stavový automat na IAC a CR NUL.
- `tape_play` v `common/tape.c`: čas pásky běží jen při sepnutém motoru. Bajty se čtou ze souboru až ve chvíli,
  kdy na ně páska dojde, takže kazeta může být libovolně dlouhá.

## Výsledky (2026-10-15, `docs/mereni.md`)

| Zkouška | Výsledek |
|---|---|
| Windows | nový port **COM18** (MI_04), konzole dál COM14 |
| DSM-1 na 10h jako konzole ECMONu (DSM-1V venku), COM18 | ECMON a CP/M na COM18 („CON: … (DSM1.1)“), výpisy 3× shodné, XMODEM `TAPET.COM` 17 KB, kazeta: zápis a přehrání 3 bloků, TOOL 80 30/30 součtů MIKOS |
| DSM-1 na 18h, 9600 Bd, USB, program `DSMT` pod CP/M | modem 10h (DCD aktivní), UART 7Fh, pozdrav došel, 224 znaků ozvěnou beze změny (asi 540 znaků/s tam i zpět) |
| DSM-1V B na 1Ch, 115200 Bd, telnet 2323 | vyjednání `FF FB 01 FF FB 03`, 416 znaků ozvěnou beze změny (asi 3900 znaků/s) |
| DSM-1V A (USB) a B (telnet) zároveň | oba kanály v pořádku |
| `tape.py wav2dtp` na nahrávkách z archivu (TOOL 80, TOOL 48, BASIC EX) | 30, 58 a 30 bloků, všechny kontrolní součty MIKOS OK, 0 chyb rámce |
| přehrání TOOL 80 do Z80 (program `TAPET R` pod CP/M) | 30 bloků, 8250 bajtů, 30 součtů OK, 0 přetečení, v reálném čase |
| nahrání 3 bloků (`TAPET W`), převinutí, přehrání | 3 bloky, 204 bajtů, soubor na PC odpovídá tomu, co Z80 poslal |

## Oprava příjmu po dlouhém klidu (2026-10-17)

Znak z PC (USB i telnet) do emulovaného 8250 čekal po 35,8 minutách bez jediného přijatého znaku až dalších
36 minut: začátek příjmu se počítal od `rx_ready` (konec minulého znaku) se znaménkovým rozdílem časů
`time_us_32` a starý čas vypadal jako budoucnost. Výpis ze SAPI do PC chodil, klávesy ne, Z80 čekal na portu 11h.
Teď `rx_ready` platí, jen když je v budoucnosti nejvýš o dobu jednoho znaku. Stejně opraveno v DSP-1. Nejspíš to
bylo i „COM18 po hodinách bez dat“ ze 16. 10. (`docs/mereni.md`).

Ověřeno 2026-10-17 na DSM-1 (COM18, CP/M J. Bíby): po 37 minutách bez znaku z PC došel Enter a výzva `A>` se
vrátila za 0,31 s. DSP-1 má stejný kód, samostatně nezkoušená.
