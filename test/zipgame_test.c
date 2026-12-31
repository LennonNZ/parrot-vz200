#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/vz.h"
#include "../src/vfat.h"
#include "../src/zip.h"
static FILE *zfp; static zip_t z; static uint8_t window[32768];
static bool zrd(void *ctx, uint32_t off, uint8_t *buf, uint32_t len) {
  (void)ctx; if (fseek(zfp, off, SEEK_SET)) return false;
  return fread(buf, 1, len, zfp) == len;
}
static bool read_file(void *ctx, int idx, uint32_t off, uint8_t *buf) {
  (void)ctx; return zip_read512(&z, idx, off, buf);
}
static uint32_t find(void *ctx, const char *name, uint32_t *size) {
  return vfat_find_lba(ctx, name, size);
}
int main(int argc, char **argv) {
  zfp = fopen(argv[1], "rb"); if (!zfp) { perror(argv[1]); return 1; }
  fseek(zfp, 0, SEEK_END); long sz = ftell(zfp);
  int n = zip_open(&z, zrd, NULL, sz, window);
  printf("zip entries=%d\n", n);
  static vfat_t fat; vfat_init(&fat, read_file, NULL);
  int boot = -1;
  for (int i = 0; i < n; i++) {
    const char *base = strrchr(z.entries[i].name, '/');
    base = base ? base + 1 : z.entries[i].name;
    int idx = vfat_add(&fat, base, z.entries[i].uncomp_size);
    printf(" vfat[%d]=zip[%d] %s %u\n", idx, i, base, z.entries[i].uncomp_size);
    if (strstr(base, ".VZ")) boot = i;
  }
  // vfat index == zip index here because all entries added in order
  vfat_finish(&fat);
  static vz_t v; vz_init(&v);
  v.sector = vfat_sector; v.sector_ctx = &fat;
  v.sector_count = fat.total_sectors; v.find_file = find; v.find_ctx = &fat;
  static uint8_t data[65536];
  if (!zip_read(&z, boot, 0, data, z.entries[boot].uncomp_size)) return 2;
  const char *err = vz_load_vz(&v, data, z.entries[boot].uncomp_size);
  printf("boot %s err=%s\n", v.boot_name, err ? err : "ok");
  int frames = atoi(argv[3]);
  for (int i = 0; i < frames; i++) {
    vz_run_frame(&v);
    if (i == frames / 2) { // press space midway (VZANITY menu)
      int r, c; vz_key_for_char(' ', &r, &c); vz_set_key(&v, r, c, 1);
    }
    if (i == frames / 2 + 30) {
      int r, c; vz_key_for_char(' ', &r, &c); vz_set_key(&v, r, c, 0);
    }
  }
  int nz = 0; for (int i = 0; i < 2048; i++) if (v.ram[0x7000 + i]) nz++;
  printf("final pc=%04X latch=%02X vram_nonzero=%d edges=%u\n",
         v.pc, v.latch, nz, v.speaker_edges);
  FILE *o = fopen(argv[2], "wb"); fprintf(o, "P6\n256 192\n255\n");
  for (int y = 0; y < 192; y++) for (int x = 0; x < 256; x++)
    fwrite(vz_palette[vz_pixel(&v, x, y)], 1, 3, o);
  fclose(o);
  return 0;
}
