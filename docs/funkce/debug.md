# Lehký debugger: zastavení přes NMI, registry, body přerušení, krokování (jen DPI-1)

Plán bod 7, etapy 1 a 2 2026-10-20, etapa 3 2026-10-23. Program SAPI se zastaví přes **NMI**, DPI ukáže všechny
registry, dají se změnit a program pokračuje (etapa 1). **Body přerušení** jsou instrukce `RST 30h` na místě
instrukce, **krok** je dočasný bod přerušení tam, kam instrukce půjde (etapa 2). **Podmíněné body** (registr nebo
bajt paměti proti hodnotě, „každý n-tý“), **krok přes celou smyčku** a **běh na adresu** (etapa 3). Disassembler Z80
je v prohlížeči, mnemoniky **Zilog nebo Intel 8080**. Bez zásahu do PIO (`devio1` zůstává, jak je): jen bus master
a NMI.

Kód: `firmware/debug.c`, kam instrukce jde `firmware/z80next.c`, obsluha NMI `tests/z80/dbgstub.asm`
(→ `firmware/dbgstub.h` přes `tools/gen_dbgstub.py`), stránka Debug a disassembler `z80dis()`
ve `firmware/web/index.html`.

## Zastavení a registry (etapa 1)

- **Půjčená RAM 0066h–00D1h** (108 B na stránce 0): DPI ji bus masterem přečte a odloží, zapíše tam obsluhu
  (73 B na 0066h) a nuly, pak stáhne /INT1 (bit INT1 latche U9; NMI bere sestupnou hranu).
- **Obsluha** uloží SP do SSP (00B4h), vlastní zásobník pod 00D2h: `AF BC DE HL IX IY`, pak `AF' BC' DE' HL'`
  a nakonec `I` s příznaky z `LD A,I` (P/V = IFF2, tedy jestli byla přerušení před NMI zapnutá). R uloží na 00B6h.
  Nastaví STATE (00B7h) = 1 a čeká, až DPI zapíše CMD (00B8h) = 1.
- **/INT1 drží DPI dole, dokud obsluha nehlásí STATE = 1.** Pak zapíše na 0066h `RETN` (ED 45) a teprve potom
  /INT1 pustí. Další NMI (zákmit náběžné hrany, cizí puls) se tak hned vrátí do čekací smyčky; jeho návratová
  adresa padne do volných 2 B pod registry (00BAh–00BBh). Proč: viz „Dvojité NMI“ níž.
- DPI přečte proměnné a registry jedním čtením (00B4h–00D1h) a PC na adrese SSP (návratová adresa NMI).
  SP programu = SSP + 2. Když je PC v obsluze samé, varuje „PC in the handler (an NMI twice?)“.
- **Změna registru** = zápis do uložené kopie v půjčené RAM. PC se zapíše na SSP. SP posune návratovou adresu
  (PC jde na nové SP − 2, SSP = SP − 2).
- **Pokračování:** DPI zapíše na EIOP (00ACh, bajt před `RETN`) `EI`, když měl program přerušení zapnutá (P/V
  z `LD A,I`), jinak `NOP`, a CMD = 1. Obsluha obnoví registry (i `LD I,A`), STATE = 2, `LD SP,(SSP)`, EIOP
  a `RETN`. `EI` je tam proto, že každé další NMI během zastavení vynuluje IFF2 a samotné `RETN` by přerušení
  nevrátilo. DPI počká na STATE = 2, 200 µs a vrátí odložených 108 B.
- Zastavený Z80 se točí ve smyčce obsluhy a přerušení (/INT0) nebere. Při zastavení odmítnou `bus nmi`,
  `bus go`/`bus run` (NMI by už obsluze neublížilo, ale program by nespustilo). `dpi keep` a restart DPI napřed
  pokračují a body přerušení zruší.

## Body přerušení a kroky (etapa 2)

- **Bod přerušení:** DPI odloží bajt programu a zapíše tam F7h (`RST 30h`), zápis ověří čtením (ROM: chyba).
  Nejvýš 8 bodů. Dokud je nějaký nastavený, je na 0030h–0037h (obsah programu odložený, jako u 0066h):

  ```text
  0030h  ED 73 36 00   LD (0036h),SP    Z80 řekne, kde je (SP po RST, na něm adresa bodu + 1)
  0034h  18 FE         JR $             a čeká
  0036h  00 00                          sem SP
  ```

