# Krok 12 (vedlejší): Wi-Fi Pico 2 W

Konzole na USB (COM14):

| Příkaz | Co dělá |
|---|---|
| `scan` | přístupové body v dosahu (SSID, kanál, RSSI) |
| `wifi <ssid>` | připojení WPA2, **heslo se zadá na výzvu a zobrazí se jako hvězdičky** |
| `status` | stav spojení, IP adresa, maska, brána, RSSI |
| `dns <name>` | překlad jména (ověří DNS a cestu do internetu) |
| `off` | odpojení |

## Co je tu nového

- Wi-Fi čip CYW43 se síťovým stackem lwIP (`pico_cyw43_arch_lwip_threadsafe_background`). lwIP běží na pozadí
  v přerušení, volání lwIP z programu se obalí `cyw43_arch_lwip_begin()` a `cyw43_arch_lwip_end()`.
- `lwipopts.h` (konfigurace lwIP) je ze šablon rozšíření Pico pro VS Code.
- **Heslo:** nikdy ve zdrojáku, v repu, ve flash ani ve výpisu. Zadává se za běhu v terminálu, použije se jednou
  a hned se v RAM přepíše nulami. Pro automatické připojení bude v `DPI.INI` na microSD (plán), autor ho má
  v `E:\SAPI_GIT\secret.ini` mimo repa.

## Výsledky (2026-10-15)

- Síť autora DomaciSit vidět s RSSI −51 dBm, připojení funguje.
