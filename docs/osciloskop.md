# Osciloskop Siglent SDS2354X Plus a sonda s malou kapacitou (plán, 2026-10-25)

Účel: uvidět rušení na /CS A karty RAM-1V (IC10 pin 20, výstup Y0 dekodéru IC7 74LS138), které s podezřelým čipem
62256 vyvolá chyby v `RAMTEST L` ([mereni.md](mereni.md), 23.–25. 10.). Rušení je krátké (odhad 1–3 ns) a **každá
kapacita kolem 10 pF ho zamaskuje** (háček Saleae, běžná sonda 10×, 22 pF u IC10 i u IC7), proto je potřeba sonda
s kapacitou pod ~1 pF. Martin má osciloskop (zatím ve skladu) a objedná díly na sondu; až dorazí, měří se.
Rešerše 25. 10. (datasheet a manuál Siglent, Pico, Mouser; stránky Mouseru se nenačetly, čísla dílů jsou
z vyhledávačů, ceny a sklad starší snímky: před objednáním ověřit na mouser.cz).

## Osciloskop

- Datasheet: https://www.siglent.eu/_downloads/bf5eb27853edd6bac61f3d5662891af9 (str. 9–12), manuál str. 107,
  produkt https://www.siglent.eu/oscilloscopes/sds2000x-plus .
- Vstup 1 MΩ ‖ 17 pF nebo **vestavěných 50 Ω ±1 %** (po kanálech), na 50 Ω nejvýš 5 Vrms / ±10 V: vnější
  zakončení 50 Ω netřeba.
- 350 MHz, náběh 1 ns; 2 GSa/s jen při jednom kanálu z dvojice (CH1, případně CH1 + CH3).
- Spouštění **Runt** a **Pulse Width** od 2 ns (podmínka „≤ 10 ns“); spolehlivost na runt ~1 ns neověřená.
  Sběr záchytů: Sequence / History (až 90 000 snímků).
- Přibalená sonda SP2035A má 12 pF (maskuje). Aktivní sondy Siglent SAP1000 potřebují SAPBus, na SDS2000X Plus
  nejdou.
- **Dálkové ovládání:** LAN, SCPI přes TCP port 5025 (také VXI-11), Python socket nebo `pyvisa-py`. Claude může
  nastavit kanály a spouštění, čekat na záchyt, stáhnout průběh (`:WAVeform:DATA?`) a snímek obrazovky. Potřeba:
  osciloskop v síti a jeho IP adresa (Utility → I/O → LAN). Nejdřív `*IDN?`.

## Nejdřív zkouška zdarma

Bez kondenzátoru 22 pF dát mezi IC10 pin 20 a pin 14 jen odpor 1 kΩ (bez osciloskopu) a pustit
`RAMTEST L 1100 11FF`:
- chyby zůstanou: sonda se stejnosměrnou vazbou (varianta 1);
- chyby zmizí: maskuje je proud do sondy (v úrovni H asi 3,4 mA, výstup LS má zaručených jen 0,4 mA; rozbor, ne
  měření): sonda s 100 nF v sérii (varianta 2).

## Sonda: vlastní odporová (doporučeno, ~45 €)

Odpor 1 kΩ na hrotu a koax 50 Ω do vstupu 50 Ω: dělič 21:1, zátěž uzlu odhadem 0,3–0,6 pF.

| Mouser PN | Díl | Ks | Cena |
|---|---|---|---|
| 523-245101-01-24.00 (potvrzeno) | Amphenol RF 245101-01-24.00, kabel BNC–SMA, RG316, 61 cm (SMA konec ustřihnout) | 2 | ~20 € |
| 667-ERA-8AEB102V (neověřeno) | Panasonic ERA-8AEB102V, 1 kΩ, 1206 (náhrada: jakýkoli 1 kΩ 1 % 1206) | 3 | ~0,3 € |
| 667-ERA-8AEB202V (pravděpodobně) | Panasonic ERA-8AEB202V, 2 kΩ, 1206 (srovnání, dělič 41:1) | 2 | ~0,3 € |
| 603-MFR-25FBF52-1K (potvrzeno) | YAGEO MFR-25FBF52-1K, 1 kΩ vývodový (záloha) | 5 | ~0,10 € |
| libovolný | 100 nF X7R 0805 (jen varianta 2) | 3 | haléře |
| 710-74271140S (neověřeno) | Würth 74271140S, ferit na kabel (volitelně) | 1 | ~2 € |

Nekupovat: průchozí zakončení 50 Ω (Pomona 4119-50), klip DIP-28, sondy 10:1 (450–500 Ω), Keysight N2876A,
SAP1000. Hotová alternativa: **Pico TA275** (PicoConnect 912; 0,3 pF, 20:1, 960 Ω, ~619 € bez DPH; Mouser
146-TA275, dodání do ČR neověřené; Farnell 2691314), AC verze TA274 ~629 €.

### Stavba a zapojení

1. Ustřihnout SMA konec, 10 mm pláště pryč, stínění stočit, dielektrikum odstranit na 2 mm.
2. Odpor 1 kΩ připájet přímo na střední vodič, jeho druhý konec je hrot (varianta 2: mezi odpor a koax 100 nF).
3. Zem co nejkratší (pod 1 cm), **napřed na IC10 pin 14**, pak hrot na **pin 20**.
4. Ohmmetr: hrot proti středu BNC 1000 Ω, střed proti plášti rozpojeno.
5. Nulová zkouška: hrot také na pin 14; co se ukáže za běhu testu, je šum zemní smyčky.
6. Odraz v kabelu se vrátí asi po 6 ns; kabel jiné délky ho posune, skutečné rušení zůstane na místě.
7. Kontrola: se sondou musí `RAMTEST L` hlásit stejně chyb jako bez ní (jinak sonda maskuje).
8. Hrot nikdy na ±12 V sběrnice (proto odpor 1206, ne 0805); holý střed koaxu nikdy na signál.

### Nastavení osciloskopu

CH1, DC, 50 Ω, plné pásmo, útlum sondy 21 (s 2 kΩ 41), 0,5 V/div, 2–5 ns/div. Úroveň 5 V dá na vstupu ~0,24 V,
runt 1–2 V asi 50–100 mV. Horní práh Runt 2,6–2,8 V (runt 1 ns se ukáže jen asi na 80 % hloubky); u varianty 2
prahy podle zobrazené základní úrovně (posouvá se se střídou /CS). Příkazy (programovací příručka EN11C):

```text
:CHANnel1:IMPedance FIFTy
:CHANnel1:PROBe VALue,2.10E+01
:TRIGger:TYPE RUNT
:TRIGger:RUNT:SOURce C1
:TRIGger:RUNT:POLarity NEGative
:TRIGger:RUNT:LLEVel 1.00E+00
:TRIGger:RUNT:HLEVel 2.70E+00
:TRIGger:RUNT:LIMit LESSthan
:TRIGger:RUNT:TUPPer 1.00E-08
:TRIGger:MODE NORMal
```

Pro úplný úzký impuls `:TRIGger:TYPE PULSE`, `LESSthan`, `TUPPer` 5 ns. Měřit bez 22 pF během
`RAMTEST L 1100 11FF`; druhý kanál běžnou sondou na signál, který nemaskuje (A15 nebo /M1 na sběrnici), jako
časová značka.