- `debug_poll` v hlavní smyčce čte každých 10 ms 0036h (2 bajty bus masterem, asi 30 µs, tedy 0,3 % času Z80).
  Když tam není nula, zastaví Z80 přes NMI jako `debug stop`. Z80 stojí na 0034h (nebo 0030h): PC = slovo na
  zásobníku − 1 (adresa bodu), návratová adresa RST se ze zásobníku sundá (na její místo jde návratová adresa NMI
  s PC bodu) a 0036h se vynuluje. Na konzoli `[debug] stopped at 901Fh (breakpoint)`, web se obnoví sám.
- **Krok (`step`):** z bajtů na PC a registrů spočítá `z80next()` délku instrukce a kam půjde: podmínky podle
  příznaků (a B u DJNZ), RET/RETI/RETN na slovo na SP, `JP (HL)`/`(IX)`/`(IY)` na registr, CALL a RST dovnitř. Tam
  dočasný bod, bod na PC (je-li) se na tu chvíli vyndá, pokračování, a do 300 ms je Z80 zpět zastavený (jinak
  „a step not ended yet“ a dočasný bod chytí `debug_poll` později, třeba po HALT).
- **Přes (`over`):** CALL, CALL cc (splněná) a RST jako jedna instrukce: dočasný bod za ní. Když podprogram narazí
  na bod přerušení, zastaví se tam (krok se zruší).
- **Instrukce, která skočí sama na sebe** (`JR $`, `DJNZ $`): krok jde druhou cestou (DJNZ $ doběhne celé), bez
  druhé cesty (`JR $`) ho DPI odmítne.
- **Pokračování z bodu přerušení:** napřed krok (bod vyndaný), pak bod zpět a pokračování. Když krok nejde (další
  instrukce v ROM), bod se vyndá, Z80 pokračuje a za 2 ms se bod vrátí.
- **Paměť během bodů:** výpis (Memory, `bus dump`, `bus peek`, disassembler) ukazuje na bodech a na 0030h–0037h
  bajty programu, ne F7h a smyčku. Zápis tam jde do odložené kopie. Když program bod sám přepíše (nový program
  nahraný přes `bus load`), ukáže se jeho bajt a při zrušení se nic nevrací.
- **Reset nebo vypnutí SAPI:** DPI body zapomene a do 300 ms od běhu SAPI vrátí své bajty (na bodech, 0030h,
  0066h), jen kde ještě jsou. Při samotném resetu zápis neprošel, proto až potom.
- `bench test` při zastavení i s body přerušení odmítne (přepisuje paměť).

## Podmínky, smyčky, běh na adresu (etapa 3)

- **Podmíněný bod:** `debug break <adresa> if <podmínka> [every <n>]`. Podmínka je registr nebo bajt paměti,
  porovnání a hodnota hex: `A=03`, `HL>=2000`, `B<>0`, `SP<9000`, `I=00`, `(HL)=FF`, `(IX)<80`, `(9000)!=00`
  (operátory `= == != <> < > <= >=`; registry jako u `debug set`, závorky jen HL, IX, IY nebo adresa). Bez mezer.
- Bod je pořád `RST 30h`: Z80 se na něm zastaví vždy, DPI vyhodnotí podmínku na registrech v obsluze (bajt paměti
  čte bus masterem) a když neplatí, **hned pokračuje** (krok přes instrukci bodu a bod zpět, jako u `go`).
  Každý průchod tak stojí asi 10 ms (čtení 0036h každých 10 ms, NMI, krok); smyčka s bodem uvnitř běží pomalu.
- **`every n`** (i `count n`): zastaví jen při každém n-tém průchodu se splněnou podmínkou (bez podmínky každý
  n-tý průchod). DPI počítá splnění („hits“), ukazuje je konzole i web; nové `break` na stejné adrese podmínku,
  `every` i počet přepíše.
