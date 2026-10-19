# DPP-1 s emulátorem disket PMD32-SD

**Dva kusy** (2026-10-19): `[card.dpp.2]`, jiná báze (např. 30h), `pmd_channel=0` (PMD32-SD je jen jedna).
Ověřeno z MBASICu: `OUT &H33,&H80`, `OUT &H30,&HA5`, `INP(&H30)` = 165 na DPP-1 #2 a PMD32-SD na první dál
funguje (`docs/konfigurace.md`).

DPI emuluje kartu **DPP-1** (2× 8255) na portech 28h–2Fh a na jejím kanálu 2
(2Ch–2Fh) emulátor disket **PMD32-SD**. ECMON (varianta pro DPP-1, je v PicoROM) a BIOS CP/M J. Bíby tak mají disky
**D:** a **E:** z obrazů na microSD bez změny softwaru i propojek (JP1/JP2 zůstávají v BM).

## Jak to funguje

```
Z80 ─ IN/OUT 28h-2Fh ─► jádro 1 (devio): 8255 kanálu 1 a 2 (common/i8255.c), odpověď hned ze stavu
                                   │ sdílený stav pod zámkem (dpi_lock)
                        jádro 0, přerušení časovače každých 20 µs: PMD32-SD (common/pmd32.c), stavový
                                 automat firmwaru v3.2, časové limity v ms jako originál
                                   │ úloha pro SD (až po ACK příkazu)
                        jádro 0, hlavní smyčka: obrazy na SD přes FatFs (pmd32_poll)
```

- **8255** je převod modelu ze SAPIemu (`src/chips/i8255.cpp`): módy 0, 1, 2. PMD32-SD je na portu A v módu 2
  (řídicí slovo C4h). Host čte INTRA (PC3) a přepíná INTE set/reset příkazy 09h, 0Ch, 08h, 0Dh.
