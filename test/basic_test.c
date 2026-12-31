// BASIC-boot stub test: no real ROM available/bundled, so a synthetic
// 16K stub ROM (written here, not copyrighted) prints a prompt to VRAM
// and echoes 'K' when any keyboard-matrix key is down. Verifies
// vz_boot_basic() cold-boots ROM at $0000 and keyboard matrix works.
// usage: basic_test out.ppm
#include <stdio.h>
#include <string.h>
#include "../src/vz.h"
int main(int argc, char **argv) {
  static vz_t v; vz_init(&v);
  // Stub ROM assembled by hand:
  //  DI; LD SP,$B500; clear VRAM to spaces; copy msg to $7020;
  // loop: scan 8 keyboard rows ($68FE..$687F), if any col bit low
  //       write 'K' at $7060 else space; JR loop. RST38: EI; RET.
  static const uint8_t rom_code[] = {
    0xF3,                         // DI
    0x31,0x00,0xB5,               // LD SP,$B500
    0x21,0x00,0x70,               // LD HL,$7000
    0x11,0x01,0x70,               // LD DE,$7001
    0x01,0xFF,0x01,               // LD BC,$01FF
    0x36,0x20,                    // LD (HL),$20 space
    0xED,0xB0,                    // LDIR
    0x21,0x40,0x00,               // LD HL,$0040 msg
    0x11,0x20,0x70,               // LD DE,$7020
    0x01,0x1A,0x00,               // LD BC,26
    0xED,0xB0,                    // LDIR
    0xFB,                         // EI
    // loop at $001C:
    0x06,0x08,                    // LD B,8
    0x21,0xFE,0x68,               // LD HL,$68FE
    0x3E,0x20,                    // LD A,$20 (space = no key)
    // scan at $0023:
    0x7E,                         // LD A,(HL) -- overwritten below, see note
    0xE6,0x3F,                    // AND $3F
    0xFE,0x3F,                    // CP $3F
    0x28,0x04,                    // JR Z,+4 (no key this row)
    0x3E,0x0B,                    // LD A,'K'&63
    0x18,0x08,                    // JR +8 store
    0xCB,0x3C,                    // SRL H? no: rotate row select via L
    0x10,0xF2,                    // DJNZ scan
    0x3E,0x20,                    // LD A,space
    // store:
    0x32,0x60,0x70,               // LD ($7060),A
    0x18,0xE2,                    // JR loop
  };
  // The scan above is intentionally simple but flawed (row rotate);
  // replace with explicit row checks generated here instead:
  uint8_t rom[16384]; memset(rom, 0xC9, sizeof rom);
  memcpy(rom, rom_code, 0x1C); // up to EI
  rom[0x38] = 0xFB; rom[0x39] = 0xC9; // RST38 EI;RET
  // loop at $001C: LD A,space; for each row addr: LD A,(addr); AND 3F;
  // CP 3F; JR NZ,found; ... JR store; found: LD A,'K'; store: LD(7060),A; JR loop
  rom[0x1C]=0xC3; rom[0x1D]=0x60; rom[0x1E]=0x00; // JP $0060
  uint8_t *p = rom + 0x60;
  *p++ = 0x3E; *p++ = 0x20;                       // LD A,space
  static const uint8_t rows[8] = {0xFE,0xFD,0xFB,0xF7,0xEF,0xDF,0xBF,0x7F};
  uint8_t *fixups[8];
  for (int i = 0; i < 8; i++) {
    *p++ = 0x3A; *p++ = rows[i]; *p++ = 0x68;     // LD A,($68xx)
    *p++ = 0xE6; *p++ = 0x3F;                     // AND $3F
    *p++ = 0xFE; *p++ = 0x3F;                     // CP $3F
    *p++ = 0x20; fixups[i] = p; *p++ = 0;         // JR NZ,found
  }
  *p++ = 0x3E; *p++ = 0x20;                       // LD A,space
  *p++ = 0x18; *p++ = 0x02;                       // JR store
  uint8_t *found = p;
  *p++ = 0x3E; *p++ = 0x0B;                       // found: LD A,'K'
  uint8_t *store = p;
  *p++ = 0x32; *p++ = 0x60; *p++ = 0x70;           // LD ($7060),A
  *p++ = 0x18; *p++ = (uint8_t)(0x60 - (p - rom) - 1); // JR loop
  for (int i = 0; i < 8; i++) *fixups[i] = (uint8_t)(found - fixups[i] - 1);
  (void)store;
  const char *msg = "VZ BASIC STUB\x00READY\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00";
  // cell codes: ASCII & 63 (space=32)
  for (int i = 0; i < 26; i++) rom[0x40 + i] = msg[i] ? (msg[i] & 63) : 0x20;
  memcpy(v.rom, rom, sizeof rom); v.rom_loaded = true;
  vz_boot_basic(&v);
  printf("boot pc=%04X sp=%04X rom_loaded=%d\n", v.pc, v.sp, v.rom_loaded);
  for (int i = 0; i < 60; i++) vz_run_frame(&v);
  printf("after 60f pc=%04X vram[20..]=%02X %02X keycell=%02X\n",
         v.pc, v.ram[0x7020], v.ram[0x7021], v.ram[0x7060]);
  int r, c; vz_key_for_char('A', &r, &c); vz_set_key(&v, r, c, 1);
  for (int i = 0; i < 10; i++) vz_run_frame(&v);
  printf("key A row=%d col=%d keycell=%02X (0B='K' expected)\n", r, c, v.ram[0x7060]);
  FILE *o = fopen(argv[1], "wb"); fprintf(o, "P6\n256 192\n255\n");
  for (int y = 0; y < 192; y++) for (int x = 0; x < 256; x++)
    fwrite(vz_palette[vz_pixel(&v, x, y)], 1, 3, o);
  fclose(o);
  return (v.ram[0x7020] == ('V' & 63) && v.ram[0x7060] == 0x0B) ? 0 : 2;
}