- **Over na smyčce:** když `over` stojí na skoku zpět, který má i druhou cestu na další instrukci (`DJNZ`,
  `JR cc`, `JP cc` dozadu), dá dočasný bod jen za něj a smyčka doběhne celá (důvod zastavení „loop“). Bod přerušení
  uvnitř smyčky zastaví dřív (podmíněný jen když platí; neplatný DPI přeskočí a krok pokračuje).
- **Běh na adresu:** `debug to <adresa>` dá na adresu bod (důvod zastavení „run to“), který po zastavení zmizí;
  při zastavení program rovnou pokračuje. Bod přerušení po cestě zastaví dřív, „to“ pak zůstává čekat
  (`debug` ukáže `on to 0118 (run to)`), `debug clear all` ho zruší.
- Smyčka bodů s neplatnou podmínkou, které na sebe ukazují: DPI je objede bez rekurze, po 1000 kolech v řadě
  zastaví s hlášením.

## Dvojité NMI (2026-10-23)

- Při testu etapy 3 se jednou (z asi 40 zastavení) Z80 zastavil s PC 006Ah v obsluze: NMI přišlo podruhé hned po
  první instrukci obsluhy (`LD (SSP),SP`), na zásobníku pod sebou 006Ah, 0034h (smyčka bodu) a 010Bh (RST 30h).
  Obsluha tím přepsala SSP a druhé vstoupení by bralo registry obsluhy. Debugger pak ukazoval nesmysly.
- DPI tehdy dávalo puls 2 µs přes latch U9. Do latche za tohoto stavu (emulace RAM-1V vypnutá) zapisuje jen jádro 0
  s vypnutým přerušením, softwarový souběh to tedy není. Nejpravděpodobnější je zákmit při náběžné hraně /INT1
  (otevřený kolektor a pull-up, pomalý náběh), neměřeno.
- **Oprava:** /INT1 dole až do STATE = 1, pak `RETN` na 0066h, pak /INT1 nahoru (náběžná hrana už jen do smyčky
  `wait`), proměnné o 2 B níž, `EI` na EIOP podle IFF2. Ověřeno: 30 NMI během zastavení (dočasný příkaz `debug nmi`,
  zase odstraněný) změnilo jen 00BAh (návratová adresa 008Ah smyčky `wait`), registry v půjčené RAM beze změny,
  program po `go` pokračoval správně a s `DBGCOND E` zůstala přerušení zapnutá (IFF2 = 1 po deseti cyklech).
- **Jiná NMI:** `bus run` má stejné ošetření (můstek pod CCP čeká, RETN na 0066h, EI podle přerušení CCP;
  [sapimem.md](sapimem.md)). `bus go` a `bench test` dávají dál krátký puls (druhé NMI jen znovu skočí na začátek
  programu), `bus nmi` je holý puls pro zkoušky.

## Omezení

- Program musí mít na 0066h–00D1h RAM (CP/M: ano, tam je jen konec FCB a začátek DMA bufferu 0080h). Kde je
  ROM, obsluha se nezapíše a DPI po 300 ms ohlásí, že se Z80 nezastavil, a stránku 0 vrátí.
- Body přerušení jen v RAM a jen když je RAM na 0030h–0037h. Program nesmí sám používat `RST 30h` (CP/M
  ho nepoužívá, na SAPI s CP/M bylo 0030h–0037h samé nuly; 003Bh používá ECMON, to DPI nebere).
- Program, který čte svůj kód, uvidí na bodu F7h.
- Zásobník programu v 0066h–00D3h: zastavení projde s varováním, pokračování se může pokazit.
- Zastavení je NMI: přeruší i práci s diskem. Z80 je zastavený, emulované karty DPI ale běží dál (časovače,
  sériové linky, RAM disk), znaky z terminálu se mohou ztratit.
- Čtení paměti pro disassembler a zásobník je bus master (Z80 se na chvíli zastaví /HOLD), proto stránka obnovuje
  kód a zásobník jen při změně stavu a na „Read again“.

## Konzole

