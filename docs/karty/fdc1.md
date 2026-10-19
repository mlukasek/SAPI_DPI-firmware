# FDC-1 a MFC-1A: řadiče disket s DMA (2026-10-19, jen DPI-1)

DPI-1 emuluje řadiče disket **FDC-1** (desky FDC-1A + FDC-1B) a **MFC-1A**. Obě karty mají řadič 8272 (NEC 765)
a DMA 8257 (kanál 2) na portech 04h–0Fh, takže v rámu smí být jen jedna z nich. Přenos DMA dělá DPI jako
**bus master** přímo do paměti SAPI, proto to jde jen na DPI-1 (DPI-1L bus master do paměti nemá).

Podklady jsou ze SAPIemu (`docs/desky/FDC-1.md`, `MFC-1A.md`; modely `src/chips/i8272`, `i8257`, `src/cards/fdc1`,
`mfc1a`, jen čteno), dekodéry portů z PROM D5B a DD9 (`roms/fdc-1`, `roms/mfc-1a`), BIOSy z `SAPI-karty/ZRMD-1/SRC`
(ECBIF8C, ECBIM8C). Kód: `common/fdc.c`.

## Porty

| Port | FDC-1 | MFC-1A |
|---|---|---|
| 04h, 05h | 8257 kanál 2: adresa, počet (TC15 TC14: 01 = zápis do paměti, 10 = čtení z paměti) | totéž |
| 06h, 07h | 8257 kanál 3 | – |
| 08h | 8257 režim (W), stav (R) | totéž |
| 09h–0Bh | zrcadla 08h | – |
| 0Ch | 8272 MSR | totéž |
| 0Dh | 8272 data | totéž |
| 0Eh | W: D1 D0 jednotka pro SA2, D2 reset 8272, D3 povolení INT; R: SA2 té jednotky (D1 = 8", D0 = DD) | – |
| 0Fh | W: motory a head load | W: D1 D0 jednotka, D3 D2 motor, D4 INT, D5 reset 8272, D6 = 1 jednotky zapnuté |

DPP-1 musí být mimo 08h (u FDC-1 to platilo i originálně: DPP-1 na 18h).

## Jak to funguje (rychlý režim)

- **Jádro 1** odpovídá na všechny porty hned: MSR, příkazové a výsledkové bajty, registry 8257 a karty. SEEK
  a RECALIBRATE skončí okamžitě a jejich stav vrátí SENSE INTERRUPT STATUS.
- **Jádro 0** dělá READ, WRITE (i DELETED), READ ID, READ TRACK a FORMAT: sektor z obrazu na SD kartě, pak **DMA
  jako bus master najednou** na adresu a počet kanálu 2 až do TC, aktualizace registrů a stavu 8257 (TC stop,
  autoload), nakonec výsledková fáze. MSR mezitím ukazuje jen „pracuji“ (10h). Kombinace RQM+CB bez DIO nikdy
  nenastane, ECBIF8 by na ní zastavil HALT.
- Všechny známé BIOSy čtou MSR a sektor ukončí TC kanálu 2. Na časování po bajtech nezávisí nic.
- Před relací bus mastera DPI počká nejvýš 5 ms na mezeru ve znacích sériových karet (`bm_uart_chars_quiet`). Pravidlo
  RTS z `bm_begin_retry` tu neplatí, protože Z80 teď čeká na disk a neobsluhuje přenos.
- Neemulováno: režim bez DMA (SPECIFY ND, nahlásí se do logu a použije se DMA), SCAN, přerušení INT0 (žádný software ho
  nepoužívá), skutečné časování otáčky a kroků.
- **FDC-1:** RDY je uzemněné (kabel Consul 7113), všechny 4 jednotky jsou připravené. Jednotka bez diskety vrátí
  „missing address mark“ (skutečný řadič by čekal věčně). SA2 se řídí obrazem (8" pro FM a HD, DD pro MFM).
- **MFC-1A:** jednotku vybírá registr 0Fh (DS 8272 se nepoužívá), připravená je, když D6 = 1 a je v ní disketa. Vždy
  250 kbit/s: 8" SD a DD, ne HD.
- Reset 8272 od programu (0Eh D2, MFC D5) vyvolá hlášení „připravena“ pro každou jednotku (jako skutečný čip).
  Start DPI ani /RES SAPI je nevyvolá. Zbylá hlášení dřív předběhla stav RECALIBRATE a FORM6 čekal věčně na bit D3
  v MSR (2026-10-19).

## Diskety

Obrazy bez hlavičky, formát podle velikosti (jako SAPIemu `floppy.cpp`): C = stopa, H = strana, R = 1..n.

| Velikost (B) | Formát |
|---|---|
| 256256 | 8" SS SD 77 × 26 × 128, FM (`.img`, `.8sd`) |
| 1474560 | 3,5" DS HD 80 × 2 × 18 × 512 |
| 1228800 | 5,25" DS HD 80 × 2 × 15 × 512 |
| 737280, 368640 | DS DD 80 nebo 40 stop × 2 × 9 × 512 |
| 327680, 163840 | SAPI-1.5 `.sp2` / `.sp1`, 40 × 2 (1) × 16 × 256 |

ImageDisk (`.imd`) zatím ne. FORMAT, který obrazu neodpovídá (jiné N nebo počet sektorů), se do obrazu nezapíše a
zapíše se to do logu.

```ini
[card.fdc]                  ; nebo [card.mfc] type=MFC-1A (jen jedna z nich zapnutá)
type=FDC-1
folder=/FDC
drive_a=TEST8.IMG
drive_b=CPM48AF.IMG
wp_b=1                      ; drive_c, drive_d, wp_c, wp_d
```

Konzole: `disk` ukáže jednotky, `disk mount fdc B CPM48AF.IMG wp`, `disk eject fdc B` (i `mfc`), zapíše se to do
`DPI.INI`. V režimu expert i MSR, poslední příkaz 8272 a stav výsledku, registry 8257 a karty. Přidání: `card add
FDC-1` nebo `card add MFC-1A`. Druhá z nich se přidá i k vypnuté první, s upozorněním.

## Ověření (2026-10-19, SAPI s JPR-1V, ECMON z ZRMD-1, 115200 Bd)

| Zkouška | Výsledek |
|---|---|
| FDC-1, ECMON varianta 0 (FDC8, ECBIF8): `DIR C:` (CPM22P_48AF Peřina), `DIR B:` (prázdná) | výpis správně, B: „No File“ |
| FDC-1: `PIP B:NS.COM=A:MBASIC.COM[V]`, `PIP B:FORM6.COM=C:FORM6.COM[V]` | bez chyby; soubor vytažený z obrazu na PC shodný s MBASIC.COM (25 344 B) |
| FDC-1: FORM6 (AGRODAT Znojmo), formát A (8" SS SD 26 × 128) na jednotku D, obraz předtím 55h | „O.K.“, celý obraz E5h |
| MFC-1A, varianta 2 (MFC8, ECBIM8 s opravou RET na 583Dh ZRMD-1): `DIR C:`, `DIR B:`, `ERA`, `PIP ...[V]` | vše v pořádku, registr 0Fh = 40h |
| Bus master | sběrnice držená nejvýš 330 µs na sektor 128 B (asi 2,3 µs na bajt) |

Obrazy na SD v `/FDC`: `CPM48AF.IMG` (systém Peřiny s FORM6), `TEST8.IMG` (pokusná), `Z4PROG.IMG`, `F1ZRMD4.IMG`,
`M1ZRMD.IMG`, `Z6PROG.IMG` (SAPIMAN), `FMT8.IMG` (naformátovaná FORM6).

**Oprava ZRMD-1 pro MFC8 (Martin souhlasil):** blok varianty 2 (4000h–5FFFh) byl shodný s obrazem z roku 2019 a
`INIT_MFC` v něm nemá RET (propadne do READ_MFC, zapíše FFh do 0Fh a 8272 zůstane v resetu). Bajt 583Dh `0E` → `C9`
(RET, následující `00` je NOP), jako `SAPI_CPM_Martin_2019-10-07_fixMFC.bin` v SAPIemu. Záloha bloku před opravou
`/ZRMD/V2PRED.BIN`, po ní `/ZRMD/V2PO.BIN` (liší se jen tím bajtem).

## Dál

- Monitory J. Bíby (MON130711 FDC, MON281211 MFC) přes PicoROM: boot přímo z diskety (`F1ZRMD4.IMG`, `M1ZRMD.IMG`).
- ECBIF3/F5 (EC1045, HD 3,5" a 5,25"), `.imd` (FM 14 × 256, 8 × 512), SAPI-1.5 (`.sp2`, MFC-1A).
- Disketa na webu (stránka Disks), rychlejší smyčka DMA.
