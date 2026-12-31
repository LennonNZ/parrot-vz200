// frame.h -- frame-kernel picture for the VZ200 plugin (v0.3.0).
//
// The Parrot docs recommend the frame kernel (cvframes) for emulators:
// one command list per TV frame, ~1,800 VRAM bytes a frame, instead of
// the screen kernel's canvas lists. On a real cart the screen kernel
// tore into random character blocks when a VZ frame changed most of
// the screen (VZANITY); the frame kernel is what the cart's own
// emulator plugins use. This header is the example's diff() adapted:
// keep `want` (pattern+colour tables, Graphics II bitmap, names set
// once by frame_names_list) and `shown` (what the console has once
// every published list has run), and each frame send the differing
// bytes that fit the blank + active parts' cycle budgets. Anything
// that doesn't fit stays differing and goes in a later frame, so the
// picture converges coherently instead of tearing.
//
// Plain C, no Pico dependencies: main.c and the host test share it.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "dac3.h"

// Coleco colours (same numbering as the SDK canvas, vdp.h)
enum { FC_BLACK = 1, FC_MGREEN, FC_LGREEN, FC_DBLUE, FC_LBLUE, FC_DRED,
       FC_CYAN, FC_MRED, FC_LRED, FC_DYELLOW, FC_LYELLOW, FC_DGREEN,
       FC_MAGENTA, FC_GRAY, FC_WHITE };

#define FRAME_TABLE 6144            // pattern table, then colour table
#define FRAME_PATTERN 0x0000
#define FRAME_COLOUR 0x2000
#define FRAME_NAMES 0x1800          // frame kernel's name table
#define FRAME_LIST_MAX 0x1000       // CVF_LIST_MAX

static uint8_t frame_want[2 * FRAME_TABLE];
static uint8_t frame_shown[2 * FRAME_TABLE];
static uint32_t frame_cursor;

// The SDK 6x8 font glyphs (cvfont.c, linked by cvfont_use on the cart
// and directly in the host test): space first, 8 rows, bit 7 left.
extern const uint8_t cvfont[95][8];

// Stamp one glyph row of `text` into a 256-pixel row of Coleco colours
// at x, in fg (background pixels left as the caller filled them).
// glyph_row 0..7. Cells are 6 wide; keep one fg/bg pair along a text
// row so no 8x1 segment needs a third colour.
static inline void frame_stamp(uint8_t *row, int x, int glyph_row,
                               const char *text, uint8_t fg) {
  for (const char *s = text; *s; s++, x += 6) {
    int ch = (unsigned char)*s;
    if (ch < 32 || ch > 126) ch = '?';
    uint8_t bits = cvfont[ch - 32][glyph_row & 7];
    for (int b = 0; b < 6; b++)
      if ((bits & (0x80 >> b)) && x + b >= 0 && x + b < 256)
        row[x + b] = fg;
  }
}

// Encode one 256-pixel row (Coleco colours) into want at screen row y:
// each 8x1 segment keeps its two commonest colours, other pixels take
// the commonest (the VDP allows two colours a segment).
static inline void frame_encode_row(int y, const uint8_t *px) {
  for (int tx = 0; tx < 32; tx++) {
    int count[16] = {0};
    for (int b = 0; b < 8; b++) count[px[tx * 8 + b] & 15]++;
    int c1 = 1, c2 = -1;
    for (int i = 1; i < 16; i++) if (count[i] > count[c1]) c1 = i;
    for (int i = 1; i < 16; i++)
      if (i != c1 && (c2 < 0 || count[i] > count[c2])) c2 = i;
    if (c2 < 0) c2 = c1;
    uint8_t bits = 0;
    for (int b = 0; b < 8; b++) {
      uint8_t p = px[tx * 8 + b] & 15;
      if (p == c1 && c1 != c2) bits |= (uint8_t)(0x80 >> b);
      else if (p != c2 && c1 != c2 && p != c1) bits |= (uint8_t)(0x80 >> b);
    }
    const int i = (y / 8 * 32 + tx) * 8 + (y & 7);
    frame_want[i] = bits;
    // colour byte: high nibble = pattern-1 colour, low = pattern-0;
    // canvas black (1) is sent as 0, the backdrop, as the SDK does
    frame_want[FRAME_TABLE + i] =
        (uint8_t)(((c1 == FC_BLACK ? 0 : c1) << 4) |
                  (c2 == FC_BLACK ? 0 : c2));
  }
}

