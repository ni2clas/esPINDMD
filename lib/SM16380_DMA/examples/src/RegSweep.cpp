// RegSweep: searches for the SM5368 register write that turns its outputs
// on. Each step writes 0x28 into every row driver, with B flipped from its
// idle level over the last N A pulses (N 1 to 16), B idle low (steps 0-15)
// or high (16-31). Then it holds all rows on (C high) with the panel white.
// A step that works lights the panel. A write may stick in the chip, so the
// first step that lights is the one that matters. 6 s per step; the ESP32
// restarts for each, the step survives in RTC memory.
// Serial: a step number and Enter jumps to it, h holds the current step,
// c continues.
#include <Arduino.h>
#include <SM16380_DMA.h>
#include <esp_attr.h>

#include "ExamplePins.h"

constexpr int STEPS = 32;
constexpr uint32_t STEP_MS = 6000;
constexpr uint32_t MARKER = 0x52454753;

RTC_NOINIT_ATTR static uint32_t marker;
RTC_NOINIT_ATTR static int step;
RTC_NOINIT_ATTR static bool hold;

SM16380Panel panel;

static void go(int to) {
  step = to;
  ESP.restart();
}

void setup() {
  Serial.begin(115200);
  delay(1500);
  if (marker != MARKER || step < 0 || step >= STEPS) {
    step = 0;
    hold = false;
  }
  marker = MARKER;
  SM16380Layout layout = exampleLayout();
  layout.allRows = true;
  layout.rowB = step < 16 ? sm16380::RowB::Low : sm16380::RowB::High;
  layout.rowRegCmd = step % 16 + 1;
  layout.rowReg = 0x28;
  if (!panel.begin(PINS, layout)) {
    Serial.print("RegSweep: begin() failed\r\n");
    return;
  }
  panel.fill(SM16380Panel::color(255, 255, 255));
  panel.show();
  Serial.printf("RegSweep: step %d of %d: B idle %s, command over the last %d A pulses%s\r\n", step, STEPS - 1,
                step < 16 ? "low" : "high", step % 16 + 1, hold ? " (held)" : "");
}

void loop() {
  static char line[8];
  static int len = 0;
  while (Serial.available()) {
    char c = Serial.read();
    if (c == 'h') {
      hold = true;
      Serial.printf("RegSweep: holding step %d\r\n", step);
    } else if (c == 'c') {
      hold = false;
      Serial.print("RegSweep: continuing\r\n");
    } else if (c >= '0' && c <= '9' && len < 7) {
      line[len++] = c;
    } else if ((c == '\r' || c == '\n') && len) {
      line[len] = 0;
      len = 0;
      int to = atoi(line);
      if (to >= 0 && to < STEPS) go(to);
    }
  }
  if (!hold && millis() > STEP_MS) go((step + 1) % STEPS);
  delay(10);
}
