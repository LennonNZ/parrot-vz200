#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/zip.h"
static FILE *fp;
static bool rd(void *ctx, uint32_t off, uint8_t *buf, uint32_t len) {
  (void)ctx; if (fseek(fp, off, SEEK_SET)) return false;
  return fread(buf, 1, len, fp) == len;
}
static uint32_t crc32_(uint32_t c, const uint8_t *p, size_t n) {
  c = ~c;
  for (size_t i = 0; i < n; i++) { c ^= p[i];
    for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320 & (0 - (c & 1))); }
  return ~c;
}
int main(int argc, char **argv) {
  fp = fopen(argv[1], "rb"); if (!fp) { perror(argv[1]); return 1; }
  fseek(fp, 0, SEEK_END); long sz = ftell(fp);
  static zip_t z; static uint8_t window[32768];
  int n = zip_open(&z, rd, NULL, sz, window);
  printf("entries=%d\n", n);
  for (int i = 0; i < n; i++)
    printf(" %d %s method=%d comp=%u uncomp=%u data_off=%u\n", i,
           z.entries[i].name, z.entries[i].method, z.entries[i].comp_size,
           z.entries[i].uncomp_size, z.entries[i].data_off);
  // full inflate CRC each entry, then seek tests on largest
  int big = 0;
  for (int i = 0; i < n; i++) {
    uint32_t crc = 0; static uint8_t buf[65536];
    for (uint32_t off = 0; off < z.entries[i].uncomp_size; off += sizeof buf) {
      uint32_t want = z.entries[i].uncomp_size - off;
      if (want > sizeof buf) want = sizeof buf;
      if (!zip_read(&z, i, off, buf, want)) { printf("FAIL read %d @%u\n", i, off); return 2; }
      crc = crc32_(crc, buf, want);
    }
    printf(" crc %s %08X\n", z.entries[i].name, crc);
    if (z.entries[i].uncomp_size > z.entries[big].uncomp_size) big = i;
  }
  // random seeks: end, middle, back to start, forward
  uint32_t offs[] = {z.entries[big].uncomp_size - 512, 1000000, 0, 512, 5000000};
  for (int k = 0; k < 5; k++) {
    if (offs[k] + 512 > z.entries[big].uncomp_size) continue;
    static uint8_t buf[512];
    if (!zip_read512(&z, big, offs[k], buf)) { printf("FAIL seek %u\n", offs[k]); return 3; }
    printf(" seek %u crc512=%08X first=%02X\n", offs[k], crc32_(0, buf, 512), buf[0]);
  }
  printf("OK\n");
  return 0;
}
