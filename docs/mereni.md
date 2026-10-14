# Měření na skutečném SAPI-1 (DPI-1L)

Sestava (2026-10-14): JPR-1V (ECMON v PicoROM), AND-1V (konzole), DSM-1V, ZRD-1V, RAM-1V, DPI-1L s Pico 2 W
(RP2350 **A2**), JP1/JP2 v poloze BM. Bez DKS-1, takže reset dělá DPI-1L (`rtl`) nebo tlačítko.

## 2026-10-14: první zasunutí do SAPI, pasivní poslech (02_pins)

- Klid při běžícím ECMON: /IOR, /IOW, RDY, /HOLD, /HLDA, /RES i /RTL jsou všechny v H.
- ECMON ve smyčce čte status UART: asi **60 600 /IOR za sekundu** (jinde v ECMON asi 12 900/s, adresa 18h).
- Po resetu ECMON zapíše **11×** na porty (/IOW). Zachytíme je v kroku 03_sniffer.
- **Tlačítko RESET** zakmitá na /RTL (např. 3 sestupné hrany na jeden stisk), na /RES z toho JPR-1V udělá jediný pulz.
- **Reset z Pico přes /RTL** (příkaz `rtl`: GP22 jako výstup 0, 12 mA, přes R1 330 Ω, drženo 100 ms):
  - /RTL čte při stažení 0, SAPI se resetuje;
  - **/RES klesne 20,7 ms po stažení /RTL**. 20 µF na JPR-1V se vybíjí přes R1 330 Ω + R13 100 Ω (τ ≈ 8,6 ms)
    pod práh 74LS14, potom se čeká na synchronizaci s /M1;
  - šířka pulzu /RES z časů v přerušení asi **5 µs** (přesnost 1–2 µs; logickým analyzátorem dříve naměřeno 6,2 µs);
  - **10 ms po uvolnění čte /RTL pořád 0:** 20 µF se nabíjí přes R14 10k (τ ≈ 200 ms). Další reset z Pico tedy
    nemá smysl dřív než za ~1 s.
