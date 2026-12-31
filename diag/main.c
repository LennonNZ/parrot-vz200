// VZ diagnostic: staged isolation of the random-blocks fault on real cart.
// Stage 0: static text + colour bars only (screen-example pattern, no
//          USB/SD/PSRAM/VZ). If this is garbled, the fault is below the
//          plugin (kernel/list/bus), not our subsystems.
// Fire advances: 1 +USB keyboard host, 2 +PSRAM init+pattern,
// 3 +SD mount+scan /VZ200, 4 +heavy SRAM hammer (mimics VZ frame +
// canvas encode load on core0 while lists flush), 5 = stage 4 but with
// 1K-capped lists + paced work (the v0.2.3 main-plugin strategy).
// Each stage draws a 1Hz counter so a live picture is distinguishable
// from a frozen/garbled one. Tell Muse the first stage that garbles.
#include <stdio.h>
#include <string.h>
#include "pico/stdlib.h"
#include "cvkernel.h"
#include "cvscreen.h"
#include "cvsd.h"
#include "cvusb.h"
#include "cvpsram.h"
#include "handoff.h"
#include "rom_image.h"
#include "wired.h"

static cvs_t screen;
static uint8_t list[CVS_LIST_MAX];
static wired_t pad;
static fs_t fs;
static int stage;
static unsigned counter;
static char note[40] = "STAGE 0 STATIC ONLY";
static uint8_t hammer_a[49152], hammer_b[49152]; // canvas-sized SRAM churn

static void enter_stage(int s) {
  stage = s;
  if (s == 1) { cvusb_start(); snprintf(note, sizeof note, "STAGE 1 +USB HOST"); }
  if (s == 2) {
    bool ok = cvpsram_init();
    unsigned bad = 0;
    if (ok) {
      uint8_t *r = CVPSRAM_CACHED;
      for (uint32_t i = 0; i < 0x100000; i++) r[i] = (uint8_t)(i ^ i >> 8);
      for (uint32_t i = 0; i < 0x100000; i++) bad += r[i] != (uint8_t)(i ^ i >> 8);
    }
    snprintf(note, sizeof note, "STAGE 2 +PSRAM %s BAD %u", ok ? "OK" : "FAIL", bad);
  }
  if (s == 3) {
    int n = -1;
    if (cvsd_init() && fs_mount(&fs, cvsd_read) == FS_OK) {
      static fs_dir_t dir; fs_file_t e; n = 0;
      if (fs_dir_open_path(&fs, &dir, "/VZ200") == FS_OK)
        while (fs_dir_next(&fs, &dir, &e) == 1) n++;
    }
    snprintf(note, sizeof note, "STAGE 3 +SD /VZ200 ENTRIES %d", n);
  }
  if (s == 4) snprintf(note, sizeof note, "STAGE 4 +SRAM HAMMER 4K LISTS");
  if (s == 5) snprintf(note, sizeof note, "STAGE 5 HAMMER 1K LISTS PACED");
}

static void draw(canvas_t *c, bool all, void *ctx) {
  (void)ctx;
  if (all) canvas_fill(c, 0, 0, 256, 192, C_BLACK);
  canvas_text(c, 8, 8, "VZ DIAG 0.2.3", C_LYELLOW, 2);
  for (int i = 0; i < 15; i++)
    canvas_fill(c, 8 + 16 * i, 40, 16, 16, (uint8_t)(i + 1));
  canvas_text(c, 8, 64, "ABCDEFGHIJKLMNOPQRSTUVWXYZ", C_WHITE, 1);
  canvas_text(c, 8, 76, "0123456789 THE QUICK BROWN FOX", C_CYAN, 1);
  cvs_line(c, 8, 96, 240, note, C_LGREEN, C_BLACK, 1);
  char s[40];
  snprintf(s, sizeof s, "COUNT %u  LISTS %lu", counter,
           (unsigned long)screen.lists);
  cvs_line(c, 8, 112, 240, s, C_WHITE, C_BLACK, 1);
  // moving block: small diff every update, like the screen example ball
  int bx = 8 + (int)((counter * 7) % 224);
  canvas_fill(c, 8, 128, 240, 16, C_BLACK);
  canvas_fill(c, bx, 128, 16, 16, C_LRED);
  cvs_line(c, 8, 168, 240, "FIRE: NEXT STAGE  RESET: MENU", C_GRAY, C_BLACK, 1);
}

int main(void) {
  static const cvk_config_t cfg = {rom_image, addr_line, data_bit,
                                   handoff_bin, HANDOFF_BIN_LEN};
  cvk_start(&cfg);
  cvs_init(&screen);
  wired_init(&pad);
  cvk_note("VZ Diag 0.2.3");
  uint32_t t_screen = 0, t_count = 0;
  for (;;) {
    const uint32_t t = time_us_32();
    cvk_task(t);
    if (stage >= 1) cvusb_task();
    int kind; uint8_t bits;
    while (cvk_report(t, &kind, &bits)) {
      if (kind == REPORT_KIND_HELLO || kind == REPORT_KIND_ACK)
        cvs_report(&screen, kind == REPORT_KIND_HELLO, bits & 31, t);
      else wired_report(&pad, kind, bits);
    }
    if ((wired_pressed(&pad) & WIRED_FIRE_L) && stage < 5)
      enter_stage(stage + 1);
    if (stage >= 4) {
      // mimic emulator load: full-canvas memcpy churn between updates;
      // stage 5 paces it in slices with idle gaps for core1
      int slices = stage == 5 ? 4 : 16;
      for (int i = 0; i < slices; i++) {
        memcpy(hammer_b, hammer_a, sizeof hammer_a);
        memcpy(hammer_a, hammer_b, sizeof hammer_a);
        hammer_a[counter & 0xFFFF] ^= 0xFF;
        if (stage == 5) sleep_us(2000);
      }
    }
    if (t - t_count >= 1000000) { t_count = t; counter++; }
    if (t - t_screen >= 20000) {
      t_screen = t;
      size_t cap = stage == 5 ? 1024 : sizeof list;
      const size_t n = cvs_update(&screen, draw, NULL, list, cap, t);
      if (n) cvk_list(list, n, screen.out_full, screen.seq);
    }
  }
}
