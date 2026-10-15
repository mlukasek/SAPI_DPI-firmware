# Testovací ROM pro Z80

Malé programy, které se místo ECMONu nahrají do ROM na JPR-1V přes [PicoROM](https://github.com/wickerwaka/PicoROM)
(`tools/rom.py <soubor.bin>`, zpět `tools/rom.py ecmon`). Nepotřebují RAM ani CP/M, takže ověří sběrnici i na
nové desce. Překlad: [pasmo](https://pasmo.speccy.org/) 0.5.3, `pasmo x.asm x.bin`. Pravidla a pasti jsou
v [docs/pracoviste.md](../docs/pracoviste.md).

| ROM | Co dělá | Protistrana v DPI |
|---|---|---|
| `repotest.asm` | tabulka příkazů Repository API na B0h/B1h, výsledky zapisuje na BFh | aktuální firmware: `log` (co přišlo na BFh), `fixture` vytvoří `/DPITEST` |
| `setopt3.asm` | nastaví volbu ECMONu na 3 (CP/M z RAM disku) a zastaví | žádná |
| `iotest.asm` | zapisuje všechny vzorky na testovací porty | krok `03_sniffer` (`iotest`) |
| `porttest.asm` | čte B0h a ozvěnu zapisuje na B1h | krok `04_port_in` (`porttest`) |
| `inttest.asm` | přerušení IM 1, počítá je a hlásí na B1h | krok `08_int` (`inttest`, JP1/JP2 v INT) |

Protějšky posledních tří jsou ve vývojových krocích (git tag `kroky-01-21`). Hodí se na oživení nové desky DPI-1L.
