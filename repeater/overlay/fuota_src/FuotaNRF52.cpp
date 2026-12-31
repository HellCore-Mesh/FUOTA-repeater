#if defined(HAS_FUOTA_T096) || defined(HAS_FUOTA_T114) || defined(HAS_FUOTA_T1000E) || defined(HAS_FUOTA_RAK3401)

#include <Arduino.h>
#include <InternalFileSystem.h>
#include <flash/flash_nrf5x.h>
#include <nrf.h>
#include <nrf_sdm.h>
#include "FuotaNRF52.h"
#include "fuota_sha256.h"

#define FUOTA_CFG_FILE "/fuota_cfg"

static const uint8_t ff_block[64] = {
  0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,
  0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,
  0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,
  0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF };

static bool inFuotaArea(uint32_t addr) {
  // never touch slot A (running code), MBR/SoftDevice, InternalFS or the bootloader
  return addr >= FUOTA_SLOT_B && addr + 4096 <= FUOTA_STORE_END && (addr & 4095) == 0;
}

bool FuotaNRF52Platform::flashWritePage(uint32_t addr, const uint8_t* data, uint32_t len) {
  if (!inFuotaArea(addr) || len > 4096) return false;
  // the Adafruit flash cache does read-modify-erase-write of the whole 4 KB page on flush
  if (flash_nrf5x_write(addr, data, len) != (int)len) return false;
  for (uint32_t off = len; off < 4096; ) {
    uint32_t n = 4096 - off; if (n > sizeof(ff_block)) n = sizeof(ff_block);
    flash_nrf5x_write(addr + off, ff_block, n);
    off += n;
  }
  flash_nrf5x_flush();
  return memcmp((const void*)addr, data, len) == 0;
}

bool FuotaNRF52Platform::flashErasePage(uint32_t addr) {
  if (!inFuotaArea(addr)) return false;
  flash_nrf5x_flush();
  return flash_nrf5x_erase(addr);
}

// Adafruit bootloader settings page (nRF52840)
#define BL_SETTINGS_ADDR  0xFF000
#define BANK_VALID_APP    0x01

bool FuotaNRF52Platform::canInstall(char* why) {
  // sanity check of the layout: the running image must start at FUOTA_SLOT_A
  uint32_t sp = *(const volatile uint32_t*)FUOTA_SLOT_A, rst = *(const volatile uint32_t*)(FUOTA_SLOT_A + 4);
  if ((sp & 0xFFF00000u) != 0x20000000u || rst < FUOTA_SLOT_A || rst >= FUOTA_SLOT_A + FUOTA_SLOT_SIZE) {
    strcpy(why, "FUOTA_SLOT_A does not match the linker script");
    return false;
  }
  // The bootloader checks a CRC16 of the app if one was stored by a serial/BLE DFU.
  // After our copy that CRC would no longer match and the node would stay in DFU mode.
  // UF2 flashing stores CRC 0 (= no check), so: flash the FUOTA firmware once via UF2.
  const volatile uint16_t* s = (const volatile uint16_t*)BL_SETTINGS_ADDR;
  uint16_t bank0 = s[0], crc = s[1];
  if (bank0 == BANK_VALID_APP && crc != 0) {
    strcpy(why, "bootloader CRC set, flash once via UF2");
    return false;
  }
  // UICR.NRFFW[0] = bootloader start address; our store must end below it
  uint32_t bl_addr = *(const volatile uint32_t*)0x10001014;
  if (bl_addr != 0xFFFFFFFFu && bl_addr < FUOTA_STORE_END) {
    strcpy(why, "bootloader address below store");
    return false;
  }
  return true;
}

// ---------------------------------------------------------------- RAM copy routine
// Runs from RAM with interrupts and SoftDevice off. Page 0 of slot A is erased first and
// written last: if power fails in between, page 0 is empty, the bootloader sees no valid
// app and stays in DFU mode (USB UF2 / BLE) instead of jumping into a half-copied image.

