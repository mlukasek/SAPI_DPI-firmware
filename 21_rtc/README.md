# Krok 21: hodiny RTC 72421 ze ZRMD-1, systémový čas z NTP

Všechno z kroku 20. K tomu:

- **Systémový čas DPI** (`common/systime`): AON timer RP2350 (z krystalu) drží UTC, časové pásmo z `DPI.INI` z něj
  dělá místní čas i s letním časem. Ten samý čas teď používají hodiny ZRMD-1, Unicard GETTIME/SETTIME (60h–63h)
  a časy souborů na SD kartě (FatFs `get_fattime`).
- **NTP** (`common/ntp`, lwIP SNTP): po připojení Wi-Fi se zeptá serveru (na pracovišti odpověď do 10 s po startu),
  pak každou hodinu.
- **Hodiny RTC-72421 karty ZRMD-1** (`common/rtc72421`) na 70h–7Fh: 16 čtyřbitových registrů jako SAPIemu
  (`src/chips/rtc72421.cpp`), program `RTC421.COM` J. Bíby je ukazuje.

## Odkud je čas

| Zdroj | Kdy | Poznámka |
|---|---|---|
| NTP | po připojení Wi-Fi, pak každou hodinu | `[time] ntp`, `ntp=off` vypne |
| konzole | `time set 2026-10-15 21:30:00` | místní čas |
| Unicard SETTIME/SETDATE (61h/60h) | program na SAPI | DPI změnu pozná (zdroj „SAPI“), další NTP ji přepíše |
| karta RTC | program nastaví hodiny (`RTC421.COM`) | **jen dokud DPI nemá čas odjinud**: pak se stane systémovým časem; jinak jen posun karty proti systému |
| nic | | AON timer počítá od 1.1.1980 00:00 jako Unicard |

AON timer **přežije reset Pico** (nahrání firmwaru, watchdog), ne vypnutí. Po resetu tedy čas běží dál, jen zdroj
je „not set“, dokud se neozve NTP.

## Wi-Fi se připojuje samo (`common/wifi.c`)

Aby čas přišel i po výpadku sítě: když se připojení nepovede nebo přístupový bod zmizí (vypnutý či restartovaný
router), DPI to zkouší znovu, 3× po 2 s a pak jednou za minutu, dokud se nepřipojí. Dřív to po 3 pokusech vzdalo.
Po návratu Wi-Fi se NTP zeptá hned, pokud ještě čas nemá. Vrátí se tím i NET a telnet DSM-1.

- **Pokus blokuje jádro 0** (naměřeno): čtení `SECRET.INI` 3–5 ms, `cyw43_arch_wifi_connect_async` 14 ms, po
  neúspěšném pokusu až 41 ms (ovladač čeká na odpovědi čipu), nastavení úspory energie po připojení 8–10 ms.
  Jádro 1 (odpovědi Z80, DSM-1, RTC) se to netýká. Jen Z80, který zrovna čeká na jádro 0 (blok RAM disku,
  příkaz Repository), počká o tolik déle, a to jednou za minutu, dokud není síť. Se SRAM (RAM-1V) to nevadí.
- **Watchdog `devio` to nespustí:** jeho 50 ms se počítá od chvíle, kdy čekající cyklus uvidí jádro 0, a jádro 0 ho
  pak ve stejném průchodu smyčkou obslouží.
- Nejdřív jsem pokus odkládal, dokud SAPI 1 s nesáhne na naše porty. To bylo zbytečné (watchdog, viz výše) a
  s emulovanou DSM-1 jako konzolí CP/M (čte stav pořád) by to ani nefungovalo, proto je to pryč. Se sestavou s DRAM
  (`[bus] dram`, zatím není) by dlouhý WAIT vadil, stejně jako jiné dlouhé WAIT.
- Konzole `wifi` ukáže, kdy bude další pokus. Test `wifi drop <s>`: DPI se odpojí a s sekund
  se připojuje k neexistujícímu SSID, jako by byl router vypnutý.

## Registry 72421 (SAPIemu `docs/desky/ZRMD-1.md`)

`0` S1, `1` S10, `2` MI1, `3` MI10, `4` H1, `5` H10 (b2 = PM ve 12 h), `6` D1, `7` D10, `8` MO1, `9` MO10, `A` Y1,
`B` Y10, `C` W (0 = neděle), `D` CD (HOLD, BUSY, IRQ FLAG, 30s ADJ), `E` CE (MASK, ITRPT/STND, perioda), `F` CF (RESET,
STOP, 24/12, TEST). Horní 4 bity se čtou jako 1.