// First list: names (tile i at place i in each third) so the tables
// are a plain bitmap. Idempotent: safe for the console to run again
// while the plugin is busy (SD scan, zip inflate).
static inline size_t frame_names_list(uint8_t *list) {
  size_t len = 0;
  list[len++] = 0;                              // nothing in the blank part
  for (int third = 0; third < 3; third++)
    for (int half = 0; half < 2; half++) {
      const uint16_t address =
          (uint16_t)(FRAME_NAMES + 256 * third + 128 * half);
      list[len++] = 1;
      list[len++] = (uint8_t)address;
      list[len++] = (uint8_t)(address >> 8 | 0x40);
      list[len++] = 128;
      for (int i = 0; i < 128; i++) list[len++] = (uint8_t)(128 * half + i);
    }
  list[len++] = 0;
  return len;
}

// List costs in Z80 cycles (gbkernel.asm header, via examples/frames)
#define FRAME_T (262 * 228)
#define FRAME_BLANK_LIMIT (70 * 228 - 2000)
#define FRAME_LIST_LIMIT (FRAME_T - 4000)
#define FRAME_RUN_T 106
#define FRAME_PSG_T(n) (75 + 52 * (n))
#define FRAME_END_T 54

typedef struct { uint8_t *list; size_t len; uint32_t cost; } frame_out_t;

static inline void frame_diff(frame_out_t *o, uint32_t limit,
                              uint32_t per_byte) {
  for (uint32_t scanned = 0; scanned < 2 * FRAME_TABLE;) {
    const uint32_t i = frame_cursor;
    const uint32_t table_end = i < FRAME_TABLE ? FRAME_TABLE : 2 * FRAME_TABLE;
    if (frame_want[i] == frame_shown[i]) {
      frame_cursor = (frame_cursor + 1) % (2 * FRAME_TABLE);
      scanned++;
      continue;
    }
    if (o->cost + FRAME_RUN_T + per_byte > limit) return;
    uint32_t n = 0, same = 0;
    while (n < 255 && i + n < table_end &&
           o->cost + FRAME_RUN_T + per_byte * (n + 1) <= limit &&
           o->len + 4 + n + 1 < FRAME_LIST_MAX) {
      same = frame_want[i + n] == frame_shown[i + n] ? same + 1 : 0;
      if (same == 4) break;
      n++;
    }
    n -= same == 4 ? 3 : same;
    if (!n) return;
    const uint16_t address =
        (uint16_t)(i < FRAME_TABLE ? FRAME_PATTERN + i
                                   : FRAME_COLOUR + i - FRAME_TABLE);
    o->list[o->len++] = 1;
    o->list[o->len++] = (uint8_t)address;
    o->list[o->len++] = (uint8_t)(address >> 8 | 0x40);
    o->list[o->len++] = (uint8_t)n;
    memcpy(o->list + o->len, frame_want + i, n);
    memcpy(frame_shown + i, frame_want + i, n); // so once this list runs
    o->len += n;
    o->cost += FRAME_RUN_T + per_byte * n;
    frame_cursor = (i + n) % (2 * FRAME_TABLE);
    scanned += n;
  }
}

