# Krok 7: microSD přes SPI1 a FatFs

Konzole na USB (COM14):

| Příkaz | Co dělá |
|---|---|
| `sd` | inicializuje kartu, vypíše výrobce, velikost a souborový systém, připojí ho |
| `ls [dir]` | výpis adresáře |
| `sdtest [kb]` | zapíše `DPI_TEST.BIN` (výchozí 256 KB), přečte zpět, porovná, změří rychlost |
| `cat <file>` | začátek textového souboru |
| `pins` | signály sběrnice (piny sběrnice jsou v tomto kroku jen pasivní vstupy) |

## Co je tu nového

- **Externí knihovna jako git submodul:** `lib/no-OS-FatFS` (Carl Kugler, Apache-2.0), stejná verze jako
  v MZPico-firmware. Po klonování repa: `git submodule update --init`.
  - `CMakeLists.txt` ji přidá přes `add_subdirectory(../lib/no-OS-FatFS/src …)` a linkuje knihovnu
    `no-OS-FatFS-SD-SDIO-SPI-RPi-Pico`.
- **`hw_config.c`:** knihovna se ptá aplikace, jaký má hardware (SPI1, piny GP26–28, bez CS, 25 MHz).
  Převzato z MZPico. Opravená drobnost: `num <= count` místo `num < count` v `sd_get_by_num`.
- **Pořadí volání:** nejdřív `sd_init_driver()` (nastaví SPI a ukazatele na funkce karty), pak `card->init()`
  nebo `f_mount()`. Opačně skok na adresu 0 → HardFault → lockup.
- **FatFs:** `f_mount`, `f_getfree`, `f_opendir`/`f_readdir`, `f_open`/`f_write`/`f_read`/`f_close`. Výchozí
  `ffconf.h` knihovny: dlouhá jména (LFN), exFAT, svazky `0:`–`3:`.

## Výsledky (2026-10-15)

- Karta funguje i s **CS natrvalo na GND**. SanDisk 32 GB, FAT32, `sdtest` PASSED, zápis asi 2,1 MB/s,
  čtení asi 1,9 MB/s.
