// RowProbe: cycles through the row driver modes by itself, 8 s each, for
// capturing the SM5368 with a logic analyzer. Modes 0-5: all rows (C held
// high or low, B low / high / pulse); modes 6-11: normal scan with a high or
// a low token, B low / high / pulse. The panel is white. The ESP32 restarts
// for each mode (the library starts once), the mode survives in RTC memory.
#include <Arduino.h>
#include <SM16380_DMA.h>
#include <esp_attr.h>

#include "ExamplePins.h"

static const char *const B_NAMES[] = {"low", "high", "pulse"};
constexpr int MODES = 12;
constexpr uint32_t MODE_MS = 8000;
constexpr uint32_t MARKER = 0x50524f42;

RTC_NOINIT_ATTR static uint32_t marker;
RTC_NOINIT_ATTR static int mode;

SM16380Panel panel;

void setup() {
  Serial.begin(115200);
  delay(300);
  if (marker != MARKER || mode < 0 || mode >= MODES) mode = 0;
  marker = MARKER;
  SM16380Layout layout = exampleLayout();
  bool all = mode < 6;
  bool inv = (mode % 6) >= 3;
  layout.allRows = all;
  layout.invertC = inv;
  layout.rowB = (sm16380::RowB)(mode % 3);
  if (!panel.begin(PINS, layout)) {
    Serial.print("RowProbe: begin() failed\r\n");
    return;
  }
  panel.fill(SM16380Panel::color(255, 255, 255));
  panel.show();
  Serial.printf("RowProbe: mode %d: %s, C %s, B %s\r\n", mode, all ? "all rows" : "scan",
                inv ? "inverted" : "normal", B_NAMES[mode % 3]);
}

void loop() {
  if (millis() > MODE_MS) {
    mode = (mode + 1) % MODES;
    ESP.restart();
  }
  delay(10);
}