```text
DPI# debug break 901F
  debug      the program runs with breakpoints ('debug stop' stops it by NMI)
  breakpoints 901F
DPI# debug
  stopped    at PC 901Fh (breakpoint), SP 9EFEh; interrupts off
  main       AF 0302  BC 0202  DE CE06  HL AAB0   flags ------N-
  index      IX 0000  IY 0000  I 00  R 1C
  alternate  AF' 0400  BC' 2000  DE' 0000  HL' 0000   flags --------
  at PC      78 FE 02 C0 4F C9 B0 AA
  stack      9008 0000 0000 0000 0000 0000 0000 0000 (from 9EFEh)
  breakpoints 901F
DPI# debug step
  stopped    at PC 9020h (step), SP 9EFEh; interrupts off
  ...
DPI# debug clear all
DPI# debug go
```

- `debug` bez parametru vypíše stav; `debug stop`, `go`, `step`, `over`, `to <adresa>`; `debug set <reg> <hex>`:
  `AF BC DE HL IX IY AF' BC' DE' HL'`, 8bitové `A F B C D E H L`, `I`, `PC`, `SP`; `debug break <adresa>
  [if <podmínka>] [every <n>]`, `debug clear <adresa>|all`. Je to příkaz pro vývojáře (`expert`).
- Etapa 3 v konzoli:

  ```text
  DPI# debug break 010D if A=05
    debug      the program runs with breakpoints ('debug stop' stops it by NMI)
    breakpoints 010D
               010D if A=05, 0 hits
  DPI# debug
    stopped    at PC 010Dh (breakpoint), SP 0132h; interrupts off
    ...
    breakpoints 010D
               010D if A=05, 1 hit
  DPI# debug over                        (na DJNZ 0116h)
    stopped    at PC 0118h (loop), SP 0132h; interrupts off
  DPI# debug to 011F
    debug      the program runs, a step not ended yet ('debug stop' stops it by NMI)
    on to      011F (run to)
  ```
- Na CP/M na `A>` je PC F33Fh smyčka BIOSu `IN A,(11h)` (čeká na klávesu). CP/M SAPI přerušení nepoužívá ani pro
  klávesnici (Martin), proto „interrupts off“ (IFF2 = 0).

## Web a MCP

- **Stránka Debug:** Stop, Go on, Step, Over, **Run to** s polem adresy, Read again; registry jako tlačítka
  (kliknutím nová hodnota), příznaky a IFF2; stav „stopped at 901Fh (breakpoint)“; body přerušení jako tlačítka
  (× zruší) s podmínkou a počtem splnění („010D když A=05, každý 2., splněno 2×“) a Clear all; pole **Podmínka
  nového bodu** (`A=03 every 5`): klik na řádek kódu nastaví bod s ní (prázdné pole: bez podmínky); kód od PC (nebo
  od zadané adresy, i když program běží) 24 řádků, šipka na PC, **klik na řádek nastaví nebo zruší bod** (● vlevo);
  přepínač Zilog / Intel 8080 (pamatuje si ho prohlížeč); zásobník 8 slov od SP.
- **API:** `GET /api/v1/debug` → `{stopped, stepping, why, bps[], conds{adresa: text}, pc, sp, iff2, r, i,
  regs{AF..HL'}, warn}` (registry jen při zastavení), příkazy přes `/api/v1/cmd`.
- **MCP:** nástroj `debug` (`action` stop | regs | set | go | step | over | to | break | clear, `reg`, `value`;
  clear i `all`; u break `cond` a `every`), viz [mcp.md](mcp.md).
- **Disassembler** `z80dis(get, addr, intel)`: celá sada Z80 včetně DD/FD/CB/ED, IXH/IXL a DD CB d op.
  V režimu Intel mají 8080 instrukce jména Intel (`MOV M,A`, `LXI H`, `JNZ`), rozšíření Z80 zůstávají Zilog
  (`DJNZ`, `JR`, `LDIR`, `EX AF,AF'`). Čísla hex s `H` a nulou napřed (`0F33FH`), jak je píše pasmo i M80.

## Testy

