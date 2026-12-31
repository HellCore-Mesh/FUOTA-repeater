#if defined(HAS_FUOTA_V4)

#include <Arduino.h>
#include <SPIFFS.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <Preferences.h>
#include "FuotaESP32.h"

#define VA_A 0x10000000u
#define VA_B 0x20000000u
#define VA_S 0x30000000u
#define FUOTA_CFG_FILE "/fuota_cfg"

static uint8_t s_ff_page[FUOTA_PAGE_SIZE];   // returned for unmapped addresses (all 0xFF)
static uint8_t s_copy_buf[FUOTA_PAGE_SIZE];

FuotaESP32Platform::FuotaESP32Platform(mesh::Mesh& mesh, mesh::Radio& radio, mesh::RNG& rng)
  : FuotaMeshPlatform(mesh, radio, rng), _run(NULL), _next(NULL), _map_a(NULL), _map_b(NULL), _map_s(NULL),
    _slot_size(0), _ok(false) {
  memset(s_ff_page, 0xFF, sizeof(s_ff_page));
  strcpy(_err, "not initialised");
  _run = esp_ota_get_running_partition();
  _next = esp_ota_get_next_update_partition(NULL);
  if (!_run || !_next || _run == _next || _run->subtype < ESP_PARTITION_SUBTYPE_APP_OTA_MIN ||
      _run->subtype > ESP_PARTITION_SUBTYPE_APP_OTA_MAX) {
    strcpy(_err, "no OTA partitions (app0/app1)");
    return;
  }
  uint32_t psize = _run->size < _next->size ? _run->size : _next->size;
  if (psize < FUOTA_STORE_SIZE + 0x100000) { strcpy(_err, "OTA partitions too small"); return; }
  _slot_size = psize - FUOTA_STORE_SIZE;
  if (_slot_size > FUOTA_ESP_SLOT_MAX) _slot_size = FUOTA_ESP_SLOT_MAX;
  const void* p;
  if (esp_partition_mmap(_run, 0, _slot_size, SPI_FLASH_MMAP_DATA, &p, &_h_a) != ESP_OK) { strcpy(_err, "mmap A"); return; }
  _map_a = (const uint8_t*)p;
  if (esp_partition_mmap(_next, 0, _slot_size, SPI_FLASH_MMAP_DATA, &p, &_h_b) != ESP_OK) { strcpy(_err, "mmap B"); return; }
  _map_b = (const uint8_t*)p;
  if (esp_partition_mmap(_run, _run->size - FUOTA_STORE_SIZE, FUOTA_STORE_SIZE, SPI_FLASH_MMAP_DATA, &p, &_h_s) != ESP_OK) {
    strcpy(_err, "mmap store"); return;
  }
  _map_s = (const uint8_t*)p;
  _ok = true;
  Serial.printf("FUOTA: running %s @0x%x, update -> %s, slot %u KB, store %u KB\n", _run->label,
                (unsigned)_run->address, _next->label, (unsigned)(_slot_size / 1024), (unsigned)(FUOTA_STORE_SIZE / 1024));
}

FuotaLayout FuotaESP32Platform::layout() {
  FuotaLayout l = { VA_A, VA_B, _ok ? _slot_size : 0, VA_S, _ok ? (uint32_t)FUOTA_STORE_SIZE : 0 };
  return l;
}

const uint8_t* FuotaESP32Platform::flashPtr(uint32_t addr) {
  uint32_t off = addr & 0x0FFFFFFFu;
  if (_ok) {
    switch (addr & 0xF0000000u) {
      case VA_A: if (off < _slot_size) return _map_a + off; break;
      case VA_B: if (off < _slot_size) return _map_b + off; break;
      case VA_S: if (off < FUOTA_STORE_SIZE) return _map_s + off; break;
    }
  }
  return s_ff_page;
}

// only slot B and the store may be written; slot A is the running image
bool FuotaESP32Platform::resolve(uint32_t addr, const esp_partition_t** part, uint32_t* off) {
  if (!_ok || (addr & (FUOTA_PAGE_SIZE - 1))) return false;
  uint32_t o = addr & 0x0FFFFFFFu;
  if ((addr & 0xF0000000u) == VA_B && o + FUOTA_PAGE_SIZE <= _slot_size) { *part = _next; *off = o; return true; }
  if ((addr & 0xF0000000u) == VA_S && o + FUOTA_PAGE_SIZE <= FUOTA_STORE_SIZE) {
    *part = _run; *off = _run->size - FUOTA_STORE_SIZE + o; return true;
  }
  return false;
}

