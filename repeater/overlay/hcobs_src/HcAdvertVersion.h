#pragma once
// HellCore verzió a hirdetésben (advert): a MeshCore „feature 1” és „feature 2” mezője (2 × 16 bit, kis végű).
//   feat1 alsó bájt: 0x48 | típus (0 = companion, 1 = FUOTA, 2 = observer);  felső bájt: alverzió << 3 | javítás
//   feat2: build szám (1..65534)
// Példa: v1.19.0-hcfb106 -> feat1 = 0x9849, feat2 = 106 (hcb = companion, hcfb = FUOTA, hcob = observer; a "b" elhagyható). Ezt fejti vissza a MeshBotHub, az Outpost és a weboldal.
// Ami nem fér bele (más főverzió, nagyobb build szám), azzal a hirdetés jelölés nélkül megy ki.
#include <stdint.h>

namespace hcadv {

inline bool readNum(const char*& p, uint32_t& n) {
  if (*p < '0' || *p > '9') return false;
  for (n = 0; *p >= '0' && *p <= '9'; p++) {
    n = n * 10 + (uint32_t)(*p - '0');
    if (n > 1000000) return false;
  }
  return true;
}

inline bool encode(const char* p, uint16_t& feat1, uint16_t& feat2) {
  uint32_t major, minor, patch, build;
  if (*p == 'v') p++;
  if (!readNum(p, major) || *p++ != '.' || !readNum(p, minor) || *p++ != '.' || !readNum(p, patch)) return false;
  if (p[0] != '-' || p[1] != 'h' || p[2] != 'c') return false;
  p += 3;
  uint8_t kind = 0;
  if (*p == 'f') { kind = 1; p++; }
  else if (*p == 'o') { kind = 2; p++; }
  if (*p == 'b') p++;                                  // "b" = build: hcb111, hcfb111, hcob111
  if (!readNum(p, build) || *p != 0) return false;
  if (major != 1 || minor > 31 || patch > 7 || build < 1 || build > 65534) return false;
  feat1 = (uint16_t)((((minor << 3) | patch) << 8) | 0x48 | kind);
  feat2 = (uint16_t)build;
  return true;
}

}  // namespace hcadv
