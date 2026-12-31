// VZ200/VZ300 (Laser 210/310) + BennVenn SD emulation for Parrot Cart.
// See README.md for install, controls and honest limits.
#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include <strings.h>
#include "pico/stdlib.h"
#include "cvframes.h"
#include "cvdiag.h"
#include "cvinput.h"
#include "cvsd.h"
#include "cvusb.h"
#include "vzkernel.h" // gbkernel + sample stream + F18A (src/kernel.asm)
#include "handoff.h"
#include "frame.h"
#include "vz.h"
#include "vfat.h"
#include "zip.h"
#include "cvpsram.h"

static uint8_t list[FRAME_LIST_MAX];
static cvin_t pad;
static fs_t fs;
static vz_t vz;
static vfat_t fat;
static char status[64] = "PUT .VZ FILES IN /VZ200";
static bool booted, tried, mounted;
static bool keys_qam; // stick scheme: false QAOP+WASD, true Q/A/M/comma (keypad * toggles)
static bool pencil_on; // Pencil II keyboard reports accepted (default off:
                       // on a stock Coleco the scan aliases the controllers
                       // and would phantom-type; hold keypad # to toggle, or
                       // auto-on when the kernel finds the Pencil BIOS)
static bool f18a; // kernel probe: fire-report bit 2 (F18A palette loaded)
static bool rendered_once;
static uint32_t rendered_snap_seq; // vz.snap_seq last encoded
static int dc_state; // DC block state, avg x256
static uint64_t vz_sched; // VZ cycle the next list starts at
static void audio_reset(void);
static uint64_t vz_time, next_irq;
static uint8_t secbuf[512]; // static: core0 stack is only 2K

typedef struct {
  fs_file_t f; char path[96]; char name[40]; char label[48]; uint32_t size;
  int zip_id, zip_entry; // zip_id -1 = loose file; else entry inside zips[]
  int group; // loose folder id, or 100+zip_id: keeps .VZ with its own .DAT
} entry_t;
static int next_group = 1;
static int group_for_path(const char *path) {
  // one group per folder: /VZ200, /VZ200/HALCYON, launched file's folder...
  static char folders[16][96]; static int nfolders;
  char dir[96]; snprintf(dir, sizeof dir, "%s", path);
  char *slash = strrchr(dir, '/'); if (slash && slash != dir) *slash = 0;
  for (int i = 0; i < nfolders; i++)
    if (!strcasecmp(folders[i], dir)) return i + 1;
  if (nfolders < 16) { snprintf(folders[nfolders], 96, "%s", dir); return ++nfolders; }
  return next_group++;
}
static entry_t entries[VFAT_MAX_FILES];
static int nentries, open_idx = -1, open_zip = -1;
#define MAX_ZIPS 4
typedef struct { fs_file_t f; char path[64]; zip_t z; } zipfile_t;
static zipfile_t zips[MAX_ZIPS];
static int nzips;
// Inflate window in SRAM, shared (one stream at a time): it was in
// PSRAM, where every literal/match byte went through the 16K XIP
// cache -- a large part of HALCYON's streaming stalls (v0.5.0).
static uint8_t zip_window_sram[32768];
static uint8_t *zip_window = zip_window_sram;
// PSRAM layout: sector cache, checkpoint index, program buffer.
#define PSRAM_SECCACHE_OFF 0
#define SECCACHE_SLOTS 1024 // 512K of inflated/loose sectors
#define PSRAM_CKPT_OFF (512 * 1024)
#define PSRAM_CKPT_CAP (3 * 1024 * 1024)
#define PSRAM_PROG_OFF (PSRAM_CKPT_OFF + PSRAM_CKPT_CAP)
static uint8_t *psram_base; // CVPSRAM_CACHED when PSRAM is up
static uint32_t sec_tags[SECCACHE_SLOTS]; // (entry+1)<<20 | sector, 0=empty
static int active_zip = -1;
static void zip_activate(int id) {
  if (active_zip != id) { zips[id].z.cur = -1; active_zip = id; }
}
static entry_t *browser[VFAT_MAX_FILES];
static int nbrowser, sel;

