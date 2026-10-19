# IDE-1: disk IDE a PMD32-SD na IDE-1

**Dva kusy** (2026-10-19): `[card.ide.2]` (`ide_base`, `pmd_base` = báze + 4, obraz `/IDE/SAPI_HDD2.IMG`,
vytvoří se 128 MB). Ověřeno: stav disku #2 na 80h přečtený přes 8255 = 50h.

DPI emuluje kartu **IDE-1** na 58h–5Fh: disk IDE na první 8255 (58h–5Bh) dává BIOSu
ECBIHD (volba 3 ECMONu) disky **B:** a **C:**. Na druhou 8255 (5Ch–5Fh) jde připojit PMD32-SD, stejně jako
u skutečné desky (ECMON ve variantě pro IDE-1).

## Jak to funguje

```
Z80 OUT 5Ah (port C) ─► jádro 1: hrana /DIOR (PC6) → registr disku na PA/PB (vstupy 8255)
                                  hrana /DIOW (PC5) → zápis registru z výstupů PA/PB
                                  data: 512 B buffer, slovo za strobe
                        jádro 0: READ/WRITE SECTORS = načíst / zapsat sektor obrazu na SD (FatFs),
                                 do té doby disk hlásí BSY
```

- **8255 IDE** (podle SAPIemu `src/cards/ide1.cpp`): port C přes 7406/7407 řídí signály IDE, 1 je aktivní.
  - PC0–2 jsou DA0–2, PC3 /CS1FX (registry příkazů), PC4 /CS3FX (řízení), PC5 /DIOW, PC6 /DIOR, PC7 /RESET.
  - Registr se čte při náběžné hraně PC6 a Z80 ho pak čte z PB (D8–15) a PA (D0–7). Zapisuje se při sestupné hraně
    PC5 z výstupních latchů PA a PB.
  - Signály platí, jen když je port C výstup (CW 80h nebo 92h).
- **Disk** (`common/ide_disk.c`, podle SAPIemu `src/chips/ide_disk.cpp`): IDENTIFY („DPI-1L IDE disk“), READ/WRITE
  SECTORS (LBA28 i CHS 16 hlav × 63 sektorů), SRST.
  - Registry a buffer obsluhuje jádro 1 při strobech. Čtení a zápis sektoru je úloha pro jádro 0.
  - BIOS čeká na DRQ a „není BSY“ bez časového limitu, takže zdržení SD karty nevadí.
  - Celé zarovnané sektory zapisuje FatFs na kartu hned, `f_sync` není potřeba (velikost souboru se nemění).
- **Bez obrazu** čtou registry FFh (plovoucí sběrnice) a BIOS ohlásí „nenalezen“. Obě 8255 odpovídají vždy, jako na
  skutečné desce.
- **Karty dohromady** (`common/cards.c`): start, hlavní smyčka, reset, výpis, háčky SD karty. PMD32-SD je jedna
  jednotka (`[pmd32]`) a připojí se k DPP-1, nebo k IDE-1, ne k oběma.

## `DPI.INI`

```ini
[card.ide]
type=IDE-1
ide_base=58h
pmd_base=5Ch
image=/IDE/SAPI_HDD.IMG ; surový obraz, 16 slotů po 8 MB (B: slot 0, C: slot 1)
create_mb=128           ; když chybí, vytvoří se (0 = ne)
readonly=0
pmd=0                   ; 1 = PMD32-SD na 5Ch (ECMON pro IDE-1); pak [card.dpp] pmd_channel=0
```

- **Nový obraz:** `f_expand` (souvislé místo, nic se nezapisuje) a E5h jen do prvních 24 KB každého 8MB slotu, kde
  má BIOS adresář CP/M (DRM 767). Všech 16 disků tak začíná prázdných. 128 MB je hotových za 0,86 s.
- PMD32-SD na DPP-1 (výchozí, ECMON v PicoROM): `[card.dpp] pmd_channel=2`, `[card.ide] pmd=0`.
  Na IDE-1: `pmd=1`, DPP-1 vypnutá (`[card.dpp] enable=0`, nebo `pmd_channel=0`) a v PicoROM ECMON pro IDE-1
  (`python tools/rom.py ecmon-ide`, ze `JPR-1ZI_ECMON_2k_IDE-1_Martin.zip`; ověřeno znovu 2026-10-17: A:–E: a restart
  DPI). S ECMONem pro DPP-1 je pak D: „Bdos Err On D: Select“. `JPR-1ZI_ECMON_2k_IDE-1_Martin.bin` (od verze pro DPP se liší
  12 bajty).

## Konzole

- `cards`: DPP-1 (CW obou kanálů), IDE-1 (CW, port C, počet strobů), disk (sektory, načtení/zápisy a nejdelší
  čas), PMD32-SD.
- `pmd …` jako u [DPP-1](dpp1.md).

## Zajímavá místa v kódu

- `pc_changed` v `common/ide1.c`: hrany se počítají z rozdílu proti minulé hodnotě portu C. Volá se po zápisu na port
  C i po zápisu řídicího slova (bit set/reset mění port C, nastavení módu ho nuluje).
- `start_job` a `ide_disk_poll` v `common/ide_disk.c`: jádro 1 nastaví BSY a úlohu, jádro 0 načte sektor mimo zámek
  a pod zámkem ho jen zkopíruje. Kontrola `job_lba == lba` zahodí výsledek, když mezitím přišel reset disku.
- `i8255_t.pins_a/b`: piny vstupů 8255. IDE na ně „vystaví“ data disku, PMD32-SD je nechá FFh.

## Výsledky (2026-10-15, `docs/mereni.md`)

| Zkouška | Výsledek |
|---|---|
| boot (ECMON pro DPP-1, volba 3) | „INIT HDD DPI-1L IDE disk“, „OFFSET B: 0000H, C: 0200H“ (předtím „YXYX…“) |
| `STAT B:`, `STAT C:` | 8168K volných (nový obraz) |
| `PIP B:=A:DPI.COM`, `B:DPI INFO`, `PIP C:=D:BASCOM.COM` | v pořádku, IDE i PMD32-SD dohromady |
| čtení / zápis 32 KB | asi 1,2 s / 2,7 s (26 / 12 KB/s), sektor ze SD nejvýš 2,1 ms, zápis 4,1 ms, 0 chyb |
| reset SAPI, zapůjčení SD karty PC | soubory na B: a C: zůstanou |
| PMD32-SD na IDE-1 (5Ch) s ECMON pro IDE-1 | „PMD32-SD OK“, `DIR D:`, `DIR E:` |
