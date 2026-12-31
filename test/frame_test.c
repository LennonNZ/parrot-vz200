// Frame-kernel host test (v0.3.0): runs a program through the exact
// frame.h encoder/diff the plugin uses, applies each list to a
// simulated Coleco VRAM (validating list format), and screenshots the
// simulated VRAM -- i.e. what the TV would show, including diff lag.
// usage: frame_test out.png tv_frames space_at mode file...
//   mode vz:    files as paths_test (loose or zip:path), boot first .VZ
//   mode basic: file = 16K ROM; boots BASIC, types PRINT 2+3
//   mode menu:  no files; renders the file-picker menu lines
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/vz.h"
#include "../src/vfat.h"
#include "../src/zip.h"
#include "../src/frame.h"

static uint8_t vram[0x4000];
static int list_errors;
static void apply_list(const uint8_t *list, size_t len) {
  size_t i = 0;
  for (int part = 0; part < 2; part++) {
    for (;;) {
      if (i >= len) { list_errors++; return; }
      uint8_t cmd = list[i++];
      if (cmd == 0) break;
      if (cmd == 1) {
        if (i + 3 > len) { list_errors++; return; }
        uint16_t addr = list[i] | ((list[i + 1] & 0x3F) << 8);
        if (!(list[i + 1] & 0x40)) list_errors++;
        int n = list[i + 2]; i += 3;
        if (!n || i + n > len || addr + n > 0x4000) { list_errors++; return; }
        memcpy(vram + addr, list + i, n); i += n;
      } else if (cmd == 2) {
        if (i >= len) { list_errors++; return; }
        int n = list[i++];
        if (i + n > len) { list_errors++; return; }
        i += n; // PSG bytes
      } else if (cmd == 3) {
        if (i + 2 > len) { list_errors++; return; }
        i += 2; // VDP register (first part only; we never emit it)
      } else { list_errors++; return; }
    }
  }
  if (i != len) list_errors++;
}

static const uint8_t coleco_rgb[16][3] = {
  {0,0,0},{0,0,0},{33,200,66},{94,220,120},{84,85,237},{125,118,252},
  {212,82,77},{66,235,245},{252,85,84},{255,121,120},{212,193,84},
  {230,206,128},{33,176,59},{201,91,186},{204,204,204},{255,255,255}};
static uint32_t crc32_(const uint8_t *p, size_t n) {
  uint32_t c = 0xFFFFFFFF;
  for (size_t i = 0; i < n; i++) { c ^= p[i];
    for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320 & (0 - (c & 1))); }
  return ~c;
}
static void chunk(FILE *f, const char *t, const uint8_t *d, uint32_t n) {
  uint8_t h[4] = {n >> 24, n >> 16, n >> 8, n};
  fwrite(h, 1, 4, f); fwrite(t, 1, 4, f); if (n) fwrite(d, 1, n, f);
  uint32_t cc = 0xFFFFFFFF; const uint8_t *parts[2] = {(const uint8_t *)t, d};
  size_t lens[2] = {4, n};
  for (int pi = 0; pi < 2; pi++) for (size_t i = 0; i < lens[pi]; i++) {
    cc ^= parts[pi][i];
    for (int k = 0; k < 8; k++) cc = (cc >> 1) ^ (0xEDB88320 & (0 - (cc & 1)));
  }
  uint8_t cb[4] = {(~cc) >> 24, (~cc) >> 16, (~cc) >> 8, ~cc};
  fwrite(cb, 1, 4, f);
}
static void write_png(const char *path) {
  static uint8_t raw[192 * (1 + 256 * 3)]; int p = 0;
  for (int y = 0; y < 192; y++) {
    raw[p++] = 0;
    for (int x = 0; x < 256; x++) {
      int tile = vram[FRAME_NAMES + (y / 8) * 32 + x / 8];
      int idx = ((y / 64) * 256 + tile) * 8 + (y & 7);
      uint8_t pat = vram[FRAME_PATTERN + idx];
      uint8_t col = vram[FRAME_COLOUR + idx];
      int c = (pat & (0x80 >> (x & 7))) ? col >> 4 : col & 15;
      memcpy(raw + p, coleco_rgb[c], 3); p += 3;
    }
  }
  static uint8_t z[200000]; int zp = 0; z[zp++] = 0x78; z[zp++] = 0x01;
  for (int off = 0; off < p;) {
    int n = p - off > 65535 ? 65535 : p - off;
    z[zp++] = (off + n >= p) ? 1 : 0; z[zp++] = n; z[zp++] = n >> 8;
    z[zp++] = ~n; z[zp++] = ~(n >> 8); memcpy(z + zp, raw + off, n);
    zp += n; off += n;
  }
  uint32_t a = 1, b = 0;
  for (int i = 0; i < p; i++) { a = (a + raw[i]) % 65521; b = (b + a) % 65521; }
  uint32_t ad = (b << 16) | a;
  z[zp++] = ad >> 24; z[zp++] = ad >> 16; z[zp++] = ad >> 8; z[zp++] = ad;
  FILE *f = fopen(path, "wb");
  uint8_t sig[8] = {137, 80, 78, 71, 13, 10, 26, 10}; fwrite(sig, 1, 8, f);
  uint8_t ihdr[13] = {0, 0, 1, 0, 0, 0, 0, 192, 8, 2, 0, 0, 0};
  chunk(f, "IHDR", ihdr, 13); chunk(f, "IDAT", z, zp); chunk(f, "IEND", NULL, 0);
  fclose(f);
}

