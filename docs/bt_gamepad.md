# Joystick z Bluetooth gamepadu: rozbor proveditelnosti (2026-10-22)

Bod `docs/plan.md` 12.8 (README, Plány; `docs/plan_faze2.md`). Jen rozbor, kód se neměnil. Fakta z kódu firmwaru
(`firmware/CMakeLists.txt`, `common/CMakeLists.txt`, `common/devio.h`, `common/cards.c`, `firmware/benchtest.c`),
z popisu karet v SAPIemu (`docs/desky/MPH-1V.md`, `JPR-1S.md`), z pico-sdk 2.3.1 na tomto PC
(`~/.pico-sdk/sdk/2.3.1`) a z webu. **Nejistá fakta jsou označená (?).**

## Doporučení napřed

1. **Firmware DPI teď nedělat, odložit.** Hlavní použití (Prince of Persia s gamepadem) DPI obsloužit nemůže.
   PoP čte joystick na **54h** (`SAPI-Prince-of-Persia/sapi/kbd.asm`, `JOYPORT equ 054h`) a k tomu potřebuje
   fyzickou MPH-1V kvůli zvuku YM3812. Fyzická karta pak na 54h odpovídá sama a DPI tam budit sběrnici nesmí.
2. **Pro hraní s gamepadem je lepší samostatný převodník Bluetooth → DB9 do K4 na MPH-1V.** Například
   Unijoysticle 2 (ESP32 + Bluepad32, pro Amigu nebo Atari) nebo vlastní destička: Pico W + Bluepad32 + 74LS07
   (otevřený kolektor, DIL). Na DPI to nemá žádný vliv, funguje to s každým programem a s fyzickou MPH-1V v rámu.
   Ověřit (?): napájení z K4 kolík 7 (+5 V přes polyswitch BK60-030) a tlačítko 2 na kolíku 9.
3. **Variantu v DPI dělat až tehdy, když bude jasný program, který ji využije.** Napřed jen krok 0 (překlad
   a změření paměti), další kroky podle výsledku.

## 1. Kam by hodnota joysticku šla

| Cíl | Port | Jde to? |
|---|---|---|
| **Registr JOY emulované MPH-1V** | báze + 4, výchozí **54h** (čtení JOY, zápis IEN) | Technicky snadné, ale jen když fyzická MPH-1V **není** v rámu |
| **Vstup joysticku JPR-1S** | P1-IN D5–D0, paměť **2800h**, dekóduje se na desce CPU, signály jdou z K2 (klávesnice ANK-1M2) | **Ne.** Sběrnicí se to nedá, DPI by musela budit vodiče K2. Martin má v rámu JPR-1V, ne JPR-1S |
| **Vlastní port DPI** (bajt ve stejném formátu jako JOY) | volný port v okně DPI B0–BFh (Repository API B0h/B1h), číslo v `DPI.INI` | Ano, bez kolize. Programy ho ale musí znát (PoP: volba portu joysticku) |

Formát JOY (`MPH-1V.md`): D7 = 1, D6 = 1, D5 FR, D4 FL, D3 vlevo, D2 vpravo, D1 nahoru, D0 dolů, vše aktivní
v 0. Mapování gamepadu stejné jako v SAPIemu: kříž nebo levá páčka (s mrtvou zónou), A/X = FL, B/Y = FR.

**Emulace čtení portu** (`common/devio.h`): `devio_map(0x54, 0x54, joy_read, NULL, 0)`. `joy_read` běží na jádru 1
a jen vrátí bajt, který jádro 0 zapsalo z Bluetooth (zápis jednoho bajtu je atomický, zámek není potřeba).
Odpověď stojí na DPI-1 stejně jako jiné naše `IN` (rychlá cesta, asi 1 µs). Na smyčku jádra 1 to nesahá.

**Kolize s fyzickou MPH-1V:** `[bench] ports=MPH-1V:50-57` zakáže emulované kartě port 54h
(`cards.c`: „OFF the bus: a port collides“). Tak to má zůstat. Dvě karty, které budí D0–D7 současně, se
přetahují o sběrnici (74LS244 na MPH-1V proti budičům DPI). Cizí `IN 54h` DPI jen odposlouchává. **Do odpovědi
cizí karty se zasahovat nedá.** Emulovaná MPH-1V jen s JOY bez zvuku (a bez 82C54 a přerušení) má malou cenu:
programy pro MPH-1V chtějí hlavně zvuk.

