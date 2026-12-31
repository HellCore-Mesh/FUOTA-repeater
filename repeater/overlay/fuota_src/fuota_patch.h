// FUOTA delta patch decoder (portable C, streaming, no malloc).
//
// Patch = LZSS-compressed stream of bsdiff-style records:
//   [add_len u32][copy_len u32][seek i32]  (little endian)
//   [add_len bytes "diff"]   new[i] = old[oldpos+i] + diff[i]
//   [copy_len bytes "extra"] copied verbatim into new
//   oldpos += add_len + seek
//
// LZSS bitstream (MSB first):
//   1 + 8 bits          -> literal byte
//   0 + W bits + L bits -> back reference: distance = v+1, length = l + FUOTA_LZ_MINLEN
#pragma once
#include <stdint.h>
#include <stddef.h>

#define FUOTA_LZ_WBITS   11
#define FUOTA_LZ_LBITS   6
#define FUOTA_LZ_WINDOW  (1u << FUOTA_LZ_WBITS)
#define FUOTA_LZ_MINLEN  3

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
  const uint8_t* in;
  uint32_t in_len;
  uint32_t in_pos;
  uint32_t bitbuf;
  int      bitcnt;
  uint16_t wpos;
  uint16_t ref_dist;
  uint16_t ref_len;
  uint8_t  window[FUOTA_LZ_WINDOW];
} fuota_lz_t;

void fuota_lz_init(fuota_lz_t* z, const uint8_t* in, uint32_t in_len);
// Produces exactly n bytes; returns 0 on success, -1 if the input ran out / is corrupt.
int  fuota_lz_read(fuota_lz_t* z, uint8_t* out, uint32_t n);

typedef struct {
  fuota_lz_t lz;
  const uint8_t* old_data;
  uint32_t old_size;
  uint32_t new_size;
  uint32_t new_pos;     // bytes of new image produced so far
  int64_t  old_pos;
  uint32_t add_rem;
  uint32_t copy_rem;
  int32_t  seek;
  uint8_t  phase;       // 0 = need ctrl, 1 = add, 2 = copy
  int8_t   error;
} fuota_patch_t;

void fuota_patch_init(fuota_patch_t* p, const uint8_t* old_data, uint32_t old_size,
                      const uint8_t* patch, uint32_t patch_len, uint32_t new_size);
// Produces up to 'cap' bytes of the new image into 'out'.
// Returns number of bytes produced (0 when finished), or -1 on error.
int32_t fuota_patch_run(fuota_patch_t* p, uint8_t* out, uint32_t cap);

#ifdef __cplusplus
}
#endif
