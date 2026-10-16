# RPD-1: řadič 8" disket (RPD-1A + RPD-1B)

DPI emuluje dvoudeskový řadič pružných disků **RPD-1** s dvěma 8" mechanikami. Obrazy disket jsou na microSD, stejné
256 256bajtové obrazy `.8SD` jako u PMD32-SD. ECMON volbou **1** („B,C: RPD8“) zavede CP/M z RAM disku a disky
**B:** a **C:** jsou na RPD-1 (BIOS ECBIR8 J. Bíby). Kód: `common/rpd1.c`, převzato ze SAPIemu
(`src/cards/rpd1.cpp`, popis desky `docs/desky/RPD-1.md`).

## Proč to jde

RPD-1 **nemá DMA ani obvod řadiče disket**. Řadič jen posílá bajty z otáčející se diskety do datového registru
a software Z80 si je bere sám, jeden bajt každých 32 µs. Sám také hledá značky, sektory a počítá CRC. Pro DPI jsou to
obyčejné I/O porty, jen s pevným časováním, které dává otáčející se disketa.

## Registry

| Port | Zápis | Čtení |
|---|---|---|
| 20h–22h | čítače 0–2 obvodu 8253 (datové vodiče obráceně) | FFh |
| 23h | řídicí slovo 8253 | FFh |
| 24h | bajt na disketu | bajt z diskety |
| 25h | řízení: D7–D5 tabulka skoků, D3 RAM (hledej ID), D2 RDM (hledej data), D1 WE, D0 RE | stav: D7–D5, D4 OVFL, D3 TOUT, D2 /DR |
| 3Ch | mechanika: D5 INTE, D3 T43, D2 DIR, D1 FR, D0 SEL | D7 HLR, D6 STR, D5 T00, D4 INDX, D3 WP, D2 RDY, D1 WF |
| 3Dh | přiklopení hlavy | (nedekódováno) |
| 3Eh | krok | (nedekódováno) |
| 3Fh | simulace přerušení | (nedekódováno) |

- **Čítač 0** hlídá čas operace (TOUT), **čítač 1** po nalezení ID otevírá zápis, nebo vymezuje okno pro datovou
  značku, **čítač 2** počítá přenosy přes 24h a po N+1 ukončí přenos (OVFL).
- Disketa: IBM 3740, 77 stop × 26 sektorů × 128 B, FM, bajt každých 32 µs, otáčka 166,7 ms (5208 B).
- Přerušení (INTE, INR, 3Fh) se neemuluje, software ho nepoužívá. Pětipalcové mechaniky také ne.

## Jak to funguje

```
Z80 IN 24h ─► jádro 1: číslo bajtu = čas Pico / 32 µs, pozice na stopě = číslo mod 5208
                       bajt na pozici se dopočítá z rozložení IBM 3740:
                       mezery, nuly, značky FE/FB, ID (stopa, sektor, CRC), data z RAM, CRC dat
              jádro 0: po kroku hlavy načte stopu ze SD (3328 B), změněné stopy zapíše 0,5 s po zápisu
```

- **Disketa se točí podle času Pico.** Kdo bajt nepřečte včas, přijde o něj, jako u skutečné mechaniky.
- **V RAM je jen stopa pod hlavou** (3328 B dat a CRC 26 datových polí) pro každou mechaniku. Mezery, značky a ID
  se počítají z pozice, takže není potřeba 5208bajtový obraz stopy.
- **Novou stopu načte jádro 0** po kroku hlavy. Krok trvá 8 ms a přiklopení hlavy 35 ms, takže stopa je v RAM dřív,
  než ji software chce číst. Kdyby nebyla, Z80 počká ve WAIT, než ji jádro 0 načte.
- **Zápis:** po otevření hradla (čítač 1 za ID) se každých 32 µs posune bajt z datového registru. Prázdný registr
  znamená, že data přišla pozdě (WF). Zapsaný proud (nuly, FB, 128 B, CRC) nahradí datové pole sektoru, jehož ID se
  četlo naposledy. Změněná stopa jde na SD 0,5 s po posledním zápisu, před načtením jiné stopy a před zapůjčením SD
  karty PC.
- **Čas** je v polovinách mikrosekund (64 bitů). Pozice na stopě se bere z dolních 32 bitů čísla bajtu, takže
  jádro 1 nepotřebuje 64bitové dělení (otáčka jednou za 38 hodin poskočí).

## `DPI.INI`

```ini
[card.rpd]
type=RPD-1
folder=/PMD32               ; složka obrazů (cesta začínající / se bere celá)
drive_a=uzivat_prog.8sd     ; mechanika 0 = B: v CP/M volby 1 ECMONu
wp_a=1                      ; chráněná proti zápisu
drive_b=b_rtc_zdp_zrmd.8sd  ; mechanika 1 = C:
wp_b=1
;step_ms=8                  ; krok mechaniky (Consul 7213: 8 ms, 7212: 12 ms)
;settle_ms=35               ; přiklopení hlavy
```

Obraz musí mít přesně 256 256 B. Stejný obraz nepřipojujte zároveň k PMD32-SD a RPD-1.

## Konzole

- `disk`: mechaniky, poloha hlavy, načtená stopa, počty nalezených ID, přečtených a zapsaných sektorů, přeskočených
  bajtů (Z80 nestihl), pozdních zápisů (WF), načtených a zapsaných stop a kolikrát Z80 čekal na stopu.
- `disk mount rpd <A|B> <obraz> [wp]`, `disk eject rpd <A|B>`: výměna diskety, uloží se do `DPI.INI`. Pak v CP/M ^C.
- `disk flush`: změněné stopy hned na SD.
- `python tools/load.py --reset serial --boot 1`: reset SAPI s volbou 1 ECMONu (CP/M s disky RPD-1). Volba zůstává
  v RAM, zpět `--boot 3`.

## Zajímavá místa v kódu

- `byte_at`: celá stopa jako funkce pozice. Data a jejich CRC jsou jediné, co potřebuje načtenou stopu.
- `next_mark`: další značka ID nebo dat se spočítá přímo (`FIRST_SECTOR + k × 188`), bez prohledávání 5208 bajtů.
- `write_commit`: kopie 128 B do stopy přes `volatile` ukazatel. Obyčejnou smyčku GCC přepsal na `memcpy` a ta je
  ve flash, kam jádro 1 sahat nesmí.

## Výsledky (2026-10-15, `docs/mereni.md`)

| Zkouška | Výsledek |
|---|---|
| ECMON volba 1 | BIOS hlásí „B,C: RPD1; 8" SS,SD“, CP/M naběhne |
| `DIR B:`, `DIR C:` | obsah obrazů `uzivat_prog.8sd` a `b_rtc_zdp_zrmd.8sd` |
| `TYPE C:RTC421.MAC` | všech 780 řádků shodných se souborem vytaženým z obrazu na PC |
| `PIP B:=C:RTC421.MAC` na kopii obrazu | `TYPE B:` shodné, soubor v obrazu na SD bajtově shodný s originálem (14 080 B) |
| rychlost | kopie 14 KB z C: na B: asi 14 s (čtení i zápis), z B: na B: 14 s |
| časování | 1137 přečtených a 341 zapsaných sektorů: 0 přeskočených bajtů, 0 pozdních zápisů, Z80 na stopu nečekal ani jednou |