// One frame's list: the whole PSG state every frame (a byte read wrong
// on the bus then lasts a frame, not until RESET), then differing VRAM
// bytes in the blank part (23 cycles/byte) and the active part (31).
// Absolute writes only: safe to run twice.
static inline size_t frame_build_list(uint8_t *list, const uint8_t psg[10]) {
  frame_out_t o = {list, 0, 480};               // kernel's frame start
  o.list[o.len++] = 2;
  o.list[o.len++] = 10;
  memcpy(o.list + o.len, psg, 10);
  o.len += 10;
  o.cost += FRAME_PSG_T(10);
  frame_diff(&o, FRAME_BLANK_LIMIT, 23);
  o.list[o.len++] = 0;
  o.cost += FRAME_END_T;
  frame_diff(&o, FRAME_LIST_LIMIT, 31);
  o.list[o.len++] = 0;
  return o.len;
}

// Silence for all PSG voices (examples/frames' psg array, voice 0 off)
static const uint8_t frame_psg_silence[10] = {
    0x8E, 0x0F, 0x9F, 0xA0, 0x00, 0xBF, 0xC0, 0x00, 0xDF, 0xFF};

// ---- back-to-back sample lists (v0.4.0, timing/DAC rework v0.8.0) ----
// Real speaker waveform through the PSG-as-DAC (examples/samples):
// 100 samples a list, lists longer than a frame, blank part empty,
// picture diff runs fill the time between samples. The list period
// is the sample clock.
//
// v0.8.0 static fix, measured on the v0.7.0 chain:
//  * Sample timing is now exact. Fills used to land 0-31 T early
//    (run granularity), jittering every sample (-30 dB at 1 kHz,
//    -24 dB at 2 kHz), and the tail fill left the last sample held
//    1215 T (2.04 sample periods) once a list. Now each interval
//    is exactly 616 T (PSG 231 + one 9-byte run 385), the park
//    bytes ride as PSG filler in four intervals (three 609 T with
//    a period latch+data pair, run 3; one 619 T with the noise
//    byte, run 5 -- pairs must stay consecutive, a data byte after
//    volume writes would land on the latched volume register),
//    and the tail is one 1-byte run: period 61899 T, 5783
//    samples/s, boundary hold 933 T (the
//    796 T of kernel/blank/end overhead cannot be absorbed at
//    this rate; 933 is near that floor). Picture bytes a list go
//    up, not down (870 vs ~800), and the longer period is CPU
//    headroom; VZ cycles a list scale with the period, so pitch
//    and game speed are unchanged.
//  * The DAC triple and write order are chosen per sample from
//    generated candidates minimising the partial-sum error
//    of the three writes 52 T apart. Fixed triple/order measured
//    -8.7 dB error/signal on random levels; this is -17.8 dB.
//  * Idle silence (v0.6.0) is now a faded gate with hysteresis
//    instead of a whole-list switch to 0xFFF, which clicked at
//    list rate on quiet material and at every start/stop. Gain
//    ramps over 128 samples toward silence (level 0) after 30
//    quiet lists, and back up on the first active list. The
//    parked period-1 carrier (111.9 kHz, aliasing to 15.86 kHz
//    in 48 kHz captures) is inherent to the PSG-as-DAC while
//    sound plays; the gate removes it in silence.
#define FRAME_SAMPLES 100
#define FRAME_LIST_T 61440 // commands; +459 kernel = 61899 period
#define FRAME_PERIOD_T (FRAME_LIST_T + 354 + 105)
static uint32_t frame_refresh;
static bool frame_dirty = true; // want may differ from shown

