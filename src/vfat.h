#pragma once
#include <stdbool.h>
#include <stdint.h>
// Streaming virtual FAT32 volume for BennVenn SD emulation.
// Metadata sectors are generated on the fly; file data sectors are
// fetched from the real card through the callback, never loaded whole.
#define VFAT_MAX_FILES 64
typedef bool (*vfat_read_fn)(void *ctx, int file_index, uint32_t offset, uint8_t *buf512);
typedef struct {
  char name83[11];
  uint32_t size;
  uint32_t first_cluster;
  uint32_t first_lba;
} vfat_file_t;
typedef struct {
  vfat_file_t files[VFAT_MAX_FILES];
  int nfiles;
  uint32_t fat_secs, data_start, total_sectors;
  vfat_read_fn read_file; void *ctx;
} vfat_t;
void vfat_init(vfat_t *f, vfat_read_fn fn, void *ctx);
// returns file index or -1; name is any filename, converted to 8.3
int vfat_add(vfat_t *f, const char *name, uint32_t size);
void vfat_finish(vfat_t *f); // compute layout after adding all files
bool vfat_sector(void *ctx, uint32_t lba, uint8_t *buf, bool write);
// find by name (exact, or with .DAT/.VZ appended); returns LBA or 0
uint32_t vfat_find_lba(vfat_t *f, const char *name, uint32_t *size_out);
