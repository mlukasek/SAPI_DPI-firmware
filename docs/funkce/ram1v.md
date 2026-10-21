# Emulace RAM-1V (DPI-1)

DPI-1 umí nahradit kartu **RAM-1V**: 64 KB RAM Pica je hlavní paměť SAPI, karta RAM-1V je z rámu venku.
Čtení i zápisy jsou **bez čekacích taktů**, včetně operačních kódů. Ověřeno 2026-10-18 večer: boot CP/M z HDD
(IDE-1 v DPI), programy v C, testy paměti (`mereni.md`). Martin to bere jako „nice to have“: tlačí to hardware
na hranu a jde se bez toho obejít, karta RAM-1V se dá kdykoli vrátit.

Kód: `common/mem1.pio` (stejný program jako okno, [okno.md](okno.md)), `common/sniffer_dpi1.c` (díra podle mapy,
MAP1/MAP2, reset, zápisy, I/O), `common/memwin.c` (obraz 64 KB), `common/dpi_cyc.h`. Konzole: `bus ram1v`, `bus win`.

## Zapnutí a vypnutí

Pořadí je důležité: **karta RAM-1V a DPI nesmí být v rámu obě zapnuté** (obě by budily datovou sběrnici).

**Pojistka (2026-10-21):** `bus ram1v on` za běhu SAPI napřed bus masterem přečte 12 bajtů v 0000h–BFFFh jako
`bench check`; když odpovídá aspoň 8, emulaci nezapne (karta je v rámu). S emulací zapnutou DPI totéž zkusí 1 s
poté, co SAPI běží (start DPI, zapnutí, reset; PIO při tom stojí, čte se jen sběrnice). Když karta odpovídá, zapíše
`[card.ram1v] enable=0` a `stopped=<počet odpovídajících bajtů>`, hlášení do `LOG.TXT` a na web a restartuje se; Z80 jede dál z karty, která má všechno, co
Z80 zapsal. Proč: 21. 10. zůstala karta v rámu hodinu. CP/M běželo, ale Z80 četl AND obou pamětí, takže vše, co DPI
zapsalo bus masterem jen do svého obrazu (skok NMI na 0066h, `bus run`, `debug stop`), vyšlo špatně (`mereni.md`).

**Kde je vidět:** `status` a `cards` (řádek RAM-1V), `/api/v1/status` (`ram1v`: `s` 0 vypnutá, 1 čeká na kontrolu,
2 bez karty, 3 nešlo zkontrolovat, 4 vypnutá pojistkou; `n` odpovídajících bajtů z `of`). Ve vaně na webu je
emulovaná RAM-1V panel vedle DPI-1 (popisek `mem`, klik vede na stránku Memory). Po zásahu pojistky je panel šedý
s nápisem KARTA V RÁMU a **červeným rámečkem**, klik ukáže co se stalo a co dál; hlášení zůstává i po restartu, dokud
ho `bus ram1v on` nebo `off` nesmaže.

```text
bus ram1v on        [card.ram1v] enable=1 do DPI.INI
                    SAPI vypnout, RAM-1V vytáhnout, SAPI zapnout
dpi restart         DPI je RAM SAPI (obraz je po restartu nulový)
sapi reset          (nebo tools/load.py --reset serial --boot 3) ECMON, CP/M
bus win             stav: mapa, díra, počty čtení a zápisů, diagnostika jádra 1
```

Zpět na kartu: `bus ram1v off`, `dpi restart` (paměť se vrátí do cache RAM disku), **SAPI vypnout**, RAM-1V
zasunout, SAPI zapnout. Bez DPI v režimu RAM-1V a bez karty RAM-1V SAPI nemá paměť (AND-1V ukazuje náhodný obsah).

**Restart DPI (i nahrání firmwaru) smaže celou paměť SAPI**: Z80 pak běží v nulách (NOP), potřeba `sapi reset`
a znovu nabootovat. Obsah RAM disku ZRMD-1 (jiná karta) zůstává.

## Jak to funguje

- **Mapa paměti** jako u karty ([okno.md](okno.md), změřeno `mereni.md`): port 63h b7–b6 (MAP2, MAP1). Při MAP1 = L
  má RAM-1V díru F800h–FFFFh (AND-1V), při MAP1 = H díru C000h–FFFFh (CGA-1V při MAP1 = MAP2 = H). MAP2 karta
  ignoruje. `mem1.pio` má test díry v instrukcích `hole0`–`hole2`, jádro 1 je přepíše při každé změně mapy.
- **MAP1/MAP2 budí DPI** přes latch U9 (74LS05, jen do L; H drží vstupy TTL karet). Registr 63h je teď v DPI:
  `OUT 63h` čeká, než jádro 1 přepíše díru a latch. ZRMD-1 v této sestavě linky MAP nebudí (Martin), proto nic
  nekoliduje. Bity 0–5 portu 63h dál bere ZRMD-1 (banka RAM disku).
- **Reset SAPI** registr 63h karty vynuluje. DPI ho pozná dvěma cestami: /RES dole v U6 (čte ho nejméně 1× za ms,
  synchronně s /M1), nebo Z80 čte 0000h s mapou jinou než 00 (puls /RES po /RTL trvá jen 6 µs a čtení U6 ho mine).
