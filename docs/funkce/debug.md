# Lehký debugger: zastavení přes NMI, registry, disassembler (jen DPI-1)

Etapa 1 (2026-10-20, plán bod 7): program SAPI se zastaví přes **NMI**, DPI ukáže všechny registry, dají se změnit
a program pokračuje. Disassembler Z80 je v prohlížeči, mnemoniky **Zilog nebo Intel 8080**. Bez zásahu do PIO
(`devio1` zůstává, jak je). Etapa 2 (body přerušení přes RST 30h a krokování) přijde později.

Kód: `firmware/debug.c`, obsluha `tests/z80/dbgstub.asm` (→ `firmware/dbgstub.h` přes `tools/gen_dbgstub.py`),
stránka Debug a disassembler `z80dis()` ve `firmware/web/index.html`.

## Jak to funguje

- **Půjčená RAM 0066h–00D1h** (108 B na stránce 0): DPI ji bus masterem přečte a odloží, zapíše tam obsluhu
  (72 B na 0066h) a nuly, pak puls NMI (bit INT1 latche U9, jako `bus go`).
- **Obsluha** uloží SP do SSP (00B6h), vlastní zásobník pod 00D2h: `AF BC DE HL IX IY`, pak `AF' BC' DE' HL'`
  a nakonec `I` s příznaky z `LD A,I` (P/V = IFF2, tedy jestli byla přerušení před NMI zapnutá). R uloží na 00B8h.
  Nastaví STATE (00B9h) = 1 a čeká, až DPI zapíše CMD (00BAh) = 1.
- DPI přečte proměnné a registry jedním čtením (00B6h–00D1h) a PC na adrese SSP (návratová adresa NMI).
  SP programu = SSP + 2.
- **Změna registru** = zápis do uložené kopie v půjčené RAM. PC se zapíše na SSP. SP posune návratovou adresu
  (PC jde na nové SP − 2, SSP = SP − 2).
- **Pokračování:** CMD = 1, obsluha obnoví registry (i `LD I,A`), STATE = 2, `LD SP,(SSP)` a `RETN` (IFF1 zpět
  z IFF2). DPI počká na STATE = 2, 200 µs a vrátí odložených 108 B.
- **Během zastavení** ukazuje paměť (stránka Memory, `bus dump`, `bus peek`) v 0066h–00D1h obsah programu
  (odloženou kopii), ne obsluhu. Zápis do těchto adres jde do kopie a do paměti se dostane při pokračování.
- Zastavený Z80 se točí ve smyčce obsluhy: přerušení (/INT0) nebere, NMI by obsluhu přepsalo. Proto při zastavení
  odmítnou `bus nmi`, `bus go`/`bus run` a `bench test`. `dpi keep` a restart DPI napřed pokračují.

## Omezení

- Program musí mít na 0066h–00D1h RAM (CP/M: ano, tam je jen konec FCB a začátek DMA bufferu 0080h). Kde je
  ROM, obsluha se nezapíše a DPI po 300 ms ohlásí, že se Z80 nezastavil, a stránku 0 vrátí.
- Zásobník programu v 0066h–00D3h: zastavení projde s varováním, pokračování se může pokazit.
- Zastavení je NMI: přeruší i práci s diskem. Z80 je zastavený, emulované karty DPI ale běží dál (časovače,
  sériové linky, RAM disk), znaky z terminálu se mohou ztratit.
- Čtení paměti pro disassembler a zásobník je bus master (Z80 se na chvíli zastaví /HOLD), proto stránka obnovuje
  kód a zásobník jen při změně stavu a na „Read again“.

## Konzole

```text
DPI# debug stop
  stopped    at PC F33Fh, SP D937h; interrupts off
  main       AF FE28  BC 0050  DE CE06  HL D90E   flags --5-3---
  index      IX 0000  IY 0000  I 00  R 74
  alternate  AF' 0400  BC' 2000  DE' 0000  HL' 0000   flags --------
  at PC      DB 11 17 D2 3F F3 DB 12
  stack      D7F4 CE07 0050 CE07 E374 0000 CE06 0000 (from D937h)
DPI# debug set HL 0
DPI# debug go
  debug      the program runs ('debug stop' stops it by NMI)
```

- `debug` bez parametru vypíše stav, `debug set <reg> <hex>`: `AF BC DE HL IX IY AF' BC' DE' HL'`, 8bitové
  `A F B C D E H L`, `I`, `PC`, `SP`. Je to příkaz pro vývojáře (`expert`).
- Příklad výše je CP/M na `A>`: PC F33Fh je smyčka BIOSu `IN A,(11h)` (čeká na klávesu). CP/M SAPI přerušení
  nepoužívá ani pro klávesnici (Martin), proto „interrupts off“ (IFF2 = 0).
- MCP nástroj `debug` (stop, regs, set, go) ověřený 2026-10-20 v novém sezení Claude Code na CP/M: `set IY 1234`
  a zpět, po `go` CP/M odpovídá na `A>`.

## Web a MCP

- **Stránka Debug:** Stop, Go on, Read again; registry jako tlačítka (kliknutím nová hodnota), příznaky
  a IFF2; kód od PC (nebo od zadané adresy, i když program běží) 24 řádků, šipka na PC; přepínač Zilog / Intel 8080
  (pamatuje si ho prohlížeč); zásobník 8 slov od SP.
- **API:** `GET /api/v1/debug` → `{stopped, pc, sp, iff2, r, i, regs{AF..HL'}, warn}`, příkazy přes `/api/v1/cmd`.
- **MCP:** nástroj `debug` (`action` stop | regs | set | go, `reg`, `value`), viz [mcp.md](mcp.md).
- **Disassembler** `z80dis(get, addr, intel)`: celá sada Z80 včetně DD/FD/CB/ED, IXH/IXL a DD CB d op.
  V režimu Intel mají 8080 instrukce jména Intel (`MOV M,A`, `LXI H`, `JNZ`), rozšíření Z80 zůstávají Zilog
  (`DJNZ`, `JR`, `LDIR`, `EX AF,AF'`). Čísla hex s `H` a nulou napřed (`0F33FH`), jak je píše pasmo i M80.
  Test: `node tests/web/z80dis_test.js` (62 vektorů v obou režimech a délka všech opcodů).

## Ověřeno 2026-10-20

- CP/M na `A>`: zastavení na F33Fh, v 0066h–00D1h výpis ukazuje bajty CP/M, po pokračování CP/M odpovídá.
- Čítač na 9000h (`LD HL,0 / LD B,0 / DJNZ $ / INC HL / LD (9100H),HL / JR`, `bus go 9000`): zastavení na 9005h
  (DJNZ), `set HL 0` a pokračování: čítač v 9100h jede od nuly. Totéž na webu (Stop, klik na HL, Go on, kód
  v obou mnemonikách, kód od F800h za běhu).
