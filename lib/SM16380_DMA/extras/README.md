# Bring-up notes: P2.5 128x64 1/64 panel with SM16380SH and SM5368PS

Findings of the bring-up of a SM16380 panel on the Adafruit Matrix Portal S3,
December 2026. The panel lit up partly before, driven by an Adafruit Metro
ESP32-S3 with an earlier version of this library, and stays completely dark on
the Matrix Portal. This file records what was measured, what is ruled out and
what is still open, so the work can continue from here.

## The panel

Read off the board:

| Part | Count | Role |
|---|---|---|
| SM16380SH | 24 | S-PWM column drivers, 8 per colour, 16 columns each, one lane for the full width (`Lanes::First`) |
| 74HC245KAJ | 2 | Input buffers of the HUB75 lines |
| SM5368PS | 8 | Row drivers, 8 rows each (64 rows), cascaded SDO to SDI |

- HUB75 pin 8 (E) is grounded on the panel (measured constantly low).
- Two panels of this type behave identically in every test below.
- The 74HC245 runs at 5 V and needs at least 3.5 V for a high input. The Metro
  drives the panel with 3.3 V directly, below that limit, the Matrix Portal
  with 5 V through its level shifters.

### What worked before (Metro)

On the Metro, with the library of commit `89f6c3c` or `595280a`, the panel
showed a picture with some dead bands of 8 rows, and green and blue only lit
with `Registers::Uniform`. 8 rows is exactly one SM5368, so the dead bands
were single row drivers that did not switch their outputs. The panel was
described as finicky.

The configuration the firmware last used on the Metro, read back from its
NVS: 1/64 scan, shift-register rows, lanes first, default registers, row
change clock 204, B `pulse`, seamless, chain reversed, pins R1 G1 B1 R2 G2 B2
= 2 to 7, A = 14, B = 15, C = 16, D = 17, E = -1, LAT = 10, OE = 9, CLK = 8
(the same as `examples/include/ExamplePins.h`, except E).

## Ruled out

| What | How it was checked | Result |
|---|---|---|
| Driver and DMA | `stats()` of the examples | Starts, uploads, 0 restarts, 0 overflows |
| PSRAM | Size of the buffers | ~1.86 MB of 2 MB at 1/64 scan, bus divider 16 |
| Matrix Portal pinout | Adafruit Protomatter and ESP32-HUB75-MatrixPanel-DMA pin tables | Matches `SM16380Pins::matrixPortalS3()` |
| ESP32 outputs | Pin probe of the panel test | Every line the layout uses toggles |
| Matrix Portal level shifters and cable | Logic analyzer at the panel input and at its HUB75 output connector | Every signal arrives intact |
| Scan timing | Logic analyzer | 5 MHz CLK, 232 clocks per row, 4-clock OE every row, A 5 clocks once per row 17 clocks before OE, C 7 clocks once per 64 rows |
| Config | Decoded from the capture | All 32 registers bit-exact (default set, register 0 = `0x023f`), the same in all 8 chips of a lane, framing words and LAT lengths (14 / 5 / 3 clocks) correct |
| Upload | Decoded from the capture | 1024 pixel words with the right colours and levels, data changes on the falling CLK edge (~100 ns setup and hold) |
| Column chips | R1 G1 B1 at the panel output connector | The input delayed by exactly 128 clocks (8 chips x 16 bits), 100 % match over ~1.5 M clocks, config and upload included: all 24 chips are powered and shift every bit |
| Row driver token | SM5368 SDO (pin 14) | High for exactly one row once per frame: the token enters, shifts 8 times and leaves |
| Power | External supply, multimeter on the board | 5.14 V on SM5368 pin 1 and on SM16380 pin 2, no dips |
| Library version | Six versions of the history built for the Matrix Portal (`c07c140`, `5a705b7` lanes first and split, `89f6c3c` = upstream 0.1.0 at 1/32, `595280a` lanes first and split) | All dark, on both panels |
| Settings | Sweep and single tests | Register sets, B low / pulse / high / short / latch, A normal and inverted, seamless and blanking, bus divider 16 and 24, lanes, row change clock: all dark |
| All rows at once | `allRows` (C held high, every shift adds a token) | Dark |
| Row line routing | Row clock, token and B rotated over A, B and C | Dark |
| Back on the Metro | Current panel test, `89f6c3c` (default layout, 1/32 binary), `595280a` with the stored settings, B `low` and `pulse` | All dark |
| Seengreat adapter | Seengreat RGB Matrix Adapter (E) with an ESP32-S3-DevKitC-1 N16R8, the setup of the upstream author (`panel_test_seengreat`): B `latch` and `high`, normal scanning and all rows on | All dark, driver runs without restarts or overflows |
| `5a705b7` on the Seengreat adapter | Library of `5a705b7` (B and C high for 3 clocks, A on the last 2, all falling together) with the Metro's stored layout, then B high, lanes first / second / split, registers default / hx6158 / hx6158h, row shift 150 to 220, seamless on and off (branch `sm16380-retest-5a705b7`, `retest/`) | All dark, driver runs without restarts or overflows |

