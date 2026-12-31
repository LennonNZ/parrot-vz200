#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/vz.h"
#include "../src/vfat.h"
// usage: sdgame_test game.VZ out.ppm frames file1 [file2...]
// files are placed in virtual FAT root; .VZ also loaded as boot program.
static FILE *fps[VFAT_MAX_FILES];
static bool read_file(void *ctx, int idx, uint32_t off, uint8_t *buf) {
  (void)ctx; if (!fps[idx] || fseek(fps[idx], off, SEEK_SET)) return false;
  int n = fread(buf, 1, 512, fps[idx]); if (n < 512) memset(buf + n, 0, 512 - n);
  return true;
}
static uint32_t find(void *ctx, const char *name, uint32_t *size) {
  return vfat_find_lba(ctx, name, size);
}
static void shot(vz_t *v, const char *fn) {
  FILE *o = fopen(fn, "wb"); fprintf(o, "P6\n256 192\n255\n");
  for (int y = 0; y < 192; y++) for (int x = 0; x < 256; x++) {
    uint8_t c = vz_pixel(v, x, y); fwrite(vz_palette[c], 1, 3, o);
  }
  fclose(o);
}
int main(int argc, char **argv) {
  static vz_t v; static vfat_t fat;
  int frames = atoi(argv[3]);
  vfat_init(&fat, read_file, NULL);
  for (int i = 4; i < argc; i++) {
    fps[i - 4] = fopen(argv[i], "rb");
    if (!fps[i - 4]) { perror(argv[i]); return 1; }
    fseek(fps[i - 4], 0, SEEK_END); long sz = ftell(fps[i - 4]);
    const char *base = strrchr(argv[i], '/'); base = base ? base + 1 : argv[i];
    vfat_add(&fat, base, (uint32_t)sz);
    printf("vfat add %s %ld\n", base, sz);
  }
  vfat_finish(&fat);
  printf("vfat total_sectors=%u data_start=%u\n", fat.total_sectors, fat.data_start);
  vz_init(&v); v.sector = vfat_sector; v.sector_ctx = &fat;
  v.sector_count = fat.total_sectors; v.find_file = find; v.find_ctx = &fat;
  FILE *f = fopen(argv[1], "rb"); static uint8_t data[65536];
  int n = fread(data, 1, sizeof data, f); fclose(f);
  const char *err = vz_load_vz(&v, data, n);
  printf("load %s addr=%04X err=%s\n", v.boot_name, v.load_addr, err ? err : "ok");
  static uint16_t ring[64]; int rp = 0;
  long steps = (long)frames * 20000;
  for (long i = 0; i < steps; i++) {
    if (i % 20000 == 0) vz_frame_irq(&v);
    ring[rp++ & 63] = v.pc; uint16_t pc0 = v.pc; vz_step(&v);
    if (pc0 < 0x9000 && v.pc >= 0x9000) {
      printf("jump to exp pc=%04X from %04X sp=%04X last:", v.pc, pc0, v.sp);
      for (int k = 0; k < 32; k++) printf(" %04X", ring[(rp + k) & 63]);
      printf("\n");
    }
    if (v.pc < 0x100 && v.pc != 0x38 && i > 1000) {
      printf("crash pc=%04X sp=%04X last:", v.pc, v.sp);
      for (int k = 0; k < 64; k++) printf(" %04X", ring[(rp + k) & 63]);
      printf("\n"); if (v.pc != 0x38 && v.pc != 0x39) break;
    }
  }
  int nz = 0; for (int i = 0; i < 2048; i++) if (v.ram[0x7000 + i]) nz++;
  printf("final pc=%04X latch=%02X vram_nonzero=%d speaker_edges=%u\n",
         v.pc, v.latch, nz, v.speaker_edges);
  printf("exp0 A800:"); for(int k=0;k<16;k++)printf(" %02X",v.ram[0xA800+k]);
  printf("\nexp1 A800:"); for(int k=0;k<16;k++)printf(" %02X",v.exp[1][0xA800-0x9000+k]); printf("\n");
  shot(&v, argv[2]);
  return nz > 50 ? 0 : 2;
}
