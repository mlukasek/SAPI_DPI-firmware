# Krok 12 (vedlejší): Wi-Fi Pico 2 W

Konzole na USB (COM14):

| Příkaz | Co dělá |
|---|---|
| `scan` | přístupové body v dosahu (SSID, kanál, RSSI) |
| `wifi <ssid>` | připojení WPA2, **heslo se zadá na výzvu a zobrazí se jako hvězdičky** |
| `status` | stav spojení, IP adresa, maska, brána, RSSI |
| `dns <name>` | překlad jména (ověří DNS a cestu do internetu) |
| `off` | odpojení |
| `auto` | připojení podle `DPI.INI` na SD (proběhne i samo při startu) |
| `inicheck` | délka a druhy znaků hesla z `DPI.INI`, **ne obsah** |
| `fput`/`fdata`/`fclose` | zápis souboru na SD z PC (`tools/sdput.py`), obsah se nikdy nevypisuje |
| `ls [dir]` | adresář SD karty |

## Co je tu nového

- Wi-Fi čip CYW43 se síťovým stackem lwIP (`pico_cyw43_arch_lwip_threadsafe_background`). lwIP běží na pozadí
  v přerušení, volání lwIP z programu se obalí `cyw43_arch_lwip_begin()` a `cyw43_arch_lwip_end()`.
- `lwipopts.h` (konfigurace lwIP) je ze šablon rozšíření Pico pro VS Code.
- **Heslo:** nikdy ve zdrojáku, v repu, ve flash ani ve výpisu. Buď se zadá za běhu v terminálu (hvězdičky),
  nebo je v `DPI.INI` na microSD:
  ```
  [wifi]
  ssid=...
  password=...
  ```
  Autor ho má v `E:\SAPI_GIT\secret.ini` mimo repa a na SD ho kopíruje
  `python tools/sdput.py E:\SAPI_GIT\secret.ini DPI.INI` (obsah se nikde nezobrazí).
- Po použití se heslo v RAM přepíše nulami. Ovladač CYW43 si ho při `cyw43_wifi_join` hned zkopíruje.
- **Opakování připojení:** po tvrdém restartu Pico první pokus vždy skončí „wrong password“ (přístupový bod nejspíš
  drží staré spojení), proto se při neúspěchu zkusí znovu za 2 s, nejvýš 3×. Připojení trvá asi 17 s od startu.

## Výsledky (2026-10-15)

- Síť autora DomaciSit vidět s RSSI −51 dBm, připojení funguje ručně i automaticky z `DPI.INI`
  (IP 192.168.1.184), DNS funguje.