static const uint8_t vz_to_coleco[11] = {
  FC_BLACK, FC_MGREEN, FC_LYELLOW, FC_DBLUE, FC_LRED, FC_WHITE,
  FC_CYAN, FC_MAGENTA, FC_DYELLOW, FC_DGREEN, FC_DYELLOW};
static vz_t v;
static void render_booted(const char *status) {
  static uint8_t row[256];
  for (int y = 0; y < 176; y++) {
    vz_render_row(&v, y * 192 / 176, row);
    for (int x = 0; x < 256; x++) row[x] = vz_to_coleco[row[x] % 11];
    frame_encode_row(y, row);
  }
  for (int y = 176; y < 192; y++) {
    memset(row, FC_BLACK, 256);
    if (y >= 180 && y < 188) frame_stamp(row, 8, y - 180, status, FC_GRAY);
    frame_encode_row(y, row);
  }
}
static void render_menu(void) {
  static const struct { int y; const char *t; uint8_t fg; } lines[] = {
    {8, "VZ200 / VZ300 + BennVenn SD", FC_LYELLOW},
    {32, "> OCTO.VZ", FC_LYELLOW},
    {42, "  VZTYPE.VZ", FC_WHITE},
    {52, "  HALCYON.VZ [ZIP]", FC_WHITE},
    {62, "  VZANITY.VZ [ZIP]", FC_WHITE},
    {160, "Stick + fire to run", FC_GRAY},
    {180, "4 FILES, 4 PROGRAMS IN /VZ200", FC_GRAY}};
  static uint8_t row[256];
  for (int y = 0; y < 192; y++) {
    memset(row, FC_BLACK, 256);
    for (unsigned i = 0; i < sizeof lines / sizeof *lines; i++)
      if (y >= lines[i].y && y < lines[i].y + 8)
        frame_stamp(row, 8, y - lines[i].y, lines[i].t, lines[i].fg);
    frame_encode_row(y, row);
  }
}

// file loading for mode vz (as paths_test)
typedef struct { char name[40]; uint32_t size; int group; FILE *fp; int zip_entry; } ent_t;
static ent_t ents[64]; static int nents;
static zip_t z; static FILE *zfp; static uint8_t window[32768];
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
static uint32_t find_cb2(void *c, const char *name, uint32_t *sz) {
  return vfat_find_lba(c, name, sz);
}
static const char *base_of(const char *p) {
  const char *b = strrchr(p, '/'); return b ? b + 1 : p;
}