- **HOLD** zachytí registry v okamžiku nastavení, čas běží dál. BUSY je vždy 0.
- **STOP** čas opravdu zastaví a po uvolnění jde dál od zastaveného okamžiku. SAPIemu při STOP jen přestane
  obnovovat registry.
- **Den v týdnu** si čip počítá sám: když program zapíše jiný den, než odpovídá datu, karta si posun drží.
- **Příznak IRQ** v CD se nastaví na začátku každé periody (1/64 s, 1 s, 1 min, 1 h) a smaže zápisem 0 do bitu 2.
  Výstup přerušení se neemuluje (DPI běží v BM a software přerušení nepoužívá).
- **RESET** vynuluje sekundy (jako SAPIemu), **30s ADJ** zaokrouhlí na celou minutu.
- Výchozí stav CF = 4 (24 h, běží). Bez toho by `RTC421.COM` při startu hlásil „nutný INIT“.
- /RES SAPI hodiny neovlivní (na kartě jsou zálohované baterií).

## `DPI.INI`

```ini
[time]
ntp=pool.ntp.org                   ; off = bez NTP
tz=CET-1CEST,M3.5.0,M10.5.0/3      ; POSIX pásmo: středoevropský čas, letní od poslední neděle v březnu do poslední v říjnu

[card.rtc]
type=ZRMD-1                        ; nebo RTC-72421
base=70h                           ; násobek 16, RTC421.COM čeká 70h
```

## Konzole

- `time`: systémový čas, zdroj, NTP, karta RTC (registry a posun proti systému).
- `time set YYYY-MM-DD HH:MM[:SS]`: nastaví místní čas.
- `time sync`: zeptá se NTP hned.
- `time rtc`: karta zase ukazuje systémový čas (po programu, který ji nastavil).

## Zajímavá místa v kódu

- **Čas pro jádro 1** (`systime_local`): jádro 1 nesmí volat AON timer ani `localtime` (flash, zámky newlib).
  Jádro 0 proto zveřejní dvojici „místní čas v sekundách, okamžik `time_us_32()`“ a jádro 1 přičte mikrosekundy od té
  doby. Dvojici chrání čítač: lichý znamená, že jádro 0 právě zapisuje. Každých 10 minut se zveřejní novější okamžik,
  aby mikrosekundový čítač nepřetekl (71 min). Jinak jen při změně času nebo přechodu na letní či zimní čas.
- **Kdo nastavil AON timer:** jádro 0 desetkrát za sekundu srovná zveřejněný čas s AON timerem. Rozdíl přes 20 ms
  znamená, že ho nastavil Unicard SETTIME. Změna jen posunu pásma znamená přechod na letní nebo zimní čas.
- **Přenos času z karty do systému** (`rtc72421_poll`) čeká, až nastavování skončí: bez HOLD a STOP a 2 s od poslední
  změny. `RTC421.COM` totiž nejdřív zapíše RESET (vynuluje sekundy) a teprve pak číslice. Při prvním pokusu se
  přenesla už ta první změna a nastavený rok 2027 zůstal jen jako posun karty.
- `load_fields`, `store_fields` a `systime_civil_from_days` jsou v RAM (`__not_in_flash_func`). Dělení je instrukcí
  Cortex-M33, takže nic nevolá funkce ve flash (ověřeno v disassembleru).

## Výsledky (2026-10-15, `docs/mereni.md`)

- NTP: odpověď 9 s po startu, čas DPI proti PC v rámci desítek ms (zpoždění konzole). Pásmo UTC+2 (letní čas)
  a v lednu UTC+1.
- `RTC421.COM` (z diskety SAPIemu `b_rtc_zdp_zrmd.8sd`) ukazuje čas shodný s PC. „Den: 5“ ve čtvrtek je W + 1,
  tak to program vypisuje.
- Test `work/rtctest/rtct.c` (`RTCT T`): příznak IRQ po 1 s (13 300 dotazů za sekundu), HOLD drží registry,
  nastavení postupem `RTC421.COM` přes přelom roku 31.12.26 23:59:58 → 1.1.27 00:00:01 (čtvrtek → pátek),
  12 h (00:00 = 12 AM), STOP 2 s, 30s ADJ 00:00:40 → 00:01:00.
- Unicard SETTIME z konzole (`repo 61 0C 22 00`) → systémový čas i karta 12:34:00, zdroj „SAPI“, `time sync` vrátil
  čas z NTP.
- Bez NTP (`ntp=off`): nastavení karty programem se stalo systémovým časem (1.1.2027, UTC+1).
- Soubory na SD mají správný čas zápisu (`DPI.INI`, `LOG.TXT`).
- Wi-Fi: `wifi drop 15` (přístupový bod pryč na 15 s), DPI se samo připojilo za 73 s (pokusy po 2 s, pak po
  minutě).
