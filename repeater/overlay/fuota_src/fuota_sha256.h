// Small, dependency-free SHA-256 for the FUOTA module (portable C).
#pragma once
#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
  uint32_t state[8];
  uint64_t bitlen;
  uint8_t  buf[64];
  uint32_t buflen;
} fuota_sha256_ctx;

void fuota_sha256_init(fuota_sha256_ctx* c);
void fuota_sha256_update(fuota_sha256_ctx* c, const void* data, size_t len);
void fuota_sha256_final(fuota_sha256_ctx* c, uint8_t out[32]);
void fuota_sha256(const void* data, size_t len, uint8_t out[32]);

#ifdef __cplusplus
}
#endif