static bool zip_src_read(void *ctx, uint32_t off, uint8_t *buf, uint32_t len) {
  zipfile_t *zf = ctx;
  int id = (int)(zf - zips);
  if (open_zip != id) {
    if (fs_open(&fs, &zf->f) != FS_OK) return false;
    open_zip = id; open_idx = -1;
  }
  while (len) {
    uint32_t lba = fs_lba(&fs, off / 512);
    if (!lba || !cvsd_read(lba, secbuf)) return false;
    uint32_t n = 512 - (off % 512); if (n > len) n = len;
    memcpy(buf, secbuf + (off % 512), n);
    buf += n; off += n; len -= n;
  }
  return true;
}
static int vfat_to_entry[VFAT_MAX_FILES];
static bool vfat_read(void *ctx, int vfat_idx, uint32_t off, uint8_t *buf) {
  (void)ctx;
  if (vfat_idx < 0 || vfat_idx >= fat.nfiles) return false;
  int idx = vfat_to_entry[vfat_idx];
  if (idx < 0 || idx >= nentries) return false;
  // Sector cache in PSRAM (1024 sectors): loaders re-read and verify
  // sectors constantly, and a zip re-read of an earlier sector used
  // to restart inflate from zero (HALCYON: ~80 restarts in its first
  // 10 s, each discarding up to 0.5 MB). Direct-mapped by sector.
  uint32_t tag = ((uint32_t)(idx + 1) << 20) | (off >> 9);
  uint32_t slot = ((off >> 9) + (uint32_t)idx * 131) & (SECCACHE_SLOTS - 1);
  if (psram_base && sec_tags[slot] == tag) {
    memcpy(buf, psram_base + PSRAM_SECCACHE_OFF + slot * 512, 512);
    return true;
  }
  bool ok;
  if (entries[idx].zip_id >= 0) {
    zip_activate(entries[idx].zip_id);
    ok = zip_read512(&zips[entries[idx].zip_id].z,
                     entries[idx].zip_entry, off, buf);
  } else {
    if (open_idx != idx) {
      if (fs_open(&fs, &entries[idx].f) != FS_OK) return false;
      open_idx = idx; open_zip = -1;
    }
    uint32_t lba = fs_lba(&fs, off / 512);
    if (!lba) { memset(buf, 0, 512); ok = true; }
    else ok = cvsd_read(lba, buf);
  }
  if (ok && psram_base) {
    memcpy(psram_base + PSRAM_SECCACHE_OFF + slot * 512, buf, 512);
    sec_tags[slot] = tag;
  }
  return ok;
}
// Rebuild virtual FAT with the booted program's own group first, so if
// the same game is on the card both unzipped and as a .zip (duplicate
// HALCYON.DAT names), DOS find returns the copy matching the .VZ booted.
static void rebuild_fat(int prefer_group) {
  vfat_init(&fat, vfat_read, NULL);
  int n = 0;
  for (int pass = 0; pass < 2; pass++)
    for (int i = 0; i < nentries; i++) {
      if ((entries[i].group == prefer_group) != (pass == 0)) continue;
      vfat_to_entry[n++] = i;
      vfat_add(&fat, entries[i].name, entries[i].size);
    }
  vfat_finish(&fat);
  vz.sector_count = fat.total_sectors;
}
static uint32_t find_cb(void *ctx, const char *name, uint32_t *size) {
  return vfat_find_lba(ctx, name, size);
}
static bool has_ext(const char *name, const char *ext) {
  size_t n = strlen(name), e = strlen(ext);
  if (n < e) return false;
  for (size_t i = 0; i < e; i++)
    if (toupper((unsigned char)name[n - e + i]) != ext[i]) return false;
  return true;
}
static void add_entry(const fs_file_t *f, const char *path) {
  if (nentries >= VFAT_MAX_FILES || f->is_dir) return;
  entry_t *en = &entries[nentries];
  en->f = *f; en->zip_id = -1; en->zip_entry = -1;
  en->size = (uint32_t)f->size; en->group = group_for_path(path);
  snprintf(en->path, sizeof en->path, "%s", path);
  snprintf(en->name, sizeof en->name, "%.39s", f->name);
  { char nm[40]; snprintf(nm, sizeof nm, "%.39s", en->name);
    snprintf(en->label, sizeof en->label, "%.39s", nm); }
  if (has_ext(en->name, ".VZ")) browser[nbrowser++] = en;
  nentries++;
}
// A .zip pack as given (HALCYON-sd.zip): inner .VZ/.DAT stream from
// the zip on the card, no unzip, DAT never extracted whole.
static void add_zip(const fs_file_t *f, const char *path) {
  if (nzips >= MAX_ZIPS || f->is_dir || !zip_window) return;
  zipfile_t *zf = &zips[nzips];
  zf->f = *f;
  snprintf(zf->path, sizeof zf->path, "%s", path);
  if (zip_open(&zf->z, zip_src_read, zf, (uint32_t)f->size, zip_window) < 0)
    return;
  int id = nzips++;
  for (int i = 0; i < zf->z.nentries && nentries < VFAT_MAX_FILES; i++) {
    const char *base = strrchr(zf->z.entries[i].name, '/');
    base = base ? base + 1 : zf->z.entries[i].name;
    if (!has_ext(base, ".VZ") && !has_ext(base, ".DAT") &&
        !has_ext(base, ".ROM") && !has_ext(base, ".BIN")) continue;
    entry_t *en = &entries[nentries];
    en->f = *f; en->zip_id = id; en->zip_entry = i;
    en->size = zf->z.entries[i].uncomp_size; en->group = 100 + id;
    snprintf(en->path, sizeof en->path, "%s", path);
    snprintf(en->name, sizeof en->name, "%s", base);
    { char nm[40]; snprintf(nm, sizeof nm, "%.39s", en->name);
    snprintf(en->label, sizeof en->label, "%.30s [ZIP]", nm); }
    if (has_ext(en->name, ".VZ")) browser[nbrowser++] = en;
    nentries++;
  }
}
typedef struct { fs_file_t f; char path[96]; } pending_zip_t;
static pending_zip_t pending_zips[MAX_ZIPS];
static int npending_zips;
static void scan_dir(const char *path, int depth) {
  static fs_dir_t dirs[3]; // one per depth: recursion must not clobber parent
  fs_dir_t *dir = &dirs[depth];
  if (fs_dir_open_path(&fs, dir, path) != FS_OK) return;
  fs_file_t e;
  while (fs_dir_next(&fs, dir, &e) == 1) {
    static char full[96];
    snprintf(full, sizeof full, "%s/%s", path, e.name);
    if (e.is_dir) { if (depth < 2) scan_dir(full, depth + 1); }
    else if (has_ext(e.name, ".ZIP")) {
      if (npending_zips < MAX_ZIPS) {
        pending_zips[npending_zips].f = e;
        snprintf(pending_zips[npending_zips].path, 96, "%s", full);
        npending_zips++;
      }
    } else if (has_ext(e.name, ".VZ") || has_ext(e.name, ".DAT") ||
             has_ext(e.name, ".ROM") || has_ext(e.name, ".BIN"))
      add_entry(&e, full);
    if (nentries >= VFAT_MAX_FILES) return;
  }
}
static void open_pending_zips(void) {
  for (int i = 0; i < npending_zips; i++)
    add_zip(&pending_zips[i].f, pending_zips[i].path);
  npending_zips = 0;
}
static bool read_whole(entry_t *en, uint8_t *buf, uint32_t max, uint32_t *len) {
  if (en->size > max) return false;
  if (en->zip_id >= 0) {
    zip_activate(en->zip_id);
    if (!zip_read(&zips[en->zip_id].z, en->zip_entry, 0, buf, en->size))
      return false;
    *len = en->size; return true;
  }
  if (fs_open(&fs, &en->f) != FS_OK) return false;
  open_idx = (int)(en - entries); open_zip = -1;
  uint32_t done = 0;
  while (done < en->size) {
    uint32_t lba = fs_lba(&fs, done / 512);
    if (!lba || !cvsd_read(lba, secbuf)) return false;
    uint32_t n = en->size - done; if (n > 512) n = 512;
    memcpy(buf + done, secbuf, n); done += n;
  }
  *len = done; return true;
}
static void try_rom(void) {
  // fs_find is case-insensitive, so vz300.rom works too; listed
  // explicitly because that is the name Craig's ROM has.
  const char *paths[] = {"/BIOS/VZ200.ROM", "/BIOS/VZ300.ROM",
                         "/BIOS/vz300.rom", "/BIOS/vz200.rom",
                         "/VZ200/VZ200.ROM", "/VZ200/VZ300.ROM", "/VZ200/VZ.ROM"};
  for (int i = 0; i < 7; i++) {
    fs_file_t f;
    if (fs_find(&fs, paths[i], &f) != FS_OK || f.size != 16384) continue;
    entry_t en; en.f = f; en.zip_id = -1; en.size = (uint32_t)f.size;
    snprintf(en.path, sizeof en.path, "%s", paths[i]);
    uint32_t len;
    if (read_whole(&en, vz.rom, 16384, &len)) { vz.rom_loaded = true; return; }
  }
}
static uint8_t prog_small[4096]; // no-PSRAM fallback (was 8192; ADAM code
                                 // needed the RAM); PSRAM cap is 64K
