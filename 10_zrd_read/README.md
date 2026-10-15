# Krok 10: záloha ZRD-1V (bus master) na microSD a do PC

JP1/JP2 v BM, JP3 na ARB-1C v AEN. Konzole na USB (COM14):

| Příkaz | Co dělá |
|---|---|
| `zrdstate` | co Pico ví o registrech RAM disku (poslední zápisy Z80, počet přístupů na 60h) |
| `zrdread <addr> [len]` | výpis RAM disku (hex, nejvýš 1000h bajtů) |
| `zrdbackup [kb]` | celé 4 MB na SD do `ZRMD/ZRDnnn.BIN`, úseky kb KB (výchozí 4) |
| `zrdcmp <file> [kb]` | porovná RAM disk s obrazem 4 MB na SD |
| `zrddump <addr> <len>` | hex řádky pro `tools/zrd.py` na PC |
| `sd`, `ls [dir]`, `pins`, `stats`, `rtl` | jako dříve |

Na PC: `python tools/zrd.py dump zaloha.bin` (COM14 nesmí mít otevřený Tera Term), `python tools/zrd.py compare a.bin b.bin`.

## Co je tu nového

- **Sniffer s jedním automatem** (`common/io_cycle.pio`): hlídá oba strobe, takže čtení a zápisy jdou do jedné
  FIFO ve správném pořadí. Dva automaty v kroku 3 pořadí mezi čtením a zápisem ztrácely.
- **Sniffer v režimu přerušení** (`sniffer_start_irq`): každý cyklus Z80 předá obsluze přerušení PIO. Nic se
  neztratí, ani když hlavní smyčka zapisuje na SD nebo do USB.
- **`common/zrd.c`:**
  - `zrd_track()` sleduje Z80;
  - `zrd_read()` čte po stránkách 256 B (nízký bajt 61h se inkrementuje jen uvnitř stránky) v jedné relaci
    bus mastera;
  - po relaci vrátí 63h (včetně MAP1/MAP2 RAM-1V), 62h a 61h (+ počet přístupů na 60h) a vlastní cykly smaže
    z FIFO snifferu, aby je tracker neviděl;
  - čte jen tehdy, když Z80 na RAM disk aspoň 20 ms nesáhl.
- **Doporučení:** po startu Pico dát `rtl`, aby Pico vidělo, jak si CP/M při bootu nastaví 61h–63h.

## Výsledky (2026-10-15)

- Záloha 4 MB za 8,6 s, druhé čtení bez rozdílu, CRC32 přes SD i USB stejné.
- Obsah se shoduje bajt po bajtu s `SAPIemu/media/zrmd-1/ba-ramdisk.bin` (demo Bad Apple).