bool FuotaESP32Platform::flashWritePage(uint32_t addr, const uint8_t* data, uint32_t len) {
  const esp_partition_t* part; uint32_t off;
  if (len > FUOTA_PAGE_SIZE || !resolve(addr, &part, &off)) return false;
  if (esp_partition_erase_range(part, off, FUOTA_PAGE_SIZE) != ESP_OK) return false;
  if (len && esp_partition_write(part, off, data, len) != ESP_OK) return false;
  return memcmp(flashPtr(addr), data, len) == 0;   // also proves the mmap cache is coherent
}

bool FuotaESP32Platform::flashErasePage(uint32_t addr) {
  const esp_partition_t* part; uint32_t off;
  if (!resolve(addr, &part, &off)) return false;
  return esp_partition_erase_range(part, off, FUOTA_PAGE_SIZE) == ESP_OK;
}

bool FuotaESP32Platform::canInstall(char* why) {
  if (!_ok) { strncpy(why, _err, 39); why[39] = 0; return false; }
  return true;
}

void FuotaESP32Platform::installAndReboot(uint32_t src, uint32_t dst, uint32_t len) {
  if (!_ok || src != VA_B || dst != VA_A || len == 0 || len > _slot_size) return;
  // carry the campaign over: it must sit in the tail of the partition that will be running
  uint32_t dst_off = _next->size - FUOTA_STORE_SIZE;
  if (esp_partition_erase_range(_next, dst_off, FUOTA_STORE_SIZE) != ESP_OK) { log("FUOTA: store erase failed"); return; }
  for (uint32_t o = 0; o < FUOTA_STORE_SIZE; o += FUOTA_PAGE_SIZE) {
    memcpy(s_copy_buf, _map_s + o, FUOTA_PAGE_SIZE);    // via RAM: flash cache is off while writing
    bool empty = true;
    for (uint32_t i = 0; i < FUOTA_PAGE_SIZE; i++) if (s_copy_buf[i] != 0xFF) { empty = false; break; }
    if (!empty && esp_partition_write(_next, dst_off + o, s_copy_buf, FUOTA_PAGE_SIZE) != ESP_OK) {
      log("FUOTA: store copy failed"); return;
    }
  }
  esp_err_t err = esp_ota_set_boot_partition(_next);   // also verifies the new image
  if (err != ESP_OK) {
    Serial.printf("FUOTA: set boot partition failed (%d), staying on old image\n", (int)err);
    return;
  }
  Serial.println("FUOTA: rebooting into the new image");
  Serial.flush();
  delay(200);
  esp_restart();
}

// ---------------------------------------------------------------- trial record (NVS)
#define NVS_NS "fuota"
#define SOFT_WDT_MS (5UL * 60 * 1000)     // loop() must run at least this often during a trial

static volatile uint32_t s_last_feed = 0;
static esp_timer_handle_t s_wdt = NULL;

static void soft_wdt_cb(void*) {
  if (millis() - s_last_feed > SOFT_WDT_MS) esp_restart();   // hung firmware -> counts as a failed boot
}
static void soft_wdt_start() {
  if (s_wdt) return;
  s_last_feed = millis();
  esp_timer_create_args_t a = {};
  a.callback = soft_wdt_cb;
  a.name = "fuota_wdt";
  if (esp_timer_create(&a, &s_wdt) == ESP_OK) esp_timer_start_periodic(s_wdt, 10ULL * 1000 * 1000);
}
static void soft_wdt_stop() {
  if (s_wdt) { esp_timer_stop(s_wdt); esp_timer_delete(s_wdt); s_wdt = NULL; }
}

static bool switch_to(const char* label) {
  const esp_partition_t* p = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_ANY, label);
  esp_app_desc_t d;
  if (!p || esp_ota_get_partition_description(p, &d) != ESP_OK) return false;
  return esp_ota_set_boot_partition(p) == ESP_OK;
}

