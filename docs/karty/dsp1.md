# DSP-1: deska dvou sériových kanálů (2× 8251)

DPI emuluje desku **DSP-1** (Tesla Elstroj, 3WN 120 05) se dvěma USART 8251. Linky vedou do PC stejně jako
u DSM-1: přes druhý COM port USB DPI, nebo přes telnet či surové TCP po Wi-Fi. Kód `common/dsp1.c`, převzato ze
SAPIemu (`src/cards/dsp1.cpp`, `src/chips/i8251.cpp`, popis `docs/desky/DSP-1.md`). Software: XMODEM programy
J. Bíby `DOPCP` (soubor do PC) a `DOCPMP` (soubor z PC), varianty `…X3` pro druhý konektor.

## Registry

| Port (J. Bíba) | Funkce |
|---|---|
| 48h / 49h | kanál 2 (konektor X2): data / řízení a stav 8251 |
| 4Ah / 4Bh | kanál 1 (konektor X3): data / řízení a stav |
| 4Ch | maska přerušení (jen zápis) |

- Horní číslici portů volí přepínač SA2, dolní SA1 (každá funkce na X0/X8, X2/XA, X4/XC).
- **Rychlost:** SA3 (kanál 2) a SA4 (kanál 1), N = 0..6: TxC = RxC = 153,6 kHz / 2^N (N = 6: 3,2 kHz). S násobkem
  ×16 v instrukci módu je N = 0 9600 Bd.
- **8251:** po resetu je první zápis do řídicího portu instrukce módu (asynchronní: násobek, délka znaku, parita,
  stop bity), další jsou příkazy (TxEN, RxE, ER, IR = vnitřní reset). Stav: TxRDY, RxRDY, TxE, OE, DSR.

## Nastavení za běhu (2026-10-28, jako DSM-1V)

`lines set <port> baud|charset|xmodem <hodnota>` v konzoli (i MCP `console`) a na webu u karty na stránce Emulované
karty: rychlost (přepínač SA3 / SA4: 9600, 4800, 2400, 1200, 600, 300 nebo 200 Bd při ×16, do `DPI.INI` jako
`rate_x2` / `rate_x3` = N), čeština UTF-8 / binary (jen na telnetu) a rozpoznávání XMODEMu (`charset_x2/_x3`,
`xmodem_x2/_x3`; popis v `karty/dsm1.md`). Platí hned bez restartu DPI a zapíše se do `DPI.INI`. Na panelu v obrázku
rámu je u konektorů X2 a X3 port, rychlost a převod. Ověřeno na DPI-1 (DSP-1 na zkoušku zapnutá, X2 telnet 2325);
Martin pak DOPCP a DOCPMP přes DSP-1 tam i zpět v pořádku (0.5.3, 28. 10.).
Bez klíčů jako skutečná karta: bajty beze změny, bez rozpoznávání.

## Jak to emuluje DPI

- **Registry 8251** jsou na jádru 1, **linka** na jádru 0 jako u DSM-1. Znak trvá podle rychlosti a formátu
  (start, data, parita, stop bity). Další znak z PC přijde až po přečtení předchozího: deska měla RTS a programy
  J. Bíby ho zvedají jen při čekání na znak.
- **CTS a DSR** (kabel): výchozí je „připraven“ (`cts=1`), nebo jen při připojeném terminálu (`cts=connected`).
- **Druhý COM port USB** má jen jedna karta (`usb_serial_claim`): když ho má DSM-1, DSP-1 dostane telnet nebo TCP.
- Synchronní mód se přijme, ale nic se nevysílá. Přerušení (INT0 přes masku) se neemuluje.

## `DPI.INI`

```ini
[card.dsp]
type=DSP-1
;high=4                 ; SA2: horní číslice portů
;ch2=X8                 ; X0, X8 nebo none (SA1); ch1=XA (X2, XA, none); mask=XC (X4, XC, none)
;rate_x2=0              ; N kanálu 2 (SA3), rate_x3 kanálu 1 (SA4)
backend_x2=raw:2325     ; usb | telnet:port | raw:port | none | usb,raw:port (obojí, dsm1.md)
backend_x3=raw:2326
;cts=1                  ; connected = jen s připojeným terminálem
```

Pro XMODEM je lepší `raw` než `telnet`: telnet zdvojuje bajt FFh a spoléhá na vyjednání binárního režimu.

## Na PC

`tools/xmodem_tcp.py` je XMODEM (součet, 128 B) přes TCP, protistrana programů J. Bíby:

```sh
python tools/xmodem_tcp.py recv soubor.bin --port 2325    # pak v CP/M: DOPCP SOUBOR.TXT
python tools/xmodem_tcp.py send soubor.bin --port 2325    # pak v CP/M: DOCPMP SOUBOR.TXT
```

Funguje i s DSM-1, když má `backend=raw:port`.

## Konzole

`cards`: pro každý kanál port, instrukce módu a poslední příkaz 8251, CTS, PC strana (připojeno), počty odeslaných
a přijatých znaků, maska přerušení.

## Výsledky (2026-10-15, `docs/mereni.md`)

| Zkouška | Výsledek |
|---|---|
| `DOPCP C:RTC421.MAC` (X2, 48h, raw TCP 2325) | 110 paketů za 27 s, data shodná s originálem (14 009 B bez výplně ^Z) |
| `DOCPMP B:T.MAC` z PC, pak `DOPCP B:T.MAC` | PC → SAPI (disketa B: na RPD-1) → PC beze změny, 33 s a 27 s |
| `DOPCPX3 C:RTC421.COM` (X3, 4Ah, port 2326) | 1408 B za 6 s, shodné |

## Oprava příjmu po dlouhém klidu (2026-10-17)

Stejná chyba jako u DSM-1 ([dsm1.md](dsm1.md)): po 35,8 minutách bez přijatého znaku čekal další znak z PC až
36 minut. Opraveno (`rx_ready` nejvýš jeden znak dopředu).

Ověřeno 2026-10-17 na DSM-1 (COM18, CP/M J. Bíby): po 37 minutách bez znaku z PC došel Enter a výzva `A>` se
vrátila za 0,31 s. DSP-1 má stejný kód, samostatně nezkoušená.
