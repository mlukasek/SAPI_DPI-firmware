# SAPI_DPI-firmware

Firmware pro karty **DPI-1** a **DPI-1L** počítače SAPI-1, obě s Raspberry Pi Pico 2 W (RP2350).

- Hardware DPI-1L: [SAPI_DPI-1L](../SAPI_DPI-1L). Mapa GPIO a pravidla pro firmware jsou v `docs/navrh.md`.
- Hardware DPI-1: [SAPI_DPI-1](../SAPI_DPI-1).

Firmware vzniká od nuly po malých krocích, zároveň jako výuka vývoje pro Pico. Každý krok je samostatný projekt
v podsložce `NN_nazev/` a má vlastní README s výkladem.

## Nástroje

- VS Code a rozšíření **Raspberry Pi Pico** (`raspberry-pi.raspberry-pi-pico`). Rozšíření samo nainstaluje
  do `~/.pico-sdk` Pico SDK 2.2.0, ARM GCC 14_2_Rel1, CMake, Ninja, picotool a OpenOCD.
- Projekt se ve VS Code otevírá jako složka kroku, např. `01_hello`. Rozšíření pozná CMakeLists s blokem
  „DO NOT EDIT … Pico VS Code Extension“ a nabídne Compile a Run.
- Překlad z příkazové řádky (Git Bash, ve složce kroku):

  ```sh
  P=~/.pico-sdk
  export PATH="$P/cmake/v3.31.5/bin:$P/ninja/v1.12.1:$P/toolchain/14_2_Rel1/bin:$PATH"
  cmake -S . -B build -G Ninja
  cmake --build build
  ```

## Nahrání do Pico

- **UF2:** podržet BOOTSEL a připojit USB. Objeví se disk `RP2350`, na který se přetáhne `build/*.uf2`.
- **picotool:** `picotool load -f -x build/hello.uf2`. Volba `-f` restartuje běžící Pico do BOOTSEL (funguje, když
  firmware má USB stdio), `-x` po nahrání program spustí.
- **Debug Probe (SWD):** ve VS Code „Run“ nebo F5, přes OpenOCD a Cortex-Debug. UART z Debug Probe na DPI-1L použít
  nejde, protože GP0/GP1 jsou datová sběrnice D0/D1. Konzole proto běží vždy přes USB (virtuální COM port Pico).

## Kroky (fáze 1: oživení DPI-1L)

| Krok | Obsah | Stav |
|---|---|---|
| 01_hello | LED (přes CYW43) a `printf` přes USB | přeloženo |
| 02_pins | piny sběrnice jako vstupy, konzole, test zkratů mimo SAPI | |
| 03_sniffer | první PIO: odposlech I/O cyklů, test všech vstupů s testovací ROM | |
| 04_port_in | první emulovaný port (čtení), RDY, /RTL, /HOLD+/HLDA, /INT0+/INTA | |
| 05_sd | microSD přes SPI1 + FatFS | |

## Poznámky

- LED na Pico 2 W není na GPIO RP2350, ale na pinu WL_GPIO0 Wi-Fi čipu CYW43. Proto `pico_cyw43_arch_none`
  a `cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, …)`. GP23–25 a GP29 jsou na Pico W obsazené rozhraním CYW43.
