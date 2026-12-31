#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
// Minimal ZIP reader for game packs (HALCYON-sd.zip, VZANITY-sd.zip):
// stored + deflate entries, streamed through a 32K window, never
// extracted whole. Random reads: forward reads continue the inflate
// stream; backward/far reads restart it from the entry start, or from
// the nearest checkpoint when an index is attached (below).
//
// v0.5.0: the inflate core is bulk/table-driven. The old byte-at-a-time
// core discarded about 1.2 MB/s on the cart (armcount), so HALCYON's
// 29 MB forward jump in its 171 MB .DAT was a ~25 s frozen list, and
// every re-read of an earlier sector restarted inflate from zero.
// Checkpoints every ZIP_CKPT_SPACING bytes (full inflate state + the
// 32K window, kept in PSRAM by the caller) cap any seek's discard at
// one spacing; main.c builds/loads the index once per big entry and
// caches it on the card.
#define ZIP_MAX_ENTRIES 8
#define ZIP_CKPT_SPACING (2u * 1024 * 1024)
// Random-access read of the .zip file itself.
typedef bool (*zip_read_fn)(void *ctx, uint32_t off, uint8_t *buf, uint32_t len);
typedef struct {
  char name[64];       // full path inside zip
  uint16_t method;     // 0 stored, 8 deflate
  uint32_t comp_size, uncomp_size, data_off; // data_off in zip file
} zip_entry_t;
// Resumable inflate state at one uncompressed offset (the window copy
// is stored beside it by the caller, 32768 bytes per checkpoint).
typedef struct {
  uint32_t out_pos;    // uncompressed offset this state produces next
  uint32_t fetch_pos;  // next compressed byte to fetch from the zip
  uint32_t bitbuf;
  uint32_t stored_left, copy_left, copy_dist;
  int16_t bitcnt, state, final_block, pad;
  uint8_t lit_lens[288], dist_lens[32];
} zip_ckpt_t;
#define ZIP_CKPT_BYTES (sizeof(zip_ckpt_t) + 32768)
typedef struct {
  zip_read_fn read; void *ctx; uint32_t file_size;
  zip_entry_t entries[ZIP_MAX_ENTRIES]; int nentries;
  uint8_t *window;     // caller-provided 32768 bytes (SRAM: hot)
  // inflate state for current entry
  int cur;             // entry index or -1
  uint32_t out_pos;    // next uncompressed byte to produce
  uint32_t comp_pos;   // next compressed byte to fetch
  uint8_t inbuf[512]; uint32_t in_len, in_pos;
  uint32_t bitbuf; int bitcnt;
  int state;           // 0 block header, 1 stored, 2 compressed, 3 done
  int final_block;
  uint32_t stored_left;
  uint16_t lit_count[16], lit_sym[288];
  uint16_t dist_count[16], dist_sym[32];
  uint8_t lit_lens[288], dist_lens[32];
  // fast Huffman tables are shared statics in zip.c (one stream at a
  // time; rebuilt when the stream changes): packed symbol|length<<9
  uint32_t copy_left, copy_dist;
  bool error;
  // checkpoint index for one entry (caller-owned, e.g. in PSRAM):
  // ckpts[i] is the state at out_pos i*ZIP_CKPT_SPACING, and
  // ckpt_windows[i*32768] its window copy. count includes offset 0.
  int ckpt_entry;
  uint32_t ckpt_spacing;
  const zip_ckpt_t *ckpts;
  const uint8_t *ckpt_windows;
  int ckpt_count;
} zip_t;
// window must point to 32768 bytes. Returns entry count or -1.
int zip_open(zip_t *z, zip_read_fn fn, void *ctx, uint32_t file_size,
             uint8_t *window);
// Read 512 bytes at uncompressed offset (zero-padded past EOF).
bool zip_read512(zip_t *z, int entry, uint32_t off, uint8_t *buf512);
// Read len bytes at uncompressed offset (for small .VZ files).
bool zip_read(zip_t *z, int entry, uint32_t off, uint8_t *buf, uint32_t len);
// Inflate-discard forward to uncompressed offset (index building and
// seeks). The stream must already be on this entry at or before off.
bool zip_skip_to(zip_t *z, int entry, uint32_t off);
// Save/restore the current inflate state. Save also copies the window
// to window_copy; restore copies it back and rebuilds the tables.
void zip_ckpt_save(zip_t *z, zip_ckpt_t *ck, uint8_t *window_copy);
bool zip_ckpt_restore(zip_t *z, int entry, const zip_ckpt_t *ck,
                      const uint8_t *window_copy);
// Attach a checkpoint index (see zip_t fields). count 0 detaches.
void zip_ckpts_attach(zip_t *z, int entry, const zip_ckpt_t *ckpts,
                      const uint8_t *windows, int count, uint32_t spacing);