**Hardware DPI:** volné GPIO není (Pico 2 W 26 GPIO, všechna obsazená, `docs/navrh.md`), takže výstup do K4
z DPI by chtěl změnu desky. Pro rev 1.1 to nedoporučuji, vnější převodník je jednodušší.

## 2. BTstack v pico-sdk

- pico-sdk 2.3.1 má BTstack (řada 1.8). Knihovny `pico_btstack_cyw43` (přenos HCI přes CYW43),
  `pico_btstack_classic` (obsahuje `src/classic/hid_host.c`), `pico_btstack_ble` (`hids_host.c`, HOGP host,
  ve verzi 1.8 přejmenovaný z `hids_client.c`), `pico_btstack_flash_bank` (klíče ve flash).
- Ukázky v BTstacku: `hid_host_demo.c` (Classic), `hog_host_demo.c` a `hog_boot_host_demo.c` (BLE). pico-examples
  je překládá jako `picow_bt_example_*` ve variantách poll, background a FreeRTOS (?, podle mé znalosti; ověřit).
- **Který gamepad** (Bluepad32 FAQ): Xbox Wireless s firmwarem v3.x a v4.x je Classic, **od v5.x BLE**. Aktualizovaný
  ovladač Xbox Series/One je dnes skoro jistě BLE. DualShock 4, DualSense, Switch Pro a většina 8BitDo jsou
  Classic. CYW43439 umí obojí, takže Pico W pokryje všechny (Bluepad32 je podporuje na Pico W i Pico 2 W od verze
  4.2.0). Pro začátek doporučuji **8BitDo nebo DS4 (Classic)**, Xbox s BLE jako druhý krok.
- **Párování Classic:** inquiry → gamepad v režimu párování → `hid_host_connect` → SSP „Just Works“ (gamepad nemá
  displej) → link key do TLV. Při dalším zapnutí se **připojí gamepad sám**, DPI musí mít zapnutý page scan.
- **Párování BLE (Xbox v5):** scan reklam se službou HID 0x1812 → spojení → SM s bondingem (LE Secure Connections)
  → objevení GATT HIDS → notifikace vstupních reportů. Klíče jdou do `le_device_db_tlv`. Při dalším zapnutí
  gamepad vysílá reklamu a DPI ji musí zachytit (scan s malým poměrem nebo auto-connect podle whitelistu).
- **Report Xboxu BLE:** páčky 16bitové, spouště 10bitové, kříž jako hat, tlačítka (?). Obecný parser
  `btstack_hid_parser` podle HID deskriptoru stačí na osy X/Y, hat a tlačítka. Zvláštnosti jednotlivých gamepadů
  (DS4 a Switch potřebují inicializaci pro plné reporty) řeší Bluepad32 (Apache 2.0). Pro JOY stačí základní
  report. Bluepad32 na Pico W ale používá `pico_cyw43_arch_none` a vlastní běh smyčky BTstacku. Začlenění vedle
  lwIP a hlavní smyčky DPI je nejisté (?), doporučuji napřed čistý BTstack.
- **Klíče ve flash nepoužít.** `pico_btstack_flash_bank` zapisuje přes `flash_safe_execute` (multicore lockout,
  timeout `UINT32_MAX`). To by zastavilo jádro 1 na dobu mazání sektoru (desítky až stovky ms): Z80 ve WAIT,
  okno a emulace RAM-1V by spadly. Firmware dnes do flash nezapisuje vůbec. Místo toho vlastní `btstack_tlv_t`
  v RAM se souborem na SD (`/DPI/BT.TLV`, podle vzoru `btstack_tlv_posix`), zápis jen z hlavní smyčky
  (callback TLV běží v kontextu async, kde FatFs být nesmí). Pro první kroky stačí TLV jen v RAM a párovat znovu.
- Licence: BTstack má pro čipy Raspberry Pi licenci od Raspberry Pi (`pico_btstack/LICENSE.RP`). Pro tento projekt
  bez omezení (?, přečíst při začátku).