typedef struct { uint8_t *list; size_t len; uint32_t cost; } frame_sout_t;
static inline void frame_srun(frame_sout_t *o, uint32_t i, uint32_t n) {
  const uint16_t address =
      (uint16_t)(i < FRAME_TABLE ? FRAME_PATTERN + i
                                 : FRAME_COLOUR + i - FRAME_TABLE);
  o->list[o->len++] = 1;
  o->list[o->len++] = (uint8_t)address;
  o->list[o->len++] = (uint8_t)(address >> 8 | 0x40);
  o->list[o->len++] = (uint8_t)n;
  memcpy(o->list + o->len, frame_want + i, n);
  memcpy(frame_shown + i, frame_want + i, n);
  o->len += n;
  o->cost += 106 + 31 * n;
}
// Exactly n picture bytes in one run (exact sample timing): dirty
// bytes if any, else refresh bytes the console already has. A run
// that would cross a table end backs up and resends a few bytes,
// rather than splitting into two runs and breaking the timing.
static inline void frame_fill_exact(frame_sout_t *o, uint32_t n) {
  uint32_t scanned = 0;
  while (frame_dirty && scanned < 2 * FRAME_TABLE &&
         frame_want[frame_cursor] == frame_shown[frame_cursor]) {
    frame_cursor = (frame_cursor + 1) % (2 * FRAME_TABLE);
    scanned++;
  }
  if (scanned == 2 * FRAME_TABLE) frame_dirty = false;
  uint32_t i;
  if (frame_dirty) i = frame_cursor;
  else { i = frame_refresh; frame_refresh = (frame_refresh + n) % (2 * FRAME_TABLE); }
  const uint32_t end = i < FRAME_TABLE ? FRAME_TABLE : 2 * FRAME_TABLE;
  if (i + n > end) i = end - n;
  frame_srun(o, i, n);
  if (frame_dirty) frame_cursor = (i + n) % (2 * FRAME_TABLE);
}
// DAC state across lists: attenuations last written, gate gain.
static uint8_t dac_att[3] = {15, 15, 15};
static int dac_gain;        // 0..256, 0 = silence (level 0)
static int dac_quiet_lists; // consecutive quiet lists
static bool dac_open;       // gate target: playing
// Ladder in 1/512 units (dac3.h's measured levels), for costs.
static const int16_t dac_lq[3][16] = {
    {512, 405, 324, 260, 206, 162, 126, 98, 71, 55, 43, 34, 27, 22, 16, 0},
    {512, 400, 314, 248, 201, 159, 124, 96, 70, 54, 42, 33, 27, 21, 16, 0},
    {512, 409, 319, 252, 202, 154, 120, 96, 73, 57, 43, 35, 27, 22, 17, 0}};