static uint8_t *prog_buf = prog_small; // PSRAM when available
static uint32_t prog_cap = sizeof prog_small;

// ---- checkpoint index for big zip entries (v0.5.0) ----
// HALCYON jumps around its 171 MB .DAT (0.5 MB -> 29.5 MB at 9 s,
// similar every attract loop); without an index each jump inflate-
// discards from the entry start or the current stream position.
// The index (inflate state + window every 2 MB, in PSRAM) caps a
// seek's discard at 2 MB. Building it inflates the entry once, so
// it is cached on the card in /VZ200 as <zip-stem>.ZXnn parts and
// loaded on later launches; the header is validated against the
// zip and entry, and the whole index is checksummed.
static void render(void);
static int indexed_zip = -1, indexed_entry = -1;
typedef struct {
  char magic[8];       // "VZIX1"
  uint32_t zip_size, data_off, comp_size, uncomp_size;
  uint32_t spacing, count, total, checksum; // checksum of bytes after this sector
  char zip_path[64];
  char entry_name[64];
} ix_header_t;
static uint32_t ix_checksum(const uint8_t *p, uint32_t n) {
  uint32_t h = 2166136261u;
  for (uint32_t i = 0; i < n; i++) { h ^= p[i]; h *= 16777619u; }
  return h;
}
// Show progress and keep the console fed with silent lists while a
// long index load/build/save blocks the main loop.
static void pump_progress(const char *verb, const char *name, int pct) {
  snprintf(status, sizeof status, "%s %.28s %d%%", verb, name, pct);
  render();
  static uint8_t silent[FRAME_SAMPLES];
  for (int k = 0; k < FRAME_SAMPLES; k++) silent[k] = PCM_REST;
  size_t len = frame_build_sample_list(list, silent);
  while (!cvf_publish(list, len)) cvf_task(time_us_32());
  cvf_task(time_us_32());
}
static void ix_stem(const char *path, char *out, size_t cap) {
  const char *base = strrchr(path, '/');
  base = base ? base + 1 : path;
  size_t n = 0;
  for (const char *p = base; *p && *p != '.' && n + 1 < cap && n < 24; p++)
    out[n++] = isalnum((unsigned char)*p) || *p == '-' || *p == '_'
                   ? *p : '_';
  out[n] = 0;
  if (!n) snprintf(out, cap, "ZIP");
}
static uint32_t ix_part_cap(void) {
  // fs_create caps a file at 256 clusters; parts of 200, at most 1 MB
  uint32_t cap = 200u << fs.spc_shift << 9;
  return cap > 1024 * 1024 ? 1024 * 1024 : cap;
}
static bool ix_read_part(const char *stem, int part, uint8_t *dst,
                         uint32_t want, const char *name, int pct) {
  char path[96];
  snprintf(path, sizeof path, "/VZ200/%s.ZX%02d", stem, part);
  fs_file_t f;
  if (fs_find(&fs, path, &f) != FS_OK || f.is_dir ||
      (uint32_t)f.size != want || fs_open(&fs, &f) != FS_OK)
    return false;
  uint32_t done = 0;
  while (done < want) {
    uint32_t lba = fs_lba(&fs, done / 512);
    if (!lba || !cvsd_read(lba, secbuf)) return false;
    uint32_t n = want - done; if (n > 512) n = 512;
    memcpy(dst + done, secbuf, n);
    done += n;
    if (!(done & 0xFFFF)) pump_progress("LOADING INDEX", name, pct);
  }
  return true;
}
static bool ix_load(const char *stem, uint8_t *base, uint32_t total,
                    const char *name) {
  uint32_t cap = ix_part_cap(), done = 0;
  for (int part = 0; done < total; part++) {
    uint32_t want = total - done; if (want > cap) want = cap;
    if (!ix_read_part(stem, part, base + done, want, name,
                      (int)(done * 100 / total)))
      return false;
    done += want;
  }
  return true;
}
static bool ix_save(const char *stem, const uint8_t *base, uint32_t total,
                    const char *name) {
  fs_file_t f;
  if (fs_find(&fs, "/VZ200", &f) != FS_OK) {
    static const uint16_t dir16[5] = {'V', 'Z', '2', '0', '0'};
    bool made = false;
    fs_set_writer(&fs, cvsd_write);
    if (fs_mkdir(&fs, "/", dir16, 5, &f, &made) != FS_OK) return false;
  }
  if (!f.is_dir) return false;
  fs_set_writer(&fs, cvsd_write);
  uint32_t cap = ix_part_cap(), done = 0;
  for (int part = 0; done < total; part++) {
    uint32_t want = total - done; if (want > cap) want = cap;
    char nm[48];
    snprintf(nm, sizeof nm, "%s.ZX%02d", stem, part);
    uint16_t name16[48]; int nn = 0;
    for (const char *p = nm; *p && nn < 47; p++) name16[nn++] = (uint8_t)*p;
    bool made = false;
    int cr = fs_create(&fs, "/VZ200", name16, nn, want, &f, &made);
    if (cr == FS_OK && (uint32_t)f.size != want) { // stale part, wrong size
      fs_delete(&fs, "/VZ200", name16, nn);
      cr = fs_create(&fs, "/VZ200", name16, nn, want, &f, &made);
    }
    if (cr != FS_OK || (uint32_t)f.size != want ||
        fs_open(&fs, &f) != FS_OK)
      return false;
    for (uint32_t off = 0; off < want; off += 512) {
      uint32_t n = want - off; if (n > 512) n = 512;
      memset(secbuf, 0, 512);
      memcpy(secbuf, base + done + off, n);
      if (fs_write_sec(&fs, off / 512, secbuf) != FS_OK) return false;
      if (!(off & 0xFFFF))
        pump_progress("SAVING INDEX", name, (int)((done + off) * 100 / total));
    }
    done += want;
  }
  return true;
}
// Index the largest deflated entry in the booted program's group, if
// it is big enough for seeks to hurt. Failure leaves the fast
// inflate + sector cache path; the game still boots.
static void ensure_index(entry_t *boot) {
  if (!psram_base || !mounted) return;
  entry_t *big = NULL;
  for (int i = 0; i < nentries; i++) {
    entry_t *en = &entries[i];
    if (en->group != boot->group || en->zip_id < 0) continue;
    zip_entry_t *ze = &zips[en->zip_id].z.entries[en->zip_entry];
    if (ze->method != 8 || ze->uncomp_size <= 4 * 1024 * 1024) continue;
    if (!big || en->size > big->size) big = en;
  }
  if (!big) return;
  if (indexed_zip == big->zip_id && indexed_entry == big->zip_entry) return;
  zipfile_t *zf = &zips[big->zip_id];
  zip_entry_t *ze = &zf->z.entries[big->zip_entry];
  uint32_t spacing = ZIP_CKPT_SPACING;
  int count;
  uint32_t total;
  for (;;) {
    count = (int)(ze->uncomp_size / spacing) + 1;
    total = 512 + (uint32_t)count * ZIP_CKPT_BYTES;
    if (total <= PSRAM_CKPT_CAP) break;
    spacing *= 2;
  }
  uint8_t *base = psram_base + PSRAM_CKPT_OFF;
  zip_ckpt_t *ckpts = (zip_ckpt_t *)(base + 512);
  uint8_t *windows = base + 512 + (size_t)count * sizeof(zip_ckpt_t);
  char stem[32];
  ix_stem(zf->path, stem, sizeof stem);
  bool have = false;
  if (ix_load(stem, base, total, big->name)) {
    ix_header_t *h = (ix_header_t *)base;
    have = !memcmp(h->magic, "VZIX1", 6) &&
           h->zip_size == (uint32_t)zf->f.size &&
           h->data_off == ze->data_off && h->comp_size == ze->comp_size &&
           h->uncomp_size == ze->uncomp_size && h->spacing == spacing &&
           h->count == (uint32_t)count && h->total == total &&
           !strcmp(h->zip_path, zf->path) &&
           !strcmp(h->entry_name, ze->name) &&
           h->checksum == ix_checksum(base + 512, total - 512);
  }
  open_idx = -1; open_zip = -1; // cache reads changed the open file
  if (!have) {
    // Build: inflate the entry once, checkpointing each boundary.
    zip_ckpts_attach(&zf->z, big->zip_entry, NULL, NULL, 0, spacing);
    zip_activate(big->zip_id);
    static uint8_t dummy[512];
    if (!zip_read(&zf->z, big->zip_entry, 0, dummy, 0)) return;
    for (int i = 0; i < count; i++) {
      uint32_t at = (uint32_t)i * spacing;
      while (zf->z.out_pos < at) {
        uint32_t step = at - zf->z.out_pos;
        if (step > 256 * 1024) step = 256 * 1024;
        if (!zip_skip_to(&zf->z, big->zip_entry, zf->z.out_pos + step))
          return;
        pump_progress("INDEXING ZIP", big->name,
                      (int)((uint64_t)zf->z.out_pos * 100 / ze->uncomp_size));
      }
      zip_ckpt_save(&zf->z, &ckpts[i], windows + (size_t)i * 32768);
    }
    ix_header_t *h = (ix_header_t *)base;
    memset(base, 0, 512);
    memcpy(h->magic, "VZIX1", 6);
    h->zip_size = (uint32_t)zf->f.size;
    h->data_off = ze->data_off; h->comp_size = ze->comp_size;
    h->uncomp_size = ze->uncomp_size;
    h->spacing = spacing; h->count = count; h->total = total;
    snprintf(h->zip_path, sizeof h->zip_path, "%s", zf->path);
    snprintf(h->entry_name, sizeof h->entry_name, "%s", ze->name);
    h->checksum = ix_checksum(base + 512, total - 512);
    if (!ix_save(stem, base, total, big->name))
      snprintf(status, sizeof status, "INDEX NOT SAVED - CHECK SD");
    open_idx = -1; open_zip = -1;
  }
  if (indexed_zip >= 0 && indexed_zip != big->zip_id)
    zip_ckpts_attach(&zips[indexed_zip].z, indexed_entry, NULL, NULL, 0,
                     ZIP_CKPT_SPACING);
  zip_ckpts_attach(&zf->z, big->zip_entry, ckpts, windows, count, spacing);
  indexed_zip = big->zip_id; indexed_entry = big->zip_entry;
}
static void boot_entry(entry_t *en) {
  uint32_t len;
  if (!read_whole(en, prog_buf, prog_cap, &len)) {
    snprintf(status, sizeof status, "FILE WON'T OPEN / TOO BIG");
    return;
  }
  ensure_index(en);
  rebuild_fat(en->group);
  vz_reset(&vz);
  const char *err = vz_load_vz(&vz, prog_buf, len);
  if (err) { snprintf(status, sizeof status, "LOAD: %s", err); booted = false; return; }
  booted = true; rendered_once = false; vz.vram_dirty = true;
  vz_time = 0; next_irq = 3580000 / 50; audio_reset();
  (void)vz_speaker_take(&vz);
  snprintf(status, sizeof status, "RUNNING %.24s", vz.boot_name);
  static char note[33];
  snprintf(note, sizeof note, "VZ200: %.25s", en->name);
  cvf_note(note);
}
static const uint8_t vz_to_coleco[11] = {
  FC_BLACK, FC_MGREEN, FC_LYELLOW, FC_DBLUE, FC_LRED, FC_WHITE,
  FC_CYAN, FC_MAGENTA, FC_DYELLOW, FC_DGREEN, FC_DYELLOW
};
// Render the wanted picture into frame_want (frame.h): the VZ screen
// scaled to 176 rows + a status line, or the file-picker menu. The
// frame diff then sends what fits each TV frame; the rest follows in
// later frames, so heavy frames converge instead of tearing.
typedef struct { int y; char text[44]; uint8_t fg; } menu_line_t;
static char last_status[64];
static int last_sel = -1, last_nbrowser = -1;
static bool last_booted;
static void render_status(void) {
  static uint8_t row[256];
  for (int y = 176; y < 192; y++) {
    memset(row, FC_BLACK, 256);
    if (y >= 180 && y < 188)
      frame_stamp(row, 8, y - 180, status, FC_GRAY); // 8px TV margin
    frame_encode_row(y, row);
  }
}
static void render(void) {
  static uint8_t row[256];
  if (booted) {
    bool status_changed = strcmp(status, last_status) != 0;
    // Render the completed VZ frame snapshot (50 Hz), not the live
    // latch at this list's instant: mid-frame CSS flips (raster
    // splits) aliased against the 59.94 Hz list and shimmered
    // (FOX FORCE FIVE film, v0.9.6).
    if (vz.snap_seq == rendered_snap_seq && !status_changed &&
        rendered_once && last_booted)
      return; // no new VZ frame: no encode work this list
    // frame_want's picture rows were encoded at the frame IRQ;
    // here we only note the new frame and refresh the status line.
    rendered_snap_seq = vz.snap_seq;
    vz.vram_dirty = false;
    if (status_changed || !rendered_once || !last_booted) render_status();
    frame_dirty = true;
    snprintf(last_status, sizeof last_status, "%s", status);
    last_booted = true; rendered_once = true;
    return;
  }
  if (rendered_once && !last_booted && sel == last_sel &&
      nbrowser == last_nbrowser && !strcmp(status, last_status))
    return;
  static menu_line_t lines[20];
  int nl = 0;
  #define LINE(yy, fg_, ...) do { lines[nl].y = (yy); lines[nl].fg = (fg_); \
    snprintf(lines[nl].text, sizeof lines[nl].text, __VA_ARGS__); nl++; } while (0)
  LINE(8, FC_LYELLOW, f18a ? "VZ200 / VZ300 + BennVenn SD  F18A"
                            : "VZ200 / VZ300 + BennVenn SD");
  if (!nbrowser) {
    LINE(32, FC_WHITE, "No .VZ in /VZ200 on card");
    LINE(52, FC_WHITE, "Put .VZ or .ZIP in /VZ200");
    LINE(72, FC_WHITE, "BASIC ROM: /BIOS/VZ300.ROM");
    LINE(92, FC_GRAY, "USB keyboard: full VZ keys");
    LINE(112, FC_GRAY, "Stick WASD+QAOP, fire space");
  }
  for (int i = 0; i < nbrowser && i < 14; i++)
    LINE(32 + i * 10, i == sel ? FC_LYELLOW : FC_WHITE, "%s %.36s",
         i == sel ? ">" : " ", browser[i]->label);
  LINE(160, FC_GRAY, "* keys %s  #hold Pencil %s",
       keys_qam ? "Q/A/M/comma" : "QAOP+WASD", pencil_on ? "ON" : "OFF");
  LINE(180, FC_GRAY, "%.40s", status);
  #undef LINE
  for (int y = 0; y < 192; y++) {
    memset(row, FC_BLACK, 256);
    for (int i = 0; i < nl; i++)
      if (y >= lines[i].y && y < lines[i].y + 8)
        frame_stamp(row, 8, y - lines[i].y, lines[i].text, lines[i].fg);
    frame_encode_row(y, row);
  }
  frame_dirty = true;
  snprintf(last_status, sizeof last_status, "%s", status);
  last_sel = sel; last_nbrowser = nbrowser;
  last_booted = false; rendered_once = true;
}
static void set_char(char ch, bool down) {
  int r, col, shift;
  if (vz_key_for_char_shift(ch, &r, &col, &shift)) {
    if (shift) vz_set_key(&vz, 2, 2, down); // SHIFT row2 col2
    vz_set_key(&vz, r, col, down);
  }
}
static void apply_pad(void) {
  // Both common VZ schemes at once: WASD and QAOP (VZTYPE is QAOP;
  // WASD-only left Up/Down/Right dead there and Left, as 'A', moved
  // the ship down). 'A' is Down in QAOP but Left in WASD, so it can
  // only be Down: Left sends 'O' alone, else QAOP games diagonal
  // down-left. A WASD-only game loses stick-Left (USB 'A' still works).
  const bool up = !!(pad.held & CVIN_UP), down = !!(pad.held & CVIN_DOWN);
  const bool left = !!(pad.held & CVIN_LEFT), right = !!(pad.held & CVIN_RIGHT);
  // FOX FORCE FIVE is Q/A/M/comma with P=pause and W=call a friend, so
  // sending every scheme at once pauses it when steering right and
  // calls a friend when steering up. Keypad * toggles to that scheme
  // alone (fire2 = W there); default keeps QAOP+WASD for VZTYPE.
  if (keys_qam) {
    set_char('W', !!(pad.held & CVIN_FIRE_R));
    set_char('Q', up); set_char('A', down);
    set_char('M', left); set_char(',', right);
    set_char('S', false); set_char('O', false);
    set_char('D', false); set_char('P', false);
  } else {
    set_char('W', up);   set_char('Q', up);
    set_char('S', down); set_char('A', down);
    set_char('O', left); set_char('M', left); // PLUMMET: Q/A/M/comma
    set_char('D', right); set_char('P', right); set_char(',', right);
  }
  set_char(' ', !!(pad.held & CVIN_FIRE_L));
  set_char('\r', !keys_qam && !!(pad.held & CVIN_FIRE_R));
  for (int d = 0; d <= 9; d++) set_char('0' + d, pad.key == d);
  int r, c;
  if (vz_key_for_char(1, &r, &c)) vz_set_key(&vz, r, c, pad.key == CVIN_STAR);
  if (vz_key_for_char(2, &r, &c)) vz_set_key(&vz, r, c, pad.key == CVIN_HASH);
}
// USB keyboard state, held across frames (v0.6.0). The old code set a
// VZ key only on the USB event, then apply_pad() cleared W/A/S/D,
// space, RETURN and the digits every frame, so a held USB key died a
// frame later; and it copied the US shift modifier straight to the VZ
// SHIFT key, so '=' (VZ shift+'-', no US shift) typed '-' and an
// uppercase letter typed its VZ graphics character. Now the held
// ASCII characters are re-applied after the pad every frame, and VZ
// SHIFT is whatever the held characters need on the VZ matrix (a
// standalone US shift, with no character held, still gives VZ SHIFT
// for games; shift+letter graphics characters are the trade-off).
static bool usb_held[128], usb_applied[128];
static bool usb_shift, usb_ctrl;
static void apply_usb(void) {
  cvkey_t k;
  while (cvusb_key(&k)) {
    usb_shift = !!(k.mods & CVKEY_SHIFT);
    usb_ctrl = !!(k.mods & CVKEY_CTRL);
    char ch = 0;
    if (k.ascii && (unsigned char)k.ascii < 128)
      ch = (char)toupper((unsigned char)k.ascii);
    else if (k.usage == 0x52) ch = keys_qam ? 0 : 'W';
    else if (k.usage == 0x51) ch = keys_qam ? 0 : 'S';
    else if (k.usage == 0x4F) ch = keys_qam ? 0 : 'D';
    if (ch) usb_held[(unsigned char)ch] = k.down;
    // Arrows also give the QAOP scheme, like the stick (above);
    // Left is 'O' alone, Down is 'A'+'S' ('A' cannot be both).
    // In Q/A/M/comma scheme (keypad *) arrows give only that scheme.
    if (k.usage == 0x52) usb_held['Q'] = k.down;
    else if (k.usage == 0x51) usb_held['A'] = k.down;
    else if (k.usage == 0x50) { if (!keys_qam) usb_held['O'] = k.down; usb_held['M'] = k.down; }
    else if (k.usage == 0x4F) { if (!keys_qam) usb_held['P'] = k.down; usb_held[','] = k.down; }
  }
  bool any_held = false, need_shift = false;
  for (int ch = 0; ch < 128; ch++) {
    if (usb_applied[ch] && !usb_held[ch]) {
      set_char((char)ch, false);
      usb_applied[ch] = false;
    }
    if (usb_held[ch]) {
      int r, c, shift;
      set_char((char)ch, true);
      usb_applied[ch] = true;
      any_held = true;
      if (vz_key_for_char_shift((char)ch, &r, &c, &shift) && shift)
        need_shift = true;
    }
  }
  int r, c;
  if (vz_key_for_char(1, &r, &c))
    vz_set_key(&vz, r, c,
               need_shift || (usb_shift && !any_held) ||
                   pad.key == CVIN_STAR);
  if (vz_key_for_char(2, &r, &c))
    vz_set_key(&vz, r, c, usb_ctrl || pad.key == CVIN_HASH);
}