#define RAMFUNC __attribute__((section(".data.fuota_ramfunc"), noinline, long_call, used, \
                               optimize("O2", "no-tree-loop-distribute-patterns")))

static inline __attribute__((always_inline)) void nv_wait() {
  while (NRF_NVMC->READY == NVMC_READY_READY_Busy) { }
}
static inline __attribute__((always_inline)) void wdt_feed() {
  if (NRF_WDT->RUNSTATUS) {
    for (int i = 0; i < 8; i++) if (NRF_WDT->RREN & (1u << i)) NRF_WDT->RR[i] = 0x6E524635u;
  }
}
static inline __attribute__((always_inline)) void nv_erase(uint32_t addr) {
  NRF_NVMC->CONFIG = NVMC_CONFIG_WEN_Een; nv_wait();
  NRF_NVMC->ERASEPAGE = addr; nv_wait();
  NRF_NVMC->CONFIG = NVMC_CONFIG_WEN_Ren; nv_wait();
}

// page buffers for the swap (RAM, .bss)
static uint32_t s_a0[1024], s_b0[1024], s_ta[1024], s_tb[1024];

static inline __attribute__((always_inline)) void ram_read(uint32_t* dst, uint32_t src) {
  for (uint32_t i = 0; i < 1024; i++) dst[i] = ((volatile uint32_t*)src)[i];
}
static inline __attribute__((always_inline)) void nv_write(uint32_t dst, const uint32_t* src) {
  NRF_NVMC->CONFIG = NVMC_CONFIG_WEN_Wen; nv_wait();
  for (uint32_t i = 0; i < 1024; i++) {
    ((volatile uint32_t*)dst)[i] = ((volatile const uint32_t*)src)[i];
    nv_wait();
  }
  NRF_NVMC->CONFIG = NVMC_CONFIG_WEN_Ren; nv_wait();
}

// Swaps 'pages' pages between slot A (a) and slot B (b), then resets.
// Page 0 of slot A is erased first and written last: while the swap runs the bootloader sees
// no valid app (power cut -> DFU mode, never a half-copied app). Swapping twice restores the
// original state, which is how the automatic rollback works.
extern "C" RAMFUNC __attribute__((noreturn)) void fuota_ram_swap(uint32_t a, uint32_t b, uint32_t pages) {
  wdt_feed();
  ram_read(s_a0, a);
  ram_read(s_b0, b);
  nv_erase(a);                                   // app invalid from here on
  nv_erase(b); nv_write(b, s_a0);                // old page 0 -> slot B
  for (uint32_t p = 1; p < pages; p++) {
    uint32_t pa = a + p * 4096u, pb = b + p * 4096u;
    wdt_feed();
    ram_read(s_ta, pa);
    ram_read(s_tb, pb);
    nv_erase(pa); nv_write(pa, s_tb);
    nv_erase(pb); nv_write(pb, s_ta);
  }
  nv_write(a, s_b0);                             // new page 0 last: app valid again
  NRF_POWER->GPREGRET = 0;                       // normal boot, no DFU request
  __DSB();
  SCB->AIRCR = (0x5FAUL << SCB_AIRCR_VECTKEY_Pos) | SCB_AIRCR_SYSRESETREQ_Msk;
  __DSB();
  for (;;) { }
}

static void swap_and_reset(uint32_t pages, bool quiet = false) {
  if (pages == 0 || pages > FUOTA_SLOT_SIZE / 4096u) return;
  if (!quiet) {
    Serial.println("FUOTA: swapping firmware slots, do not power off (~20 s)");
    Serial.flush();
    delay(100);
  }
  flash_nrf5x_flush();
  uint8_t sd_en = 0;
  sd_softdevice_is_enabled(&sd_en);
  if (sd_en) sd_softdevice_disable();
  __disable_irq();
  fuota_ram_swap(FUOTA_SLOT_A, FUOTA_SLOT_B, pages);
}

