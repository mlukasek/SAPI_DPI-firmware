# Krok 8: přerušení /INT0 a /INTA

JP1/JP2 na DPI-1L v poloze INT (1–2). Konzole na USB (COM14):

| Příkaz | Co dělá |
|---|---|
| `int` | vyvolá jedno přerušení, vypíše čas /INT0 → /INTA a počet z obsluhy |
| `inttest [n]` | n přerušení (výchozí 1 000) s testovací ROM `z80/inttest.asm`, kontrola každého |
| `pins`, `stats`, `rtl` | jako v předchozích krocích |

## Jak to funguje

- **`int_line.c`:** Pico stáhne /INT0 (open-drain, Z80 /INT) a čeká na /INTA (= /IORQ + /M1 na JPR-1V).
  Jakmile /INTA spadne, /INT0 hned pustí.
  - Z80 má úrovňové přerušení: kdyby linka zůstala v L i po `EI; RET` v obsluze, stejný požadavek by se
    přijal znovu. Periferie Z80 proto drží /INT jen do potvrzení.
  - /INT0 sdílí i DSM-1V (open-collector, „drátový součet“).
- **`z80/inttest.asm`:** IM 1, obsluha na 0038h (RST 38h). Zásobník je v RAM (0BF00h), protože přerušení ukládá
  návratovou adresu. Obsluha zapíše počet přerušení na B1h a sniffer z kroku 3 ho přečte, takže je každé přerušení
  ověřené od začátku do konce.
- IM 2 (vektor od periferie během /INTA) zatím netestujeme. Podle rešerše ho žádná emulovaná karta nepotřebuje.

## Výsledky (2026-10-15)

- `inttest` PASSED (1 000 přerušení). /INT0 → /INTA 1,0–4,0 µs. Saleae: na každé přerušení 1× /IOW, 4× /MW, 4× /MR.
