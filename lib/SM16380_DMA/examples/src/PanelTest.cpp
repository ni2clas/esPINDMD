// PanelTest: test patterns and every layout option of the driver, set using
// a menu over the serial console (e.g. minicom). Each change restarts the
// driver, which also rewrites the configuration of the chips. Enter on an
// empty line shows the menu.
#include <Arduino.h>
#include <SM16380_DMA.h>
#include <driver/gpio.h>
#include <soc/gpio_reg.h>
#include <soc/io_mux_reg.h>
#include <soc/gpio_periph.h>

#include "ExamplePins.h"

using namespace sm16380;

SM16380Panel panel;
SM16380Layout layout = exampleLayout();
bool seamless = true;
int busDivider = 16;
int pattern = 0;
int movingRow = 0;
uint32_t movedAt = 0;

// Sweep: steps through every combination of the options that decide whether
// the panel lights up at all, SWEEP_MS each, until a key is pressed
const int SWEEP_COUNT = 4 * 4 * 2 * 2 * 2;
const uint32_t SWEEP_MS = 4000;
int sweepStep = 0;
bool sweeping = false;
uint32_t sweptAt = 0;

static const char *PATTERNS[] = {"bands",      "white",  "red",   "green", "blue",
                                 "moving row", "chips",  "rows of 8 (one at a time)"};
static const int PATTERN_COUNT = sizeof(PATTERNS) / sizeof(PATTERNS[0]);
static const char *ROW_B[] = {"low", "pulse", "high", "short", "latch"};
static const char *LANES[] = {"split", "first", "second"};
static const char *REGISTERS[] = {"default", "hx6158", "hx6158h", "uniform"};

static uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) { return SM16380Panel::color(r, g, b); }

static const uint16_t BAND_COLOURS[] = {rgb(255, 0, 0),   rgb(0, 255, 0),   rgb(0, 0, 255),   rgb(255, 255, 0),
                                        rgb(0, 255, 255), rgb(255, 0, 255), rgb(255, 128, 0), rgb(255, 255, 255)};

void draw() {
  int w = panel.width(), h = panel.height();
  panel.clear();
  switch (pattern) {
    case 0:  // 8 rows per band, each in its own colour: band n = rows 8n..8n+7
      for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) panel.setPixel(x, y, BAND_COLOURS[(y / 8) % 8]);
      break;
    case 1:
      panel.fill(rgb(255, 255, 255));
      break;
    case 2:
      panel.fill(rgb(255, 0, 0));
      break;
    case 3:
      panel.fill(rgb(0, 255, 0));
      break;
    case 4:
      panel.fill(rgb(0, 0, 255));
      break;
    case 5:  // a single white row, moving down every half second
      for (int x = 0; x < w; x++) panel.setPixel(x, movingRow, rgb(255, 255, 255));
      break;
    case 6:  // 16 columns per chip, each chip in its own colour
      for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) panel.setPixel(x, y, BAND_COLOURS[(x / 16) % 8]);
      break;
    case 7:  // one band of 8 rows at a time, white, moving every half second
      for (int y = (movingRow / 8) * 8; y < (movingRow / 8) * 8 + 8 && y < h; y++)
        for (int x = 0; x < w; x++) panel.setPixel(x, y, rgb(255, 255, 255));
      break;
  }
}

void printState() {
  SM16380Stats stats = panel.stats();
  Serial.printf(
      "PanelTest: pattern %s | scan 1/%d, rows %s, lanes %s%s, row change %d, B %s, A %s, registers %s, %s, "
      "bus divider %d, chain %s | %u uploads, %u restarts, %u overflows\r\n",
      PATTERNS[pattern], layout.scan, layout.rowSelect == RowSelect::Binary ? "binary" : "shift register",
      LANES[(int)layout.lanes], layout.swapHalves ? " (halves swapped)" : "", layout.advanceAt,
      ROW_B[(int)layout.rowB], layout.invertA ? "inverted" : "normal", REGISTERS[(int)layout.registers],
      seamless ? "seamless" : "blanking", busDivider, layout.firstShiftIsFar ? "normal" : "reversed", (unsigned)stats.uploads,
      (unsigned)stats.restarts, (unsigned)stats.overflows);
}

// Which HUB75 row line (A..E) carries each row driver signal of a shift
// register: the row clock (sent as A), the token (sent as C) and B. Panels
// route them differently; the remaining lines are held low as D and E.
static const char *HUB_LINES[] = {"A", "B", "C", "D", "E"};
int rowClockLine = 0, rowDataLine = 2, rowBLine = 1;