int main(int argc, char **argv) {
  if (argc < 5) { fprintf(stderr, "usage: %s out.png frames space_at mode [file...]\n", argv[0]); return 1; }
  const char *out = argv[1]; int frames = atoi(argv[2]), space_at = atoi(argv[3]);
  const char *mode = argv[4];
  vz_init(&v);
  char status[64] = "RUNNING";
  if (!strcmp(mode, "menu")) {
    // no program
  } else if (!strcmp(mode, "basic")) {
    FILE *f = fopen(argv[5], "rb"); if (!f) { perror(argv[5]); return 1; }
    if (fread(v.rom, 1, 16384, f) != 16384) return 2;
    fclose(f); v.rom_loaded = true; vz_boot_basic(&v);
    snprintf(status, sizeof status, "VZ BASIC - USB KEYBOARD / STICK");
  } else {
    int boot = -1, group = 1;
    for (int i = 5; i < argc; i++) {
      if (!strncmp(argv[i], "zip:", 4)) {
        zfp = fopen(argv[i] + 4, "rb"); if (!zfp) { perror(argv[i]); return 1; }
        fseek(zfp, 0, SEEK_END); long sz = ftell(zfp);
        zip_open(&z, zrd, NULL, sz, window);
        for (int j = 0; j < z.nentries; j++) {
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
        if (boot < 0 && strstr(argv[i], ".VZ")) boot = nents;
        nents++;
      }
    }
    if (boot < 0) { printf("no boot .VZ\n"); return 1; }
    static vfat_t fat; vfat_init(&fat, read_file, NULL);
    int n = 0, prefer = ents[boot].group;
    for (int pass = 0; pass < 2; pass++)
      for (int i = 0; i < nents; i++) {
        if ((ents[i].group == prefer) != (pass == 0)) continue;
        vfat_map[n++] = i; vfat_add(&fat, ents[i].name, ents[i].size);
      }
    vfat_finish(&fat);
    v.sector = vfat_sector; v.sector_ctx = &fat;
    v.sector_count = fat.total_sectors; v.find_file = find_cb2; v.find_ctx = &fat;
    static uint8_t data[65536];
    ent_t *be = &ents[boot];
    if (be->zip_entry >= 0) {
      if (!zip_read(&z, be->zip_entry, 0, data, be->size)) return 2;
    } else { fseek(be->fp, 0, SEEK_SET);
             if (fread(data, 1, be->size, be->fp) != be->size) return 2; }
    const char *err = vz_load_vz(&v, data, be->size);
    printf("boot %s err=%s\n", v.boot_name, err ? err : "ok");
    if (err) return 2;
    snprintf(status, sizeof status, "RUNNING %.24s", v.boot_name);
  }

  static uint8_t list[FRAME_LIST_MAX];
  apply_list(list, frame_names_list(list));
  int irq_acc = 0, max_list = 0;
  const char *type = "PRINT 2+3\r";
  for (int i = 0; i < frames; i++) {
    if (strcmp(mode, "menu")) {
      if (i == space_at) { int r, c; vz_key_for_char(' ', &r, &c); vz_set_key(&v, r, c, 1); }
      if (i == space_at + 30) { int r, c; vz_key_for_char(' ', &r, &c); vz_set_key(&v, r, c, 0); }
      if (!strcmp(mode, "basic") && i >= 300 && i < 300 + 24 * 10 && (i - 300) % 24 == 0) {
        int r, c, sh; char ch = type[(i - 300) / 24];
        if (vz_key_for_char_shift(ch, &r, &c, &sh)) {
          if (sh) vz_set_key(&v, 2, 2, 1);
          vz_set_key(&v, r, c, 1);
        }
      }
      if (!strcmp(mode, "basic") && i >= 312 && i < 312 + 24 * 10 && (i - 312) % 24 == 0) {
        int r, c, sh; char ch = type[(i - 312) / 24];
        if (vz_key_for_char_shift(ch, &r, &c, &sh)) {
          vz_set_key(&v, r, c, 0);
          if (sh) vz_set_key(&v, 2, 2, 0);
        }
      }
      irq_acc += 50;
      if (irq_acc >= 60) { irq_acc -= 60; vz_frame_irq(&v); }
      vz_run_cycles(&v, 3580000 / 60);
      render_booted(status);
    } else render_menu();
    size_t len = frame_build_list(list, frame_psg_silence);
    if ((int)len > max_list) max_list = len;
    apply_list(list, len);
  }
  // flush: keep sending lists of the same picture until shown == want
  int flush = 0;
  while (memcmp(frame_want, frame_shown, sizeof frame_want) && flush < 60) {
    size_t len = frame_build_list(list, frame_psg_silence);
    if ((int)len > max_list) max_list = len;
    apply_list(list, len); flush++;
  }
  int diff = 0;
  for (unsigned i = 0; i < sizeof frame_want; i++)
    if (frame_want[i] != frame_shown[i]) diff++;
  // simulated VRAM must match want in pattern+colour tables
  int vram_diff = 0;
  for (int i = 0; i < FRAME_TABLE; i++) {
    if (vram[FRAME_PATTERN + i] != frame_want[i]) vram_diff++;
    if (vram[FRAME_COLOUR + i] != frame_want[FRAME_TABLE + i]) vram_diff++;
  }
  printf("mode=%s pc=%04X latch=%02X edges=%u max_list=%d flush_frames=%d "
         "want_diff=%d vram_diff=%d list_errors=%d\n",
         mode, v.pc, v.latch, v.speaker_edges, max_list, flush, diff,
         vram_diff, list_errors);
  write_png(out);
  return (list_errors || diff || vram_diff) ? 2 : 0;
}
