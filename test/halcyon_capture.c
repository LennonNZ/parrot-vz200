#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "../src/vz.h"
#include "../src/vfat.h"
// Capture HALCYON host output: raw RGB frames to stdout file + WAV audio
// from speaker latch levels sampled at CPU-cycle resolution.
// usage: vzanity_capture out.rgb out.wav seconds [probe]
static FILE *fps[VFAT_MAX_FILES];
static bool read_file(void *ctx, int idx, uint32_t off, uint8_t *buf) {
  (void)ctx; if (!fps[idx] || fseek(fps[idx], off, SEEK_SET)) return false;
  int n = fread(buf, 1, 512, fps[idx]); if (n < 512) memset(buf + n, 0, 512 - n);
  return true;
}
static uint32_t find(void *ctx, const char *name, uint32_t *size) {
  return vfat_find_lba(ctx, name, size);
}
#define SR 48000
#define CPU_HZ 3580000.0
int main(int argc, char **argv) {
  const char *dir = getenv("HALCYON_DIR") ? getenv("HALCYON_DIR") : "/tmp/halcyon/HALCYON";
  FILE *rgb = fopen(argv[1], "wb");
  double seconds = atof(argv[3]);
  int probe = argc > 4;
  static vz_t v; static vfat_t fat;
  vfat_init(&fat, read_file, NULL);
  const char *names[2] = {"HALCYON.VZ", "HALCYON.DAT"};
  for (int i = 0; i < 2; i++) {
    char path[256]; snprintf(path, sizeof path, "%s/%s", dir, names[i]);
    fps[i] = fopen(path, "rb");
    if (!fps[i]) { perror(path); return 1; }
    fseek(fps[i], 0, SEEK_END); long sz = ftell(fps[i]);
    vfat_add(&fat, names[i], (uint32_t)sz);
    fprintf(stderr, "vfat add %s %ld\n", names[i], sz);
  }
  vfat_finish(&fat);
  vz_init(&v); v.sector = vfat_sector; v.sector_ctx = &fat;
  v.sector_count = fat.total_sectors; v.find_file = find; v.find_ctx = &fat;
  char path[256]; snprintf(path, sizeof path, "%s/HALCYON.VZ", dir);
  FILE *f = fopen(path, "rb"); static uint8_t data[65536];
  int n = fread(data, 1, sizeof data, f); fclose(f);
  const char *err = vz_load_vz(&v, data, n);
  fprintf(stderr, "load %s addr=%04X err=%s\n", v.boot_name, v.load_addr, err ? err : "ok");

  long total_frames = (long)(seconds * 50);
  long total_samples = (long)(seconds * SR);
  float *audio = calloc(total_samples, sizeof(float));
  // latch level histogram / transitions (bits 0 and 5)
  long hist[4] = {0}, trans[4][4] = {{0}};
  int prev_lvl = -1;
  uint64_t frame_cycles = 3580000 / 50; // 71600
  int sr_row, sr_col; vz_key_for_char(argc>6?argv[6][0]:' ', &sr_row, &sr_col); if(getenv("KROW")){sr_row=atoi(getenv("KROW"));sr_col=atoi(getenv("KCOL"));}
  for (long frame = 0; frame < total_frames; frame++) {
    vz_frame_irq(&v);
    // press SPACE at 2.0s for 0.3s to start show from menu
    int ks = argc>5?atoi(argv[5]):100; bool space = frame >= ks && frame < ks+25;
    vz_set_key(&v, sr_row, sr_col, space);
    uint64_t frame_end = (frame + 1) * frame_cycles;
    while (v.cycles < frame_end) {
      uint64_t c0 = v.cycles;
      vz_step(&v);
      // speaker level from latch bits 0+5: sum 0..2 -> -1,0,+1 (3-level)
      int bits = (v.latch & 1) | ((v.latch >> 4) & 2);
      hist[bits]++;
      if (prev_lvl >= 0 && bits != prev_lvl) trans[prev_lvl][bits]++;
      prev_lvl = bits;
      float lvl = (float)((v.latch & 1) - ((v.latch >> 5) & 1)); // 01=+1 10=-1 00=0
      long s0 = (long)(c0 / CPU_HZ * SR), s1 = (long)(v.cycles / CPU_HZ * SR);
      if (s1 > total_samples) s1 = total_samples;
      for (long s = s0; s < s1; s++) audio[s] = lvl;
    }
    for (int y = 0; y < 192; y++) for (int x = 0; x < 256; x++) {
      uint8_t c = vz_pixel(&v, x, y); fwrite(vz_palette[c], 1, 3, rgb);
    }
    if (frame % 250 == 0)
      fprintf(stderr, "frame %ld pc=%04X latch=%02X edges=%u\n",
              frame, v.pc, v.latch, v.speaker_edges);
  }
  fclose(rgb);
  fprintf(stderr, "final pc=%04X latch=%02X edges=%u cycles=%llu\n",
          v.pc, v.latch, v.speaker_edges, (unsigned long long)v.cycles);
  fprintf(stderr, "latch bits hist 00=%ld 01=%ld 10=%ld 11=%ld\n",
          hist[0], hist[1], hist[2], hist[3]);
  for (int i = 0; i < 4; i++)
    fprintf(stderr, "trans %d%d -> %ld %ld %ld %ld\n", i >> 1, i & 1,
            trans[i][0], trans[i][1], trans[i][2], trans[i][3]);
  // audio stats + write WAV (16-bit mono), gentle one-pole lowpass to
  // tame 31kHz latch steps, DC block, normalize to -3dBFS peak
  double peak = 0, sumsq = 0; float lp = 0, dc = 0;
  static float out[48000 * 40];
  for (long s = 0; s < total_samples; s++) {
    lp += 0.35f * (audio[s] - lp);
    dc += 0.001f * (lp - dc);
    out[s] = lp - dc;
    double a = fabs(out[s]); if (a > peak) peak = a; sumsq += out[s] * out[s];
  }
  double rms = sqrt(sumsq / total_samples);
  fprintf(stderr, "audio raw peak=%.3f rms=%.4f (%.1f dBFS rms)\n",
          peak, rms, 20 * log10(rms + 1e-12));
  double gain = peak > 0 ? 0.707 / peak : 1.0;
  if (gain > 8) gain = 8;
  FILE *w = fopen(argv[2], "wb");
  uint32_t data_bytes = total_samples * 2;
  fwrite("RIFF", 1, 4, w); uint32_t riff = 36 + data_bytes; fwrite(&riff, 4, 1, w);
  fwrite("WAVEfmt ", 1, 8, w); uint32_t fsz = 16; fwrite(&fsz, 4, 1, w);
  uint16_t fmt = 1, ch = 1, bits = 16, align = 2;
  uint32_t sr = SR, brate = SR * 2;
  fwrite(&fmt, 2, 1, w); fwrite(&ch, 2, 1, w); fwrite(&sr, 4, 1, w);
  fwrite(&brate, 4, 1, w); fwrite(&align, 2, 1, w); fwrite(&bits, 2, 1, w);
  fwrite("data", 1, 4, w); fwrite(&data_bytes, 4, 1, w);
  for (long s = 0; s < total_samples; s++) {
    int16_t x = (int16_t)(out[s] * gain * 32767);
    fwrite(&x, 2, 1, w);
  }
  fclose(w);
  fprintf(stderr, "wav gain=%.2f final rms dBFS=%.1f\n", gain,
          20 * log10(rms * gain + 1e-12));
  (void)probe;
  return 0;
}
