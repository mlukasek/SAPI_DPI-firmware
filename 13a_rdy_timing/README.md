# Krok 13a: termín RDY (WAIT)

Měřicí krok před rámcem emulovaných portů (13b). Rámec musí u každého IN rozhodnout „je to náš port?“ a stáhnout RDY
dřív, než Z80 navzorkuje /WAIT. Tady se změří, kolik na to je času.

## Jak to funguje

- `rdy_timing.pio`, automat **`rdy_delay`**:
  - při IN z B0h počká nastavitelné zpoždění (krok 26,7 ns), stáhne RDY, drží ho 1,7 µs a **sám ho pustí**;
  - ARM jen nastaví zpoždění, Z80 tedy nemůže zůstat viset, ať firmware udělá cokoli;
  - data se nebudí.
- Automat **`ior_len`** měří délku každého /IOR na B0h a posílá ji ARM. Bez WAIT trvá /IOR 620 ns, s WAIT asi 2,4 µs.
- Příkaz `sweep` projde zpoždění od–do a u každého vypíše délky /IOR a podíl cyklů, ve kterých Z80 čekal.

Na straně Z80 běží `z80/porttest.bin` z PicoROM (čte B0h v nekonečné smyčce).

## Zajímavá místa v kódu

- **Port do registru Y** (`rdy_timing_set_port`): ARM vloží číslo do TX FIFO a přes `pio_sm_exec` nechá automat
  provést `pull` a `mov y, osr`.
  - **Past:** `ior_len` měl nejdřív FIFO spojené jen pro příjem (`PIO_FIFO_JOIN_RX`). TX FIFO pak má nulovou hloubku,
    `pull` čekal navždy a automat neměřil nic. Proto tu FIFO spojené nejsou.
- **Vypnutí RDY** (`rdy_off`): automat se může zastavit uprostřed držení RDY. Proto se po vypnutí ještě provede
  `set pindirs, 0`. Jinak by Z80 zůstal ve WAIT navždy a nepomohl by ani reset (JPR-1V ho vzorkuje jen v /M1).
- Zpoždění: `jmp x--, delay [3]` je jedna instrukce se 3 takty čekání navíc, tedy 4 takty na krok.

## Výsledek (2026-10-15, `docs/mereni.md`)

| Zpoždění | RDY v L na sběrnici | Z80 čekal |
|---|---|---|
| krok 7 | 312–320 ns po /IOR | vždy |
| krok 8 | 336–344 ns | jen výjimečně |
| krok 9 | 360–368 ns | nikdy |

**RDY musí být v L do asi 320 ns po sestupu /IOR** (4 MHz). V čase PIO je to 270 ns, pro rámec 13b počítáme
s nejvýš 230 ns.

## Příkazy

```
sweep [od] [do] [n]   kroky zpoždění od..do (výchozí 0..20), n vzorků na krok (výchozí 200)
len [n]               délky /IOR bez RDY
delay <k> | off       nechá běžet RDY se zpožděním k (pro logický analyzátor)
pins                  piny sběrnice
```

Postup: `python tools/load.py 13a_rdy_timing`, do PicoROM `z80/porttest.bin` a reset. Po měření vrátit ECMON
a `python tools/load.py 11_zrd_write --reset and`.