// ADAM keyboard (v0.9.3): on a real ADAM the kernel initialises
// AdamNet at start-up (no EOS in ColecoVision mode) and polls the
// keyboard DCB in a sample-stream tail slot, reporting the key byte
// as two nibbles plus status/seq in controller 2's report slots
// (cvf_input2: hi, lo, (status<<2)|seq; status 0 no ADAM, 1 ready,
// 2 ADAM but keyboard init failed). The keyboard sends character
// events, no key-up, so each byte is queued and held on the VZ
// matrix for a few lists, then released for a few (BASIC debounce),
// generally -- BASIC and games alike. Mapping: ASCII as labelled
// (lowercase types uppercase, as with USB), Return, Backspace and
// Delete as CTRL+M+CTRL+; (VZ rubout), Tab as space, CTRL+letter as CTRL+letter,
// arrows as Q/A/O/P, SmartKeys I-VI as 1-6; Home/Wild Card/Undo/
// Move/Store/Insert/Print/Clear are ignored.
//
// Pencil II keyboard (v0.9.5): the same report slots carry a Pencil
// key byte pos|mod<<6 (pos 0-62 in the BIOS matrix order, mod 0
// none, 1 SHIFT, 2 CODE, 3 FUNC) with status 0 (no BIOS seen) or 3
// (kernel found "COPYRIGHT SOUNDIC" at $01E8). The kernel scans the
// matrix in the sample tails when no ADAM keyboard is polling
// (ADAM status 1 takes precedence; status 2 reports are ignored
// here, so a failed ADAM keyboard cannot phantom-type). On a stock
// ColecoVision the matrix ports alias the controllers, so Pencil
// reports are ignored unless pencil_on: hold keypad # about a
// second to toggle (menu line and status line show the state), or
// status 3 auto-enables once. Mapping below is the BIOS tables
// (mt.u4 $19FD unshifted, $1A7B shifted, $1AF9 FUNC): letters,
// digits and symbols as labelled, CR = Return, SHIFT+cursor-left
// ($08) = Backspace (VZ cursor-left CTRL+M + rubout CTRL+;; CTRL+H
// types CLS in VZ BASIC, both verified in the simulator), cursors
// = Q/A/O/P as ADAM arrows,
// CODE+key = CTRL+key, FUNC+L/K/J = / ? @ (no other FUNC keyword
// codes are typed). This kernel has a Coleco header a Pencil BIOS
// would reject direct, so the path is a PEN-621 Coleco adaptor in
// the Pencil (pass-through unproven) or a future Pencil-header
// kernel; no direct-boot claim.
static int adam_status;               // 0 none, 1 ready, 2 failed
static int adam_seq = -1;
typedef struct { char ch; bool ctrl; } adam_ev_t;
static adam_ev_t adam_q[32];
static int adam_qh, adam_qt;
static char adam_cur;
static bool adam_cur_ctrl;
static int adam_phase;                // >0 holding, <0 gap, 0 idle
static void adam_push(char ch, bool ctrl) {
  int n = (adam_qt + 1) & 31;
  if (n != adam_qh) { adam_q[adam_qt] = (adam_ev_t){ch, ctrl}; adam_qt = n; }
}
static void adam_decode(uint8_t b) {
  if (b >= 0x20 && b < 0x7F) adam_push((char)b, false);
  else if (b == 0x0D) adam_push('\r', false);
  else if (b == 0x08 || b == 0x97) { adam_push('M', true); adam_push(';', true); }
  else if (b == 0x09) adam_push(' ', false);
  else if (b >= 1 && b <= 26) adam_push((char)('A' + b - 1), true);
  else if (b == 0xA0) adam_push('Q', false);        // arrows: QAOP
  else if (b == 0xA2) adam_push('A', false);
  else if (b == 0xA3) adam_push('O', false);
  else if (b == 0xA1) adam_push('P', false);
  else if (b >= 0x81 && b <= 0x86) adam_push((char)('1' + b - 0x81), false);
}
// Pencil BIOS key tables, mt.u4 $19FD / $1A7B / $1AF9, matrix order
// ports $F2 $EA $E6 $E3 $F0 $E8 $E4 $E1 $E0, bits 6..0.
static const uint8_t pencil_ktab0[63] = {
  250,248,251,246,51,50,49, 89,86,85,68,83,65,90, 54,53,55,69,88,87,81,
  72,66,0,67,32,0,0, 249,247,0,56,48,57,45, 71,82,0,75,59,76,58,
  84,52,0,73,80,79,13, 78,70,0,77,46,44,74, 167,0,0,160,10,161,163};
