# AstroCart PCB

`AstroCart_V4/` is the KiCad project for the next board revision. It
started as an exact copy of the AstroCart_V2 board that everything in this
repository was developed on (same netlist: 25 parts, 86 nets; only the
project name changed), without V2's Gerbers and production files, which
would no longer match once the board is edited. The copy passes KiCad's
design rule check with schematic parity (0 violations, 0 unconnected); the
electrical rule check has one complaint, a power input with no power output
driving it, which is a matter of a PWR_FLAG.

The V2 board works with this repository's bitstream after two hand
modifications (changes 1 and 2 below). The revision planned on 2026-11-29
adds changes 3-7. Changes 3-7 need new pin constraints and small RTL
changes (listed at the end); a V4 board will not work with a V2 bitstream,
nor the other way round.

## Changes

### 1. HALT: Q1 drives HALT, not IRQ

| V2 as drawn | What to draw |
|---|---|
| Q1 (BSS138) drain on cartridge pin 31 (IRQ) | Q1 drain on cartridge **pin 2 (HALT)**. Net `/IRQ` at Q1 pin 3 becomes `/HALT` (which already goes to U5 pin 19) |

Renaming the gate net `/T_IRQ` to `/T_HALT_PULL` would match the RTL
(`halt_pull`); `/T_HALT` is already the name of the HALT input through U5.
Since build 4 the cart does not pull HALT for games started from the menu;
only `devcart.py load` without `--no-halt` still uses Q1. It is worth
keeping: two parts, and the only way the cart can stop the 6502.

### 2. Q1 gate pull-down

**10 k from Q1's gate (Tang Nano pin 83) to GND.** On V2 the gate net has
nothing on it but the FPGA pin; it floats high while the FPGA configures,
Q1 pulls HALT during the console's power-on reset and some consoles do not
start (`docs/HARDWARE.md`).

### 3. IRQ: pulled by Q2, read through U5

* **Q2**, a second BSS138: drain on cartridge **pin 31 (IRQ)**, source GND,
  gate on **Tang Nano pin 80**, **10 k gate to GND** (same reason as
  change 2). Net names: `/T_IRQ_PULL` (gate), `/IRQ` (drain).
* **IRQ in**: `/IRQ` to **U5 B5 (pin 17)**, U5 A5 (pin 7) to **Tang Nano
  pin 81** (net `/T_IRQ`). This is the channel A15 uses now (change 5).
* The console holds IRQ high with its own pull-up; the cart only pulls it
  low. Nothing on the cart may pull IRQ down at rest (V2's J2 had a 10 k
  pull-down, R3/R4, on its inputs; they go with J2, change 7).
* Uses: return to the menu (change 6), POKEY interrupts if a game ever
  wants them.

### 4. U3's output enable tied on, U3's direction pulled down

* U3 `/OE` (pin 19): **to GND**. R2 (the pull-up that held U3 off until the
  FPGA was configured) is removed. Tang Nano pin 35 is freed (change 5).
* **10 k from U3 DIR (pin 1, net `/U3_DIR`, Tang Nano pin 40) to GND.**
  Required with `/OE` tied: on V2 the DIR net has no resistor at all, and
  while the FPGA configures (its pins undriven) a floating DIR could turn U3
  round and drive the Atari's data bus during the console's boot. DIR low =
  U3 passes the Atari's bus to the FPGA, which is harmless. (DIR high = the
  FPGA drives the Atari; the gateware sets it per read cycle.)
* The gateware already holds `/OE` low all the time, so U3 behaves as
  before once the FPGA runs.

### 5. A14 and A15 through U4, on 3.3 V pins

A0-A13 come through SN74LVC245s (U2, U4) on 3.3 V banks; A14 and A15 come
through the SN74LVC8T245 (U5) on the 1.8 V bank, with different delays and
thresholds. They are the two bits that decide which window an address is
in (which slot, and whether a read during a bank switch is served from
PSRAM), so their extra skew is in the worst place; builds 9b-9h were about
exactly that margin (`docs/DEVELOPMENT.md`, "Bank-switch crashes").

U4 has two unused channels: A1/A2 (pins 2, 3) are unconnected and B2/B1
(pins 17, 18) are tied to GND.

| | V2 | What to draw |
|---|---|---|
| A14 | cart A14 -> U5 B4 (pin 18) -> U5 A4 (pin 6) -> Tang Nano pin 82 | cart A14 -> **U4 B1 (pin 18)** -> **U4 A1 (pin 2)** -> **Tang Nano pin 35** |
| A15 | cart A15 -> U5 B5 (pin 17) -> U5 A5 (pin 7) -> Tang Nano pin 81 | cart A15 -> **U4 B2 (pin 17)** -> **U4 A2 (pin 3)** -> **Tang Nano pin 76** |