SM16380Pins mappedPins() {
  int8_t gpio[5] = {PINS.a, PINS.b, PINS.c, PINS.d, PINS.e};
#if defined(ARDUINO_ADAFRUIT_MATRIXPORTAL_ESP32S3)
  gpio[4] = 21;  // E, reaches the panel only with the address E jumper closed
#endif
  SM16380Pins p = PINS;
  int8_t *role[5] = {&p.a, &p.c, &p.b, &p.d, &p.e};  // clock, token, B, then the rest
  int line[3] = {rowClockLine, rowDataLine, rowBLine};
  bool used[5] = {};
  for (int i = 0; i < 3; i++) {
    *role[i] = used[line[i]] ? -1 : gpio[line[i]];
    used[line[i]] = true;
  }
  for (int i = 3, l = 0; i < 5; i++) {
    while (l < 5 && used[l]) l++;
    *role[i] = l < 5 ? gpio[l] : -1;
    if (l < 5) used[l] = true;
  }
  return p;
}

void restart() {
  panel.end();
  panel.setSeamless(seamless);
  panel.setBusDivider(busDivider);
  if (!panel.begin(mappedPins(), layout)) {
    Serial.print("PanelTest: begin() refused this layout, see the log level ERROR output\r\n");
    return;
  }
  draw();
  panel.show();
}

// Whether bus line i (R1 G1 B1 R2 G2 B2 A B C D E LAT OE CLK) stays low with
// this layout, so a probe finding it unchanged is no fault.
bool unusedLine(int i) {
  bool shift = layout.rowSelect == RowSelect::ShiftRegister;
  if (layout.scan == 64 && layout.lanes == Lanes::First && i >= 3 && i <= 5) return true;
  if (layout.scan == 64 && layout.lanes == Lanes::Second && i <= 2) return true;
  if (shift && (i == 9 || i == 10)) return true;  // D, E
  if (shift && i == 7 && layout.rowB == RowB::Low) return true;  // B
  if (!shift && layout.scan == 32 && i == 10) return true;  // E
  return false;
}

// Samples the levels at the pads of every bus pin while the driver runs and
// uploads the picture again and again:
// how often each pin was high and how often it changed. A pin that never
// changes is stuck, e.g. not driven or shorted.
void probePins() {
  static const char *NAMES[] = {"R1", "G1", "B1", "R2", "G2", "B2", "A", "B", "C", "D", "E", "LAT", "OE", "CLK"};
  const SM16380Pins P = mappedPins();
  const int8_t pins[] = {P.r1, P.g1, P.b1, P.r2, P.g2, P.b2, P.a, P.b, P.c, P.d, P.e, P.lat, P.oe, P.clk};
  const int n = sizeof(pins) / sizeof(pins[0]);
  Serial.print("PanelTest: checking the pin levels...\r\n");
  for (int i = 0; i < n; i++)
    if (pins[i] >= 0) PIN_INPUT_ENABLE(GPIO_PIN_MUX_REG[pins[i]]);
  uint32_t high[14] = {}, changes[14] = {};
  const uint32_t samples = 200000;
  uint64_t last = 0;
  for (uint32_t s = 0; s < samples; s++) {
    // A new upload every 20000 samples, so the data lines and LAT move too
    if (s % 20000 == 0) panel.show();
    uint64_t in = REG_READ(GPIO_IN_REG) | (uint64_t)REG_READ(GPIO_IN1_REG) << 32;
    for (int i = 0; i < n; i++) {
      if (pins[i] < 0) continue;
      bool v = (in >> pins[i]) & 1;
      high[i] += v;
      if (s && v != ((last >> pins[i]) & 1)) changes[i]++;
    }
    last = in;
  }
  Serial.printf("PanelTest: pin levels over %u samples (high %%, changes):\r\n", (unsigned)samples);
  for (int i = 0; i < n; i++) {
    if (pins[i] < 0) {
      Serial.printf("  %-3s  not connected\r\n", NAMES[i]);
      continue;
    }
    Serial.printf("  %-3s GPIO %2d  %5.1f %%  %8u changes%s\r\n", NAMES[i], pins[i], 100.0 * high[i] / samples,
                  (unsigned)changes[i], changes[i] ? "" : unusedLine(i) ? "  (unused by this layout)" : "  <- stuck");
  }
}

// Sets the options of combination n of the sweep, the register set and B
// change fastest, then A, seamless and the bus divider.
void applySweep(int n) {
  layout.registers = (Registers)(n % 4);
  layout.rowB = (RowB)(n / 4 % 4);
  layout.invertA = n / 16 % 2;
  seamless = n / 32 % 2 == 0;
  busDivider = n / 64 % 2 ? 24 : 16;
}

void sweepTo(int n) {
  sweepStep = (n + SWEEP_COUNT) % SWEEP_COUNT;
  applySweep(sweepStep);
  Serial.printf("PanelTest: sweep %d of %d\r\n", sweepStep + 1, SWEEP_COUNT);
  restart();
  printState();
  sweptAt = millis();
}

