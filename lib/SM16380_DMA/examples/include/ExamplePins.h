// Wiring of the examples. The board is chosen by the environment of
// platformio.ini, change the pins of the Metro to match your wiring.
#pragma once

#include <SM16380_DMA.h>

#if defined(ARDUINO_ADAFRUIT_MATRIXPORTAL_ESP32S3)
// Adafruit Matrix Portal S3: the panel plugs into the HUB75 connector of the
// board, no wiring needed
static const SM16380Pins PINS = SM16380Pins::matrixPortalS3();
#else
// Adafruit Metro ESP32-S3 connected to the HUB75 input of the panel
#if defined(EXAMPLE_SEENGREAT)
// Seengreat RGB Matrix Adapter Board (E) V2.x with an ESP32-S3-DevKitC-1
// (N16R8), the adapter the upstream library was developed with. E is left
// unconnected: the P2.5 128x64 panel grounds HUB75 pin 8.
static const SM16380Pins PINS = [] {
  SM16380Pins p = SM16380Pins::seengreatS3();
  p.e = -1;
  return p;
}();
#else
//                                 R1 G1 B1 R2 G2 B2  A   B   C   D   E   LAT OE CLK
static const SM16380Pins PINS = {2, 3, 4, 5, 6, 7, 14, 15, 16, 17, 18, 10, 9, 8};
#endif
#endif

// The panel: a P2.5 128x64 64S panel with SM5368 shift-register row drivers,
// where R1 G1 B1 drive the full width
static SM16380Layout exampleLayout() {
  SM16380Layout layout;
  layout.scan = 64;
  layout.rowSelect = sm16380::RowSelect::ShiftRegister;
  layout.lanes = sm16380::Lanes::First;
  return layout;
}