## SM5368PS pinout, as measured

There is no public SM5368PS datasheet. The SM5368PF datasheet (Chinese,
[linkage.cn](https://www.linkage.cn/uploads/allimg/20231204/2-231204163A3I9.pdf))
has a different pinout and must not be used for probing this panel. Measured
on the first SM5368PS of the cascade, with the default settings:

| Pin | Signal |
|---|---|
| 1 | VDD (5.14 V) |
| 3 | HUB75 C |
| 5 | HUB75 A |
| 7 | HUB75 B |
| 14 | SDO, the token, one row per frame |
| 16 | GND |
| 10, 12 | Read high on the logic analyzer, not VDD on the multimeter, function unknown |
| 2, 4, 6, 8, 9, 11, 13, 15 | Presumably OUT1 to OUT8, high impedance (0.25 V on the multimeter) |

As the token arrives on SDO, the shift register works with A = DCLK and
C = SDI, which is the mapping the encoder assumes. B goes to the input the
PF datasheet calls OE, a "command signal" (指令信号) that feeds an internal
decoder, together with SDI and DCLK. The PF datasheet also lists 16 levels of
ghost-cancelling voltage set "via external input data", but describes no
command format.

## The open problem: the row outputs never switch on

The column chips work, the row driver shifts, the supply is fine, and still no
LED lights. The row outputs stay high impedance in every mode, so the SM5368
never switches a row on.

Things that looked like progress and were not:

- With B `high` or `latch` and all rows on, the logic analyzer saw the probed
  outputs solidly high, and the panel showed a stripe of rows 5 to 8 with
  irregular patches. The stripe disappeared when the analyzer clips were
  removed from the chip, and without them the panel stays dark in the same
  modes. The clips (1.27 mm pitch) most likely bridged outputs to pins 10 or
  12. Don't clip onto the SM5368 while judging the picture.
- On high-impedance outputs the logic analyzer reads noise (~75 % high with a
  pattern following the column chips). Use a multimeter or a scope on the
  outputs; a switched-on output is ~5 V.

### Multimeter on the first SM5368 (Seengreat adapter, all rows on)

| Pin | B `high` | B `low` |
|---|---|---|
| 7 (B) | 5 V | 0 V |
| 2 | 0.3 V, rising slowly | 0.16 V |
| 9 | 0.15 V | 0.6 V |
| 10 | 0.7 V, peaks of 1.6 V | 0 V |
| 12 | 5 V | 5 V |

B reaches the chip through the adapter and the 74HC245. The outputs are
neither driven high nor held at a ghost-cancel clamp, they float in both
states. Pin 10 reads constantly high on the logic analyzer in every state
(B high or low, all rows or scanning) while the meter reads 0 to 1.6 V: the
fx2lafw analyzer reads a floating pin as high, so pin 10 is no logic output
either, most likely another output that is off.

### What NovaStar sends to the SM5368

NovaStar's LED controller software has a plugin per row driver
(`Nova.LCT.GigabitSystem.DecodeChip_SM5368.dll` and `..._SM5368ND.dll`,
included in [sarakusha/novastar](https://github.com/sarakusha/novastar)).
Decompiled, they show that the receiving card writes an **8-bit register**
into the SM5368:

- Default `40` (`0x28`).
- Bits 2 to 5: the blanking voltage (消隐电压), level 1 to 16 as `bits / 4 + 1`,
  the default is level 11.
- Bit 1 (SM5368ND only): ghost cancelling boost (消影增强).
- Bits 0, 6 and 7: not used by the software, 0.
- The ND plugin also sets the number of chips in series (IC串联个数, 8 on this
  panel) and "repeat decoding" (重复译码), so the register is shifted through
  the whole cascade.

The software only hands the byte to the receiving card's FPGA, the waveform
on SDI, DCLK and OE is not in the plugin. No driver of this library sends the
SM5368 a register.

## Hypotheses

1. **The SM5368 needs its register written before its outputs work.**
   NovaStar always writes the 8-bit register above. The
   datasheet names the pin a command input, and pulses on B around DCLK edges
   are presumably decoded as commands, as the SM16380 decodes LAT widths. The
   encoding is unknown. The only tested open-source driver for the SM5368,
   board707's [DMD_STM32](https://github.com/board707/DMD_STM32/wiki/Led_drivers)
   (`DMD_Mux595`), raises B before the clock pulse and lowers it after; that is
   `RowB::Latch` here, and it stays dark on the Matrix Portal.
2. **The Metro sent something different.** The panel only ever lit on the
   Metro, with hand wiring and 3.3 V levels below the 74HC245's input
   threshold. Noise, slow edges or a wiring difference on B (or LAT, OE) may
   have formed the command by chance for some SM5368, which would explain
   dead bands of exactly 8 rows and a finicky panel. Every library version is
   dark on the Matrix Portal, so the difference is in the controller side, not
   in the code.

Since the commits and settings that lit the panel before are dark on the
Metro as well, something outside the code has changed since: the wiring of
the Metro, the panel (both panels now behave the same), or the supply.

## Next steps

1. ~~On the Metro, flash the version that worked and confirm the panel lights
   again.~~ Done: dark with `89f6c3c` and `595280a` (both B modes).
2. Write down the Metro wiring: which Metro pin goes to which pin (1 to 16) of
   the panel's HUB75 input, and compare it with `ExamplePins.h` and the
   standard pinout the Matrix Portal uses.
3. Capture the HUB75 lines at the panel input with the logic analyzer while
   it lights on the Metro (A, B, C, LAT, OE, CLK) and compare them with the
   Matrix Portal captures, B in particular. If the logic is the same, look at
   the analog side with a scope (levels, ringing on B and A).
4. Measure an SM5368 output with the multimeter while it works on the Metro,
   to know what "on" looks like on this chip.

## Tools

- The panel test (`examples/src/PanelTest.cpp`) has a serial menu with every
  layout option, a sweep of the options that decide whether the panel lights,
  a pin level check, the all rows test (`allRows`) and the routing of the row
  clock, token and B over the HUB75 lines A to E.
- `RowB::Latch` (B high from 2 clocks before A to 2 clocks after it, C held)
  is available in the library, the panel test and the firmware (`row_b`).
- Opening or closing minicom resets the Matrix Portal, and the panel test
  forgets its settings. Change a setting and look at the panel within one
  session.
- After changing a header in `src`, run `pio run -t clean` in `examples`:
  PlatformIO does not always rebuild the library.
- Logic analyzer: an 8-channel fx2lafw device, read with
  `sigrok-cli -d fx2lafw --config samplerate=24m`, 24 MHz is about 5 samples
  per panel clock at bus divider 16. PulseView has to be closed first.