## 3. Odhad paměti (odhad, změřit)

| | Flash | RAM (statická) |
|---|---:|---:|
| firmware CYW43 s BT (`wb43439A0…combined`: 231 077 B proti 224 190 B) | +7 KB | – |
| patch BT `cyw43_btfw_43439` | +7 KB | – (stáhne se do čipu) |
| BTstack: HCI, L2CAP, SDP, HID host, GAP/SM, ATT/GATT client, HIDS host | **80–200 KB** | **15–40 KB** |
| vlastní kód (mapování, TLV, příkazy, web) | 5–10 KB | 1–3 KB |

- Zdroje čísel: arduino-pico uvádí pro Bluetooth „asi 80 KB flash a 20 KB RAM“ (jiná konfigurace). Classic
  i BLE a HID host vyjdou spíš nahoru. Velikost firmwaru CYW43 je z hlaviček v SDK.
- **Flash:** dnes 667 KB ze 4 MB, volno 3,3 MB. Bez problému.
- **RAM:** statická data 289 KB, halda 34 KB, pool 47 stránek (DPI-1, `mem`). BTstack 20–40 KB vezme **5–10 stránek
  cache RAM disku** (47 → 37–42). Rezerva linkeru (128 KB nad statickými daty) zůstane splněná, `POOL_CACHE_MIN`
  také. S emulací RAM-1V (64 KB) zbude cache kolem 100 KB.
- BTstack bez `HAVE_MALLOC`, všechny `MAX_NR_*` pevně (1 HCI spojení, 1 HID). Halda 32 KB tak zůstane jen pro
  FatFs (priorita „bezpečná halda“).
- **Zásobník jádra 0 má jen 6 KB** (`common/stackmon.h`). Obsluhy BTstacku běží v kontextu async CYW43 (s
  `threadsafe_background` v přerušení s nízkou prioritou) na stejném zásobníku. Hloubku (parser HID, SM) změřit
  přes `stackmon`.
- **Jak měřit:** přeložit dvakrát (s BT a bez BT, stejný commit) a porovnat
  `python tools/memmap.py --modules` a `arm-none-eabi-size dpi.elf` (`.text`, `.data`, `.bss`), na DPI `mem`
  (počet stránek poolu) a nejvyšší bod haldy.

## 4. Souběh Wi-Fi a Bluetooth v CYW43439

- Jedno rádio 2,4 GHz a jedna anténa. Wi-Fi a BT se střídají v čase (koexistence ve firmwaru čipu). HCI i Wi-Fi jde
  po stejném gSPI (PIO, dnes dělič 3). Raspberry Pi souběh podporuje. **Změřený pokles propustnosti Wi-Fi jsem
  nenašel (?).** Čekám: spojený gamepad (BLE interval obvykle 7,5–15 ms, Classic sniff) bere málo; **inquiry,
  scan a page scan** berou rádio hodně. Proto hledat jen na povel (`bt pair`, 30 s) a v klidu scan s malým poměrem.
- pico-sdk: `pico_btstack_cyw43` + `pico_btstack_ble` + `pico_btstack_classic` vedle dnešního
  `pico_cyw43_arch_lwip_threadsafe_background` jde (BTstack má běh smyčky nad `async_context`,
  `btstack_run_loop_async_context.c`). Funkce BTstacku z hlavní smyčky volat jen v kontextu async (stejně jako
  lwIP pod `cyw43_arch_lwip_begin`).
- **Latence:** report gamepadu za 7,5–15 ms (BLE) nebo asi 10 ms (Classic) (?), k tomu obsluha CYW43 v řádu ms.
  Celkem asi 10–25 ms. Hry čtou joystick jednou za snímek nebo za několik přerušení (PoP), to stačí. Při stahování
  z webu se latence může zhoršit (sdílené rádio), změřit.

## 5. Rizika pro hotové funkce

