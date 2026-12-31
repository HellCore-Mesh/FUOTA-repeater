// MeshCore FUOTA - ESP32-S3 platform (Arduino-ESP32, OTA partitions app0/app1).
//
// Uses the native OTA mechanism instead of copying:
//   slot A = running app partition, slot B = the other OTA partition (esp_ota_get_next_update_partition)
//   store  = last FUOTA_STORE_SIZE bytes of the running partition (never used by the app image)
// Installing = esp_ota_set_boot_partition(B) + restart. The old image stays in A, so a power
// cut never bricks the node. The new image runs as a trial (record in NVS, software watchdog):
// without confirmation it switches back to the old partition by itself; "fuota rollback" by hand.
// The manager works with virtual addresses: A = 0x10000000, B = 0x20000000, store = 0x30000000.
#pragma once
#if defined(ESP32)

#include "FuotaMeshPlatform.h"
#include <esp_partition.h>
#include <esp_ota_ops.h>

#define FUOTA_STORE_SIZE   (FUOTA_PAGE_SIZE * (FUOTA_MAX_PAGES + 1))
#ifndef FUOTA_ESP_SLOT_MAX
  #define FUOTA_ESP_SLOT_MAX 0x300000    // largest app image FUOTA handles (3 MB)
#endif

class FuotaESP32Platform : public FuotaMeshPlatform {
  const esp_partition_t* _run;
  const esp_partition_t* _next;
  const uint8_t* _map_a;
  const uint8_t* _map_b;
  const uint8_t* _map_s;
  spi_flash_mmap_handle_t _h_a, _h_b, _h_s;
  uint32_t _slot_size;
  bool _ok;
  char _err[48];
  bool resolve(uint32_t addr, const esp_partition_t** part, uint32_t* off);
public:
  FuotaESP32Platform(mesh::Mesh& mesh, mesh::Radio& radio, mesh::RNG& rng);
  FuotaLayout layout();

  const uint8_t* flashPtr(uint32_t addr) override;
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
