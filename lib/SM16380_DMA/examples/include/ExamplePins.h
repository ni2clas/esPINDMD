// Wiring of the examples. The board is chosen by the environment of
// platformio.ini, change the pins of the Metro to match your wiring.
#pragma once

#include <SM16380_DMA.h>

#if defined(EXAMPLE_WAVESHARE)
// Waveshare ESP32-S3-RGB-Matrix: the panel plugs into the HUB75 connector of
// the board. E is left unconnected: the P2.5 128x64 panel grounds HUB75 pin 8.
static const SM16380Pins PINS = [] {
  SM16380Pins p = SM16380Pins::waveshareS3();
  p.e = -1;
  return p;
}();
#elif defined(ARDUINO_ADAFRUIT_MATRIXPORTAL_ESP32S3)
//                                 R1  G1  B1  R2  G2  B2  A   B   C   D   E   LAT OE  CLK
static const SM16380Pins PINS = {42, 41, 40, 38, 39, 37, 45, 36, 48, 35, -1, 47, 14, 2};
#elif defined(EXAMPLE_SEENGREAT)
static const SM16380Pins PINS = [] {
  SM16380Pins p = SM16380Pins::seengreatS3();
  p.e = -1;
  return p;
}();
#else
// Adafruit Metro ESP32-S3 connected to the HUB75 input of the panel
//                                 R1 G1 B1 R2 G2 B2  A   B   C   D   E   LAT OE CLK
static const SM16380Pins PINS = {2, 3, 4, 5, 6, 7, 14, 15, 16, 17, -1, 10, 9, 8};
#endif

// The panel: a P2.5 128x64 64S panel with SM16380SH column and SM5368PS
// shift-register row drivers
static SM16380Layout exampleLayout() {
  SM16380Layout layout;
  layout.scan = 64;
  layout.rowSelect = sm16380::RowSelect::ShiftRegister;
  return layout;
}