| Riziko | Dopad | Opatření |
|---|---|---|
| Jádro 1 (smyčka sběrnice) | žádný, když se nic nemění | BTstack jen na jádru 0. Žádný zápis do flash. Jádro 1 jen čte bajt JOY |
| Web, telnet, MCP: propustnost Wi-Fi | pokles hlavně při scanu | hledat jen na povel. Změřit stahování RAM disku v HEXu (dnes 11 s / 4 MB), telnet XMODEM (noční test linek) |
| Kontext async déle obsazený | lwIP odpovídá později (párování LE SC: ECDH může být v softwaru, desítky až stovky ms (?)) | párování jen na povel. Změřit `bus loop` (mezery jádra 0) |
| Přerušení časovače PMD32-SD (20 µs) | časovač má vyšší prioritu než práce async, takže by zůstal v pořádku (?, ověřit priority IRQ) | ověřit `DIR D:` ve smyčce a noční test se zapnutým BT |
| Zásobník jádra 0 (6 KB) | přetečení = pád | `stackmon` po párování a hodině hraní |
| RAM disk | menší cache (o 5–10 stránek), víc čtení ze SD | změřit PoP z emulované ZRD-1V (počet chybějících bloků) |
| Start DPI | BT firmware se nahrává do čipu, start o něco delší (?) | změřit čas do Wi-Fi a WAIT po zapnutí (studený start, ECMON menu) |
| DPI-1L | stejný firmware, stejné dopady | `[bt] enable=0` jako výchozí, BT jen když ho Martin zapne |

## 6. Postup po malých krocích (kdyby se dělalo)

0. **Jen překlad a měření** (bez změny chování): přidat knihovny BT a `btstack_config.h`, BT neinicializovat.
   Porovnat flash a RAM (bod 3), na DPI `mem`. **Rozhodnutí, jestli pokračovat.**
1. **BT zapnutý, nic nehledá** (`[bt] enable=1`): `hci_power_on`, v konzoli `bt` (stav, adresa). Ověřit regresi:
   stahování HEX, telnet, `bus loop`, PMD32-SD, studený start, noc s testem linek.
2. **`bt scan`** (inquiry a scan BLE na 10 s, výpis zařízení). Při tom měřit stahování z webu.
3. **Classic HID host** (8BitDo nebo DS4): `bt pair`, reporty v konzoli (`bt show`: osy, tlačítka, bajt JOY).
4. **BLE HOGP host** (Xbox s firmwarem v5): totéž. Ověřit, že se gamepad po vypnutí a zapnutí připojí sám.
5. **TLV na SD** (`/DPI/BT.TLV`): gamepad se připojí i po `dpi restart` a po vypnutí DPI. Zapisuje jen hlavní smyčka.
6. **Bajt JOY na webu a v MCP** (stav gamepadu, baterie), mapování v `DPI.INI`.
7. **Port pro Z80:** podle rozhodnutí buď emulovaná JOY na 54h (jen bez fyzické MPH-1V; `[bench]` to hlídá),
   nebo vlastní port DPI v okně B0–BFh. Ověřit `IN` z programu v Z80 ve smyčce (MPH-test, joystick) a MCP
   `port_in`. Latenci změřit záznamem času reportu a změny bajtu, případně zpomaleným videem obrazovky.
8. **Hra:** PoP s volbou portu joysticku (změna hry), nebo jiný program. Noc s PoP a BT spojeným.

## Zdroje

- Bluepad32 FAQ a platforma Pico W: https://bluepad32.readthedocs.io/en/latest/FAQ/ ,
  https://bluepad32.readthedocs.io/en/latest/plat_picow , `examples/pico_w/CMakeLists.txt` (cyw43_arch_none).
- arduino-pico Bluetooth (80 KB flash, 20 KB RAM): https://arduino-pico.readthedocs.io/en/stable/bluetooth.html
- Raspberry Pi, Bluetooth pro Pico W: https://www.raspberrypi.com/news/new-functionality-bluetooth-for-pico-w/
- BLE a Wi-Fi s FreeRTOS na Pico W (nastavení CMake): https://mcuoneclipse.com/2023/03/19/ble-with-wifi-and-freertos-on-raspberry-pi-pico-w/
- pico-sdk 2.3.1 lokálně: `lib/cyw43-driver/firmware/` (velikosti firmwaru), `src/rp2_common/pico_btstack/`
  (`CMakeLists.txt`, `btstack_flash_bank.c` → `flash_safe_execute`), `lib/btstack/example/`.
