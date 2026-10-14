# Krok 2: piny sběrnice jako vstupy, konzole, test zkratů

Konzole na USB (COM port Pico, u Martina COM14). Příkazy se potvrzují Enterem:

| Příkaz | Co dělá |
|---|---|
| `help` | seznam příkazů |
| `pins` | jednou vypíše všechny signály sběrnice |
| `watch` | vypisuje signály při každé změně, zastaví se libovolnou klávesou |
| `count` | každou sekundu vypíše počet /IOR a /IOW a změny /RES a /RTL (přerušení GPIO) |
| `rtl` | reset SAPI: stáhne /RTL na 100 ms (jako tlačítko RESET), změří pulz /RES |
| `padtest` | test zkratů, **jen s kartou mimo SAPI** (při /RES = 1 odmítne) |

## Co je tu nového

- **Pady RP2350** (`dpi_bus.c`). Každý pin má v bloku PADS svůj registr: pull-up, pull-down, Schmitt trigger
  (hystereze), proudová zatížitelnost (drive strength), strmost hran (slew rate), povolení vstupu (IE) a izolace (ISO).
  - Po resetu má každý pad zapnutý pull-down a je izolovaný.
  - `gpio_init()` nastaví směr vstup a výstupní hodnotu 0, přepne pin na SIO (ovládání ze softwaru) a izolaci zruší.
  - Pull rezistory se proto vypínají **před** `gpio_init()`, aby pin ani na okamžik nebyl na sběrnici s pull-down.
- **Open-drain:** výstupní hodnota pinu je trvale 0 a mění se jen směr. Vstup znamená „pustit“, výstup znamená
  „stáhnout do L“. Do H se tyto piny nikdy nebudí.
- **`gpio_get_all()`** přečte registr SIO GPIO_IN, tedy všechny piny ve stejném okamžiku.
- **Neblokující konzole:** `getchar_timeout_us(0)` se vrátí hned, takže smyčka mezitím bliká LED a hlídá piny.
  LED nepoužívá `sleep_ms()`, ale porovnává čas (`time_reached()`).

- **Přerušení GPIO** (`count`): hardware si hranu na pinu zapamatuje, takže se neztratí ani pulz /RES 6 µs
  nebo strobe /IOW 0,6 µs. `watch` je naopak jen dotazování ve smyčce a krátké pulzy nevidí.
  - SDK má pro všechny GPIO jednu obsluhu (callback) na jádro, dostane číslo pinu a druh události.
  - Obsluha musí být krátká, běží při každé hraně.

## Test zkratů (`padtest`)

1. Všechny piny GP0–GP22 dostanou interní pull-up (asi 50k). Mimo SAPI musí všechny číst 1. Pin, který čte 0,
   je zkratovaný na GND.
2. Postupně se každý pin aktivně stáhne do L (výstup, 2 mA):
   - pin sám musí číst 0, jinak je zkratovaný na 3,3 V nebo 5 V;
   - ostatní piny musí zůstat 1. Pin, který spadne do 0 spolu s ním, je s ním zkratovaný.
3. Test vidí i za RN1 až na konektor FRB: 100 Ω proti 50k nic neznamená.

**Pull-down se nepoužívá**: Pico na první desce má RP2350 A2 a erratum E9 dělá interní pull-down nespolehlivým.

Plovoucí piny (karta mimo SAPI) čtou v `pins` náhodně, na A2 kvůli E9 spíš 1. To je v pořádku.