Remove the GND ties on U4 pins 17 and 18. Pins 35 (bank 2) and 76 (bank 1)
are both 3.3 V, freed by changes 4 and 6. Which of A14/A15 takes which pin
does not matter to the logic; swap them if the routing prefers, and change
`hw/devcart/devcart.cst` to match.

### 6. EAUD from a 1.8 V pin; the spare pin

* **EAUD (PWM audio) from Tang Nano pin 82** (freed by change 5) into R1,
  instead of pin 76. The PWM then swings 1.8 V instead of 3.3 V: about 5 dB
  less level at the console's audio input. Make it up in the filter (see
  suggestion 1) or accept it; judge by ear against a real POKEY cart.
* **Tang Nano pin 79: a "back to the menu" button.** Push button from pin 79
  to GND, 10 k pull-up to **+1V8** (not 3.3 V: this is the 1.8 V bank),
  100 nF across the button for debouncing. Place it where it can be pressed
  with the cart in the console (board edge or top). The RTL (not written
  yet) would then pull IRQ (change 3) and answer the IRQ vector with the
  menu, which sets the console up again. Until then the button does nothing.

### 7. J2 (the UIP header) and R3, R4 removed

Pins 79 and 80 are used by changes 3 and 6. U5's now unused inputs must not
float: **U5 B6 (pin 16) and B7 (pin 15) to GND** (B8, pin 14, already is);
their A sides (pins 8, 9, 10) stay unconnected.

## Pin table after the revision

| Tang Nano pin | Bank | V2 | Revision |
|---|---|---|---|
| 35 | 2 (3.3 V) | U3 `/OE` | **A14** (via U4) |
| 76 | 1 (3.3 V) | EAUD | **A15** (via U4) |
| 40 | 2 (3.3 V) | U3 DIR | U3 DIR, **+ 10 k to GND** |
| 79 | 3 (1.8 V) | UIP_1 (via U5, J2) | **menu button** (to GND, 10 k to +1V8) |
| 80 | 3 (1.8 V) | UIP_0 (via U5, J2) | **Q2 gate: IRQ pull** (+ 10 k to GND) |
| 81 | 3 (1.8 V) | A15 (via U5) | **IRQ in** (via U5 ch 5) |
| 82 | 3 (1.8 V) | A14 (via U5) | **EAUD** (PWM, via R1) |
| 83 | 3 (1.8 V) | Q1 gate (HALT pull, bodged) | Q1 gate: HALT pull (+ 10 k to GND) |
| 84, 85, 86 | 3 (1.8 V) | HALT in, PHI2, R/W (via U5) | unchanged |

All other pins are unchanged (`docs/HARDWARE.md`, "Pin map"). Tang Nano pins
68-75 are not free pins: they carry the HDMI connector's series 100 nF
capacitors and 49.9 ohm terminations to 3.3 V (an AC-coupled 50 ohm load on
every edge), and are unusable for the bus.

## Gateware changes for a V4 board

None of this is done yet; it belongs on its own branch, with a bench check
on the new board before a console round.

* `hw/devcart/devcart.cst`: `a[14]` -> 35, `a[15]` -> 76, both LVCMOS33 (as
  the other address pins); `audio` -> 82, LVCMOS18; new `irq_pull` -> 80
  (LVCMOS18, PULL_MODE=DOWN), `irq` -> 81 (LVCMOS18, PULL_MODE=UP),
  `menu_btn` -> 79 (LVCMOS18, PULL_MODE=UP); `buf_oe` removed.
* `rtl/dev/devcart_top.v`: the ports `irq_pull`, `irq`, `menu_btn`; no
  `buf_oe`. A build option (or a separate constraints file) so V2 boards keep
  working.
* `cart_bus.v` needs nothing for change 5: A14/A15 just arrive with the same
  delay as the other address bits.
* Return to the menu: later, as its own feature.

## Suggestions for the same revision

1. **Audio filter.** R1 (1 k) and C8 (0.1 uF) form a low-pass with its
   corner at 1.6 kHz, so everything above that is attenuated (about 16 dB at
   10 kHz) before it reaches the console's audio input. The PWM carrier is
   264 kHz (67.5 MHz / 256), far above anything audible, so the corner can
   go much higher: 10 nF for C8 gives 16 kHz. With EAUD from a 1.8 V pin
   (change 6) the level also drops; choose R1 and the divider with both in
   mind. This can be tried on the V2 board first by changing the capacitor.
   (Not measured: this is from the component values.)
2. **Test points** for PHI2, HALT, R/W, A15, IRQ and a data line at the
   cartridge edge: every timing question in this project was answered with
   a probe on those.

Things looked at and left alone: D2 (SS14) keeps USB power from back-feeding
the console; U5's B side and the 1.8 V regulator run from the console's 5 V
only, and the SN74LVC8T245 isolates its A side when that is off, so
USB-only operation on the bench is fine.