- `node tests/web/z80dis_test.js`: disassembler, 62 vektorů v obou režimech a délka všech opcodů.
- `tests/host/z80next_test.c` (MSVC na PC, návod v souboru): délky z `z80next` proti `z80dis` (1782 kombinací,
  `tests/host/z80next_lens.js`) a 32 případů skoků (podmínky, DJNZ, RET, JP (IX), CALL a RST s `over`).
- `tests/z80/dbgstep.asm`: program na 9000h s CALL / RET NZ / RET, DJNZ, JP (HL), JR Z a čítačem na 9025h.
- `tests/z80/dbgcond.asm` (etapa 3): program CP/M `DBGCOND.COM` na 0100h, čítač na 0132h, A = dolní 4 bity čítače
  na 010Dh, DJNZ smyčka (0112h–0116h) s CALL. `bus run …/DBGCOND.COM` (`D` DI, `E` IM 1 a EI, bez parametru přerušení beze změny),
  zpět do CP/M `debug set PC 0000` a `debug go` (teplý start), bez resetu SAPI.

## Ověřeno 2026-10-20

- Etapa 1: CP/M na `A>` zastavení na F33Fh, v 0066h–00D1h výpis ukazuje bajty CP/M, po pokračování CP/M
  odpovídá. Čítač na 9000h: `set HL 0` a pokračování, čítač jede od nuly. Totéž na webu. MCP v novém sezení
  Claude Code (`set IY 1234` a zpět).
- Etapa 2 na `dbgstep.asm` přes MCP: bod na 901Fh (zastavení, na zásobníku 9008h), kroky `LD A,B`, `CP 2`,
  `RET NZ` nesplněný (Z = 1), `LD C,A`, `RET` na 9008h (SP 9F00h), `DJNZ` skočil (B 2 → 1); `over` na CALL
  s bodem v podprogramu zastavil na bodu; pokračování z bodu (čítač o 1 víc, znovu na bodu s B = 3); `JP (HL)` na
  900Fh, `JR Z` přes HALT; `over` na CALL bez bodu na 9008h. Po `clear all` a `go` jsou 0030h–0037h nuly
  a program beze změny.
- Reset SAPI s bodem na 9012h: DPI body zapomněla a po bootu CP/M vrátila 0030h i 9012h (první verze to dělala
  hned při resetu a zápis neprošel; opraveno).
- Web s CP/M: klik na řádek F33Fh nastavil bod, CP/M se zastavil ve smyčce klávesnice, tři kroky
  (`IN`, `RLA`, `JP NC` zpět na bod), Clear all, Go on, CP/M odpovídá (`DIR`), 0030h a F33Fh původní.

## Ověřeno 2026-10-23 (etapa 3, `DBGCOND.COM` pod CP/M, DPI-1)

- `break 010D if A=05`: zastavení s A = 05 do 0,3 s, další `go` o 16 průchodů dál (HL +16), „1 hit“, „2 hits“.
- `break 010A if (0135)=07 every 3`: zastavení při třetím splnění (HL 1C38, 1C48, 1C58 → stop na 1C58).
- `over` na DJNZ 0116h (B = 0Ah): zastavení na 0118h s B = 0, důvod „loop“; `over` na CALL 0113h → 0116h.
- `over` na DJNZ s bodem `0113 if B=03` uvnitř: zastavení na 0113h s B = 03; s `B=FF` (nikdy) průchody
  přeskočené a zastavení na 0118h.
- `to 011F` (nedosažitelná): program běží, `on to 011F`; `stop`, `to 0118` → zastavení „run to“.
- Chybná podmínka (`Q=1`) odmítnutá s výčtem registrů; `set PC 0000` a `go`: CP/M zpět na `A>`.
- Web (česky): pole podmínky `B=03 every 3` a klik na řádek 0113h, tlačítko bodu „0113 když B=03, každý 3.,
  splněno 0×“; Běž na 0118 cestou přes bod 0113h (1. splnění) → zastaveno na 0118h (běh na adresu), „splněno 1×“.
- MCP přes HTTP: `tools/list` s akcí `to` a parametry `cond`, `every`; `break` 0100 s `cond (HL)<>FF`, `every 4`.
- Dvojité NMI: viz výše (30 NMI během zastavení bez následků, IFF2 zachované).
