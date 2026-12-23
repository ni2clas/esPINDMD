// AllRows: test of the shift-register row driver for measuring it. C stays
// high, so every A shift adds a token and all 64 outputs of the row drivers
// should be on (about VDD), the panel shows white. i toggles C held low
// instead, for row drivers whose outputs are on for a 0. B stays in one state until
// a digit is entered on the serial console: 0 B low, 1 B high, 2 B pulsed
// with every shift. The ESP32 restarts for each change, the state survives
// in RTC memory.
#include <Arduino.h>
#include <SM16380_DMA.h>
#include <esp_attr.h>

#include "ExamplePins.h"

static const char *const B_NAMES[] = {"low", "high", "pulse"};
constexpr uint32_t MARKER = 0x414c4c52;

RTC_NOINIT_ATTR static uint32_t marker;
RTC_NOINIT_ATTR static int mode;
RTC_NOINIT_ATTR static bool cLow;

SM16380Panel panel;

void setup() {
  Serial.begin(115200);
  delay(1500);
  if (marker != MARKER || mode < 0 || mode > 2) {
    mode = 0;
    cLow = false;
  }
  marker = MARKER;
  SM16380Layout layout = exampleLayout();
  layout.allRows = true;
  layout.invertC = cLow;
  layout.rowB = (sm16380::RowB)mode;
  if (!panel.begin(PINS, layout)) {
    Serial.print("AllRows: begin() failed\r\n");
    return;
  }
  panel.fill(SM16380Panel::color(255, 255, 255));
  panel.show();
  SM16380Stats stats = panel.stats();
  Serial.printf("AllRows: C %s, B %s, white, %u uploads, %u restarts, %u overflows\r\n", cLow ? "low" : "high", B_NAMES[mode],
                (unsigned)stats.uploads, (unsigned)stats.restarts, (unsigned)stats.overflows);
  Serial.print("AllRows: enter 0 (B low), 1 (B high), 2 (B pulse), i (C high/low)\r\n");
}

void loop() {
  static uint32_t last = 0;
  if (Serial.available()) {
    int c = Serial.read();
    if (c >= '0' && c <= '2') {
      mode = c - '0';
      ESP.restart();
    }
    if (c == 'i') {
      cLow = !cLow;
      ESP.restart();
    }
  }
  if (millis() - last > 5000) {
    last = millis();
    Serial.printf("AllRows: C %s, B %s\r\n", cLow ? "low" : "high", B_NAMES[mode]);
  }
  delay(10);
}
