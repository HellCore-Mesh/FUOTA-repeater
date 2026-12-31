#include "fuota_patch.h"
#include <string.h>

void fuota_lz_init(fuota_lz_t* z, const uint8_t* in, uint32_t in_len) {
  z->in = in; z->in_len = in_len; z->in_pos = 0;
  z->bitbuf = 0; z->bitcnt = 0;
  z->wpos = 0; z->ref_dist = 0; z->ref_len = 0;
  memset(z->window, 0, sizeof(z->window));
}

static int lz_bits(fuota_lz_t* z, int n, uint32_t* v) {
  while (z->bitcnt < n) {
    if (z->in_pos >= z->in_len) return -1;
    z->bitbuf = (z->bitbuf << 8) | z->in[z->in_pos++];
    z->bitcnt += 8;
  }
  z->bitcnt -= n;
  *v = (z->bitbuf >> z->bitcnt) & ((1u << n) - 1);
  return 0;
}

int fuota_lz_read(fuota_lz_t* z, uint8_t* out, uint32_t n) {
  uint32_t i = 0;
  while (i < n) {
    uint8_t b;
    if (z->ref_len) {
      b = z->window[(uint16_t)(z->wpos - z->ref_dist) & (FUOTA_LZ_WINDOW - 1)];
      z->ref_len--;
    } else {
      uint32_t tag, v, l;
      if (lz_bits(z, 1, &tag)) return -1;
      if (tag) {
        if (lz_bits(z, 8, &v)) return -1;
        b = (uint8_t)v;
      } else {
        if (lz_bits(z, FUOTA_LZ_WBITS, &v)) return -1;
        if (lz_bits(z, FUOTA_LZ_LBITS, &l)) return -1;
        z->ref_dist = (uint16_t)(v + 1);
        z->ref_len = (uint16_t)(l + FUOTA_LZ_MINLEN);
        continue;
      }
    }
    z->window[z->wpos & (FUOTA_LZ_WINDOW - 1)] = b;
    z->wpos++;
    out[i++] = b;
  }
  return 0;
}

static uint32_t rd32(const uint8_t* p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

void fuota_patch_init(fuota_patch_t* p, const uint8_t* old_data, uint32_t old_size,
                      const uint8_t* patch, uint32_t patch_len, uint32_t new_size) {
  fuota_lz_init(&p->lz, patch, patch_len);
  p->old_data = old_data; p->old_size = old_size;
  p->new_size = new_size; p->new_pos = 0;
  p->old_pos = 0; p->add_rem = 0; p->copy_rem = 0; p->seek = 0;
  p->phase = 0; p->error = 0;
}

int32_t fuota_patch_run(fuota_patch_t* p, uint8_t* out, uint32_t cap) {
  uint32_t produced = 0;
  if (p->error) return -1;
  while (produced < cap && p->new_pos < p->new_size) {
    if (p->phase == 0) {
      uint8_t ctrl[12];
      if (fuota_lz_read(&p->lz, ctrl, 12)) { p->error = 1; return -1; }
      p->add_rem = rd32(ctrl);
      p->copy_rem = rd32(ctrl + 4);
      p->seek = (int32_t)rd32(ctrl + 8);
      if ((uint64_t)p->new_pos + p->add_rem + p->copy_rem > p->new_size) { p->error = 2; return -1; }
      if (p->add_rem && (p->old_pos < 0 || (uint64_t)p->old_pos + p->add_rem > p->old_size)) { p->error = 3; return -1; }
      p->phase = 1;
    }
    if (p->phase == 1) {
      uint32_t n = p->add_rem;
      if (n > cap - produced) n = cap - produced;
      if (n) {
        uint32_t k;
        if (fuota_lz_read(&p->lz, out + produced, n)) { p->error = 1; return -1; }
        for (k = 0; k < n; k++) out[produced + k] = (uint8_t)(out[produced + k] + p->old_data[p->old_pos + k]);
        p->old_pos += n; p->add_rem -= n; produced += n; p->new_pos += n;
      }
      if (p->add_rem == 0) p->phase = 2;
    }
    if (p->phase == 2) {
      uint32_t n = p->copy_rem;
      if (n > cap - produced) n = cap - produced;
      if (n) {
        if (fuota_lz_read(&p->lz, out + produced, n)) { p->error = 1; return -1; }
        p->copy_rem -= n; produced += n; p->new_pos += n;
      }
      if (p->copy_rem == 0) {
        p->old_pos += p->seek;
        p->phase = 0;
      }
    }
  }
  return (int32_t)produced;
}
