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
