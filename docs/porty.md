# Mapa I/O portů SAPI-1 a volba portů pro DPI (Repository API, okno DPI)

Analýza 2026-10-15 ze dvou zdrojů:
- **SAPIemu:** `docs/porty.md`, všech 52 popisů karet v `docs/desky/`, dekódování ve `src/cards/*.cpp`, volby
  propojek v `catalog.cpp`, sestavy v `machines/`, programy v `docs/software/`;
- **sapi.cz:** lokální kopie `E:\SAPI_GIT\SAPI.CZ\sapi\*.php` (153 stránek karet, shodná s webem ke 24. 6. 2026)
  a komunitní mapa portů `E:\SAPI_GIT\SAPI_DOKU\io_SAPI.txt` (melsoft, EC1045.01, J. B., 2010–2011).
  Přehledová mapa portů na sapi.cz není. PDF v `SAPI-karty` (CGA-1V, DGD-1V, PMD32-SD, EKL-1) nebyly přečteny.

Vysvětlivky:
- „běžná“ = karta v řadě sestav v SAPIemu nebo standardní hardware ZPS a sestav V;
- „vzácná“ = karta jen na sapi.cz, většinou Chemoprojekt CHP 3000 nebo neznámé systémy.

## Mapa (výchozí adresy, v poznámkách volby propojek)

| Porty | Karty | Poznámky |
|---|---|---|
| 00–03 | JPR-1Z/ZI/V (00 = BOOT off, 01–03 = P0–P2), JPR-1A (dekóduje A15–A8), PKT-1 8255, ADP-1 v APS-5 (00–01) | **běžné**; ECMON i CP/M čtou 01h asi 12 900× za sekundu |
| 04–0F | FDC-1 (04–0B 8257, 0C–0D 8272, 0E–0F), MFC-1A (04, 05, 08, 0C, 0D, 0F), PKT-1 (0E) | **běžné**; ECMON bez řadiče visí na `IN 0Ch` |
| 10–1F | DSM-1, DMR-1, DSM-1V po 4 portech na 10 (výchozí), 14, 18, 1C; RSW-1 18–1F; S50.1/101 00–1F | **běžné**; MikroMon zkouší 10, 14, 18 a píše 1D–1F |
| 20–25 | RPD-1A | **běžná** (ZPS-3/4) |
| 26–27 | – | jen volby DPP-1, DPV-1, RTC-1 |
| 28–2F | DPP-1 (ECMON: 28–2B PUN:, 2C–2F PMD32-SD), RPD-1C 28–2D | **běžná**; ECMON píše po resetu 2Bh a 2Fh |
| 30–37 | DPS-1 (pevně), DKM-1 (pevně), DPP-1 pod MIKOS 5, Z-141 | |
| 38–3B | BWP-1 | |
| 3C–3F | RPD-1B | **běžná**; ECMON bez RPD-1 visí na `IN 3Ch` |
| 40–4F | RMD-1 (40–43, 45), **RKD-1 40–4C** (8253 40–43, 8255 44–47), DSP-1 48–4D (J. Bíba), DRV-1A volba | RMD-1 **běžná** |
| 50–5F | MPH-1V 50–57, IDE-1 58–5B a 5C–5F (PMD32-SD) | **běžné** v sestavách V; proto ne Unicard 50h/51h |
| 60–63 | ZRMD-1, ZRD-1V, MAP RAM-1V (63h), Z-150 | **běžné** |
| 64–6F | Z-150 64–67, ZZRMD volba RAM disku na 68h, RAM-1V „typicky 64h“ (DSE-1), DSV-1, DPV-1 | 6C–6F skoro volné, ale vedle ZRMD |
| 70–7F | RTC ZRMD-1 (70–7F), DRV-1A (77h), SGA-1 78–7F, MAS, DVT | |
| 80–8F | **DMT-1 v APS-5 na 80h dekóduje jen A7–A4, zrcadlí se na celé 80–8F**; 6XB 005 21 80–8B, 6XB 006 85, DPC-10 83–8B, 7253, IOK-1 | vzácné |
| 90–9F | 6XB 006 80 90–9F, **Z-136 (watchdog) 9C–9F**, 7253, SD-52 a IOK-1 volby | vzácné |
| A0–AF | **RTC-1 na A0h** (standard programů J. Bíby, výchozí v SAPIemu), DOV-1 A0–A1, Z-154 A0–A9, DHM-1, SD-52 A8–AF | RTC-1 středně častá |
| **B0–BF** | **žádná výchozí adresa běžné karty**; Z-152 B8–BB (vzácná, CHP 3000); jen volby: IOK-1 B0/B8, SD-52 B0–B7, RPD-1D BC–BF, Z-141/Z-150 pole A0–BF, DVT BD/BF | |
| C0–CF | RMP-1 C0–CB; IOK-1 a SD-52 volby C8–CF | vzácná |
| D0–D3 | ROM-1 | vzácná, cíl emulace DPI |
| D4–DF | **žádná známá karta** kromě volby SD-52 D0–D7 | D8–DF nemá vůbec žádného známého uživatele |
| E0–EF | DBS-1A (páry E0/E1 … EE/EF), DAP-1 E0–E3, FDC bez DMA, Z-139 E8–EF, SD-52, S50.1/96 E0–FF, DPB-1A maska EFh | |
| F0–FF | RTC-1 v APS-5 F0–FC, ZDP-1 F0–F7, DSE-1 F0–F4, PDS-1Z F8–FF, DSP-1/MS80, RUB-1, ADC-12, J002, MAS, DVT | přeplněné |

