// SM16380 stream encoder: turns a frame into the exact sequence of line states
// (one 16-bit word per bus cycle) that drives an SM16380 S-PWM panel.
//
// Hardware-free on purpose: SM16380_DMA.cpp streams these words with LCD_CAM +
// GDMA, so this header compiles on a PC as well.
//
// Modified for esPINDMD, see README.md: 1/64 scan, shift-register row drivers,
// the colour lane layouts of 1/64 panels and more register sets.
//
// Bus word bits (one per panel line):
//   0..5   R1 G1 B1 R2 G2 B2
//   6..10  A B C D E (row address, or row driver lines)
//   11     LAT
//   12     OE
//   13     CLK (a data bit, so the stream sets the shape of every panel clock)
//
// Protocol:
//   - Config: 32 registers, each written with the FPP/kingdo9 grammar
//     (VSYNC, LAT 14, then 00AA 01AA <reg> F003 0055 0155, latched over the last
//     5 clocks of the chain).
//   - Upload: rows x 16 slots x chips, a 16-bit word per pixel per chip
//     (level << 9), LAT on the last bit of the last chip, then VSYNC.
//   - Scan: CLK never stops (it is the PWM clock). One 4-clock OE pulse per row,
//     232 clocks per row. The next row is selected in the gap before the OE
//     pulse, from clock `advanceAt` of the row (204 by default) on.
//   - Row select, binary (a decoder such as the SM5166): the row address on
//     A-E, set at `advanceAt`.
//   - Row select, shift register (such as the SM5368 or the DP32020): a token
//     runs through the chain of row driver outputs. A shifts it on by one row,
//     with a 5-clock pulse centred in the gap before the OE pulse. C is the
//     token, high around the A pulse that selects row 0. B stays low, or with
//     RowB::Pulse rises 2 clocks before A and falls with it. This is row
//     address type 1 (and 2) of kingdo9/rpi-rgb-led-matrix_pwm_experiment.
//     The SM5368 (SDI = C, DCLK = A, OE = B, a "command" input) pulls DCLK
//     and OE up, so RowB::High keeps B at its idle level and invertA makes A
//     idle high with low pulses.
//   - The chip counts OE pulses to know its row; only a long held OE resets the
//     count. So an upload either holds OE (panel blanks briefly, count reset) or
//     keeps scanning through it ("continuous") and is padded to whole scan
//     passes, so the count and the row never drift apart. A held-OE upload
//     also flushes the shift-register row driver and loads a single token, so
//     it starts on row 0 like the chip.
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace sm16380 {

// One panel: 128 x 64, 16 columns per chip.
constexpr int PANEL_W = 128, PANEL_H = 64, CHIP_COLS = 16;
constexpr int MAX_PANELS = 3;
constexpr int ROW_CLKS = 232;    // panel clocks per row
constexpr int LOOK_BEHIND = 28;  // default gap: the next row is selected this many clocks before the OE pulse
constexpr int OE_CLKS = 4;
// Shift-register row drivers
constexpr int SHIFT_A_CLKS = 5;   // A pulse shifting the token on by one row
constexpr int SHIFT_B_LEAD = 2;   // RowB::Pulse and Latch: B rises this many clocks before A
constexpr int SHIFT_B_TRAIL = 2;  // RowB::Latch: B falls this many clocks after A
constexpr int FLUSH_PERIOD = 10;  // clocks per shift while flushing the row driver
constexpr int ROW_REG_BIT_CLKS = 4;  // SM5368 register write: clocks per bit (C set, then A for the last 2)
constexpr int ROW_REG_MAX_CMD = 16;  // most A pulses of the register command
// The range of advanceAt: after the OE pulse, and a gap that fits the pulses.
constexpr int MIN_ADVANCE_AT = 8, MAX_ADVANCE_AT = ROW_CLKS - 12;

constexpr uint16_t BUS_RGB = 0x3f;
constexpr int BUS_ADDR_SHIFT = 6;
constexpr uint16_t BUS_ADDR = 0x1f << BUS_ADDR_SHIFT;
constexpr uint16_t BUS_A = 1 << 6, BUS_B = 1 << 7, BUS_C = 1 << 8;
constexpr uint16_t BUS_LAT = 1 << 11, BUS_OE = 1 << 12, BUS_CLK = 1 << 13;
constexpr int BUS_LINES = 14;

// How the row driver selects a row.
enum class RowSelect : uint8_t { Binary, ShiftRegister };
// 1/64 scan: which colour lanes drive which columns of a panel. Split: one
// lane the left, the other the right half (4 chips each). First or Second:
// R1 G1 B1 or R2 G2 B2 the full width (8 chips). At 1/32 scan R1 G1 B1 always
// drive the top and R2 G2 B2 the bottom half.
enum class Lanes : uint8_t { Split, First, Second };
// Shift-register row drivers: B low all the time, pulsed ahead of A, high
// all the time, or Short: B high for 2 clocks, A high on the second, C (the
// token) on both, all falling together, as ESP32-HUB75-MatrixPanel-DMA and
// esp-hub75 drive the SM5368.
// Latch: B rises 2 clocks before A and falls 2 clocks after A has fallen,
// with C held for all of it, as DMD_STM32 drives the SM5368 (its OE latches
// the shift register into the outputs when it falls).
enum class RowB : uint8_t { Low, Pulse, High, Short, Latch };
// Register sets of the chips, see CFG below. Uniform: the red values of the
// default set for all three colours, for panels whose green and blue chips
// stay dark with their own values.
enum class Registers : uint8_t { Default, Hx6158, Hx6158H, Uniform };

// Register values [set][R, G, B][register]. The first one is overwritten with
// 0x0200 | (scan lines - 1).
//   Default: kingdo9 sm16380sh.profiles regtype2 (1/32 panels)
//   Hx6158:  regtype58, "P2.5 - SM16380SH - HX6158 - 1/64"
//   Hx6158H: regtype64, "P2.5 - SM16380SH - HX6158H - 1/64"
static const uint16_t CFG[3][3][32] = {
    {{0x021f, 0x0300, 0x0400, 0x0500, 0x0600, 0x072c, 0x0800, 0x0900, 0x0a02, 0x0b0c, 0x0c08,
      0x0d00, 0x0e05, 0x0f00, 0x1000, 0x1100, 0x1200, 0x1308, 0x1414, 0x1500, 0x1630, 0x1700,
      0x1801, 0x1904, 0x1a03, 0x1b14, 0x1c12, 0x1d00, 0x1e00, 0x1f0c, 0x2000, 0x2200},
     {0x021f, 0x0300, 0x0400, 0x0500, 0x0600, 0x072c, 0x0800, 0x0900, 0x0a02, 0x0b0c, 0x0c18,
      0x0d00, 0x0e05, 0x0f00, 0x1000, 0x1100, 0x1200, 0x1308, 0x1422, 0x1500, 0x1630, 0x1700,
      0x1801, 0x1903, 0x1a01, 0x1b14, 0x1c8f, 0x1d00, 0x1e00, 0x1f0c, 0x2000, 0x2200},
     {0x021f, 0x0300, 0x0400, 0x0500, 0x0600, 0x072c, 0x0800, 0x0900, 0x0a02, 0x0b0c, 0x0c30,
      0x0d00, 0x0e05, 0x0f00, 0x1000, 0x1100, 0x1200, 0x1308, 0x1432, 0x1500, 0x1630, 0x1700,
      0x1801, 0x1903, 0x1a01, 0x1b14, 0x1c8f, 0x1d00, 0x1e00, 0x1f0c, 0x2000, 0x2200}},
    {{0x023f, 0x0300, 0x0400, 0x0500, 0x0600, 0x0725, 0x0800, 0x0900, 0x0a02, 0x0b0c, 0x0c30,
      0x0d00, 0x0e05, 0x0f40, 0x1000, 0x1100, 0x1200, 0x1308, 0x1414, 0x1500, 0x1630, 0x1700,
      0x1803, 0x1905, 0x1a01, 0x1b14, 0x1c12, 0x1d00, 0x1e00, 0x1f0c, 0x2000, 0x2200},
     {0x023f, 0x0300, 0x0400, 0x0500, 0x0600, 0x0725, 0x0800, 0x0900, 0x0a02, 0x0b0c, 0x0c18,
      0x0d00, 0x0e05, 0x0f40, 0x1000, 0x1100, 0x1200, 0x1308, 0x1412, 0x1500, 0x1630, 0x1700,
      0x1802, 0x1904, 0x1a01, 0x1b14, 0x1c8f, 0x1d00, 0x1e00, 0x1f0c, 0x2000, 0x2200},
     {0x023f, 0x0300, 0x0400, 0x0500, 0x0600, 0x0725, 0x0800, 0x0900, 0x0a02, 0x0b0c, 0x0c24,
      0x0d00, 0x0e05, 0x0f40, 0x1000, 0x1100, 0x1200, 0x1308, 0x1412, 0x1500, 0x1630, 0x1700,
      0x1802, 0x1904, 0x1a01, 0x1b14, 0x1c8f, 0x1d00, 0x1e00, 0x1f0c, 0x2000, 0x2200}},
    {{0x023f, 0x0300, 0x0400, 0x0500, 0x0600, 0x0768, 0x0800, 0x0900, 0x0a02, 0x0b0c, 0x0c08,
      0x0d00, 0x0e05, 0x0f40, 0x1000, 0x1100, 0x1200, 0x1300, 0x1404, 0x1500, 0x162e, 0x1700,
      0x1803, 0x1907, 0x1a03, 0x1b14, 0x1c12, 0x1d00, 0x1e00, 0x1f0c, 0x2000, 0x2200},
     {0x023f, 0x0300, 0x0400, 0x0500, 0x0600, 0x0769, 0x0800, 0x0900, 0x0a02, 0x0b0c, 0x0c20,
      0x0d00, 0x0e05, 0x0f40, 0x1000, 0x1100, 0x1200, 0x1300, 0x1422, 0x1520, 0x162e, 0x1700,
      0x1801, 0x1907, 0x1a01, 0x1b14, 0x1c8f, 0x1d00, 0x1e00, 0x1f0c, 0x2000, 0x2200},
     {0x023f, 0x0300, 0x0400, 0x0500, 0x0600, 0x076b, 0x0800, 0x0900, 0x0a02, 0x0b0c, 0x0c18,
      0x0d00, 0x0e05, 0x0f40, 0x1000, 0x1100, 0x1200, 0x1300, 0x1412, 0x1520, 0x162e, 0x1700,
      0x1801, 0x1907, 0x1a01, 0x1b14, 0x1c8f, 0x1d00, 0x1e00, 0x1f0c, 0x2000, 0x2200}},
};

// Which corner panel of the arrangement the controller plugs into.
enum class Corner : uint8_t { TopLeft, TopRight, BottomLeft, BottomRight };

// A buffer of bus words.
struct Stream {
  uint16_t *buf;
  size_t cap, n;
};

// Where the panel's own scan is: the row its OE count is on, the clock within
// the row (while held OE runs: the clocks since it started), OE clocks left,
// whether a held-OE opener is still running, and whether the last row change
// was the wrap to row 0. Compared with memcmp, so the padding is a member.
struct ScanState {
  int row = 0, phase = 0, oeLeft = 0;
  bool opener = false, wrapped = false;
  uint8_t pad[2] = {};
};

// Panel p of the chain (0 = the one the controller plugs into) shows the
// 128 x 64 window at (ox, oy) of the picture, upside down when rot.
struct Placement {
  int ox, oy;
  bool rot;
};

class Encoder {
 public:
  // ---- geometry, set before setLayout()
  int rows = 32;  // scan lines: 32 or 64
  RowSelect rowSelect = RowSelect::Binary;
  Lanes laneLayout = Lanes::Split;
  bool swapHalves = false;  // 1/64 split: R1 G1 B1 the right half instead of the left
  RowB rowB = RowB::Low;
  bool invertA = false;  // shift-register row drivers: A idles high, pulses low
  bool allRows = false;  // shift-register row drivers, test: C stays high, every shift adds a token
  // SM5368 register write, sent with the config (see rowRegWrite). rowRegCmd:
  // A pulses with B high that store it, 0 = no write. rowRegOverlap: B is high
  // over the last rowRegCmd bits of the data (as LAT for the SM16380), else
  // over that many extra pulses after it.
  int rowRegCmd = 0;
  bool rowRegOverlap = true;
  uint8_t rowReg = 0x28;  // NovaStar's default: blanking voltage level 11
  int advanceAt = ROW_CLKS - LOOK_BEHIND;  // clock of the row at which the next row is selected
  Registers registers = Registers::Default;

  // ---- layout
  int panelsX = 1, panelsY = 1, nPanels = 1;
  int width = PANEL_W, height = PANEL_H;  // the whole picture
  int laneChips = 8;                      // chips of a colour lane in one panel
  int chainChips = 8;                     // chips of a colour lane in the whole chain
  // The first chip shifted out ends up in the panel farthest from the
  // controller (plain shift-register order). Inside a panel it is the left edge.
  bool firstShiftIsFar = true;
  Placement place[MAX_PANELS] = {{0, 0, false}};

  int scanClks() const { return ROW_CLKS * rows; }

  // Chain order -> grid cells. Rows run away from the controller's corner;
  // snake runs every other row back the other way, those panels mounted
  // upside down so short cables reach.
  void setLayout(int px, int py, Corner first, bool snake) {
    if (px < 1) px = 1;
    if (py < 1) py = 1;
    while (px * py > MAX_PANELS) (px >= py ? px : py)--;
    panelsX = px;
    panelsY = py;
    nPanels = px * py;
    width = PANEL_W * px;
    height = PANEL_H * py;
    laneChips = rows == 64 && laneLayout == Lanes::Split ? PANEL_W / 2 / CHIP_COLS : PANEL_W / CHIP_COLS;
    chainChips = laneChips * nPanels;
    bool top = first == Corner::TopLeft || first == Corner::TopRight;
    bool left = first == Corner::TopLeft || first == Corner::BottomLeft;
    for (int k = 0; k < nPanels; k++) {
      int r = k / px, i = k % px;
      bool back = snake && (r & 1);
      int gx = (left != back) ? i : px - 1 - i;
      int gy = top ? r : py - 1 - r;
      place[k] = {gx * PANEL_W, gy * PANEL_H, back};
    }
  }

  // ---- stream state
  const uint16_t *fb = nullptr;  // RGB444 (0x0RGB), width x height, row-major
  Stream *out = nullptr;
  ScanState sc = {};
  uint16_t lines = 0, prev = 0;  // line state now, and before the last change
  int busDiv = 16;               // 160 MHz / busDiv words per second
  int upK = 2;                   // words per panel clock during uploads (2 = fastest)
  bool overflow = false;
  uint32_t clocks = 0;           // panel clocks written

  // Config words per clock: 1.2 us per clock whatever the bus rate.
  int cfgK() const { return 8 * 24 / busDiv; }

  void reset() {
    sc = ScanState{};
    lines = prev = 0;
    clocks = 0;
  }

  // All 32 config registers, each followed by 2 ms with the clock stopped.
  // (The DMA driver writes configBegin() + configReg() and serves the pauses
  // from one shared buffer instead of storing them: same words on the bus.)
  void config() {
    configBegin();
    for (int i = 0; i < 32; i++) {
      configReg(i);
      put(lines, CONFIG_PAUSE_WORDS);
    }
  }
  void configBegin() {
    k_ = cfgK();
    lines &= ~(BUS_OE | BUS_LAT | BUS_RGB);
    // The row driver idles until the held-OE upload that follows flushes it
    if (rowSelect == RowSelect::ShiftRegister) lines = (lines & ~BUS_ADDR) | rowIdle();
  }
  void configReg(int i) {
    uint16_t scan = 0x0200 | (rows - 1);
    if (i == 0) rowRegWrite();
    if (i == 0) {
      writeReg(scan, scan, scan);
    } else if (registers == Registers::Uniform) {
      uint16_t r = CFG[0][0][i];
      writeReg(r, r, r);
    } else {
      const uint16_t(&set)[3][32] = CFG[(int)registers];
      writeReg(set[0][i], set[1][i], set[2][i]);
    }
  }
  static constexpr int CONFIG_PAUSE_WORDS = 2016 * 10;  // ~2 ms at the default 10 M words/s (the DMA driver scales it)

  // SM5368 register write: rowReg to every row driver of the cascade (8 rows
  // each, so rows / 8 chips), MSB first on C, each bit clocked in by A, B
  // low; B high over the last rowRegCmd pulses is the store command. The
  // command format is not documented: NovaStar's software writes this 8-bit
  // register (bits 2-5: blanking voltage, default 0x28), the waveform is a
  // guess modelled on the SM16380's LAT commands. The chain then holds
  // register bits until the next held-OE upload flushes it.
  int rowRegClks() const {
    if (rowSelect != RowSelect::ShiftRegister || rowRegCmd <= 0) return 0;
    return (rows + (rowRegOverlap ? 0 : rowRegCmd)) * ROW_REG_BIT_CLKS + 2 * ROW_REG_BIT_CLKS;
  }
  void rowRegWrite() {
    if (!rowRegClks()) return;
    const uint16_t aIdle = invertA ? BUS_A : 0;
    const int bits = rows, total = bits + (rowRegOverlap ? 0 : rowRegCmd);
    const int cmd = rowRegCmd < total ? rowRegCmd : total;
    auto hold = [&](uint16_t l, int n) {
      lines = (lines & ~(BUS_ADDR | BUS_RGB)) | l;
      while (n-- > 0) clk(false);
    };
    hold(aIdle, ROW_REG_BIT_CLKS);
    for (int i = 0; i < total; i++) {
      uint16_t l = aIdle;
      if (i < bits && (rowReg >> (7 - i % 8) & 1)) l |= BUS_C;
      if (i >= total - cmd) l |= BUS_B;
      hold(l, ROW_REG_BIT_CLKS / 2);
      hold(l ^ BUS_A, ROW_REG_BIT_CLKS / 2);
    }
    hold(aIdle, ROW_REG_BIT_CLKS);
    lines = (lines & ~BUS_ADDR) | rowIdle();
  }

  // Clocks of an upload's pixel data.
  size_t uploadClks() const { return (size_t)rows * 16 * chainChips * 16; }

  // The frame's upload. continuous: keep scanning through it (no blank) and
  // pad to whole scan passes; otherwise hold OE for the whole upload, which
  // blanks the panel for its length and resets the chip's row count.
  void upload(bool continuous) {
    k_ = upK;
    lines &= ~(BUS_LAT | BUS_RGB);
    uint32_t clocks0 = clocks;
    if (!continuous) {
      sc = ScanState{};
      sc.oeLeft = 1 << 30;
      sc.opener = true;
      if (rowSelect == RowSelect::Binary) setRow(0);
    }
    if (k_ == 2 && !(out->n & 1) && out->n + 2 * uploadClks() <= out->cap) {
      uploadData2();
    } else {
      for (int y = 0; y < rows; y++)
        for (int slot = 0; slot < 16; slot++)
          for (int c = 0; c < chainChips; c++) {
            uint16_t p1, p2;
            pixels(c, slot, y, p1, p2);
            bool last = c == chainChips - 1;
            for (int bit = 15; bit >= 0; bit--) {
              uint16_t d = (bit >= 9 && bit <= 12) ? lanes(p1, p2, bit - 9) : 0;
              tick<false>(d, last && bit == 0);
            }
          }
    }
    if (sc.opener) sc.oeLeft = 1;  // held OE: drop it on the next clock, which starts the scan
    tick<false>(0, false);
    lines |= BUS_LAT;  // VSYNC: LAT for 3 clocks
    for (int i = 0; i < 3; i++) tick<false>(0, false);
    lines &= ~BUS_LAT;
    // Continuous: scan on to a whole number of passes, so every upload starts
    // in the same scan state (and its control bits can be reused, see patch).
    if (continuous)
      while ((clocks - clocks0) % scanClks()) tick<false>(0, false);
  }

  // One full scan pass. From the same start state it is always the same
  // words and ends in the same state.
  void scanPass() {
    for (int i = 0, n = scanClks(); i < n; i++) tick<true>(0, false);
  }

  // Rewrite only the pixel bits of an upload encoded at upK = 2 (control
  // bits, clock and latches stay as they are).
  void patch(Stream &p) const {
    uint32_t *w = (uint32_t *)p.buf;
    const uint32_t keep = ~((uint32_t)BUS_RGB | (uint32_t)BUS_RGB << 16);
    for (int y = 0; y < rows; y++)
      for (int slot = 0; slot < 16; slot++)
        for (int k = 0; k < chainChips; k++) {
          uint16_t p1, p2;
          pixels(k, slot, y, p1, p2);
          uint32_t *c = w + ((y * 16 + slot) * chainChips + k) * 16 + 3;  // the clocks for bits 12..9
          for (int lb = 3; lb >= 0; lb--, c++) {
            uint32_t d = lanes(p1, p2, lb);
            *c = (*c & keep) | d | d << 16;
          }
        }
  }

  int pixIdx(int p, int lx, int ly) const {
    const Placement &q = place[p];
    return q.rot ? (q.oy + PANEL_H - 1 - ly) * width + q.ox + PANEL_W - 1 - lx : (q.oy + ly) * width + q.ox + lx;
  }
  // The panel chip c of the chain (0 = shifted first) sits in.
  int chipPanel(int c) const { return firstShiftIsFar ? nPanels - 1 - c / laneChips : c / laneChips; }

  // The pixels the two colour lanes carry for chip c of the chain, slot
  // (column within the chip) and row y of the upload, 0 for an unused lane.
  void pixels(int c, int slot, int y, uint16_t &p1, uint16_t &p2) const {
    int p = chipPanel(c), lx = (c % laneChips) * CHIP_COLS + slot;
    if (rows == 32) {
      p1 = fb[pixIdx(p, lx, y)];
      p2 = fb[pixIdx(p, lx, y + 32)];
    } else if (laneLayout == Lanes::Split) {
      uint16_t left = fb[pixIdx(p, lx, y)], right = fb[pixIdx(p, lx + PANEL_W / 2, y)];
      p1 = swapHalves ? right : left;
      p2 = swapHalves ? left : right;
    } else {
      uint16_t v = fb[pixIdx(p, lx, y)];
      p1 = laneLayout == Lanes::First ? v : 0;
      p2 = laneLayout == Lanes::Second ? v : 0;
    }
  }

  // Lane bits for level bit lb (0..3) of the pixels of lane 1 and lane 2.
  static uint16_t lanes(uint16_t p1, uint16_t p2, int lb) {
    return ((p1 >> (8 + lb)) & 1) | (((p1 >> (4 + lb)) & 1) << 1) | (((p1 >> lb) & 1) << 2) |
           (((p2 >> (8 + lb)) & 1) << 3) | (((p2 >> (4 + lb)) & 1) << 4) | (((p2 >> lb) & 1) << 5);
  }

 private:
  int k_ = 2;  // words per clock of the phase being written

  void put(uint16_t w, int count) {
    if (out->n + count > out->cap) {
      overflow = true;
      return;
    }
    uint16_t *p = out->buf + out->n;
    out->n += count;
    while (count-- > 0) *p++ = w;
  }

  // One panel clock: the line state during it in the low and the same with
  // CLK high in the high half.
  void clk(bool fast, uint32_t w) {
    if (fast || k_ == 2) {
      if (!(out->n & 1) && out->n + 2 <= out->cap) {  // one 32-bit store, low word first
        *(uint32_t *)(out->buf + out->n) = w;
        out->n += 2;
      } else {
        put((uint16_t)w, 1);
        put((uint16_t)(w >> 16), 1);
      }
    } else {
      // Slow: the old lines for the first quarter, the new ones from mid low
      // phase, then the high half, so nothing moves next to an edge.
      int low = k_ / 2, early = k_ / 4;
      put(prev, early);
      put((uint16_t)w, low - early);
      put((uint16_t)(w >> 16), k_ - low);
    }
    prev = (uint16_t)w;
    clocks++;
  }

  // A clock of plain lines, outside the scan (config).
  void clk(bool fast) { clk(fast, lines | (uint32_t)(lines | BUS_CLK) << 16); }

  void setRow(int row) { lines = (lines & ~BUS_ADDR) | (row << BUS_ADDR_SHIFT); }

  // The row driver lines between pulses.
  uint16_t rowIdle() const {
    return (invertA ? BUS_A : 0) | (rowB == RowB::High ? BUS_B : 0) | (allRows ? BUS_C : 0);
  }

  // Shift-register row driver lines at clock b of the gap before the OE
  // pulse (b < 0: before the gap). The A pulse is centred in the gap, C
  // covers it with a clock to spare on both sides on the change to row 0.
  uint16_t shiftLines(int b, bool wrapped) const {
    return (shiftPulses(b, wrapped) ^ (invertA ? BUS_A : 0)) | (rowIdle() & (BUS_B | BUS_C));
  }
  uint16_t shiftPulses(int b, bool wrapped) const {
    if (b < 0) return 0;
    if (rowB == RowB::Short) return shortPulse(b - (ROW_CLKS - advanceAt) / 2, wrapped);
    int a0 = (ROW_CLKS - advanceAt - SHIFT_A_CLKS) / 2;
    return pulseLines(b, a0, wrapped);
  }

  // Shift-register row driver lines at clock f of a held-OE upload: rows
  // shifts with C low clear the chain, one more with C high loads the token
  // for row 0. Then the lines idle until the scan starts.
  uint16_t flushLines(int f) const {
    return (flushPulses(f) ^ (invertA ? BUS_A : 0)) | (rowIdle() & (BUS_B | BUS_C));
  }
  uint16_t flushPulses(int f) const {
    int k = f / FLUSH_PERIOD, w = f % FLUSH_PERIOD;
    if (k > rows) return 0;
    if (rowB == RowB::Short) return shortPulse(w - 4, k == rows);
    return pulseLines(w, 3, k == rows);
  }
  // A pulse from clock a0, with B and C around it as rowB says, at clock t.
  uint16_t pulseLines(int t, int a0, bool token) const {
    int a1 = a0 + SHIFT_A_CLKS;
    bool lead = rowB == RowB::Pulse || rowB == RowB::Latch;
    int b0 = lead ? a0 - SHIFT_B_LEAD : a0, b1 = rowB == RowB::Latch ? a1 + SHIFT_B_TRAIL : a1;
    uint16_t l = 0;
    if (t >= a0 && t < a1) l |= BUS_A;
    if (lead && t >= b0 && t < b1) l |= BUS_B;
    if (token && t >= b0 - 1 && t < b1 + 1) l |= BUS_C;
    return l;
  }
  // RowB::Short at clock t of the pulse: B and C (with the token) at 0 and 1,
  // A at 1.
  static uint16_t shortPulse(int t, bool token) {
    if (t < 0 || t > 1) return 0;
    return BUS_B | (t == 1 ? BUS_A : 0) | (token ? BUS_C : 0);
  }
  int flushClks() const { return (rows + 1) * FLUSH_PERIOD; }

  // One clock of data with the row scan running alongside: updates the scan
  // state s and the lines L (as they are after the clock) and returns the
  // clock's two words. State in locals of the caller, so the hot upload loop
  // keeps it in registers.
  inline uint32_t step(ScanState &s, uint16_t &L, uint16_t data, bool latch) const {
    const bool shift = rowSelect == RowSelect::ShiftRegister;
    if (!s.opener) {
      if (s.phase == advanceAt) {
        s.row = s.row + 1 == rows ? 0 : s.row + 1;
        s.wrapped = s.row == 0;
        if (!shift) L = (L & ~BUS_ADDR) | (s.row << BUS_ADDR_SHIFT);
      }
      if (s.phase == 0 && s.oeLeft == 0) s.oeLeft = OE_CLKS;
      if (shift) L = (L & ~BUS_ADDR) | shiftLines(s.phase - advanceAt, s.wrapped);
    } else if (shift) {
      L = (L & ~BUS_ADDR) | flushLines(s.phase);
    }
    L = (L & ~BUS_RGB) | data;
    if (latch) L |= BUS_LAT;
    if (s.oeLeft > 0) L |= BUS_OE;
    uint32_t w = L | (uint32_t)(L | BUS_CLK) << 16;
    if (latch) L &= ~BUS_LAT;
    if (s.oeLeft > 0 && --s.oeLeft == 0) L &= ~BUS_OE;
    if (s.opener) {
      if (s.phase < flushClks()) s.phase++;
      if (s.oeLeft == 0) {
        s.opener = false;
        s.phase = advanceAt;
      }
    } else if (++s.phase >= ROW_CLKS) {
      s.phase = 0;
    }
    return w;
  }

  // One clock of data, with the row scan running alongside.
  template <bool FAST>
  void tick(uint16_t data, bool latch) {
    clk(FAST, step(sc, lines, data, latch));
  }

  void slowClocks(int n) {
    lines &= ~BUS_RGB;
    while (n-- > 0) clk(false);
  }

  void slowLatches(int n) {
    lines = (lines & ~BUS_RGB) | BUS_LAT;
    while (n-- > 0) clk(false);
    lines &= ~BUS_LAT;
  }

  // A config word to every chip in the chain, LAT over its last `latches` clocks.
  void wordRGB(uint16_t r, uint16_t g, uint16_t b, int latches) {
    const int n = chainChips * 16;
    for (int i = 0; i < n; i++) {
      uint16_t mask = (uint16_t)(0x8000 >> (i & 15));
      uint16_t on = 0;
      if (r & mask) on |= (1 << 0) | (1 << 3);
      if (g & mask) on |= (1 << 1) | (1 << 4);
      if (b & mask) on |= (1 << 2) | (1 << 5);
      if (i == n - latches) lines |= BUS_LAT;
      lines = (lines & ~BUS_RGB) | on;
      clk(false);
    }
    lines &= ~(BUS_LAT | BUS_RGB);
  }

  // FalconChristmas/fpp BBShiftPanel grammar for the SM16380.
  void writeReg(uint16_t r, uint16_t g, uint16_t b) {
    lines &= ~BUS_RGB;  // VSYNC
    clk(false);
    slowLatches(3);
    slowClocks(8);
    slowLatches(14);
    slowClocks(8);
    const uint16_t words[6][3] = {{0x00AA, 0x00AA, 0x00AA}, {0x01AA, 0x01AA, 0x01AA}, {r, g, b},
                                  {0xF003, 0xF003, 0xF003}, {0x0055, 0x0055, 0x0055}, {0x0155, 0x0155, 0x0155}};
    for (auto &w : words) {
      wordRGB(w[0], w[1], w[2], 5);
      slowClocks(8);
    }
  }

  // The upload's pixel data at k = 2: the same clocks as the generic loop in
  // upload(), with the state in locals and one 32-bit store per clock (with
  // the state in memory every store forced a reload: ~37 ms a frame on the S3).
  void uploadData2() {
    ScanState s = sc;
    uint16_t L = lines;
    uint32_t *o = (uint32_t *)(out->buf + out->n);
    for (int y = 0; y < rows; y++)
      for (int slot = 0; slot < 16; slot++)
        for (int c = 0; c < chainChips; c++) {
          uint16_t p1, p2;
          pixels(c, slot, y, p1, p2);
          bool last = c == chainChips - 1;
          // word = level << 9: bits 15..13 zero, 12..9 the level, 8..0 zero
          *o++ = step(s, L, 0, false);
          *o++ = step(s, L, 0, false);
          *o++ = step(s, L, 0, false);
          *o++ = step(s, L, lanes(p1, p2, 3), false);
          *o++ = step(s, L, lanes(p1, p2, 2), false);
          *o++ = step(s, L, lanes(p1, p2, 1), false);
          *o++ = step(s, L, lanes(p1, p2, 0), false);
          for (int bit = 8; bit >= 1; bit--) *o++ = step(s, L, 0, false);
          *o++ = step(s, L, 0, last);
        }
    sc = s;
    lines = prev = L;
    out->n = (uint16_t *)o - out->buf;
    clocks += uploadClks();
  }
};

}  // namespace sm16380