// ---------------------------------------------------------------- trial record

#define TRIAL_MAGIC 0x52545546u   // "FUTR"
struct TrialRec {
  uint32_t magic;
  uint8_t  state;          // FUOTA_TRIAL_*
  uint8_t  boots;
  uint16_t pages;          // pages to swap (max of old/new image)
  uint8_t  cid[4];
  uint32_t old_size, new_size;
  uint8_t  old_sha[32], new_sha[32];
};

static const TrialRec* trialRec() {
  const TrialRec* r = (const TrialRec*)FUOTA_TRIAL_PAGE;
  return r->magic == TRIAL_MAGIC ? r : NULL;
}

static bool writeTrial(const TrialRec& r) {
  static uint8_t buf[sizeof(TrialRec)];
  memcpy(buf, &r, sizeof(r));
  if (flash_nrf5x_write(FUOTA_TRIAL_PAGE, buf, sizeof(buf)) != (int)sizeof(buf)) return false;
  for (uint32_t off = sizeof(buf); off < 4096; ) {
    uint32_t n = 4096 - off; if (n > sizeof(ff_block)) n = sizeof(ff_block);
    flash_nrf5x_write(FUOTA_TRIAL_PAGE + off, ff_block, n);
    off += n;
  }
  flash_nrf5x_flush();
  return memcmp((const void*)FUOTA_TRIAL_PAGE, buf, sizeof(buf)) == 0;
}

static bool imageMatches(uint32_t addr, uint32_t size, const uint8_t* sha) {
  uint8_t d[32];
  if (size == 0 || size > FUOTA_SLOT_SIZE) return false;
  fuota_sha256((const void*)addr, size, d);
  return memcmp(d, sha, 32) == 0;
}

#define WDT_TIMEOUT_S 120
static void wdt_start() {
  if (NRF_WDT->RUNSTATUS) return;
  NRF_WDT->CONFIG = 0;                           // pause while the CPU sleeps or is halted by a debugger
  NRF_WDT->CRV = WDT_TIMEOUT_S * 32768u;
  NRF_WDT->RREN = 1;
  NRF_WDT->TASKS_START = 1;
}

// runs before main(): a hang anywhere in the new firmware (even before setup) resets the node
__attribute__((constructor)) static void fuota_wdt_early() {
  const TrialRec* r = trialRec();
  if (r && r->state == FUOTA_TRIAL_ACTIVE) wdt_start();
}

void fuota_early_boot() {
  const TrialRec* r = trialRec();
  if (!r || r->state != FUOTA_TRIAL_ACTIVE) return;
  TrialRec n = *r;
  if (!imageMatches(FUOTA_SLOT_A, n.new_size, n.new_sha)) {   // re-flashed by hand in the meantime
    flash_nrf5x_flush();
    flash_nrf5x_erase(FUOTA_TRIAL_PAGE);
    return;
  }
  n.boots++;
  if (n.boots > FUOTA_TRIAL_BOOTS) {
    if (imageMatches(FUOTA_SLOT_B, n.old_size, n.old_sha)) {
      n.state = FUOTA_TRIAL_ROLLED_BACK;
      writeTrial(n);
      swap_and_reset(n.pages, true);              // does not return
    }
    n.state = FUOTA_TRIAL_CONFIRMED;              // old image is gone, nothing to go back to
    writeTrial(n);
    return;
  }
  writeTrial(n);
  wdt_start();
}

int FuotaNRF52Platform::trialState(uint8_t* cid, uint8_t* boots) {
  const TrialRec* r = trialRec();
  if (!r) return FUOTA_TRIAL_NONE;
  memcpy(cid, r->cid, 4);
  *boots = r->boots;
  return r->state;
}

