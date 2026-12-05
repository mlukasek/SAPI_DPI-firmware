# Testy pro Z80 pod CP/M

Programy v C pro [z88dk](https://github.com/z88dk/z88dk) (v2.4, `+cpm`), kterými se emulace DPI ověřuje přímo ze
SAPI-1. Výsledky měření jsou v [docs/mereni.md](../../docs/mereni.md).

| Program | Co testuje | Porty | Použití |
|---|---|---|---|
| `zrdt.c` | RAM disk ZRD-1V / ZRMD-1 ([karty/ramdisk.md](../../docs/karty/ramdisk.md)) | 68h–6Bh | `ZRDT S [n]` součty po 64 KB, `T` rychlost (1 MB `INIR`), `I` dva prokládané proudy, `R` náhodné stránky, `W` zápis, kontrola a vrácení |
| `rtct.c` | hodiny RTC 72421 ([karty/rtc.md](../../docs/karty/rtc.md)) | 70h–7Fh | `RTCT` čas, `RTCT T` příznak IRQ, HOLD, nastavení přes přelom roku, 12 h, STOP, 30s ADJ |
| `dsmt.c` | DSM-1 ([karty/dsm1.md](../../docs/karty/dsm1.md)) | 18h (`static B` v kódu) | stav modemu, pozdrav, ozvěna do ESC |
| `tapet.c` | kazeta DSM-1 | 18h, `-DB=0x10` pro 10h | `TAPET W` nahraje 3 bloky, `TAPET R` přehraje a zkontroluje bloky MIKOS |
| `rmdt.c` | RAM disk RMD-1 ([karty/rmd1.md](../../docs/karty/rmd1.md)) | 40h–45h | `RMDT S` součty 16 řad po 64 KB, `W` vzor do 1 MB a kontrola, `A` počítání adresy, `F` první záznamy jiné než E5h, `E` vyplnit E5h |
| `rport.c` | který port odpovídá Repository API | B0h, C0h | INFO (95h) na obou portech |

Porty jsou v programech napevno podle zkušební sestavy (karty, které fyzicky v rámu jsou, sedí na původních
adresách). Při jiné konfiguraci `DPI.INI` je změňte na začátku zdrojáku.

## Překlad a spuštění

```sh
export ZCCCFG=<z88dk>/lib/config
export PATH=<z88dk>/bin:$PATH
zcc +cpm -O2 -o zrdt.com zrdt.c
```

Do SAPI se `.COM` dostane XMODEMem (`tools/xmodem_send.py ZRDT.COM ZRDT.COM`, postup v
[cpm/README.md](../../cpm/README.md)) nebo přes SD kartu a `DPI GET`. Z PC se spouští `tools/cpm_run.py "ZRDT T"`.
`.com` se do gitu nedávají.

`RTCT T` nechá hodiny nastavené na testovací čas. `time rtc` v konzoli DPI je vrátí na systémový čas.

## Testy v assembleru (DPI-1)

Překlad pasmo 0.5.3 (`E:\SAPI_GIT\Tools\pasmo-0.5.3\pasmo.exe tests\z80\memst.asm tests\z80\memst.bin`, pro
`.COM` stejně, jen přípona; příkaz je i v hlavičce každého souboru). Do SAPI je nahraje bus master DPI-1 (`tools/sapimem.py`), výsledky se čtou z paměti
(`sapimem.py dump`) nebo z konzole CP/M. Hotové `.bin` a `.com` se do gitu nedávají (kromě `winx_c000.bin`).

| Program | Co testuje | Spuštění |
|---|---|---|
| `nmihi.asm` | start programu přes NMI (`load --go`), návrat RETN | `sapimem.py load nmihi.hex --go`, `bus log port BF` → „Hi“ |
| `int0t.asm` | /INT0 z DPI-1, IM 1 | `sapimem.py run int0t.com`, pak `bus log port BF`, `bus int0 100` |
| `im2t.asm` | /INT0 z DPI-1, IM 2: vektor 40h z DPI (tabulka na 0400h, jiný vektor → obsluha „wrong“, EEh na BFh) | `sapimem.py run im2t.com`, pak `bus log port BF`, `bus int0 100 40`; vypíše „good 64h, wrong 00h“ |
| `wint.asm`, `winx.asm`, `winloop.asm` | paměťové okno C000h ([funkce/okno.md](../../docs/funkce/okno.md)) | popis v hlavičce |
| `ramt.asm` | emulovaná RAM-1V: celá TPA 4 vzory, díra CGA-1V ([funkce/ram1v.md](../../docs/funkce/ram1v.md)) | `sapimem.py run ramt.com` |
| `memio.asm` | emulovaná RAM-1V: zápis hned po IN/OUT (cizí i náš port) | `sapimem.py run memio.com` |
| `iordt.asm` | emulovaná RAM-1V: data našeho IN a zápisy `INIR` hned po něm, bez CP/M | `load iordt.bin --addr 9000`, `go 9000`, `dump --addr 9000 --len 10` |
| `ioout.asm` | emulovaná RAM-1V: port a data OUT, data IN (latche 8255 IDE-1), 262 144 cyklů | `load ioout.bin --addr 9000`, `go 9000` |
| `zrdload.asm` | cache RAM disku: „snímky“ jako PoP, FR bloků čtení proudu přes 1 MB a HOT celých bloků zápisu, emulovaná ZRD-1V na 64h | `pasmo --equ FR=48 --equ HOT=2 …`, `sapimem.py --web … run zrdload.com`, klávesa ukončí; `ramdisk evict lru\|clean N` ([mereni.md](../../docs/mereni.md) 2026-10-20) |
| `memz80.asm` | test paměti bench testu na Z80 v plné rychlosti (4 průchody, March C- dvakrát), rozsah a výsledky v bloku na +2 | `tools/gen_memz80.py` → `firmware/memz80.h`, spouští ho `bench test` ([benchtest.md](../../docs/funkce/benchtest.md)) |
| `dbgstub.asm` | obsluha NMI lehkého debuggeru na 0066h: uloží registry pod 00D2h, čeká na pokyn DPI, obnoví je, EI podle DPI (EIOP) a RETN; další NMI během čekání vrátí RETN, které DPI dá na 0066h | `tools/gen_dbgstub.py` → `firmware/dbgstub.h`, zapisuje ji `debug stop` ([debug.md](../../docs/funkce/debug.md)) |
| `dbgstep.asm` | na 9000h, běží pořád: CALL / RET NZ / RET, DJNZ, JP (HL), JR Z, čítač na 9025h; na zkoušku bodů přerušení a kroků | `pasmo`, `bus poke 9000 …` a `bus go 9000` ([debug.md](../../docs/funkce/debug.md)) |
| `dbgcond.asm` | program CP/M na 0100h pro etapu 3 debuggeru: čítač na 0132h, A = dolní 4 bity na 010Dh, DJNZ smyčka s CALL; `D` DI, jiný parametr IM 1 a EI (`EI; RET` na 0038h), bez parametru přerušení nechá, jak je dal `bus run` | `pasmo … DBGCOND.COM`, `bus run /DPITEST/DBGCOND.COM [D|E]`, zpět `debug set PC 0000`, `debug go` ([debug.md](../../docs/funkce/debug.md)) |
| `hwbus.asm` | **hardwarový test nové desky** (`tools/hwtest/board_test.py`, 2026-11-20): `R` čtení paměti s putující jedničkou a nulou na A0–A15, `W` zápisy putujících dat na 2155h xor bit, `I` IN s putujícím A0–A15 a OUT (C),A na BFh s putujícím B a daty (bloky na 0200h, 0280h, 0300h, smyčka ~3 s po ~2 s čekání, sniffer je zaznamená `bus trace`); `D` OUT BFh 00h–FFh a IN latchí 8255 IDE-1 2 × 4096 | `sapimem.py --port COMx run hwbus.com R`, hned `bus trace 0200 256 10`; `D`: `bus log port BF`, pak `run hwbus.com D` |
| `memst.asm` | emulovaná RAM-1V: LDIR, PUSH/POP, rekurze CALL (čtení hned po zápisu), INIR, dokola | `load memst.bin --addr 8000`, `go 8000`, `dump --addr 8000 --len 20` |
| `chipt.asm` | karta RAM-1V: smyčka `sumpage` z `ZRDT` na hi*256+94h, 16384× 256 čtení, bez I/O (2026-10-23) | `CHIPT 04` / `CHIPT 84` (čip v patici A / B) |
| `chipt2.asm`, `chipt3.asm` | karta RAM-1V: `ZRDT S` po krocích, stránka ze ZRMD-1 na 60h (`OUT 62h/63h/61h`, `INIR`) do bufferu 2000h (`chipt3`: A000h) a součet smyčkou na hi*256+94h; `N` bez `OUT 63h`. Součet má být pokaždé stejný | `CHIPT2 04`, `CHIPT3 84 N` ([mereni.md](../../docs/mereni.md) 2026-10-23) |
| `chipt4.asm` | karta RAM-1V bez jakéhokoli I/O: smyčka sčítá měnící se stránky paměti 0000h–CFFFh (`S`), nebo je napřed kopíruje `LDIR` do bufferu (`C`); součet má být pokaždé stejný | `CHIPT4 04 S`, `CHIPT4 84 C`; `CHIPT4 04 S 80` = registr I 80h (refresh do čipu B) |
| `chipt7.asm` | karta RAM-1V: smyčka `sumpage` pořád na hh94h (výchozí 1194h), zásobník a proměnné v B; chybný součet zapíše 7F00h (spouštěč Saleae: /WE při /CS A), `*` za chybu, `.` za 4096 běhů | `CHIPT7 [hh]`, zpět `debug set PC 0000` |
| `zrdbench.asm` | **ZRDBENCH.COM** (z repa SAPI-Prince-of-Persia, 2026-10-08): takt CPU a takty na bajt `LDIR`, `INIR` z RAM disku ZRD-1V/ZRMD-1 (fyzického i emulovaného), `OTIR` na něj, smyčky `IN` z 60h a `LD`, `LDIR` do a z CGA-1V, u každého hodnota bez čekání; stopky čítač 0 MPH-1V; čte a zapisuje zpět 256 B na 3FF000h | `pasmo --bin zrdbench.asm zrdbench.com`; na vzorové kartě a ve vydání (místo `rdbench`) |
| `ramtest.asm` | **RAMTEST.COM**: důkladný test celé TPA pod CP/M bez DPI (každý bajt i jako operand po M1, March C-, LFSR, putující bit, střídání, kladivo, registr I), kola do klávesy, tabulka slabých míst | `tools/gen_ramtest.py` → `RAMTEST.COM` ([ramtest.md](../../docs/funkce/ramtest.md)) |
| `ramx.asm` | důkladné testy RAM na Z80 v plné rychlosti (March C-, vzor podle adresy, LFSR, putující bit, střídání, kladivo, běh náhodného kódu přes celou polovinu), blok parametrů a výsledků na BASE+2 | `tools/ramx.py` (pasmo s BASE 8000h a 0100h, web DPI), 2026-10-24 |
| `chipt5.asm`, `chipt6.asm` | karta RAM-1V: mapa chyb čipu, smyčka `sumpage` na pevném bufferu, reference z druhého čipu, 4096 běhů na místo; `chipt5` místa hh94h v čipu A (05h–7Dh), `chipt6` stejná místa čipu v patici B (8494h, 9194h, 85h–CDh) | `CHIPT5`, `CHIPT6` (vypíše „hh:nnnn“ chybných součtů) |

Testy bez CP/M (`iordt`, `ioout`, `memst`) přepíšou paměť CP/M a nastaví 8255 IDE-1 jinak: potom `sapi reset`
(nebo `tools/load.py --reset serial`). Před každým spuštěním přes NMI SAPI resetovat, jinak spadlý předchozí běh
může mezitím přepsat čerstvě nahraný program.
