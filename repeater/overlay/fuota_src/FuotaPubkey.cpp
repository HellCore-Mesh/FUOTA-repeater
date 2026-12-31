#if defined(HAS_FUOTA_T096) || defined(HAS_FUOTA_T114) || defined(HAS_FUOTA_T1000E) || defined(HAS_FUOTA_RAK3401) || defined(HAS_FUOTA_V4)
#include <stdint.h>

#if __has_include("fuota_pubkey.h")
  #include "fuota_pubkey.h"
#else
  #error "fuota_pubkey.h missing: run 'fuota_tool.py keygen' (see README) - scripts/integrate.py copies keys/fuota_pubkey.h here"
#endif

static const uint8_t FUOTA_PUBKEY[32] = FUOTA_PUBKEY_BYTES;
const uint8_t* fuota_pubkey() { return FUOTA_PUBKEY; }
#endif
