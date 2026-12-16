# SM16380_DMA for esPINDMD

DMA driver for HUB75 LED panels with SM16380 S-PWM column drivers on the
ESP32-S3, used by esPINDMD for the `sm16380` matrix driver.

## Origin

This library is based on [SM16380_DMA](https://github.com/StubbyDevs/sm16380-esp32s3-dma)
by StubbyDevs, version 0.1.0 (commit `c0527fb`, 2026-10-18). All credit for
the driver, the reverse engineered protocol and the hardware scan design goes
to the original author. The original README, the protocol notes, the examples
and the tests can be found in the upstream repository.

esPINDMD uses it as the base for its own driver and extends its feature set
to work with the panels and hardware of the device. This copy is maintained
as part of esPINDMD and is not synchronised with upstream, so changes made
here are not part of the original library and problems with this copy
should be reported to esPINDMD, not to the original author.

The original library builds on the work listed in its acknowledgements:
[kingdo9/rpi-rgb-led-matrix_pwm_experiment](https://github.com/kingdo9/rpi-rgb-led-matrix_pwm_experiment),
[FalconChristmas/fpp](https://github.com/FalconChristmas/fpp),
[board707/DMD_STM32](https://github.com/board707/DMD_STM32) and
[mrcodetastic/ESP32-HUB75-MatrixPanel-DMA](https://github.com/mrcodetastic/ESP32-HUB75-MatrixPanel-DMA).

## Changes

Changes compared to upstream 0.1.0:

- Ported to ESP-IDF 6, which allocates the TX and RX channel of a GDMA pair
  in one call of `gdma_new_ahb_channel`. ESP-IDF 5 is still supported.
- 1/64 scan and shift-register row drivers (e.g. SM5368, DP32020), set using
  `scan`, `rowSelect`, `advanceAt` and `rowB` of `SM16380Layout`. The
  waveform follows row address type 1 (and 2) of
  [kingdo9/rpi-rgb-led-matrix_pwm_experiment](https://github.com/kingdo9/rpi-rgb-led-matrix_pwm_experiment):
  A shifts the row token on with a 5-clock pulse centred in the gap before
  the OE pulse, C carries the token when moving on to row 0, B stays low, is
  pulsed from 2 clocks before A, stays high, or (`RowB::Short`) is high for
  2 clocks with a 1-clock A pulse on the second and C on both, all falling
  together, as ESP32-HUB75-MatrixPanel-DMA and esp-hub75 drive the SM5368.
  A can idle high with low pulses. The SM5368 datasheet names the lines SDI (C), DCLK (A) and OE (B,
  a "command" input), DCLK and OE are pulled up. A held-OE upload flushes the row driver
  and loads a single token, so it always starts on row 0 like the chips.
- The colour lane layouts of 1/64 panels, set using `lanes` and `swapHalves`:
  one lane each for the left and the right half (4 chips each), or one lane
  for the full width (8 chips).
- The register 0 (scan lines) follows the scan, and two register sets for
  P2.5 1/64 panels can be selected using `registers`: the SM16380SH profiles
  regtype58 (HX6158) and regtype64 (HX6158H) of kingdo9, where the default
  set is regtype2. `Registers::Uniform` sends the red values of the default
  set to all three colours: on a P2.5 128x64 64S panel with SM5368 row
  drivers green and blue stay dark with their own values, which differ from
  red in the registers 0x0c, 0x14, 0x19, 0x1a and 0x1c.
- A scan pass is kept as one DMA descriptor per row, rows with the same words
  share one block in internal RAM. With a shift-register row driver a pass
  needs 2 blocks (1.9 KB) instead of 59 KB at 1/64, with a binary row
  address every row differs and the memory use stays as before.
- `end()` and a destructor stop the LCD and the DMA, release the GDMA
  channel, free the buffers and return the pins to GPIO, so the driver can be
  restarted with other settings.
- With the default layout (1/32 scan, binary row address) the words sent are
  unchanged from upstream.
- The upstream examples, tests, protocol notes and the Arduino IDE metadata
  (`library.properties`) are removed. `examples` holds esPINDMD's own examples
  (`Basic` and the panel test with a serial menu).
- `RowB::Latch`: B rises 2 clocks before A and falls 2 clocks after it, with C
  held, as DMD_STM32 drives the SM5368. `SM16380Layout::allRows` holds C high
  so every shift adds a token and all rows of a shift-register row driver are
  on at once, a test of the row driver.
- The bring-up of a P2.5 128x64 panel with SM16380SH and SM5368PS chips, what
  was measured and what is still open, is documented in
  [extras/README.md](extras/README.md).
- The Adafruit Matrix Portal S3 is supported using `SM16380Pins::matrixPortalS3()`,
  its HUB75 connector and level shifters are on the board, so it is used to
  develop the driver without wiring problems. The examples build for it with
  the environments ending in `_matrixportal`, e.g.
  `pio run -e panel_test_matrixportal -t upload` in `examples`. Its 2 MB quad
  PSRAM holds a single 128x64 panel (~1.9 MB at 1/64 scan, less with a higher
  bus divider). E is left unconnected (-1) by the preset, any bus pin can
  be -1 when the panel doesn't use it.

## License

MIT, see [LICENSE](LICENSE). Copyright (c) 2026 StubbyDevs. The changes made
for esPINDMD are licensed under the MIT license as well.