static const uint8_t pencil_ktab2[63] = {
  244,242,245,240,35,34,33, 89,86,85,68,83,65,90, 38,37,39,69,88,87,81,
  72,66,0,67,32,164,0, 243,241,0,40,94,41,61, 71,82,0,75,43,76,42,
  84,36,0,73,80,79,13, 78,70,0,77,62,60,74, 167,0,0,8,0,162,0};
static const uint8_t pencil_ktabf[63] = {   // FUNC: BASIC keyword codes
  0,0,0,0,178,177,176, 189,199,190,196,194,192,193, 181,180,182,186,195,185,184,
  201,210,0,197,32,0,0, 0,0,0,183,206,204,208, 200,187,0,63,212,47,213,
  188,179,0,205,209,207,13, 211,198,0,202,191,203,64, 167,0,0,0,0,0,0};
static void pencil_decode(uint8_t b) {
  int pos = b & 63, mod = b >> 6;
  if (pos >= 63) return;
  uint8_t code = mod == 1 ? pencil_ktab2[pos]
               : mod == 3 ? pencil_ktabf[pos] : pencil_ktab0[pos];
  if (mod == 2) {                                   // CODE = CTRL
    if (code >= 0x40 && code < 0x60) adam_push((char)code, true);
    else if (code == ';') adam_push(';', true);     // rubout
    else if (code == 13) adam_push('\r', false);
    return;
  }
  if (code >= 0x20 && code < 0x7F) adam_push((char)code, false);
  else if (code == 13) adam_push('\r', false);
  else if (code == 8) { adam_push('M', true); adam_push(';', true); }
  else if (code == 160) adam_push('O', false);      // cursors: QAOP
  else if (code == 161) adam_push('P', false);
  else if (code == 162 || code == 10) adam_push('A', false);
  else if (code == 163) adam_push('Q', false);
  // 0, function keys (240-251), $A7, FUNC keyword codes: ignored
}
static bool pencil_bios_seen;
static void adam_poll_input(void) {
  uint8_t hi, lo, ss;
  cvf_input2(&hi, &lo, &ss);
  adam_status = (ss >> 2) & 3;
  int seq = ss & 3;
  if (adam_status == 3 && !pencil_bios_seen) {      // Pencil BIOS found
    pencil_bios_seen = true;
    if (!pencil_on) {
      pencil_on = true;
      snprintf(status, sizeof status, "PENCIL KB ON (BIOS FOUND)");
      rendered_once = false;
    }
  }
  if (adam_seq < 0) { adam_seq = seq; return; }     // first read: sync
  if (seq != adam_seq) {
    adam_seq = seq;
    if (adam_status == 1) adam_decode((uint8_t)((hi << 4) | lo));
    else if (pencil_on && (adam_status == 0 || adam_status == 3))
      pencil_decode((uint8_t)((hi << 4) | lo));
  }
}
// Hold keypad # about a second to toggle Pencil typing. A tap stays
// CTRL (apply_pad/apply_usb), and * stays the stick-scheme toggle.
// Returns true on the frame it toggles.
static int hash_held;
static bool pencil_toggle_poll(void) {
  if (pad.key != CVIN_HASH) { hash_held = 0; return false; }
  if (++hash_held != 60) return false;              // ~1 s of lists
  pencil_on = !pencil_on;
  snprintf(status, sizeof status, "PENCIL KB %s (# HOLD = %s)",
           pencil_on ? "ON" : "OFF", pencil_on ? "OFF" : "ON");
  rendered_once = false;
  return true;
}
static void adam_set_cur(bool down) {
  set_char(adam_cur, down);
  if (adam_cur_ctrl) vz_set_key(&vz, 1, 2, down);   // CTRL row1 col2
}
static void apply_adam(void) {
  if (adam_phase > 0) {
    adam_set_cur(true);
    if (--adam_phase == 0) { adam_set_cur(false); adam_phase = -6; }
  } else if (adam_phase < 0) {
    adam_phase++;
  } else if (adam_qh != adam_qt) {
    adam_cur = adam_q[adam_qh].ch;
    adam_cur_ctrl = adam_q[adam_qh].ctrl;
    adam_qh = (adam_qh + 1) & 31;
    adam_phase = 6;
    adam_set_cur(true);
    adam_phase--;
  }
}

