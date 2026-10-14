# Měření na skutečném SAPI-1 (DPI-1L)

Sestava (2026-10-14): JPR-1V (ECMON v PicoROM), AND-1V (konzole), DSM-1V, ZRD-1V, RAM-1V, DPI-1L s Pico 2 W
(RP2350 **A2**), JP1/JP2 v poloze BM, DKS-1 (Saleae, reset z PicoROM na /RTL).

## 2026-10-14: první zasunutí do SAPI, pasivní poslech (02_pins)

- Klid při běžícím ECMON: /IOR, /IOW, RDY, /HOLD, /HLDA, /RES i /RTL jsou všechny v H.
- ECMON v klidu čte asi **12 900× za sekundu port 01h** (vstup JPR-1V, klávesnice, hodnota FF). Jindy bylo naměřeno
  60 600 /IOR za sekundu, port tehdy nebyl známý.
- Po resetu ECMON zapíše **11×** na porty (/IOW). Zachytíme je v kroku 03_sniffer.
- **Tlačítko RESET** zakmitá na /RTL (např. 3 sestupné hrany na jeden stisk), na /RES z toho JPR-1V udělá jediný pulz.
- **Reset z Pico přes /RTL** (příkaz `rtl`: GP22 jako výstup 0, 12 mA, přes R1 330 Ω, drženo 100 ms):
  - /RTL čte při stažení 0, SAPI se resetuje;
  - **/RES klesne 20,7 ms po stažení /RTL**. 20 µF na JPR-1V se vybíjí přes R1 330 Ω + R13 100 Ω (τ ≈ 8,6 ms)
    pod práh 74LS14, potom se čeká na synchronizaci s /M1;
  - šířka pulzu /RES z časů v přerušení asi **5 µs** (přesnost 1–2 µs; logickým analyzátorem dříve naměřeno 6,2 µs);
  - **10 ms po uvolnění čte /RTL pořád 0:** 20 µF se nabíjí přes R14 10k (τ ≈ 200 ms). Další reset z Pico tedy
    nemá smysl dřív než za ~1 s.

## 2026-10-14: odposlech I/O cyklů přes PIO (03_sniffer)

- **Inicializace ECMON po resetu, 11 zápisů za 47 µs:** `00←00` (vypne BOOT ROM), `01←02`, `2B←AE`, `2F←BB`
  (řídicí slova 8255 na 28–2Fh, DPP-1), `17←BB`, `14←00`, `15←0D` (DSM-1V kanál B), `02←03`, `13←03`, `10←01`,
  `11←0D` (DSM-1V kanál A, 0Dh = 8N1).
- **Boot CP/M ze ZRD-1V (varianta 3, HDD):** `61←00 62←60 63←00`, pak střídavě `61←00/80` a `62←60, 61, 62…`,
  tedy záznamy po 128 B od 006000h. Mezi nimi čtení 60h (`INIR`). Shoduje se s `SAPIemu/docs/software/ECMON.md`.
- Za těmito zápisy byly všechny bity D0–D7 v 0 i v 1, A7 nikdy v 1 (žádný port ≥ 80h). Na úplný test vstupů je
  `z80/iotest.asm` a příkaz `iotest`.
- **`iotest` PASSED (2026-10-14):** testovací ROM `z80/iotest.asm` přes PicoROM, 320 zápisů na 16 portů s 20 vzory,
  0 chyb. Všechny vstupy A0–A7 a D0–D7 čtou správně v 0 i v 1, /IOW funguje. Spolu s `count` a `rtl` z kroku 2
  jsou ověřené všechny vstupy DPI-1L kromě /INTA|/HLDA (zatím jen klidová úroveň H).
