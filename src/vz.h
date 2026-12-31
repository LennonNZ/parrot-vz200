#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
// VZ200/VZ300 (Laser 210/310) core: Z80, MC6847, keyboard, speaker,
// BennVenn SD loader (ports 55-58 decimal) backed by a sector device.
typedef bool (*vz_sector_fn)(void *ctx, uint32_t lba, uint8_t *buf, bool write);
typedef uint32_t (*vz_find_fn)(void *ctx, const char *name, uint32_t *size_out);
typedef struct {
  // CPU
  uint16_t pc, sp, ix, iy; uint8_t a,f,b,c,d,e,h,l;
  uint8_t a2,f2,b2,c2,d2,e2,h2,l2; uint8_t i,r,im; bool iff1,iff2,halted;
  uint64_t cycles; bool irq_pending;
  // memory
  uint8_t rom[16384]; bool rom_loaded;
  uint8_t dos[2][0x2800];          // $4000-$67FF SRAM banks (BennVenn)
  uint8_t ram[65536];              // $7000-$FFFF base (VRAM $7000, RAM $7800+)
  uint8_t exp[2][0x7000];          // expanded RAM banks $9000-$FFFF
  uint8_t latch;                   // $6800 write latch
  uint8_t keys[8];                 // pressed column bits per row
  uint8_t joy;                     // joystick port bits (active low-ish, see README)
  bool speaker; uint32_t speaker_edges; uint64_t last_edge_cycle;
  int speaker_level;               // signed: bit0 - bit5 = -1, 0 or +1
  int64_t speaker_area;            // level*cycles, for sample averaging
  uint64_t speaker_area_cycle;     // cycles at last level change
  uint64_t speaker_take_cycle; int64_t speaker_take_area;
  bool vram_dirty;                 // VRAM or latch changed since render
  int frame; bool vsync_bit;
  // Completed-frame rendering: latch (mode/CSS bits) timeline of
  // the current frame, encoded into the caller's pattern/colour
  // tables at the frame IRQ, each row with the latch in force at
  // that row. Games flip CSS mid-frame for raster splits (FOX
  // FORCE FIVE: 4 flips a frame, CSS1 ~22% of it); rendering the
  // live latch at an arbitrary 59.94 Hz list instant aliased
  // against the VZ's 50 Hz frame and shimmered magenta bands
  // (v0.9.6 fix). No VRAM snapshot copy: RAM is too tight.
  uint64_t frame_start_cycle;
  uint8_t frame_latch0;            // latch bits 0x18 at frame start
  uint16_t latch_off[160];         // transition offset in frame, cycles/4
  uint8_t latch_val[160];          // latch bits 0x18 after it
  int latch_n;
  uint32_t snap_seq;               // ++ each completed frame
  uint8_t *enc_pattern, *enc_colour; // encode target, or NULL
  const uint8_t *enc_map;
  // BennVenn
  uint8_t bv_rammap, bv_cfg, bv_ctrl; // ports 55,56,58
  uint8_t dos_bank; // $4000 SRAM bank: port55 bit1 or port58 bit1, last write wins
  vz_sector_fn sector; void *sector_ctx; uint32_t sector_count;
  vz_find_fn find_file; void *find_ctx; bool dos_loaded;
  uint8_t spi_cmd[6]; int spi_cmdlen; uint8_t spi_out[600]; int spi_outlen, spi_outpos;
  uint32_t spi_lba; int spi_state; //0 cmd 1 read-data 2 write-wait-token 3 write-data 4 write-crc
  uint8_t spi_buf[512]; int spi_bufpos; bool spi_multi; bool spi_first; uint8_t spi_last; bool spi_fresh;
  char boot_name[24]; uint16_t load_addr; uint8_t file_type; bool halted_cpu;
  char halt_reason[48];
} vz_t;
void vz_init(vz_t *v);
void vz_reset(vz_t *v);
void vz_boot_basic(vz_t *v); // reset into ROM BASIC at $0000 (rom_loaded)
uint8_t vz_read(vz_t *v, uint16_t a);
void vz_write(vz_t *v, uint16_t a, uint8_t x);
uint8_t vz_in(vz_t *v, uint16_t port);
void vz_out(vz_t *v, uint16_t port, uint8_t x);
int vz_step(vz_t *v);              // one instruction, returns cycles
void vz_run_frame(vz_t *v);
void vz_run_cycles(vz_t *v,int budget); // slice, for pacing vs cart bus        // ~3.58MHz/50
void vz_frame_irq(vz_t *v);
// .VZ file: returns NULL ok or error string. F1=machine code auto-run, F0=BASIC.
const char *vz_load_vz(vz_t *v, const uint8_t *data, uint32_t len);
void vz_set_key(vz_t *v, int row, int col, bool down);
int vz_key_for_char(char ch, int *row, int *col); // ASCII -> matrix, 1 if found
int vz_key_for_char_shift(char ch, int *row, int *col, int *shift); // +SHIFT needed
// pixel at Coleco 256x192 coords -> palette index 0..10 (see vz_palette)
uint8_t vz_pixel(vz_t *v, int x, int y);
// whole 256-pixel row y (0..191) into out[256], no per-pixel division
void vz_render_row(vz_t *v, int y, uint8_t *out);
// Direct-encode 176 rows into Coleco pattern/colour tables (6144 each,
// colour_map: VZ palette index -> Coleco colour). No intermediate row.
void vz_encode_frame(vz_t *v, uint8_t *pattern, uint8_t *colour,
                     const uint8_t colour_map[11]);
// Mean speaker level (-1..1, x256) since the last take: the real
// waveform area-averaged over the interval (anti-aliased sampling).
int vz_speaker_take(vz_t *v);
extern const uint8_t vz_palette[11][3];