**Karty volně přeadresovatelné kamkoli** (propojky nebo PROM): RTC-1, ADP-1, DMT-1, MPH-1V (po 8), ZRD-1V (po 4),
IDE-1 (po 4), MAP RAM-1V (1 port), DSP-1, UDR-1, RPD-1Z, RFD-Z, Z-152 a další ze sapi.cz. Úplně volný port v přísném
smyslu tedy neexistuje.

**Karty bez I/O portů:** AND-1/1A/1B/1Z/1V, CGA-1V, DGD-1/1V, BGP-1S, REM-1, RAM-1/1Z/1V (kromě MAP), CRM-1, BDK-1.
Paměťové karty dekódující A15–A8 ruší své čekání při /IOR a /IOW, horní bajt adresy u IN/OUT tedy nevadí.

## Rozhodnutí (autor, 2026-10-15)

**Okno DPI B0–BFh, Repository API na B0h (příkaz/stav) a B1h (data).** Obojí nastavitelné v konfiguraci.

Doplněno 2026-10-15 ([unicard.md](unicard.md), [emulace_karet.md](emulace_karet.md)):
- Repository API jen **B0h/B1h** (rozhodnuto, bez zrcadel B2h/B3h, která má originální Unicard na 52h/53h).
- Cíle emulace karet na jejich původních adresách (software je má napevno): DPP-1 + PMD32-SD **28–2Fh**,
  IDE-1 **58–5Fh**, RTC ZRMD-1 **70–7Fh**, DSM-1 10h nebo 14h (po vypnutí kanálu DSM-1V), RAM disk 60–63h (po
  přepojení fyzické ZRD-1V).
- **Hotovo 2026-10-15:** DPP-1 + PMD32-SD 28–2Fh (krok 17), IDE-1 58–5Fh (18), DSM-1 / DSM-1V (19, na pracovišti
  zatím 18h a 1Ch, protože fyzická DSM-1V je na 10h a 14h), RAM disk ZRD-1V / ZRMD-1 (20, na pracovišti 68h,
  fyzická ZRD-1V je na 60h), RTC 72421 ze ZRMD-1 70–7Fh (21), RPD-1 20–25h a 3C–3Fh, RTC-1 A0–AFh, DSP-1 48–4Ch.

## Doporučení (podklad pro rozhodnutí)

- **Repository API: B0h = příkaz/stav, B1h = data**, nastavitelné v konfiguraci (`dpi.ini`).
  - Žádná SAPI karta tam nemá výchozí adresu a běžné karty tam nejdou ani přepnout (kromě volně přeadresovatelných).
  - Na B0h/B1h už běžely testy kroků 04 a 05.
  - Záloha: **D8h/D9h**, jediný blok bez známého uživatele.
- **Okno DPI: B0–BF (16 portů, zarovnané).** PIO pozná okno podle A7–A4 = 1011 a nemusí zdržovat ostatní I/O.
  Jediný standardní uživatel je vzácná Z-152 (B8–BB). Záloha: 90–9F nebo D0–DF (D0–D3 je ROM-1, kterou chce DPI
  stejně emulovat).
- **Nedoporučeno:**
  - 80h/81h (původní návrh v `plan.md`): DMT-1 v APS-5 zrcadlí 80–8F a v 80–8B jsou tři další karty.
  - Okno 80–BF celé jen jako volba pro sestavy bez RTC-1 na A0h a bez DMT-1.
  - C0–FF je přeplněné.

## Poznámky pro software

- **Detekce karty nesmí spoléhat na hodnotu čtenou z neobsazeného portu.** JPR-1V vrací poslední bajt sběrnice:
  u `IN A,(n)` číslo portu, u `IN A,(C)` 78h (`mereni.md`). JPR-1 podle emulátoru FFh. Podpis karty musí být jiný.
- Programy, které sahají na jinak volné porty:
  - MikroMon: 10, 14, 18, 1D–1F, 60–63;
  - ECMON: 01, 10, 28–2F, 58/59, 60–63, při chybějícím řadiči smyčka na 0Ch nebo 3Ch;
  - ZZRMD: 10, 14 a 60 nebo 68.
- Karty DVT a MAS dekódují A15–A8 (8080). U Z80 `OUT (n),A` dá na A15–A8 registr A, takže reagují i jinde.
- Oprava dřívějšího seznamu (`SAPI_DPI-1L/docs/podklady.md`): RKD-1 začíná na 40h, ne na 43h. Seznam „asi volné“
  v `podklady.md` nezná DMT-1 na 80h, RTC-1 na A0h, ROM-1 ani DBS-1A.
