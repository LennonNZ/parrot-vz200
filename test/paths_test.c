// Paths audit: single .VZ, unzipped .VZ+.DAT, zip .VZ+.DAT, and both
// loose+zip on card at once (duplicate names, group preference).
// usage: paths_test out.png frames space_at_frame file...
//   file = loose path, or zip:path-to.zip (all inner .VZ/.DAT added),
//   boot = first .VZ added; group of boot file is preferred in vfat.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/vz.h"
#include "../src/vfat.h"
#include "../src/zip.h"
typedef struct { char name[40]; uint32_t size; int group; FILE *fp; int zip_entry; } ent_t;
static ent_t ents[64]; static int nents;
static zip_t z; static FILE *zfp; static uint8_t window[32768]; static int have_zip;
static int vfat_map[64];
static bool zrd(void *c, uint32_t off, uint8_t *b, uint32_t n) {
  (void)c; return !fseek(zfp, off, SEEK_SET) && fread(b, 1, n, zfp) == n;
}
static bool read_file(void *c, int vi, uint32_t off, uint8_t *buf) {
  (void)c; ent_t *e = &ents[vfat_map[vi]];
  if (e->zip_entry >= 0) return zip_read512(&z, e->zip_entry, off, buf);
  if (!e->fp || fseek(e->fp, off, SEEK_SET)) return false;
  int n = fread(buf, 1, 512, e->fp); if (n < 512) memset(buf + n, 0, 512 - n);
  return true;
}
static uint32_t find(void *c, const char *name, uint32_t *sz) {
  return vfat_find_lba(c, name, sz);
}
static const char *base_of(const char *p) {
  const char *b = strrchr(p, '/'); return b ? b + 1 : p;
}
int main(int argc, char **argv) {
  const char *out = argv[1]; int frames = atoi(argv[2]), space_at = atoi(argv[3]);
  int boot = -1, group = 1;
  for (int i = 4; i < argc; i++) {
    if (!strncmp(argv[i], "zip:", 4)) {
      zfp = fopen(argv[i] + 4, "rb"); if (!zfp) { perror(argv[i]); return 1; }
      fseek(zfp, 0, SEEK_END); long sz = ftell(zfp);
      int n = zip_open(&z, zrd, NULL, sz, window); have_zip = 1;
      printf("zip %s entries=%d\n", argv[i] + 4, n);
      for (int j = 0; j < n; j++) {
        const char *b = base_of(z.entries[j].name);
        if (!strstr(b, ".VZ") && !strstr(b, ".DAT")) continue;
        ent_t *e = &ents[nents];
        snprintf(e->name, 40, "%s", b); e->size = z.entries[j].uncomp_size;
        e->group = 100; e->fp = NULL; e->zip_entry = j;
        if (boot < 0 && strstr(b, ".VZ")) boot = nents;
        nents++;
      }
    } else {
      FILE *fp = fopen(argv[i], "rb"); if (!fp) { perror(argv[i]); return 1; }
      fseek(fp, 0, SEEK_END); long sz = ftell(fp);
      ent_t *e = &ents[nents];
      snprintf(e->name, 40, "%s", base_of(argv[i])); e->size = sz;
      e->group = group; e->fp = fp; e->zip_entry = -1;
      if (boot < 0 && strstr(e->name, ".VZ")) boot = nents;
      nents++;
    }
  }
  if (boot < 0) { printf("no boot .VZ\n"); return 1; }
  int prefer = ents[boot].group;
  static vfat_t fat; vfat_init(&fat, read_file, NULL);
  int n = 0;
  for (int pass = 0; pass < 2; pass++)
    for (int i = 0; i < nents; i++) {
      if ((ents[i].group == prefer) != (pass == 0)) continue;
      vfat_map[n++] = i; vfat_add(&fat, ents[i].name, ents[i].size);
      printf(" vfat %s group=%d size=%u%s\n", ents[i].name, ents[i].group,
             ents[i].size, i == boot ? " BOOT" : "");
    }
  vfat_finish(&fat);
  static vz_t v; vz_init(&v);
  v.sector = vfat_sector; v.sector_ctx = &fat;
  v.sector_count = fat.total_sectors; v.find_file = find; v.find_ctx = &fat;
  static uint8_t data[65536];
  ent_t *be = &ents[boot];
  if (be->zip_entry >= 0) {
    if (!zip_read(&z, be->zip_entry, 0, data, be->size)) return 2;
  } else { fseek(be->fp, 0, SEEK_SET); if (fread(data, 1, be->size, be->fp) != be->size) return 2; }
  const char *err = vz_load_vz(&v, data, be->size);
  printf("boot %s err=%s prefer_group=%d\n", v.boot_name, err ? err : "ok", prefer);
  for (int i = 0; i < frames; i++) {
    vz_run_frame(&v);
    if (i == space_at) { int r, c; vz_key_for_char(' ', &r, &c); vz_set_key(&v, r, c, 1); }
    if (i == space_at + 30) { int r, c; vz_key_for_char(' ', &r, &c); vz_set_key(&v, r, c, 0); }
  }
  int nz = 0; for (int i = 0; i < 2048; i++) if (v.ram[0x7000 + i]) nz++;
  printf("final pc=%04X latch=%02X vram_nonzero=%d edges=%u\n",
         v.pc, v.latch, nz, v.speaker_edges);
  FILE *o = fopen(out, "wb"); fprintf(o, "P6\n256 192\n255\n");
  for (int y = 0; y < 192; y++) for (int x = 0; x < 256; x++)
    fwrite(vz_palette[vz_pixel(&v, x, y)], 1, 3, o);
  fclose(o);
  return nz > 50 ? 0 : 2;
}