// The menu: every option with its current value. An option either picks one
// of its choices or takes a number in min..max. Options that change the
// layout restart the driver.
static const char *OFF_ON[] = {"off", "on"};
static const char *SCANS[] = {"1/32", "1/64"};
static const char *ROW_DRIVERS[] = {"binary", "shift register"};
static const char *A_MODES[] = {"normal", "inverted"};
static const char *UPLOADS[] = {"seamless", "blanking"};
static const char *CHAINS[] = {"normal", "reversed"};
static const char *REG_CMD_POS[] = {"over last bits", "after data"};

struct Option {
  const char *name;
  const char *const *choices;  // nullptr: a number in min..max
  int min, max;                // choices: max is the number of choices - 1
  int (*get)();
  void (*set)(int);
  bool restarts;
};

static const Option OPTIONS[] = {
    {"Test pattern", PATTERNS, 0, PATTERN_COUNT - 1, [] { return pattern; },
     [](int v) {
       pattern = v;
       movingRow = 0;
       draw();
       panel.show();
     },
     false},
    {"Scan lines", SCANS, 0, 1, [] { return (int)(layout.scan == 64); },
     [](int v) {
       layout.scan = v ? 64 : 32;
       if (v) layout.rowSelect = RowSelect::ShiftRegister;  // 1/64 needs a shift register
     },
     true},
    {"Row driver", ROW_DRIVERS, 0, 1, [] { return (int)(layout.rowSelect == RowSelect::ShiftRegister); },
     [](int v) {
       layout.rowSelect = v ? RowSelect::ShiftRegister : RowSelect::Binary;
       if (!v) layout.scan = 32;  // a binary row address only reaches 32 rows
     },
     true},
    {"Colour lanes (1/64)", LANES, 0, 2, [] { return (int)layout.lanes; }, [](int v) { layout.lanes = (Lanes)v; },
     true},
    {"Swap halves (1/64)", OFF_ON, 0, 1, [] { return (int)layout.swapHalves; },
     [](int v) { layout.swapHalves = v; }, true},
    {"B line (shift register)", ROW_B, 0, 4, [] { return (int)layout.rowB; }, [](int v) { layout.rowB = (RowB)v; },
     true},
    {"A line (shift register)", A_MODES, 0, 1, [] { return (int)layout.invertA; },
     [](int v) { layout.invertA = v; }, true},
    {"Register set", REGISTERS, 0, 3, [] { return (int)layout.registers; },
     [](int v) { layout.registers = (Registers)v; }, true},
    {"Row change clock", nullptr, MIN_ADVANCE_AT, MAX_ADVANCE_AT, [] { return layout.advanceAt; },
     [](int v) { layout.advanceAt = v; }, true},
    {"Upload", UPLOADS, 0, 1, [] { return (int)!seamless; }, [](int v) { seamless = !v; }, true},
    {"Bus divider", nullptr, 12, 64, [] { return busDivider; }, [](int v) { busDivider = v; }, true},
    {"Chain order", CHAINS, 0, 1, [] { return (int)!layout.firstShiftIsFar; },
     [](int v) { layout.firstShiftIsFar = !v; }, true},
    {"Row clock on line", HUB_LINES, 0, 4, [] { return rowClockLine; }, [](int v) { rowClockLine = v; }, true},
    {"Row data on line", HUB_LINES, 0, 4, [] { return rowDataLine; }, [](int v) { rowDataLine = v; }, true},
    {"Row B on line", HUB_LINES, 0, 4, [] { return rowBLine; }, [](int v) { rowBLine = v; }, true},
    {"All rows on (row test)", OFF_ON, 0, 1, [] { return (int)layout.allRows; },
     [](int v) { layout.allRows = v; }, true},
    {"Row driver register cmd", nullptr, 0, sm16380::ROW_REG_MAX_CMD, [] { return layout.rowRegCmd; },
     [](int v) { layout.rowRegCmd = v; }, true},
    {"Register cmd B position", REG_CMD_POS, 0, 1, [] { return (int)!layout.rowRegOverlap; },
     [](int v) { layout.rowRegOverlap = !v; }, true},
    {"Row driver register", nullptr, 0, 255, [] { return (int)layout.rowReg; },
     [](int v) { layout.rowReg = v; }, true},
};
static const int OPTION_COUNT = sizeof(OPTIONS) / sizeof(OPTIONS[0]);

int editing = -1;  // the option whose value is asked for, -1: none
char line[16];
int lineLen = 0;

void prompt() {
  if (editing < 0) {
    Serial.printf("Option (1-%d, x, v, z, Enter = menu): ", OPTION_COUNT);
    return;
  }
  const Option &o = OPTIONS[editing];
  if (o.choices)
    Serial.printf("%s (1-%d, Enter = keep): ", o.name, o.max + 1);
  else
    Serial.printf("%s (%d-%d, Enter = keep): ", o.name, o.min, o.max);
}