void fuota_early_boot() {
  Preferences pr;
  if (!pr.begin(NVS_NS, false)) return;
  uint8_t st = pr.getUChar("st", FUOTA_TRIAL_NONE);
  if (st != FUOTA_TRIAL_ACTIVE) { pr.end(); return; }
  String nw = pr.getString("new", ""), old = pr.getString("old", "");
  const esp_partition_t* run = esp_ota_get_running_partition();
  if (!run || nw != run->label) {                 // not running the trial image (re-flashed by hand)
    pr.putUChar("st", FUOTA_TRIAL_NONE);
    pr.end();
    return;
  }
  uint8_t boots = pr.getUChar("boots", 0) + 1;
  pr.putUChar("boots", boots);
  if (boots > FUOTA_TRIAL_BOOTS) {
    if (switch_to(old.c_str())) {
      pr.putUChar("st", FUOTA_TRIAL_ROLLED_BACK);
      pr.end();
      esp_restart();
    }
    pr.putUChar("st", FUOTA_TRIAL_CONFIRMED);     // old image unusable, keep running this one
    pr.end();
    return;
  }
  pr.end();
  soft_wdt_start();
}

int FuotaESP32Platform::trialState(uint8_t* cid, uint8_t* boots) {
  Preferences pr;
  if (!pr.begin(NVS_NS, true)) return FUOTA_TRIAL_NONE;
  int st = pr.getUChar("st", FUOTA_TRIAL_NONE);
  *boots = pr.getUChar("boots", 0);
  memset(cid, 0, 4);
  pr.getBytes("cid", cid, 4);
  pr.end();
  return st;
}

bool FuotaESP32Platform::trialBegin(const uint8_t* cid, const FuotaManifestHdr* h) {
  if (!_ok) return false;
  Preferences pr;
  if (!pr.begin(NVS_NS, false)) return false;
  pr.putBytes("cid", cid, 4);
  pr.putString("new", _next->label);
  pr.putString("old", _run->label);
  pr.putUChar("boots", 0);
  bool ok = pr.putUChar("st", FUOTA_TRIAL_ACTIVE) == 1;
  pr.end();
  return ok;
}

void FuotaESP32Platform::trialConfirm() {
  Preferences pr;
  if (pr.begin(NVS_NS, false)) { pr.putUChar("st", FUOTA_TRIAL_CONFIRMED); pr.end(); }
  soft_wdt_stop();
}

void FuotaESP32Platform::trialClear() {
  Preferences pr;
  if (pr.begin(NVS_NS, false)) { pr.putUChar("st", FUOTA_TRIAL_NONE); pr.end(); }
}

void FuotaESP32Platform::trialReboot() {
  Serial.flush();
  esp_restart();
}

void FuotaESP32Platform::feedWatchdog() { s_last_feed = millis(); }

bool FuotaESP32Platform::canRollback(char* why) {
  if (!_ok) { strcpy(why, "not available"); return false; }
  esp_app_desc_t d;
  if (esp_ota_get_partition_description(_next, &d) != ESP_OK) { strcpy(why, "no valid image in other slot"); return false; }
  return true;
}

bool FuotaESP32Platform::rollback(char* why) {
  if (!canRollback(why)) return false;
  trialClear();
  if (esp_ota_set_boot_partition(_next) != ESP_OK) { strcpy(why, "other image invalid"); return false; }
  Serial.println("FUOTA: rolling back to the previous image");
  Serial.flush();
  delay(200);
  esp_restart();
  return true;
}

bool FuotaESP32Platform::loadCfg(FuotaCfg& cfg) {
  File f = SPIFFS.open(FUOTA_CFG_FILE, "r");
  if (!f) return false;
  bool ok = f.read((uint8_t*)&cfg, sizeof(cfg)) == sizeof(cfg);
  f.close();
  return ok;
}

bool FuotaESP32Platform::saveCfg(const FuotaCfg& cfg) {
  File f = SPIFFS.open(FUOTA_CFG_FILE, "w");
  if (!f) return false;
  bool ok = f.write((const uint8_t*)&cfg, sizeof(cfg)) == sizeof(cfg);
  f.close();
  return ok;
}

#endif
