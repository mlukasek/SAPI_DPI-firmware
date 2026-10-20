# RMD-1 / RMD-1Z: RAM disk 256 KB nebo 1 MB (2026-10-17)

**Dva kusy** (2026-10-19): `[card.rmd.2]` (např. 68h, obraz `/RMD/RMD68.BIN`), stejná cache. Ověřeno z MBASICu
(77, 88 zpět) a `RMDT A` na první RMD-1 souběžně.

RAM disk z DRAM bez baterie, ovládaný jen porty 40h–45h. Používají ho CP/M R. Peřiny (E:), ELIS (C:) a J. Bíby
(C:). RMD-1 a RMD-1Z se liší jen názvem. Podklady a model jsou ze SAPIemu (`docs/desky/RMD-1.md`, `src/cards/rmd1.cpp`,
jen čteno). Kód v DPI: `common/ramdisk.c` (sdílí cache s emulovanou ZRD-1V / ZRMD-1).

## Registry (základ 40h, dekodér 74S287 podle návodu)

| Port | Směr | Funkce |
|---|---|---|
| 40h | W | řada: D0, D1 = A16, A17; D2, D3 = A18, A19 (jen 1 MB, u 256 KB se řady zrcadlí) |
| 41h | W | A8–A15 = data, A0–A7 = 00h |
| 45h | W | A8–A15 = data, A0–A7 = 80h |
| 43h | W | příprava čtení: záchytný registr vezme bajt na adrese, adresa + 1 |
| 42h | R/W | čtení vrátí záchytný registr a načte další bajt, zápis uloží bajt; adresa + 1 |

- Adresa A0–A15 počítá dál s přenosem z A7 do A8, do řady (A16) ne.
- Na čtení odpovídá jen 42h. Čtení 40h, 41h, 43h a 45h nechává sběrnici plovoucí, DPI na ně neodpovídá.
- BIOSy čtou záznam 128 B takto: `OUT 40,sektor`, `OUT 41/45,stopa`, `OUT 43`, 128× `IN 42`. Zapisují stejně,
  jen bez `OUT 43` a se 128× `OUT 42`.

## Nastavení

```ini
[card.rmd]
type=RMD-1              ; nebo RMD-1Z
base=40h                ; porty base+0 až base+5 (násobek 8)
size=1024               ; KB: 256 (4164) nebo 1024 (41256)
image=/RMD/RMD40.BIN    ; když chybí, vytvoří se plný E5h (prázdný disk CP/M)
;write_delay_ms=4000    ; změněný blok na SD nejpozději po tolika ms (karty/ramdisk.md)
```

- Obsah je v obrazu na SD kartě a **přežije vypnutí**. Skutečná deska po zapnutí obsahuje náhodná data a musí se
  inicializovat (Bíbův `IRMD40`, Peřinův `RTEST`, `INIRMD5` z ELIS). Inicializace v DPI funguje stejně, jen není
  nutná.
- Cache 4 KB bloků (48 slotů) je společná s emulovanou ZRD. Bloky RMD-1 mají v mapě čísla 1024–1279, takže se obě
  karty dělí o RAM jen tím, co právě používají. Když je jedna vypnutá, má druhá celou cache.
- `ramdisk` v konzoli ukáže RMD-1 i ZRD (obraz, bloky v cache, čtení a zápisy Z80, po `expert` řadu, adresu
  a záchytný registr). Na webu je v Disks & tape s tlačítkem „Write changes now“. Stav registrů přežije restart DPI
  (`warm.c`).

## Ověření (2026-10-17, ECMON CP/M z fyzické ZRMD-1, `tests/z80/rmdt.c`)

| Test | Výsledek |
|---|---|
| `RMDT A`: přenos A7 → A8, A15 nepřetéká do řady | OK |
| `RMDT W`: vzor do celého 1 MB, přečtení a porovnání | 0 vadných bajtů (1 049 856 zápisů, 12 min v C na Z80) |
| `RMDT S`: součty 16 řad po 64 KB | shodné s výpočtem na PC (data prošla i přes SD: 1 MB se do cache nevejde) |
| `RMDT F`: první záznamy, které nejsou E5h | jen ty, které zapsal test |
| `bus log port 42 in` | na sběrnici přesně to, co DPI posílalo (E5h) |

Cestou se ukázaly dvě vady překladače z88dk (sccz80) v testovacím programu, ne v DPI:
- součet v inline asembleru dával náhodná čísla, v C je správný;
- `?:` s `&&` uvnitř argumentů `printf` se vyhodnotil špatně, pomohly obyčejné `if`.

Při prvním `RMDT W` přestala odpovídat SD karta SanDisk Ultra 32 GB (potřetí, `mereni.md`). S novou kartou
Patriot VX V30 16 GB prošel celý test bez chyby.

## Systém J. Bíby (CP/M z 8" diskety přes RPD-1, RMD-1 jako C:)

Ze SAPIemu (`machines/cpm_boot_rpd1_rmd.sapi`, `docs/software/CPM_SAPIMAN.md`):
- **EPROM:** `roms/jpr-1zi/JPR-1ZI_MON271111_JB_RPD.bin` (monitor a 2 KB BIOSu, kopíruje se na F000h), do
  PicoROM příkazem `python tools/rom.py jb-rpd`. Zpět `python tools/rom.py ecmon-ide`.
- **Diskety** (na SD v `/PMD32`):
  - A: `r1_rmd1m_271111.8SD`, bootovací, „C: RMD1/1MB BASE40H“;
  - B: `Z6_MFC281211_RMD_programy.8SD` s `IRMD40`.
- Postup: `disk mount rpd A r1_rmd1m_271111.8SD`, `disk mount rpd B Z6_MFC281211_RMD_programy.8SD`,
  `rom.py jb-rpd` (nahraje monitor a pak resetuje SAPI přes /RTL), na SAPI `B:IRMD40` (odpověď A), `DIR C:`.
- **Konzole:** AND-1V a klávesnice (ovladač Consul 259.11 KOI-8čs2). Když je při resetu aktivní DCD linky DSM-1 (otevřený COM18 s DTR), jede
  konzole po sériové lince (Martin 2026-10-17), takže jde ovládat i z PC.

### Ověřeno 2026-10-17 (JPR-1V, RAM-1V, AND-1V, emulované RPD-1 a RMD-1)

```
JPR-1Z RPD-1 62K MON CS 271111JB
Uzivatel: J. Biba
BOOT JPR-1Z 62K CP/M V2.2
BIOS-1K V271111JB CCP:D600H
A,B: RPD1; disk 8"
C: RMD1/1MB BASE 40H
CON: AND1Z + C259.11 (SM7202)
```

- `B:IRMD40`: „Inicializace RMD-1/256/1024kb, Base adresa 40H, Pokracovat? (A/N)“, A; pak `DIR C:` = NO FILE.
- `B:PIPU C:=A:*.MAC` a `B:PIPU C:=B:*.COM`: 41 souborů na C:, `STAT C:` 670 KB volných.
- `C:XDIR C:` a `C:STAT C:*.COM` běží z RAM disku (1,4 milionu zápisů a 2,3 milionu čtení Z80 bez chyby).
- Na bootovací disketě nejsou `STAT` ani `PIP`, jsou na Z6 (B:) jako `STAT` a `PIPU`.
