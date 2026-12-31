// Reproduce VZANITY transition on real cart: screen-kernel list throughput.
// Simulates main.c timing: VZ frame 20ms, screen attempt 33ms, list ACK
// after ~50ms for a 4K list (CVS_LIST_MAX comment: ~50ms on the Z80),
// scaled by list size. Policy A = current (redraw canvas every update,
// re-dirty all tiles). Policy B = freeze canvas until dirty flushes.
// usage: transition_test A|B out_prefix seconds
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/vz.h"
#include "../src/vfat.h"
#include "../sdk/firmware/revc/midihello/vdp.h"

static FILE *fps[VFAT_MAX_FILES];
static bool read_file(void *ctx, int idx, uint32_t off, uint8_t *buf) {
  (void)ctx; if (!fps[idx] || fseek(fps[idx], off, SEEK_SET)) return false;
  int n = fread(buf, 1, 512, fps[idx]); if (n < 512) memset(buf + n, 0, 512 - n);
  return true;
}
static uint32_t find_cb(void *ctx, const char *name, uint32_t *size) {
  return vfat_find_lba(ctx, name, size);
}
static const uint8_t vz_to_coleco[11] = {
  C_BLACK, C_MGREEN, C_LYELLOW, C_DBLUE, C_LRED, C_WHITE,
  C_CYAN, C_MAGENTA, C_DYELLOW, C_DGREEN, C_DYELLOW
};
// copy of main.c draw() booted branch
static int g_policy;
static void draw_vz(canvas_t *c, vz_t *vz) {
  if (g_policy != 'C') canvas_fill(c, 0, 0, 256, 192, C_BLACK);
  static uint8_t row[256];
  for (int y = 0; y < 176; y++) {
    vz_render_row(vz, y * 192 / 176, row);
    for (int tx = 0; tx < 32; tx++) {
      uint8_t q[8]; int count[16] = {0};
      for (int b = 0; b < 8; b++) {
        q[b] = vz_to_coleco[row[tx * 8 + b] % 11];
        count[q[b]]++;
      }
      int c1 = 1, c2 = -1;
      for (int i = 1; i < 16; i++) if (count[i] > count[c1]) c1 = i;
      for (int i = 1; i < 16; i++)
        if (i != c1 && (c2 < 0 || count[i] > count[c2])) c2 = i;
      for (int b = 0; b < 8; b++) {
        uint8_t px = (q[b] == c1 || q[b] == c2) ? q[b] : c1;
        if (g_policy == 'C') {
          if (c->px[y][tx * 8 + b] != px) { c->px[y][tx * 8 + b] = px; c->dirty[y / 8][tx] = 1; }
        } else { c->px[y][tx * 8 + b] = px; c->dirty[y / 8][tx] = 1; }
      }
    }
  }
}
static int dirty_count(canvas_t *c) {
  int n = 0;
  for (int i = 0; i < 24; i++) for (int j = 0; j < 32; j++) n += !!c->dirty[i][j];
  return n;
}
static void write_ppm(const char *path, uint8_t pic[192][256]) {
  FILE *f = fopen(path, "wb");
  fprintf(f, "P6\n256 192\n255\n");
  for (int y = 0; y < 192; y++) for (int x = 0; x < 256; x++)
    fwrite(vdp_rgb[pic[y][x] & 15], 1, 3, f);
  fclose(f);
}
int main(int argc, char **argv) {
  int policy = argv[1][0]; g_policy = policy; // 'A' current, 'B' freeze
  const char *prefix = argv[2];
  double seconds = atof(argv[3]);
  static vz_t v; static vfat_t fat;
  vfat_init(&fat, read_file, NULL);
  const char *names[2] = {"VZANITY.VZ", "VZANITY1.DAT"};
  for (int i = 0; i < 2; i++) {
    char path[256]; snprintf(path, sizeof path, "test/vzanity/%s", names[i]);
    fps[i] = fopen(path, "rb"); if (!fps[i]) { perror(path); return 1; }
    fseek(fps[i], 0, SEEK_END); long sz = ftell(fps[i]);
    vfat_add(&fat, names[i], (uint32_t)sz);
  }
  vfat_finish(&fat);
  vz_init(&v); v.sector = vfat_sector; v.sector_ctx = &fat;
  v.sector_count = fat.total_sectors; v.find_file = find_cb; v.find_ctx = &fat;
  FILE *f = fopen("test/vzanity/VZANITY.VZ", "rb");
  static uint8_t data[65536]; int n = fread(data, 1, sizeof data, f); fclose(f);
  const char *err = vz_load_vz(&v, data, n);
  fprintf(stderr, "load err=%s\n", err ? err : "ok");
  int sr, sc; vz_key_for_char(' ', &sr, &sc);

  static canvas_t canvas; static vdp_t vdp;
  canvas_init(&canvas); vdp_init(&vdp);
  static uint8_t list[4096];
  static uint8_t console_vram[VRAM_SIZE]; // what TV actually shows
  // kernel initial VRAM
  { static vdp_t t; vdp_init(&t); memcpy(console_vram, t.vram, VRAM_SIZE); }

  long total_ms = (long)(seconds * 1000);
  long next_vz = 0, next_screen = 0, ack_at = -1;
  long vz_frames = 0, lists = 0, list_bytes = 0, full_lists = 0;
  long snapshots = 0, frozen_updates = 0;
  int max_dirty_after = 0;
  // pending list applied to console when ACK time arrives (kernel runs it)
  static uint8_t pending[4096]; size_t pending_n = 0;
  int shot = 0;
  for (long t = 0; t < total_ms; t++) {
    if (ack_at >= 0 && t >= ack_at) {
      if (!vdp_run(console_vram, NULL, pending, pending_n))
        fprintf(stderr, "t=%ld MALFORMED LIST\n", t);
      ack_at = -1; pending_n = 0;
    }
    if (t >= next_vz) {
      next_vz = t + 20;
      vz_set_key(&v, sr, sc, vz_frames >= 250 && vz_frames < 275);
      vz_run_frame(&v); vz_frames++;
    }
    if (t >= next_screen) {
      next_screen = t + (policy == 'C' ? 16 : 33);
      if (ack_at < 0) { // screen.out clear
        int dirty_before = dirty_count(&canvas);
        if (policy != 'A' && dirty_before > 0 && snapshots > 0) {
          frozen_updates++; // keep sending same canvas until flushed
        } else {
          draw_vz(&canvas, &v); snapshots++;
        }
        size_t ln = vdp_list(&vdp, &canvas, list, sizeof list);
        if (ln) {
          lists++; list_bytes += ln;
          if (ln > 4000) full_lists++;
          memcpy(pending, list, ln); pending_n = ln;
          ack_at = t + 5 + (long)(ln * 50 / 4096); // ~50ms per 4K
        }
        int d = dirty_count(&canvas);
        if (d > max_dirty_after) max_dirty_after = d;
        if (t > 2000 && t % 1000 < 33) {
          static uint8_t pic[192][256];
          vdp_picture(console_vram, 0, pic);
          char path[256]; snprintf(path, sizeof path, "%s-%02d.ppm", prefix, shot++);
          write_ppm(path, pic);
          long diffpx = 0;
          for (int y = 0; y < 176; y++) for (int x = 0; x < 256; x++) {
            int want = canvas.px[y][x] == C_BLACK ? 0 : canvas.px[y][x];
            if (pic[y][x] != want) diffpx++;
          }
          fprintf(stderr, "t=%ld vzf=%ld lists=%ld dirty_after=%d latch=%02X tv_vs_snapshot_diff=%.1f%% shot=%s\n",
                  t, vz_frames, lists, d, v.latch, 100.0 * diffpx / (176 * 256), path);
        }
      }
    }
  }
  fprintf(stderr, "policy %c: vz_frames=%ld snapshots=%ld lists=%ld bytes=%ld full=%ld max_dirty_after=%d frozen=%ld final_dirty=%d\n",
          policy, vz_frames, snapshots, lists, list_bytes, full_lists,
          max_dirty_after, frozen_updates, dirty_count(&canvas));
  return 0;
}
