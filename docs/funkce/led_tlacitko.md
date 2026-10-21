# LED D3 a tlačítko SW2 na DPI-1, zprávy na obrazovce SAPI

Od 2026-10-21, **ověřené 21. 10. večer** (Martin: krátký i dlouhý stisk, LED; skript: `bus btn short`, zpráva na
AND-1V a v logu, po 10 s pryč).

## LED D3 (`[bus] led`)

Zelená LED na panelu DPI-1, ovládaná přes latch U9 (bit LED). Žlutá D4 je 3V3 a svítí vždy.

| `led=` | LED |
|---|---|
| `status` (výchozí) | svítí = Wi-Fi připojená; pomalu bliká (1 s / 1 s) = Wi-Fi se připojuje nebo síť není; rychle bliká (4× za s) = problém: chyba v `DPI.INI` (`config_problems`), chyba nebo výpadek SD karty od startu |
| `wifi` | svítí s připojenou Wi-Fi |
| `sapi` | svítí, když SAPI běží |
| `off` | zhasnutá |

- `bus led on|off` v konzoli ji přebije, `bus led auto` vrátí řízení podle `DPI.INI`.
- Do latche se zapisuje jen při změně. Každý zápis zastaví Z80 asi na 1 µs (`dpi1_latch_write` si půjčí PB).
- LED potřebuje +5 V ze sběrnice, se SAPI vypnutým nesvítí.
- Web ji kreslí na panelu DPI-1 podle `"led"` ve `/api/v1/status`.

## Tlačítko SW2 (BTN)

- **Čtení:** stavový registr U6 (bit 5 ~BTN) čte monitor sběrnice každou 1 ms tak jako tak.
  `dpi1_status_recent()` vrací jeho poslední hodnotu, tlačítko tedy nepřidá žádné čtení sběrnice a Z80 kvůli
  němu nečeká. Hlídá se každých 20 ms (`button_poll`). Bez napájení SAPI monitor U6 nečte, tlačítko pak nefunguje.
- **Krátký stisk** (60 ms až 2 s): zpráva s IP adresou, jménem v síti a SSID, např.
  `DPI 192.168.1.173  http://dpi1.local/  Wi-Fi …`, bez Wi-Fi „Wi-Fi not connected“.
- **Dlouhý stisk** (2 s, provede se ještě při držení): SD karta do PC jako USB disk (`sd pc`), další dlouhý stisk
  ji vrátí SAPI (`sd sapi`). Zpráva řekne, jak to dopadlo (žádné PC na USB, Windows ještě zapisuje).
- Reset SAPI tlačítko nedělá, na to je tlačítko na SAPI (Martin, 2026-10-21).
- Vyzkoušet bez tlačítka: `bus btn short|long` (expert).

## Zprávy (`firmware/notice.c`)

- `notice_show(text, ms)`: vždy do konzole a `LOG.TXT` („message: …“). Na obrazovku SAPI jde zpráva, jen když je
  v rámu zobrazovací karta, kterou DPI umí zapsat (`[bench]`), a SAPI běží. Po `ms` (tlačítko: 10 s) se původní
  řádek vrátí.
- Teď jen **AND-1V**: horní řádek (F800h) jako `bus say`, pruh s textem do 58 znaků. Další karta (CGA-1V, pozdější
  grafická karta) dostane položku v `displays[]`: funkci, která ukáže řádek textu a vrátí ho (text NULL).
- DPI-1L nemá bus master do paměti: jen konzole a log.