- **Čtení:** `mem1` dá adresu (`base | A`) do FIFO, řetěz DMA přečte bajt z obrazu a vrátí ho do PIO, PIO ho
  vystaví přes U3. Jádro 1 se na čtení nepodílí.
- **Zápisy:** `mem1` pošle adresové slovo a za ním datové slovo (stránka FFh). **Jádro 1 musí zápis uložit dřív,
  než ho Z80 znovu čte** (DMA čte obraz bez jádra 1): nejkratší je POP hned po CALL, asi 1 µs. Proto jádro 1
  zpracuje celý kruh najednou (`win_ring`) a zapisuje přímo na adresu ze slova, a nic v jeho smyčce nesmí běžet
  z flash ani číst pomalé periferie (`dpi_cyc.h`). Při kontrole U6 (`win_check`) jádro 1 drží M1 a uloží zápisy
  dřív, než Z80 pustí (`win_drain`).
- **I/O:** každý IN a OUT obsluhuje jádro 1 (`mem1` na `io` nastaví WAIT a čeká): port z U1, data OUT z U3,
  odpověď IN vystaví automat sám přes `exec`. Cizí porty jen pustí.
- **Bus master DPI** (`sapimem.py`, `ramdisk save` na ZRMD-1, `bus peek/poke`): adresy RAM-1V jdou přímo do obrazu
  (`memwin_owns`), sběrnicí jen díry (AND-1V, CGA-1V) a I/O. `bus map` přepíná i linky MAP z latche.
- **Zastavení `mem1`** (zápis do latche z jádra 0, kontrola U6): jen v jeho klidové smyčce a jen hned po sestupu
  /M1. Tehdy se nic nezapisuje a WAIT stihne čtení operačního kódu (zápis by WAIT nepodržel).

## Rychlost a časování (`mereni.md`, 2026-10-18 večer)

- Čtení i M1: /MR → U3 budí za 196–240 ns (M1), 204–236 ns (čtení), data asi o 8 ns později. Z80 bere data M1
  ve 328 ns, čtení ve 456 ns: **rezerva asi 80 ns**. Brány PB otevřené vždy 40 ns: jiné sestavy mohou mít
  časování trochu posunuté (Martin).
- Zápis: U3 otevřená 160–200 ns po sestupu /MW na 40 ns, /MW trvá 240–250 ns.
- **I/O je pomalejší než s kartou:** každý IN a OUT má WAIT asi 1,2–2 µs (cyklus 1,6–2,4 µs místo 1 µs). Programy,
  které počítají takty I/O (kazeta, sériová linka bitově), by to poznaly. Paměť je stejně rychlá jako RAM-1V.

## Testy (`tests/z80/README.md`)

| Test | Výsledek 2026-10-18 večer |
|---|---|
| boot CP/M z HDD, `DIR`, `B:DPI INFO`, `B:DPI DIR /DPITEST`, `RMDT A`, `DIR D:`/`E:` (PMD32-SD) | v pořádku |
| `RAMT` (TPA 4 vzory, díra CGA-1V) | 0 rozdílů |
| `MEMIO` (zápis hned po IN/OUT) | 0 rozdílů ve 3 průchodech |
| `IORDT` (náš IN a `INIR` hned po něm) | 0 chyb v 4096 kolech |
| `IOOUT` (OUT/IN latchů 8255, 262 144 cyklů) | 0 chyb |
| `MEMST` (LDIR, PUSH/POP, rekurze CALL, `INIR`) | 600+ průchodů bez chyby |
| `INT0T` (`bus int0 100`) | Z80 100 přerušení, log 01–64h |
| `ramdisk save` ZRMD-1 přes bus master | 64 KB za 116 ms, CRC32 347AA7A7 jako ráno, `verify` 0 rozdílů |

## Nalezené chyby při oživení (2026-10-18 večer, podrobně `mereni.md`)

1. **`time_us_32()` v kritických smyčkách** čte časovač na APB. Když jádro 0 zrovna čte pomalý registr (AON
   časovač v POWMAN), čeká jádro 1 až ~1 µs. Po IN tak `mem1` běžel pozdě a zápis `INIR` hned po IN se ztratil
   (asi 1 ze 150 000; CP/M se nahrálo s chybnými bajty). Oprava: čítač cyklů jádra (`dpi_cyc.h`).
2. **`mem1` zastavený v `skip`** (dvě `wait 1` na konec minulého cyklu) po rozběhu přeskočil zápis, který mezitím
   začal (NMI z `bus go` právě při PUSH). Oprava: zastavovat jen v klidové smyčce a jen hned po sestupu /M1.
3. **Čtení dřív než uložený zápis**: jádro 1 bralo jedno slovo kruhu na průchod smyčkou devio a volalo funkci
   z flash, zaostávalo o 1–2 µs a POP hned po CALL vrátil starou návratovou adresu. Oprava: celý kruh najednou,
   vše v RAM; teď jádro 1 zaostane nejvýš o 3 slova, smyčka devio nejvýš 67 taktů (268 ns).

Otevřené: dvakrát se po nahrání firmwaru SAPI zaseklo v M1 s RDY dole (WAIT z DPI to nebyl) a `sapi reset`
nepomohl, pomohl až `dpi restart`. Po opravách se to ve 3 pokusech neopakovalo.
