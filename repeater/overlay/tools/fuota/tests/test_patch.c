// Host test: apply a campaign (.mcf) with the firmware's C decoder and compare.
// Build: see run_tests.sh
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "fuota_patch.h"
#include "fuota_sha256.h"
#include "FuotaFormat.h"

static uint8_t* load(const char* fn, long* len) {
  FILE* f = fopen(fn, "rb"); if (!f) { perror(fn); exit(2); }
  fseek(f, 0, SEEK_END); *len = ftell(f); fseek(f, 0, SEEK_SET);
  uint8_t* b = (uint8_t*)malloc(*len + 1); if (fread(b, 1, *len, f) != (size_t)*len) exit(2); fclose(f); return b;
}

int main(int argc, char** argv) {
  if (argc < 4) { fprintf(stderr, "usage: %s campaign.mcf old.bin new.bin [chunk]\n", argv[0]); return 2; }
  long ml, ol, nl;
  uint8_t* mcf = load(argv[1], &ml);
  uint8_t* old = load(argv[2], &ol);
  uint8_t* nw = load(argv[3], &nl);
  uint32_t chunk = argc > 4 ? (uint32_t)atoi(argv[4]) : 4096;

  FuotaManifestHdr h;
  uint32_t mlen;
  memcpy(&mlen, mcf + 4, 4);
  memcpy(&h, mcf + 8, sizeof(h));
  if (h.magic != FUOTA_MANIFEST_MAGIC) { printf("bad magic\n"); return 1; }

  // page hashes
  const uint8_t* patch = mcf + FUOTA_PAGE_SIZE;
  for (uint32_t p = 0; p < h.num_pages; p++) {
    uint32_t len = h.patch_size - p * FUOTA_PAGE_SIZE; if (len > FUOTA_PAGE_SIZE) len = FUOTA_PAGE_SIZE;
    uint8_t d[32]; fuota_sha256(patch + p * FUOTA_PAGE_SIZE, len, d);
    if (memcmp(d, mcf + 8 + sizeof(h) + p * 8, 8)) { printf("page hash %u mismatch\n", p); return 1; }
  }
  uint8_t d[32];
  fuota_sha256(patch, h.patch_size, d);
  if (memcmp(d, h.patch_sha, 32)) { printf("patch sha mismatch\n"); return 1; }
  fuota_sha256(old, ol, d);
  if ((uint32_t)ol != h.old_size || memcmp(d, h.old_sha, 32)) { printf("old sha mismatch\n"); return 1; }

  static fuota_patch_t st;
  fuota_patch_init(&st, old, (uint32_t)ol, patch, h.patch_size, h.new_size);
  uint8_t* out = (uint8_t*)malloc(h.new_size + chunk);
  uint32_t pos = 0;
  for (;;) {
    int32_t n = fuota_patch_run(&st, out + pos, chunk);
    if (n < 0) { printf("patch error %d at %u\n", st.error, pos); return 1; }
    if (n == 0) break;
    pos += n;
  }
  fuota_sha256(out, pos, d);
  int ok = pos == (uint32_t)nl && memcmp(out, nw, nl) == 0 && memcmp(d, h.new_sha, 32) == 0;
  printf("C decoder (chunk %u): %s (%u bytes)\n", chunk, ok ? "OK" : "FAILED", pos);
  return ok ? 0 : 1;
}