- **PMD32-SD** je převod `src/chips/pmd32sd.cpp` ze SAPIemu, tedy hlavní smyčky firmwaru v3.2 Romana Bórika.
  Je to obnovitelný stavový automat (makra `PT_BEGIN`/`DO`). Kde firmware čeká na bajt, funkce `run()` skončí
  a příště pokračuje.
  - **Od 2026-10-19 běží v přerušení časovače na jádru 0** (`tick()`, každých 20 µs, jeden průchod drží zámek
    8255, nejdelší průchod ~15 µs). Práci se SD (čtení a zápis sektoru, adresář, M, H, N, `CD.COM`) automat
    předá hlavní smyčce (`SD()`, `reply()`, `store()` v `pmd32_poll`) a čeká.
  - **Proč:** BIOS (ECMON `IsIntra`) dává na každý bajt jen ~5 ms, 4 pokusy, pak „R/W err!“ a čeká na klávesu.
    Hlavní smyčka bývá pryč déle: jeden zápis na SD 5–9 ms (sektor i 54 ms), `bench check` a `ramdisk save` desítky
    ms. V noci 18./19. 10. se proto CP/M 30× zaseklo v `DIR D:` (`docs/mereni.md`).
  - **Proč je to bezpečné:** úlohy pro SD jsou vždy až po ACK příkazu, kde BIOS čeká na výsledek ~15 s
    (`WaitErrT15`). Zdržení hlavní smyčky tedy jen zpomalí, chybu neudělá. FatFs zůstává jen v hlavní smyčce.
  - Presentation AAh, synchronizace, příkazy B, Q/R, T/W, S, F, I, G, H, K, L, M, N, P, XOR CRC, časové limity
    15/10/30/5/500 ms.
  - Jména pro Z80 v KOI-8čs2 (na SD v UTF-8), jako Repository API.
  - Cesty jen uvnitř složky PMD32-SD (`..`, `\`, `:` odmítne), stejně jako SAPIemu.
- **Karta DPP-1** (`common/dpp1.c`): porty báze+0..7, A2 vybírá kanál. `/RES` (reset SAPI) vrátí oba 8255 do
  módu 0. Kanál 1 je 8255 bez ničeho připojeného (u ECMONu `PUN:`).

## SD karta a `DPI.INI`

- Složka **`/PMD32`** hraje SD kartu PMD32-SD: `images.cfg` (přípony, stopy, sektory) a obrazy `.2MB`, `.8SD`, …
  Na kartě autora je kopie `SAPIemu/media/pmd32sd` (2026-10-15, přes `sd pc`).
- Nastavení:

  ```ini
  [card.dpp]
  type=DPP-1
  base=28h                ; 00h-38h po 8 (přepínač S1)
  pmd_channel=2           ; PMD32-SD na kanálu 2 (2Ch-2Fh, ECMON a BIOS J. Bíby), 0 = nepřipojený

  [pmd32]                 ; jednotka PMD32-SD (připojená k DPP-1, nebo k IDE-1)
  card=/PMD32             ; složka se images.cfg
  drive_a=1614.2MB        ; mechanika A = CP/M D:
  drive_b=1618_1.8SD      ; mechanika B = CP/M E:
  ;wp_a=1                 ; ochrana proti zápisu
  ```

  Původně bylo všechno v jedné sekci `[card.pmd]`. S IDE-1 se rozdělila, protože PMD32-SD jde připojit
  i k IDE-1 (`common/cards.c`). Bez sekce karty (nebo s `enable=0`) je karta vypnutá. Mechanika A bez obrazu dostane výchozí obraz z `images.cfg`
  (řádek `*JMÉNO`), jako firmware po zapnutí.
- **Změna mechaniky** příkazem H ze SAPI (`CD.COM` na RAM disku: `CD E:obraz`, `CD E!obraz` s ochranou) nebo z konzole se zapíše do `DPI.INI`,
  stejně jako originál do EEPROM.
- Při zapůjčení SD karty PC (`sd pc`) PMD32-SD obrazy zavře a po vrácení je znovu otevře.

## Konzole

- `disk`: stav 8255 (CW, /OBF, IBF, INTE), počet příkazů a sektorů, čas na SD na sektor, mechaniky. V režimu
  `expert` i úlohy pro SD (jak dlouho na hlavní smyčku nejvýš čekal Z80) a časovač (nejdelší průchod, kolik průchodů
  se pro obsazený zámek přesunulo na další tik); maxima se výpisem nulují.
- `disk list`: obrazy ve složce PMD32.
- `disk mount pmd <A-D> <obraz> [wp]`, `disk eject pmd <A-D>` (dřív `pmd mount`, `pmd eject`).

## Pozor

- **Po nahrání firmwaru vždy resetovat i SAPI** (`tools/load.py firmware --reset and|serial`). Restart Pico je pro
  kartu totéž co vypnutí: 8255 se vrátí do módu 0. BIOS ale nastavuje řídicí slovo C4h jen při startu CP/M,
  takže další přístup na D: nebo E: skončí chybou a CP/M čeká na klávesu (stalo se 2026-10-15).
- `tools/load.py --reset serial --show` vypíše, co SAPI při startu poslalo na COM17 (hláška BIOSu o PMD32-SD).

## Zajímavá místa v kódu

- Makro `DO` v `common/pmd32.c`: `case __LINE__` uvnitř `switch (pt)`. Návrat doprostřed cyklů `for` je v C
  legální (jako Duffovo zařízení). Proměnné, které musí přežít návrat, jsou proto statické.
- `dpp_read`/`dpp_write` v `common/dpp1.c`: jádro 1 vyřídí přístup Z80 hned z modelu 8255. Jádro 0 do něj zapisuje
  jen pod stejným zámkem (strobe = bajt pro Z80, ack = převzetí bajtu od Z80).
- `pmd32_poll` (dřív celý protokol v hlavní smyčce): zkusil jsem zůstat ve smyčce protokolu, dokud se bajty hýbou
  (až 2 ms). Nic to nezrychlilo, protože limit je smyčka BIOSu na Z80. Vráceno.
- Makro `SD` v `common/pmd32.c`: jako `DO`, jen čeká, až hlavní smyčka udělá úlohu (`job_pending`). Uvnitř
  přerušení se nesmí volat FatFs ani nic, co ho volá (`config_log`, `ini_set`, `pmd32_mount`).
- `tick()`: zámek jen zkusí (`__atomic_test_and_set`). Kdyby čekal, a zámek držela hlavní smyčka téhož jádra,
  zasekl by se navždy.

## Výsledky (2026-10-15, `docs/mereni.md`)

| Zkouška | Výsledek |
|---|---|
| boot CP/M (ECMON volba 3) | „PMD32-SD OK“ (předtím „PMD32-SD nenalezen“) |
| `DIR D:`, `DIR E:` | obsah obrazů `1614.2MB` (BASIC J. Bíby) a `1618_1.8SD` |
| `PIP D:=A:DPI.COM`, `D:DPI INFO` | zapsáno a spuštěno z D: |
| čtení / zápis 32 KB (PIP mezi D: a RAM diskem) | asi 3 s / 6 s (11 / 5 KB/s), 0 chyb; SD čte sektor za 120 µs, zápis s `f_sync` 3 ms |
| zapůjčení SD karty PC a návrat | obrazy zavřené a znovu otevřené, `DIR D:` hned funguje |
| `disk mount pmd B 1618_2.8SD` | E: ukáže jiný disk, uloženo do `DPI.INI` |
| `CD.COM` (RomBorSoft 08/2015, je na RAM disku `SAPI_CPM_Martin_2019-10-07`) | `CD @`, `CD #`, `CD *`, `CD E&`, `CD E!obraz` (vložení s ochranou), `CD E:obraz`, `CD $ TEST.8SD` (nový obraz) fungují; změny jsou v `DPI.INI` |
