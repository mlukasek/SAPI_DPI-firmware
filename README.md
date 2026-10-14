# SAPI_DPI-firmware

Firmware pro karty **DPI-1** a **DPI-1L** počítače SAPI-1, obě s Raspberry Pi Pico 2 W (RP2350).

- Hardware DPI-1L: [SAPI_DPI-1L](../SAPI_DPI-1L). Mapa GPIO a pravidla pro firmware jsou v `docs/navrh.md`.
- Hardware DPI-1: [SAPI_DPI-1](../SAPI_DPI-1).

Firmware vzniká od nuly po malých krocích, zároveň jako výuka vývoje pro Pico. Každý krok je samostatný projekt
v podsložce `NN_nazev/` a má vlastní README s výkladem.

## Nástroje

- VS Code a rozšíření **Raspberry Pi Pico** (`raspberry-pi.raspberry-pi-pico`). Rozšíření samo nainstaluje
  do `~/.pico-sdk` Pico SDK, ARM GCC, CMake, Ninja, picotool a OpenOCD.
- Projekt se ve VS Code otevírá jako složka kroku, např. `01_hello`. Rozšíření pozná CMakeLists s blokem
  „DO NOT EDIT … Pico VS Code Extension“ a nabídne Compile a Run.
- Překlad z příkazové řádky (Git Bash, ve složce kroku):

  ```sh
  P=~/.pico-sdk
  export PATH="$P/cmake/v4.3.4/bin:$P/ninja/v1.13.2:$P/toolchain/15_2_Rel1/bin:$PATH"
  cmake -S . -B build -G Ninja
  cmake --build build
  ```

## Nahrání do Pico

- **UF2:** podržet BOOTSEL a připojit USB. Objeví se disk `RP2350`, na který se přetáhne `build/*.uf2`.
- **Více zařízení Raspberry Pi na USB** (PicoROM, Debug Probe): picotool pak hlásí „Command requires a single
  RP-series device to be targeted“. Úloha Run proto vybírá Pico podle sériového čísla (`--ser A2B45BF3FCC5DE2A`,
  jedinečné ID desky, které vypíše `01_hello`). Po výměně Pico je potřeba ho v `.vscode/tasks.json` změnit.
  Volby výběru zařízení musí být až za jménem souboru: `picotool load -x x.elf --ser … -f`.
- **picotool:** `picotool load -f -x build/hello.uf2`. Volba `-f` restartuje běžící Pico do BOOTSEL (funguje, když
  firmware má USB stdio), `-x` po nahrání program spustí.
- **Debug Probe (SWD):** ve VS Code „Run“ nebo F5, přes OpenOCD a Cortex-Debug. UART z Debug Probe na DPI-1L použít
  nejde, protože GP0/GP1 jsou datová sběrnice D0/D1. Konzole proto běží vždy přes USB (virtuální COM port Pico).

## Kroky (fáze 1: oživení DPI-1L)

| Krok | Obsah | Stav |
|---|---|---|
| 01_hello | LED (přes CYW43), `printf` přes USB (COM14), informace o čipu | běží na DPI-1L |
| 02_pins | piny sběrnice jako vstupy, konzole, test zkratů, přerušení GPIO, reset přes /RTL | ověřeno v SAPI |
| 03_sniffer | první PIO: odposlech I/O cyklů, test všech vstupů s testovací ROM | přeloženo |
| 04_port_in | první emulovaný port (čtení), RDY, /RTL, /HOLD+/HLDA, /INT0+/INTA | |
| 05_sd | microSD přes SPI1 + FatFS | |

## Poznámky

- **Import projektu do rozšíření Pico padá na češtině v `CMakeLists.txt`** („Could not import new project“).
  Generátor `pico_project.py` z rozšíření 0.23.0 čte soubor v kódování Windows cp1252, ne v UTF-8. Kód včetně
  komentářů píšeme anglicky, takže se to už nemá stát. Kdyby přece, možnosti:
  - nastavit proměnnou prostředí uživatele `PYTHONUTF8=1` a restartovat VS Code;
  - nebo `.vscode/` zkopírovat z hotového kroku a v bloku „DO NOT EDIT“ v `CMakeLists.txt` nastavit stejné verze.
    Takhle vznikl krok `01_hello` (SDK 2.3.1, toolchain 15_2_Rel1, picotool 2.3.1).
  - Pozor: generátoru se cesty k `ninja` a `cmake` předávají **bez** `.exe`, na Windows si ho přidá sám
    (jinak vznikne `ninja.exe.exe` a Compile selže).
- **Ladění (F5) s GDB z toolchainu 15_2_Rel1 padá** na „Could not start gdb, no response from gdb“. Tento GDB
  občas odpoví na první příkaz až po 3–10 s (změřeno 2026-10-14), Cortex-Debug čeká jen 5 s. GDB z 14_2_Rel1
  odpovídá do 20 ms, proto má `launch.json` natvrdo `gdbPath` na 14_2_Rel1 (s programem přeloženým GCC 15 funguje).
- `.vscode/` je v gitu: cesty v něm jsou přes `${userHome}`, takže funguje na každém počítači s `~/.pico-sdk`.

- LED na Pico 2 W není na GPIO RP2350, ale na pinu WL_GPIO0 Wi-Fi čipu CYW43. Proto `pico_cyw43_arch_none`
  a `cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, …)`. GP23–25 a GP29 jsou na Pico W obsazené rozhraním CYW43.
