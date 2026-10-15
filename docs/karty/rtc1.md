# RTC-1: deska reálného času (8255 + 2× 8253, watchdog)

DPI emuluje desku **RTC-1** (Tesla Liberec, 6XV 122 84): týdenní hodiny s 20bitovým čítačem dvousekund, dva časovače
8253 a watchdog, který resetuje SAPI. Kód `common/rtc1.c`, převzato ze SAPIemu (`src/cards/rtc1.cpp`, popis
`docs/desky/RTC-1.md`). Programy J. Bíby: `RTCZ.COM` (zobrazení a nastavení času) na disketě `b_rtc_zdp_zrmd.8sd`.

## Registry (16 portů od báze, J. Bíba A0h)

| Port | Čtení | Zápis |
|---|---|---|
| +0..+2 | 8255: PA, PB, PC = čítač reálného času | 8255 PA, PB, PC |
| +3 | FFh | řídicí slovo 8255 |
| +4..+6 | 8253 DD5 (uživatelský) | 8253 DD5 |
| +7 | FFh | řídicí slovo DD5 |
| +8..+10 | 8253 DD6 (systémový) | 8253 DD6 |
| +11 | FFh | řídicí slovo DD6 |
| +12..+15 | FFh | **nahrání čítače** z výstupních pinů 8255 (s PC6 = 1) |

- **Čítač:** 20 bitů, +1 každé 2 s. Bity 0–7 na PA, 8–15 na PB, 16–18 na PC0–PC2, bit 19 na PC3 (propojka 9-11).
  Program ho čte dvakrát, dokud se obě čtení neshodují, protože čítá asynchronně.
- **Systémový 8253:** CLK2 = Φ2 sběrnice, OUT2 = CLK0 = CLK1, hradla v H.
- **Watchdog:** /RTL je v L, dokud jsou v H PC7 a OUT0 systémového 8253. /RES vynuluje 8255 (PC7), a tím /RTL uvolní.

## Jak to emuluje DPI

- **Čítač běží podle systémového času DPI** (NTP) jako počet dvousekund od pondělní půlnoci. `RTCZ` tak hned po
  startu ukáže správný den v týdnu a čas. Když ho program nahraje, uloží se posun proti systémovému času (jen
  v RAM, restart DPI ho zapomene).
- **8255** je `common/i8255.c`. Port A v módu 1 (RTCZ zapisuje B3h) bez propojky na /STB A: záchytný registr
  sleduje čítač, jako v SAPIemu.
- **Systémový 8253** se nepočítá takt po taktu. Hodnota čítače se dopočítá z času od jeho nahrání: čítač 2 z Φ2
  (`phi2_khz`, výchozí 2000), čítače 0 a 1 z period OUT2. Módy 0, 2 a 3 počítají. Módy 1 a 5 čekají na hranu
  hradla, která nepřijde.
- **Uživatelský 8253** má hodiny a hradla jen na konektoru XC2, proto tu jsou jen registry.
- **Watchdog:** jádro 0 hlídá PC7 a OUT0. Když nastanou, stáhne /RTL přes R1, jako výstup 7438 na desce, a pustí ho,
  až reset SAPI vynuluje 8255 (nejdéle po 300 ms). Jde vypnout (`watchdog=0`).
- **Přerušení** (/INT jen na XC2) se neemuluje, software čte stav.

## `DPI.INI`

```ini
[card.rtc1]
type=RTC-1
base=A0h          ; násobek 16 (přepínače SA1-SA8, propojka A7)
;phi2_khz=2000    ; Φ2 sběrnice pro systémový 8253
;watchdog=1       ; 0 = /RTL nikdy
```

## Konzole

`cards`: hodnota čítače a co znamená (den a čas od pondělí), řídicí slovo 8255, PC7, módy a předvolby systémového
8253, kolikrát watchdog stáhl /RTL.

## Zajímavá místa v kódu

- `clocks`: počet hran OUT2 od nahrání čítače 0 nebo 1 se počítá 32bitově. Dělení je pak instrukce Cortex-M33,
  ne knihovní funkce ve flash, kam jádro 1 nesmí. Po 35 minutách se hodnota zalomí, ale čítače 0 a 1 jsou periodické
  a watchdog program obnovuje nejpozději po 65 s.
- Zápis +12..+15 bere jen bity portů, které jsou nastavené jako výstupy. Ostatní si nechají hodnotu (jako 4029 se
  vstupy J na pinech 8255).

## Výsledky (2026-10-15, `docs/mereni.md`)

| Zkouška | Výsledek |
|---|---|
| start | čítač 28EB8h = čtvrtek 21:06:56, shodně s PC |
| `RTCZ.COM` (z diskety C: na RPD-1) | „Den v tydnu = 4, Hodina = 21, Minuta = 7“, sekundy po dvou, shodně s PC |
| nastavení v `RTCZ` (BS, 2, 10, 30, 00) | úterý 10:30:00, dál běží; čítač 0F299h |
| systémový 8253 po `RTCZ` | čítač 2 mód 3 ÷10000, čítače 0 a 1 mód 3 ÷5000 (BCD), PC7 = 0, watchdog nespustil |