// Real speaker waveform: run the VZ in slices, average the signed
// speaker level, play it through the kernel sample stream
// (frame.h) at 10,749 samples/s (v0.9.0, the YARG v0.24 fix;
// v0.8.0 was 5,783/s with a boundary hold). Level is
// area-averaged 2x a sample (21,498 Hz sub-rate, 360 slices a
// list, near v0.8's 400) and decimated through a 25-tap Blackman
// windowed sinc, fc 4.6 kHz (-0.2 dB at 3 kHz, -2.4 dB at 4 kHz,
// -72 dB at 7 kHz), so square harmonics and VZANITY's 31 kHz PWM
// do not fold into the audio band. Symmetric fractional DC block
// (v0.8.0). Slices run to absolute cycle targets so instruction
// overshoot does not run the VZ fast.
static uint8_t levels[FRAME_SAMPLES];
static int16_t sub_hist[25];
static int sub_pos;
static const int16_t fir[25] = {
    0, 5, 22, -35, -165, 5, 578, 426, -1293, -2093, 2038, 9884,
    14024, 9884, 2038, -2093, -1293, 426, 578, 5, -165, -35, 22, 5, 0};
static void audio_reset(void) {
  dc_state = 0;
  sub_pos = 0;
  memset(sub_hist, 0, sizeof sub_hist);
  vz_sched = vz.cycles;
}
static void run_list_samples(void) {
  // VZ cycles in one list period: 180*333 Coleco cycles at
  // 3579545 Hz, VZ at 3.58 MHz = 59,948, split over 360 slices.
  const int total = 59948;
  const uint64_t base = vz_time;
  for (int k = 0; k < FRAME_SAMPLES; k++) {
    for (int j = 0; j < 2; j++) {
      const uint64_t target =
          vz_sched + (uint64_t)total * (2 * k + j + 1) / 360;
      vz_time = base + (uint64_t)total * (2 * k + j + 1) / 360;
      if (vz_time >= next_irq) {
        vz_frame_irq(&vz);
        next_irq += 3580000 / 50;
        if (next_irq <= vz_time) next_irq = vz_time + 3580000 / 50;
      }
      if (target > vz.cycles)
        vz_run_cycles(&vz, (int)(target - vz.cycles));
      sub_hist[sub_pos] = (int16_t)vz_speaker_take(&vz);
      sub_pos = (sub_pos + 1) % 25;
    }
    int acc = 0;
    for (int t = 0; t < 25; t++)
      acc += fir[t] * sub_hist[(sub_pos + t) % 25];
    int avg = (acc + 16384) >> 15;
    int diff = avg * 256 - dc_state;      // ~13 Hz DC block
    dc_state += diff >= 0 ? (diff + 64) >> 7 : -((-diff + 64) >> 7);
    int out = avg - (dc_state >> 8);
    int level = PCM_REST + out * 110 / 256;
    levels[k] = (uint8_t)(level < 0 ? 0 : level > 255 ? 255 : level);
  }
  vz_sched += total;
  vz_time = base + total;
}
int main(void) {
  static const cvf_config_t cfg = {vzkernel_bin, VZKERNEL_BIN_LEN,
                                   handoff_bin, HANDOFF_BIN_LEN};
  cvf_start(&cfg);              // first: the console is parked, waiting
  cvd_start();                  // a crash becomes a note on the menu
  cvf_note("VZ200/VZ300 + BennVenn SD");
  cvin_init(&pad);
  const cvl_t *block = cvf_launch();
  const bool have_file = block && block->path[0];
  vz_init(&vz);
  vz.enc_pattern = frame_want; vz.enc_colour = frame_want + FRAME_TABLE;
  vz.enc_map = vz_to_coleco; // encoded at each VZ frame IRQ (vz.h)
  vfat_init(&fat, vfat_read, NULL);
  vz.sector = vfat_sector; vz.sector_ctx = &fat;
  vz.find_file = find_cb; vz.find_ctx = &fat;
  // First list sets the name table; it is idempotent, so the console
  // can safely re-run it while the SD scan below blocks.
  size_t len = frame_names_list(list);
  bool pending = true;
  uint32_t seen = 0;
  for (;;) {
    cvf_task(time_us_32());
    if (tried) cvusb_task();
    if (pending && cvf_publish(list, len)) pending = false;
    if (pending || cvf_frames() == seen) continue;
    seen = cvf_frames();        // a TV frame started: build the next list
    uint8_t joy, fire, key;
    cvf_input(&joy, &fire, &key);
    adam_poll_input();
    if (booted && adam_status == 1 &&
        strstr(status, "USB KEYBOARD / STICK"))
      snprintf(status, sizeof status, "VZ BASIC - ADAM/USB KEYBOARD");
    else if (booted && pencil_on && adam_status != 1 &&
             strstr(status, "USB KEYBOARD / STICK"))
      snprintf(status, sizeof status, "VZ BASIC - PENCIL KB ON");
    if ((fire & 4) && !f18a) { f18a = true; rendered_once = false; }
    cvin_frame(&pad, joy, fire, key);
    cvin_update(&pad);
    if (!tried && seen >= 2) {
      // PSRAM + USB + SD after the first lists are flowing (the SDK
      // examples init PSRAM in-loop, SD after the first screen).
      tried = true;
      if (cvpsram_init()) { psram_base = CVPSRAM_CACHED;
        prog_buf = psram_base + PSRAM_PROG_OFF; prog_cap = 65536; }
      cvusb_start();
      if (cvsd_init() && fs_mount(&fs, cvsd_read) == FS_OK) {
        mounted = true;
        scan_dir("/VZ200", 0);
        // Launched from outside /VZ200 (single .VZ or unzipped folder
        // anywhere on card): scan its folder too so sibling .DAT loads.
        if (have_file && strncasecmp(block->path, "/VZ200/", 7)) {
          char dir[96]; snprintf(dir, sizeof dir, "%.95s", block->path);
          char *slash = strrchr(dir, '/');
          if (slash && slash != dir) { *slash = 0; scan_dir(dir, 0); }
          else if (slash) scan_dir("/", 1);
        }
        open_pending_zips();
        rebuild_fat(-1);
        try_rom();
        if (have_file) {
          const char *base = strrchr(block->path, '/');
          base = base ? base + 1 : block->path;
          entry_t *found = NULL;
          for (int i = 0; i < nbrowser && !found; i++)
            if (!strcasecmp(browser[i]->path, block->path) &&
                (has_ext(base, ".ZIP") || !strcasecmp(browser[i]->name, base)))
              found = browser[i];
          for (int i = 0; i < nbrowser && !found; i++)
            if (!strcasecmp(browser[i]->name, base)) found = browser[i];
          if (found) boot_entry(found);
          else {
            fs_file_t f;
            // Open the launched file through the launch block, not by
            // path: non-ASCII names have '?' in block->path
            // (docs/plugin-rules.md, examples/open-file).
            if (cvsd_open_launched(&fs, block, false, &f) == FS_OK) {
              int before = nbrowser;
              if (has_ext(base, ".ZIP")) add_zip(&f, block->path);
              else add_entry(&f, block->path);
              rebuild_fat(-1);
              if (nbrowser > before) boot_entry(browser[before]);
              else if (nentries) boot_entry(&entries[nentries - 1]);
            }
          }
        }
        if (!have_file && vz.rom_loaded) {
          // BIOS present, no file selected: just run BASIC.
          rebuild_fat(-1); vz_boot_basic(&vz); booted = true;
          rendered_once = false; vz_time = 0; next_irq = 3580000 / 50;
          audio_reset();
          snprintf(status, sizeof status, "%s", adam_status == 1
              ? "VZ BASIC - ADAM/USB KEYBOARD"
              : pencil_on ? "VZ BASIC - PENCIL KB ON"
                          : "VZ BASIC - USB KEYBOARD / STICK");
          cvf_note("VZ200: BASIC");
        } else if (!booted)
          snprintf(status, sizeof status, "%d FILES, %d PROGRAMS IN /VZ200",
                   nentries, nbrowser);
      } else {
        snprintf(status, sizeof status, "NO SD CARD / MOUNT FAILED");
      }
    }
    if (booted) {
      pencil_toggle_poll();
      if (cvin_key(&pad) == CVIN_STAR) {
        keys_qam = !keys_qam;
        snprintf(status, sizeof status, "KEYS %s (* TOGGLES)",
                 keys_qam ? "Q/A/M/COMMA" : "QAOP+WASD");
      }
      apply_pad();
      apply_usb();
      apply_adam();
      run_list_samples();
    } else {
      for (int k = 0; k < FRAME_SAMPLES; k++) levels[k] = PCM_REST;
      if (mounted && nbrowser) {
        const uint8_t pressed = cvin_pressed(&pad);
        const int k = cvin_key(&pad);
        if (pressed & CVIN_DOWN) sel = (sel + 1) % nbrowser;
        if (pressed & CVIN_UP) sel = (sel + nbrowser - 1) % nbrowser;
        pencil_toggle_poll();               // hold #: Pencil KB on/off
        if (k == CVIN_STAR) { keys_qam = !keys_qam; rendered_once = false; }
        else if ((pressed & CVIN_FIRE_L) ||
                 (k >= 0 && k != CVIN_HASH)) boot_entry(browser[sel]);
        while (adam_qh != adam_qt) {        // ADAM/Pencil arrows+Return
          char ch = adam_q[adam_qh].ch;
          adam_qh = (adam_qh + 1) & 31;
          if (ch == 'A' && sel < nbrowser - 1) sel++;
          else if (ch == 'Q' && sel > 0) sel--;
          else if (ch == '\r') { boot_entry(browser[sel]); break; }
        }
      }
    }
    render();
    len = frame_build_sample_list(list, levels);
    pending = true;
  }
}