static int dac_nearest(int ch, int want) { // attenuation nearest want
  int best = 15, bd = 0x7fffffff;
  for (int a = 0; a < 16; a++) {
    int d = dac_lq[ch][a] - want; if (d < 0) d = -d;
    if (d < bd) { bd = d; best = a; }
  }
  return best;
}
// One sample's three volume writes, triple + order chosen to keep
// the two partial sums (held 52 T each) and the final level (held
// the rest of the interval) nearest the wanted level. Candidates
// are generated, not tabled (RAM): every tone-0 attenuation that
// can reach the level, tone-1 near half the remainder +-2 steps,
// tone-2 nearest the rest -- modelled -17.6 dB on random levels,
// against -17.8 dB for a 16-candidate table and -18.0 dB optimal.
static int dac_last_level = -1, dac_last_t, dac_last_o;
static inline void frame_dac_sample(frame_sout_t *o, int level) {
  if (level < 0) level = 0;
  if (level > 511) level = 511;
  static const uint8_t order[6][3] = {{0,1,2},{0,2,1},{1,0,2},
                                      {1,2,0},{2,0,1},{2,1,0}};
  int best_t, best_o;
  if (level == dac_last_level) { // steady level: stay on the triple
    best_t = dac_last_t; best_o = dac_last_o;
  } else {
    const int want = level * 1229 / 511; // 2.40 in 1/512 units
    const int prev = dac_lq[0][dac_att[0]] + dac_lq[1][dac_att[1]] +
                     dac_lq[2][dac_att[2]];
    int best_cost = 0x7fffffff;
    best_t = 0xFFF; best_o = 0;
    for (int a0 = 0; a0 < 16; a0++) {
      if (dac_lq[0][a0] > want + 64 || dac_lq[0][a0] < want - 1088)
        continue;
      const int rem = want - dac_lq[0][a0];
      const int a1best = dac_nearest(1, rem / 2);
      for (int da = -2; da <= 2; da++) {
        int a1 = a1best + da;
        if (a1 < 0) a1 = 0;
        if (a1 > 15) a1 = 15;
        const int a2 = dac_nearest(2, rem - dac_lq[1][a1]);
        const int a[3] = {a0, a1, a2};
        int d[3], fin = 0;
        for (int ch = 0; ch < 3; ch++) {
          d[ch] = dac_lq[ch][a[ch]] - dac_lq[ch][dac_att[ch]];
          fin += dac_lq[ch][a[ch]];
        }
        const int ferr = fin - want;
        const int base = 492 * ferr * ferr;
        if (base >= best_cost) continue;
        for (int oi = 0; oi < 6; oi++) {
          const int p1 = prev + d[order[oi][0]] - want;
          const int p2 = p1 + d[order[oi][1]];
          const int cost = 52 * (p1 * p1 + p2 * p2) + base;
          if (cost < best_cost) {
            best_cost = cost;
            best_t = (a0 << 8) | (a1 << 4) | a2;
            best_o = oi;
          }
        }
      }
    }
    dac_last_level = level; dac_last_t = best_t; dac_last_o = best_o;
  }
  const uint8_t byte[3] = {(uint8_t)(0x90 | (best_t >> 8)),
                           (uint8_t)(0xB0 | ((best_t >> 4) & 15)),
                           (uint8_t)(0xD0 | (best_t & 15))};
  o->list[o->len++] = 2;
  o->list[o->len++] = 3;
  for (int i = 0; i < 3; i++) o->list[o->len++] = byte[order[best_o][i]];
  o->cost += FRAME_PSG_T(3);
  dac_att[0] = (uint8_t)(best_t >> 8);
  dac_att[1] = (uint8_t)((best_t >> 4) & 15);
  dac_att[2] = (uint8_t)(best_t & 15);
}
// levels[100]: DAC level 0..511 (256 = silence). Gate: a list with
// any |level-256| > 8 opens, 30 lists all within 3 close; between
// keeps the state, so quiet music is not chopped at list rate.
static __attribute__((noinline, noclone)) size_t frame_build_sample_list(uint8_t *list,
                                             const uint16_t levels[FRAME_SAMPLES]) {
  int peak = 0;
  for (int k = 0; k < FRAME_SAMPLES; k++) {
    int d = (int)levels[k] - 256; if (d < 0) d = -d;
    if (d > peak) peak = d;
  }
  if (peak > 8) { dac_open = true; dac_quiet_lists = 0; }
  else if (peak <= 3) {
    if (++dac_quiet_lists >= 30) dac_open = false;
  } else dac_quiet_lists = 0;
  static const uint8_t park[7] = {0x81, 0x00, 0xA1, 0x00, 0xC1, 0x00, 0xFF};
  frame_sout_t o = {list, 0, 0};
  o.list[o.len++] = 0;               // blank part empty (back to back)
  o.cost += FRAME_END_T;
  for (int k = 0; k < FRAME_SAMPLES; k++) {
    if (dac_open) { if (dac_gain < 256) dac_gain += 2; }
    else if (dac_gain > 0) dac_gain -= 2;
    frame_dac_sample(&o, (int)levels[k] * dac_gain / 256);
    if (k < 3) {                     // park pair as exact filler
      frame_fill_exact(&o, 3);
      o.list[o.len++] = 2;
      o.list[o.len++] = 2;
      o.list[o.len++] = park[2 * k];
      o.list[o.len++] = park[2 * k + 1];
      o.cost += FRAME_PSG_T(2);
    } else if (k == 3) {            // noise-off byte
      frame_fill_exact(&o, 5);
      o.list[o.len++] = 2;
      o.list[o.len++] = 1;
      o.list[o.len++] = park[6];
      o.cost += FRAME_PSG_T(1);
    } else if (k < FRAME_SAMPLES - 1) {
      frame_fill_exact(&o, 9);
    } else {
      frame_fill_exact(&o, 1);       // tail: boundary hold 933 T
    }
  }
  o.list[o.len++] = 0;
  o.cost += 52;
  return o.len;
}