bool FuotaNRF52Platform::trialBegin(const uint8_t* cid, const FuotaManifestHdr* h) {
  TrialRec r;
  memset(&r, 0, sizeof(r));
  r.magic = TRIAL_MAGIC;
  r.state = FUOTA_TRIAL_ACTIVE;
  r.boots = 0;
  uint32_t big = h->old_size > h->new_size ? h->old_size : h->new_size;
  r.pages = (uint16_t)((big + 4095u) / 4096u);
  memcpy(r.cid, cid, 4);
  r.old_size = h->old_size; r.new_size = h->new_size;
  memcpy(r.old_sha, h->old_sha, 32); memcpy(r.new_sha, h->new_sha, 32);
  return writeTrial(r);
}

void FuotaNRF52Platform::trialConfirm() {
  const TrialRec* r = trialRec();
  if (!r) return;
  TrialRec n = *r;
  n.state = FUOTA_TRIAL_CONFIRMED;                // kept: allows a manual "fuota rollback" later
  writeTrial(n);
}

void FuotaNRF52Platform::trialClear() {
  const TrialRec* r = trialRec();
  if (!r) return;
  if (r->state == FUOTA_TRIAL_ROLLED_BACK) {      // the manager has recorded it, drop the record
    flash_nrf5x_flush();
    flash_nrf5x_erase(FUOTA_TRIAL_PAGE);
  }
}

void FuotaNRF52Platform::trialReboot() {
  flash_nrf5x_flush();
  Serial.flush();
  NVIC_SystemReset();
}

void FuotaNRF52Platform::feedWatchdog() {
  if (NRF_WDT->RUNSTATUS) NRF_WDT->RR[0] = 0x6E524635u;   // once started it runs until the next reset
}

bool FuotaNRF52Platform::canRollback(char* why) {
  const TrialRec* r = trialRec();
  if (!r || (r->state != FUOTA_TRIAL_CONFIRMED && r->state != FUOTA_TRIAL_ACTIVE)) {
    strcpy(why, "no previous firmware recorded"); return false;
  }
  if (!imageMatches(FUOTA_SLOT_A, r->new_size, r->new_sha)) { strcpy(why, "running image unknown"); return false; }
  if (!imageMatches(FUOTA_SLOT_B, r->old_size, r->old_sha)) { strcpy(why, "old image no longer in slot B"); return false; }
  return true;
}

bool FuotaNRF52Platform::rollback(char* why) {
  if (!canRollback(why)) return false;
  TrialRec n = *trialRec();
  n.state = FUOTA_TRIAL_ROLLED_BACK;
  if (!writeTrial(n)) { strcpy(why, "flash"); return false; }
  swap_and_reset(n.pages);
  return true;
}

void FuotaNRF52Platform::installAndReboot(uint32_t src, uint32_t dst, uint32_t len) {
  if (dst != FUOTA_SLOT_A || src != FUOTA_SLOT_B || len == 0 || len > FUOTA_SLOT_SIZE) return;
  const TrialRec* r = trialRec();
  uint32_t pages = (r && r->state == FUOTA_TRIAL_ACTIVE && r->new_size == len) ? r->pages : (len + 4095u) / 4096u;
  swap_and_reset(pages);
}

bool FuotaNRF52Platform::loadCfg(FuotaCfg& cfg) {
  using namespace Adafruit_LittleFS_Namespace;
  File f = InternalFS.open(FUOTA_CFG_FILE, FILE_O_READ);
  if (!f) return false;
  bool ok = f.read((uint8_t*)&cfg, sizeof(cfg)) == sizeof(cfg);
  f.close();
  return ok;
}

bool FuotaNRF52Platform::saveCfg(const FuotaCfg& cfg) {
  using namespace Adafruit_LittleFS_Namespace;
  InternalFS.remove(FUOTA_CFG_FILE);
  File f = InternalFS.open(FUOTA_CFG_FILE, FILE_O_WRITE);
  if (!f) return false;
  bool ok = f.write((const uint8_t*)&cfg, sizeof(cfg)) == sizeof(cfg);
  f.close();
  return ok;
}

#endif
