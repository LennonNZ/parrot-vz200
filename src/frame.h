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
#include "pcm_table.h"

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

// ---- kernel sample stream (v0.9.0, from YARG v0.24.0) ----
// Command 4 in the active part: 173 slots of exactly 333 T, each
// three PSG volume writes (one sample, pcm_table.h's 256 levels,
// tone 2 first) and four picture bytes, then seven tail slots with
// the frame chores (joystick/keypad, fire/park, AY muted, ADAM
// keyboard poll, ADAM key hi, ADAM key lo + status/seq, next list;
// v0.9.3, was 176 + 4). Lists run into each other in step: 180
// samples a list at 3579545/333 = 10,749 a second, no boundary hold
// (v0.8.0: 100 samples at 5,783/s with a 933 T hold once a list).
// Picture is 692 bytes a list; anything left goes next list.
#define FRAME_SLOTS 173
#define FRAME_SAMPLES (FRAME_SLOTS + 7)
#define FRAME_PERIOD_T (FRAME_SAMPLES * 333)
static uint32_t frame_refresh;
static bool frame_dirty = true;
static uint32_t frame_picture4(void) {
  uint32_t scanned = 0;
  while (frame_dirty && scanned < 2 * FRAME_TABLE &&
         frame_want[frame_cursor] == frame_shown[frame_cursor]) {
    frame_cursor = (frame_cursor + 1) % (2 * FRAME_TABLE);
    scanned++;
  }
  if (scanned == 2 * FRAME_TABLE) frame_dirty = false;
  uint32_t i;
  if (frame_dirty) i = frame_cursor;
  else { i = frame_refresh; frame_refresh = (frame_refresh + 4) % (2 * FRAME_TABLE); }
  const uint32_t end = i < FRAME_TABLE ? FRAME_TABLE : 2 * FRAME_TABLE;
  if (i + 4 > end) i = end - 4;
  if (frame_dirty) frame_cursor = (i + 4) % (2 * FRAME_TABLE);
  return i;
}
// Faded idle gate (v0.8.0): opens on any |level-128| > 4, closes
// after 30 quiet lists, gain ramps 2/sample so silence has no
// parked carrier and start/stop does not click.
static int dac_gain, dac_quiet_lists;
static bool dac_open;
static uint8_t *frame_sample(uint8_t *p, int level) {
  if (dac_open) { if (dac_gain < 256) dac_gain += 2; }
  else if (dac_gain > 0) dac_gain -= 2;
  if (!dac_gain) { *p++ = 0x9F; *p++ = 0xBF; *p++ = 0xDF; return p; }
  level = PCM_REST + (level - PCM_REST) * dac_gain / 256;
  if (level < 0) level = 0;
  if (level > 255) level = 255;
  const uint16_t a = pcm_table[level];
  *p++ = (uint8_t)(0xD0 | (a & 15));
  *p++ = (uint8_t)(0xB0 | ((a >> 4) & 15));
  *p++ = (uint8_t)(0x90 | (a >> 8));
  return p;
}
// levels[180]: 0..255, 128 = silence.
static __attribute__((noinline, noclone)) size_t
frame_build_sample_list(uint8_t *list, const uint8_t levels[FRAME_SAMPLES]) {
  int peak = 0;
  for (int k = 0; k < FRAME_SAMPLES; k++) {
    int d = (int)levels[k] - PCM_REST; if (d < 0) d = -d;
    if (d > peak) peak = d;
  }
  if (peak > 4) { dac_open = true; dac_quiet_lists = 0; }
  else if (peak <= 1) {
    if (++dac_quiet_lists >= 30) dac_open = false;
  } else dac_quiet_lists = 0;
  uint8_t *p = list;
  *p++ = 0; *p++ = 4; *p++ = FRAME_SLOTS;
  for (int k = 0; k < FRAME_SLOTS; k++) {
    p = frame_sample(p, levels[k]);
    const uint32_t i = frame_picture4();
    const uint16_t address = (uint16_t)(i < FRAME_TABLE
        ? FRAME_PATTERN + i : FRAME_COLOUR + i - FRAME_TABLE);
    *p++ = (uint8_t)address;
    *p++ = (uint8_t)((address >> 8) | 0x40);
    memcpy(p, frame_want + i, 4);
    memcpy(frame_shown + i, frame_want + i, 4);
    p += 4;
  }
  p = frame_sample(p, levels[173]);   // tail 1: joystick/keypad
  p = frame_sample(p, levels[174]);   // tail 2: fire/park
  static const uint8_t park[4][2] = {{0x81,0},{0xA1,0},{0xC1,0},{0xFF,0xFF}};
  static unsigned park_turn;
  memcpy(p, park[park_turn++ & 3], 2); p += 2;
  p = frame_sample(p, levels[175]);   // tail 3: AY muted
  static const uint8_t ay_mute[6] = {7,0x3F,8,0,9,0};
  memcpy(p, ay_mute, 6); p += 6;
  p = frame_sample(p, levels[176]);   // tail 4: ADAM keyboard poll
  p = frame_sample(p, levels[177]);   // tail 5: ADAM key hi report
  p = frame_sample(p, levels[178]);   // tail 6: ADAM key lo/status
  p = frame_sample(p, levels[179]);   // tail 7: next list
  return (size_t)(p - list);
}