void menu() {
  Serial.print("\r\nPanelTest menu\r\n");
  for (int i = 0; i < OPTION_COUNT; i++) {
    const Option &o = OPTIONS[i];
    if (o.choices)
      Serial.printf("  %2d  %-24s %s\r\n", i + 1, o.name, o.choices[o.get()]);
    else
      Serial.printf("  %2d  %-24s %d\r\n", i + 1, o.name, o.get());
  }
  SM16380Stats stats = panel.stats();
  Serial.printf(
      "   x  Rewrite the config of the chips\r\n"
      "   v  Check the pin levels\r\n"
      "   z  Sweep the register set, B, A, upload and bus divider (any key stops it), , and . step through it\r\n"
      "  %u uploads, %u restarts, %u overflows\r\n",
      (unsigned)stats.uploads, (unsigned)stats.restarts, (unsigned)stats.overflows);
}

void ask(int option) {
  editing = option;
  const Option &o = OPTIONS[option];
  if (o.choices) {
    for (int i = 0; i <= o.max; i++) Serial.printf("  %d  %s%s\r\n", i + 1, o.choices[i], i == o.get() ? "  (current)" : "");
  } else {
    Serial.printf("  currently %d\r\n", o.get());
  }
}

// A line from the menu: an option number, an action, or the value of the
// option being edited
void handleLine() {
  line[lineLen] = 0;
  bool empty = lineLen == 0;
  char *end;
  long n = strtol(line, &end, 10);
  bool number = !empty && *end == 0;
  lineLen = 0;

  if (editing >= 0) {
    const Option &o = OPTIONS[editing];
    editing = -1;
    if (empty) {
      menu();
      return;
    }
    int v = o.choices ? n - 1 : n;
    if (!number || v < o.min || v > o.max) {
      Serial.print("PanelTest: not a valid value\r\n");
      menu();
      return;
    }
    o.set(v);
    if (o.restarts) restart();
    menu();
    return;
  }
  if (empty) {
    menu();
  } else if (number && n >= 1 && n <= OPTION_COUNT) {
    ask(n - 1);
  } else if (!strcmp(line, "x")) {
    restart();
    menu();
  } else if (!strcmp(line, "v")) {
    probePins();
  } else if (!strcmp(line, "z")) {
    sweeping = true;
    Serial.printf("PanelTest: sweeping %d combinations, %u s each, any key stops\r\n", SWEEP_COUNT,
                  (unsigned)(SWEEP_MS / 1000));
    sweepTo(sweepStep);
    return;  // no prompt while sweeping
  } else if (!strcmp(line, ",")) {
    sweepTo(sweepStep - 1);
  } else if (!strcmp(line, ".")) {
    sweepTo(sweepStep + 1);
  } else {
    Serial.print("PanelTest: unknown option\r\n");
  }
}

void setup() {
  Serial.begin(115200);
  delay(1000);
  restart();
  delay(3000);  // time for the serial console to connect
  probePins();
  menu();
  prompt();
}

void loop() {
  if ((pattern == 5 || pattern == 7) && millis() - movedAt >= 500) {
    movedAt = millis();
    movingRow = (movingRow + (pattern == 7 ? 8 : 1)) % panel.height();
    draw();
    panel.show();
  }
  if (sweeping && millis() - sweptAt >= SWEEP_MS) {
    if (sweepStep + 1 < SWEEP_COUNT) {
      sweepTo(sweepStep + 1);
    } else {
      sweeping = false;
      Serial.print("PanelTest: sweep done\r\n");
      menu();
      prompt();
    }
  }
  static char lastKey = 0;
  while (Serial.available()) {
    char key = Serial.read();
    if (sweeping) {
      // Any key stops the sweep and keeps the combination shown
      sweeping = false;
      Serial.printf("PanelTest: sweep stopped at %d of %d\r\n", sweepStep + 1, SWEEP_COUNT);
      menu();
      prompt();
      lastKey = key;
      continue;
    }
    if (key == '\n' && lastKey == '\r') {  // CRLF: the line was handled at CR
      lastKey = key;
      continue;
    }
    lastKey = key;
    if (key == '\r' || key == '\n') {
      Serial.print("\r\n");
      handleLine();
      if (!sweeping) prompt();
    } else if ((key == '\b' || key == 0x7f) && lineLen > 0) {
      lineLen--;
      Serial.print("\b \b");
    } else if (key >= ' ' && key < 0x7f && lineLen < (int)sizeof(line) - 1) {
      line[lineLen++] = key;
      Serial.print(key);  // echo, the console doesn't
    }
  }
}
