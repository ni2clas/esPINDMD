// RowTest: steps through the settings of the shift-register row driver
// (B low / high / pulse, A normal / inverted), 15 seconds each, with the
// panel white. The library can only be started once, so every step restarts
// the ESP32; the step survives the restart in RTC memory. Enter a step number
// (0-5) on the serial console to jump to it.
#include <Arduino.h>
#include <SM16380_DMA.h>
#include <esp_attr.h>

#include "ExamplePins.h"

static const char *const B_NAMES[] = {"low", "high", "pulse"};
constexpr int STEPS = 6;
constexpr uint32_t STEP_MS = 15000;
constexpr uint32_t MARKER = 0x5354524f;

RTC_NOINIT_ATTR static uint32_t marker;
RTC_NOINIT_ATTR static int step;

SM16380Panel panel;

static void next(int to) {
  step = to;
  marker = MARKER;
  ESP.restart();
}

void setup() {
  Serial.begin(115200);
  delay(1500);
  if (marker != MARKER || step < 0 || step >= STEPS) step = 0;
  marker = MARKER;
  SM16380Layout layout = exampleLayout();
  layout.rowB = (sm16380::RowB)(step % 3);
  layout.invertA = step >= 3;
  Serial.printf("RowTest: step %d of %d: B %s, A %s\r\n", step, STEPS - 1, B_NAMES[step % 3],
                layout.invertA ? "inverted" : "normal");
  if (!panel.begin(PINS, layout)) {
    Serial.print("RowTest: begin() failed\r\n");
    return;
  }
  panel.fill(SM16380Panel::color(255, 255, 255));
  panel.show();
  SM16380Stats stats = panel.stats();
  Serial.printf("RowTest: white, %u uploads, %u restarts, %u overflows\r\n", (unsigned)stats.uploads,
                (unsigned)stats.restarts, (unsigned)stats.overflows);
}

void loop() {
  if (Serial.available()) {
    int c = Serial.read();
    if (c >= '0' && c < '0' + STEPS) next(c - '0');
  }
  if (millis() > STEP_MS) next((step + 1) % STEPS);
  delay(10);
}
