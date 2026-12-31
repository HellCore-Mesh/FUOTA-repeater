// MeshCore FUOTA - nRF52840 platform (Adafruit nRF52 core + Adafruit UF2 bootloader, S140).
#pragma once
#if defined(NRF52_PLATFORM)

#include "FuotaMeshPlatform.h"

// Flash layout (nRF52840, Adafruit bootloader, InternalFS at 0xED000):
//   0x00000-SLOT_A   MBR + SoftDevice (S140 6.1.1 -> 0x26000, S140 7.3.0 -> 0x27000)
//   FUOTA_SLOT_A     slot A  - running firmware (FUOTA_SLOT_SIZE)
//   slot A end       slot B  - new image is rebuilt here
//   slot B end       store   - manifest page + compressed patch
//   0xEC000-0xED000  trial record (last page before InternalFS)
//   0xED000-0xF4000  InternalFS (prefs, identity)   - untouched
// Installing SWAPS slot A and slot B (RAM routine), so the old image stays in slot B:
// the trial boot can roll back by swapping again.
//   0xF4000-         bootloader                     - untouched
#ifndef FUOTA_SLOT_SIZE
  #define FUOTA_SLOT_SIZE  0x5C000      // 368 KB; the linker script must use the same value
#endif
#ifndef FUOTA_SLOT_A
  #define FUOTA_SLOT_A     0x26000      // application start = end of the SoftDevice
#endif
#define FUOTA_SLOT_B       (FUOTA_SLOT_A + FUOTA_SLOT_SIZE)
#define FUOTA_STORE        (FUOTA_SLOT_B + FUOTA_SLOT_SIZE)
#define FUOTA_STORE_END    0xED000
#define FUOTA_TRIAL_PAGE   (FUOTA_STORE_END - 4096)
#if FUOTA_STORE + 3 * 4096 > FUOTA_STORE_END
  #error "FUOTA_SLOT_SIZE too large: no room left for the patch store"
#endif

class FuotaNRF52Platform : public FuotaMeshPlatform {
public:
  FuotaNRF52Platform(mesh::Mesh& mesh, mesh::Radio& radio, mesh::RNG& rng)
    : FuotaMeshPlatform(mesh, radio, rng) { }

  FuotaLayout layout() {
    FuotaLayout l = { FUOTA_SLOT_A, FUOTA_SLOT_B, FUOTA_SLOT_SIZE, FUOTA_STORE, FUOTA_TRIAL_PAGE - FUOTA_STORE };
    return l;
  }
  const uint8_t* flashPtr(uint32_t addr) override { return (const uint8_t*)addr; }
  bool flashWritePage(uint32_t addr, const uint8_t* data, uint32_t len) override;
  bool flashErasePage(uint32_t addr) override;
  bool canInstall(char* why) override;
  void installAndReboot(uint32_t src, uint32_t dst, uint32_t len) override;
  bool canRollback(char* why) override;
  bool rollback(char* why) override;
  int  trialState(uint8_t* cid, uint8_t* boots) override;
  bool trialBegin(const uint8_t* cid, const FuotaManifestHdr* h) override;
  void trialConfirm() override;
  void trialClear() override;
  void trialReboot() override;
  void feedWatchdog() override;
  bool loadCfg(FuotaCfg& cfg) override;
  bool saveCfg(const FuotaCfg& cfg) override;
};

void fuota_early_boot();   // first thing in setup(): trial boot counter / automatic rollback

#endif
