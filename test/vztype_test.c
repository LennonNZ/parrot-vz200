#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/vz.h"
// usage: vztype_test file.VZ out_prefix
// Boots, screenshots (PPM) at intervals, types HELLO CRAIG + RETURN,
// dumps VRAM text each stage.
static vz_t v;
static void ppm(const char *path) {
  FILE *f = fopen(path, "wb");
  fprintf(f, "P6\n256 192\n255\n");
  for (int y = 0; y < 192; y++) for (int x = 0; x < 256; x++)
    fwrite(vz_palette[vz_pixel(&v, x, y)], 1, 3, f);
  fclose(f);
}
static void dump_text(const char *label) {
  printf("--- %s pc=%04X latch=%02X halted=%d edges=%u\n", label, v.pc, v.latch, v.halted, v.speaker_edges);
  for (int cy = 0; cy < 16; cy++) {
    char line[33];
    for (int cx = 0; cx < 32; cx++) {
      uint8_t cell = v.ram[0x7000 + cy * 32 + cx];
      if (cell & 0x80) line[cx] = '#';
      else { int code = cell & 0x3F; int ch = code < 32 ? code + 64 : code;
             line[cx] = (ch >= 32 && ch < 127) ? ch : '.'; }
    }
    line[32] = 0;
    // trim trailing spaces for readability but keep markers
    printf("|%s|\n", line);
  }
}
static void run(int frames) { for (int i = 0; i < frames; i++) vz_run_frame(&v); }
static void type_char(char ch) {
  int r, c;
  if (!vz_key_for_char(ch, &r, &c)) { printf("no key for %c\n", ch); return; }
  vz_set_key(&v, r, c, true);  run(6);
  vz_set_key(&v, r, c, false); run(6);
}
int main(int argc, char **argv) {
  vz_init(&v);
  FILE *f = fopen(argv[1], "rb"); if (!f) { perror("open"); return 1; }
  static uint8_t data[262144];
  int n = fread(data, 1, sizeof data, f); fclose(f);
  const char *err = vz_load_vz(&v, data, n);
  printf("load name=%s type=%02X addr=%04X len=%d err=%s\n",
         v.boot_name, v.file_type, v.load_addr, n, err ? err : "ok");
  if (err) return 2;
  char path[512];
  run(50);   // 1s
  snprintf(path, sizeof path, "%s-1s.ppm", argv[2]); ppm(path);
  dump_text("after 1s");
  run(250);  // +5s
  snprintf(path, sizeof path, "%s-6s.ppm", argv[2]); ppm(path);
  dump_text("after 6s");
  // type something
  const char *msg = "HELLO CRAIG";
  for (const char *p = msg; *p; p++) type_char(*p);
  run(25);
  snprintf(path, sizeof path, "%s-typed.ppm", argv[2]); ppm(path);
  dump_text("after typing HELLO CRAIG");
  type_char('\r');
  run(50);
  snprintf(path, sizeof path, "%s-return.ppm", argv[2]); ppm(path);
  dump_text("after RETURN +1s");
  // type digits/punct too
  const char *msg2 = "12345";
  for (const char *p = msg2; *p; p++) type_char(*p);
  run(25);
  snprintf(path, sizeof path, "%s-digits.ppm", argv[2]); ppm(path);
  dump_text("after typing 12345");
  printf("final pc=%04X sp=%04X latch=%02X cycles=%llu\n", v.pc, v.sp, v.latch,
         (unsigned long long)v.cycles);
  return 0;
}
