#include "HcExt.h"
#include <helpers/fuota/FuotaBoards.h>   // HAS_FUOTA_T096, HAS_FUOTA_T114, ...
#include <helpers/SensorManager.h>   // TELEM_PERM_ENVIRONMENT
#include <target.h>                  // board, radio_driver, display (ha van)
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

#if defined(ESP32)
  #include <esp_sleep.h>
  #include <driver/gpio.h>
#endif

#define HC_CFG_MAGIC    0x48435831u   // "HCX1"
#define HC_CFG_VERSION  1
#define HC_CFG_FILE     "/hcext.bin"

#define HC_DHT_GAP_MS        2100UL    // DHT11: két olvasás között legalább 2 s
#define HC_FIRST_MEASURE_MS  30000UL   // indulás után az első mérés
#define HC_QUEUE_GRACE_MS    30000UL   // alvás előtt ennyit vár a kimenő csomagokra
#define HC_SESSION_GRACE_MS  120000UL  // alvás előtt ennyit vár egy folyamatban lévő mérésre
#define HC_DHT_GIVEUP_TRIES  3         // ennyi sikertelen DHT-olvasás után (válasz nélkül) feladja a mérést
#define HC_FAIL_BACKOFF_CNT  3         // ennyi üres mérés után ritkábban próbálkozik
#define HC_FAIL_BACKOFF_MIN  360       // ... ilyen időközzel (perc)

static inline bool hc_due(uint32_t now, uint32_t at) { return (int32_t)(now - at) >= 0; }

HcExt::HcExt() : _fs(NULL), _st(ST_IDLE), _st_at(0), _next_at(0), _force(false),
    _dht_last_try(0), _dht_tries(0), _dht_n(0), _dht_ok(false), _dht_t(0), _dht_h(0), _dht_valid_n(0),
    _dht_at(0), _ds_cnt(0), _ds_at(0), _fail_cnt(0), _lp_sleep_at(0), _trial(false) {
  defaults();
  memset(_ds_n, 0, sizeof(_ds_n));
  memset(_ds_seen, 0, sizeof(_ds_seen));
  memset(_ds_ok, 0, sizeof(_ds_ok));
  _ui[0] = 0;
}

// ------------------------------------------------------------------ beállítások

void HcExt::defaults() {
  memset(&_cfg, 0, sizeof(_cfg));
  _cfg.magic = HC_CFG_MAGIC;
  _cfg.version = HC_CFG_VERSION;
  _cfg.dht_pin = -1;
  _cfg.ds_pin = -1;
  _cfg.pwr_pin = -1;
  _cfg.pwr_active_low = 0;
  _cfg.samples = 5;
  _cfg.interval_min = 30;
  _cfg.warmup_ms = 2000;
  _cfg.lp_minutes = 0;
}

void HcExt::load() {
  defaults();
  if (_fs == NULL || !_fs->exists(HC_CFG_FILE)) return;
#if defined(RP2040_PLATFORM) || defined(ESP32)
  File f = _fs->open(HC_CFG_FILE, "r");
#else
  File f = _fs->open(HC_CFG_FILE);
#endif
  if (!f) return;
  HcCfg c;
  memset(&c, 0, sizeof(c));
  int n = f.read((uint8_t*)&c, sizeof(c));
  f.close();
  if (n != (int)sizeof(c) || c.magic != HC_CFG_MAGIC || c.version != HC_CFG_VERSION) return;
  if (c.samples < 1 || c.samples > 10) c.samples = 5;
  if (c.interval_min < 1 || c.interval_min > 1440) c.interval_min = 30;
  if (c.warmup_ms > 10000) c.warmup_ms = 2000;
  uint16_t lp;
  char tmp[8];
  sprintf(tmp, "%u", (unsigned)c.lp_minutes);
  if (c.lp_minutes != 0 && !parseLowpower(tmp, &lp)) c.lp_minutes = 0;
  _cfg = c;
}

bool HcExt::save() {
  if (_fs == NULL) return false;
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  _fs->remove(HC_CFG_FILE);
  File f = _fs->open(HC_CFG_FILE, FILE_O_WRITE);
#elif defined(RP2040_PLATFORM)
  File f = _fs->open(HC_CFG_FILE, "w");
#else
  File f = _fs->open(HC_CFG_FILE, "w", true);
#endif
  if (!f) return false;
  bool ok = f.write((const uint8_t*)&_cfg, sizeof(_cfg)) == sizeof(_cfg);
  f.close();
  return ok;
}

void HcExt::start() {
  applyPins();
  _next_at = millis() + HC_FIRST_MEASURE_MS;
  if (_cfg.lp_minutes) {
    scheduleSleep(HC_LP_AWAKE_MS);   // újraindulás után is 5 percig ébren, utána alszik tovább
    Serial.printf("HCX: lowpower %u min active, first sleep in 5 min\n", (unsigned)_cfg.lp_minutes);
  }
}

void HcExt::applyPins() {
  // adatvonalak nyugalomban: bemenet felhúzó nélkül (lekapcsolt érzékelőt ne tápláljon a felhúzó)
  if (_cfg.dht_pin >= 0) pinMode(_cfg.dht_pin, INPUT);
  if (_cfg.ds_pin >= 0) pinMode(_cfg.ds_pin, INPUT);
  _dht.configure(false, _cfg.dht_pin);
  _ds.configure(false, _cfg.ds_pin);
  sensorsPower(false);
}

// Az érzékelőnek nem adható lábak: rádió, kijelző, I2C, akku-mérés, gomb, GPS, táp-kapcsolók.
bool HcExt::pinAllowed(int pin, const char** why) const {
  *why = "";
#if defined(NRF52_PLATFORM)
  #ifdef PINS_COUNT
  if (pin < 0 || pin >= (int)PINS_COUNT) { *why = "no such pin"; return false; }
  #endif
  if (pin < 0 || g_ADigitalPinMap[pin] == 0xff) { *why = "no such pin"; return false; }   // pl. 32 kHz kvarc
#elif defined(ESP32)
  if (pin < 0 || !GPIO_IS_VALID_OUTPUT_GPIO((gpio_num_t)pin)) { *why = "not an output GPIO"; return false; }
  #if defined(CONFIG_IDF_TARGET_ESP32S3)
  if (pin >= 26 && pin <= 32) { *why = "flash/PSRAM pin"; return false; }
  #endif
#endif

#define HC_BLOCK(p, w) if ((int)(p) >= 0 && pin == (int)(p)) { *why = w; return false; }
#ifdef P_LORA_NSS
  HC_BLOCK(P_LORA_NSS, "LoRa")
#endif
#ifdef P_LORA_DIO_1
  HC_BLOCK(P_LORA_DIO_1, "LoRa")
#endif
#ifdef P_LORA_RESET
  HC_BLOCK(P_LORA_RESET, "LoRa")
#endif
#ifdef P_LORA_BUSY
  HC_BLOCK(P_LORA_BUSY, "LoRa")
#endif
#ifdef P_LORA_SCLK
  HC_BLOCK(P_LORA_SCLK, "LoRa")
#endif
#ifdef P_LORA_MISO
  HC_BLOCK(P_LORA_MISO, "LoRa")
#endif
#ifdef P_LORA_MOSI
  HC_BLOCK(P_LORA_MOSI, "LoRa")
#endif
#ifdef P_LORA_TX_LED
  HC_BLOCK(P_LORA_TX_LED, "TX LED")
#endif
#ifdef P_LORA_PA_POWER
  HC_BLOCK(P_LORA_PA_POWER, "LoRa PA")
#endif
#ifdef P_LORA_KCT8103L_PA_CSD
  HC_BLOCK(P_LORA_KCT8103L_PA_CSD, "LoRa PA")
#endif
#ifdef P_LORA_KCT8103L_PA_CTX
  HC_BLOCK(P_LORA_KCT8103L_PA_CTX, "LoRa PA")
#endif
#ifdef P_LORA_GC1109_PA_EN
  HC_BLOCK(P_LORA_GC1109_PA_EN, "LoRa PA")
#endif
#ifdef P_LORA_GC1109_PA_TX_EN
  HC_BLOCK(P_LORA_GC1109_PA_TX_EN, "LoRa PA")
#endif
#ifdef SX126X_POWER_EN
  HC_BLOCK(SX126X_POWER_EN, "LoRa power")
#endif
#ifdef PIN_BOARD_SDA
  HC_BLOCK(PIN_BOARD_SDA, "I2C")
#endif
#ifdef PIN_BOARD_SCL
  HC_BLOCK(PIN_BOARD_SCL, "I2C")
#endif
#ifdef PIN_WIRE_SDA
  HC_BLOCK(PIN_WIRE_SDA, "I2C")
#endif
#ifdef PIN_WIRE_SCL
  HC_BLOCK(PIN_WIRE_SCL, "I2C")
#endif
#ifdef PIN_VBAT_READ
  HC_BLOCK(PIN_VBAT_READ, "battery ADC")
#endif
#ifdef PIN_ADC_CTRL
  HC_BLOCK(PIN_ADC_CTRL, "battery ADC")
#endif
#ifdef PIN_BAT_CTL
  HC_BLOCK(PIN_BAT_CTL, "battery ADC")
#endif
#ifdef PIN_USER_BTN
  HC_BLOCK(PIN_USER_BTN, "button")
#endif
#ifdef PIN_VEXT_EN
  HC_BLOCK(PIN_VEXT_EN, "Vext")
#endif
#ifdef PIN_3V3_EN
  HC_BLOCK(PIN_3V3_EN, "3V3 enable")
#endif
#ifdef PIN_TFT_CS
  HC_BLOCK(PIN_TFT_CS, "display")
#endif
#ifdef PIN_TFT_DC
  HC_BLOCK(PIN_TFT_DC, "display")
#endif
#ifdef PIN_TFT_RST
  HC_BLOCK(PIN_TFT_RST, "display")
#endif
#ifdef PIN_TFT_SCL
  HC_BLOCK(PIN_TFT_SCL, "display")
#endif
#ifdef PIN_TFT_SDA
  HC_BLOCK(PIN_TFT_SDA, "display")
#endif
#ifdef PIN_TFT_LEDA_CTL
  HC_BLOCK(PIN_TFT_LEDA_CTL, "display")
#endif
#ifdef PIN_TFT_VDD_CTL
  HC_BLOCK(PIN_TFT_VDD_CTL, "display")
#endif
#ifdef PIN_OLED_RESET
  HC_BLOCK(PIN_OLED_RESET, "display")
#endif
#ifdef PIN_GPS_RX
  HC_BLOCK(PIN_GPS_RX, "GPS")
#endif
#ifdef PIN_GPS_TX
  HC_BLOCK(PIN_GPS_TX, "GPS")
#endif
#ifdef PIN_GPS_EN
  HC_BLOCK(PIN_GPS_EN, "GPS")
#endif
#ifdef PIN_GPS_RESET
  HC_BLOCK(PIN_GPS_RESET, "GPS")
#endif
#undef HC_BLOCK
  return true;
}

// ------------------------------------------------------------------ mérés

void HcExt::sensorsPower(bool on) {
  if (_cfg.pwr_pin < 0) return;
  bool level = on ? !_cfg.pwr_active_low : _cfg.pwr_active_low;
  digitalWrite(_cfg.pwr_pin, level ? HIGH : LOW);
#if defined(NRF52_PLATFORM) && defined(OUTPUT_H0H1)
  pinMode(_cfg.pwr_pin, OUTPUT_H0H1);    // nagy áramú kimenet (kb. 5 mA helyett 2 mA-es alap)
#else
  pinMode(_cfg.pwr_pin, OUTPUT);
#endif
  digitalWrite(_cfg.pwr_pin, level ? HIGH : LOW);
}

void HcExt::beginSession() {
  _force = false;
  if (_cfg.dht_pin < 0 && _cfg.ds_pin < 0) {         // nincs érzékelő
    _next_at = millis() + (uint32_t)_cfg.interval_min * 60000UL;
    return;
  }
  _dht_n = 0;
  _dht_tries = 0;
  memset(_ds_n, 0, sizeof(_ds_n));
  memset(_ds_seen, 0, sizeof(_ds_seen));
  sensorsPower(true);
  _st = ST_WARMUP;
  _st_at = millis();
}

uint32_t HcExt::sessionTimeoutMs() const {
  // DHT11: mintánként ~2,1 s (+ újrapróbák); DS18B20: keresés + mintánként ~5 s
  return 15000UL + (uint32_t)_cfg.samples * 2UL * HC_DHT_GAP_MS
       + (_cfg.ds_pin >= 0 ? (uint32_t)_cfg.samples * 6000UL : 0);
}

// DHT11: kész, ha megvan az N minta, elfogytak az újrapróbák, vagy az első néhány olvasásra
// egyáltalán nem válaszolt (nincs bekötve) – ilyenkor nem tölt több időt vele.
bool HcExt::dhtFinished() const {
  if (!_dht.active() || _dht_n >= _cfg.samples || _dht_tries >= _cfg.samples * 2) return true;
  return _dht_n == 0 && _dht_tries >= HC_DHT_GIVEUP_TRIES;
}

uint32_t HcExt::nextIntervalMs() const {
  uint32_t m = _cfg.interval_min;
  if (_fail_cnt >= HC_FAIL_BACKOFF_CNT && m < HC_FAIL_BACKOFF_MIN) m = HC_FAIL_BACKOFF_MIN;
  return m * 60000UL;
}

bool HcExt::sessionDone() const {
  bool dht_done = dhtFinished();
  bool ds_done = true;
  if (_ds.active()) {
    uint8_t n = _ds.count();
    if (n == 0) {
      ds_done = (uint32_t)(millis() - _st_at) > 12000UL;   // a keresés után sincs eszköz
    } else {
      for (uint8_t i = 0; i < n; i++) if (_ds_n[i] < _cfg.samples) ds_done = false;
    }
  }
  return dht_done && ds_done;
}

void HcExt::stepSession() {
  uint32_t now = millis();
  if (_st == ST_WARMUP) {
    if ((uint32_t)(now - _st_at) < _cfg.warmup_ms) return;
    _dht.configure(_cfg.dht_pin >= 0, _cfg.dht_pin);
    _ds.configure(_cfg.ds_pin >= 0, _cfg.ds_pin);
    _st = ST_SAMPLING;
    _st_at = now;
    _dht_last_try = now - HC_DHT_GAP_MS;
    return;
  }

  // ST_SAMPLING
  if (!dhtFinished() && (uint32_t)(now - _dht_last_try) >= HC_DHT_GAP_MS) {
    _dht_tries++;
    _dht_last_try = now;
    float t, h;
    if (_dht.readNow(t, h)) {
      _dht_tbuf[_dht_n] = t;
      _dht_hbuf[_dht_n] = h;
      _dht_n++;
    }
  }
  if (_ds.active()) {
    _ds.loop();
    for (uint8_t i = 0; i < _ds.count(); i++) {
      uint32_t at = _ds.okAt(i);
      if (at != 0 && at != _ds_seen[i] && _ds_n[i] < _cfg.samples) {
        _ds_seen[i] = at;
        float t;
        if (_ds.get(i, t)) _ds_buf[i][_ds_n[i]++] = t;
      }
    }
  }
  if (sessionDone() || (uint32_t)(millis() - _st_at) > sessionTimeoutMs()) endSession();
}

float HcExt::average(float* v, uint8_t n) {
  if (n == 0) return NAN;
  float sum = 0, mn = v[0], mx = v[0];
  for (uint8_t i = 0; i < n; i++) {
    sum += v[i];
    if (v[i] < mn) mn = v[i];
    if (v[i] > mx) mx = v[i];
  }
  if (n >= 5) return (sum - mn - mx) / (float)(n - 2);   // a legkisebb és legnagyobb kiugrót elhagyja
  return sum / (float)n;
}

void HcExt::endSession() {
  uint32_t now = millis();
  if (_st == ST_SAMPLING) {
    if (_cfg.dht_pin >= 0) {
      _dht_ok = _dht_n > 0;
      _dht_valid_n = _dht_n;
      if (_dht_ok) {
        _dht_t = average(_dht_tbuf, _dht_n);
        _dht_h = average(_dht_hbuf, _dht_n);
      }
      _dht_at = now;
    }
    if (_cfg.ds_pin >= 0) {
      _ds_cnt = _ds.count();
      for (uint8_t i = 0; i < HC_DS18B20_MAX_DEVICES; i++) {
        _ds_ok[i] = i < _ds_cnt && _ds_n[i] > 0;
        if (_ds_ok[i]) _ds_t[i] = average(_ds_buf[i], _ds_n[i]);
      }
      _ds_at = now;
    }
    bool any = _dht_n > 0;
    for (uint8_t i = 0; i < HC_DS18B20_MAX_DEVICES; i++) if (_ds_n[i] > 0) any = true;
    if (any) _fail_cnt = 0; else if (_fail_cnt < 255) _fail_cnt++;
    Serial.printf("HCX: measured dht=%d/%d ds=%d dev%s\n", (int)_dht_n, (int)_cfg.samples, (int)_ds_cnt,
                  any ? "" : " - no sensor answered");
  }
  _dht.release();
  _dht.configure(false, _cfg.dht_pin);
  _ds.configure(false, _cfg.ds_pin);
  if (_cfg.dht_pin >= 0) pinMode(_cfg.dht_pin, INPUT);
  if (_cfg.ds_pin >= 0) pinMode(_cfg.ds_pin, INPUT);
  sensorsPower(false);
  _st = ST_IDLE;
  _next_at = now + nextIntervalMs();
}

bool HcExt::resultsFresh(uint32_t at) const {
  if (at == 0) return false;
  uint32_t max_min = (uint32_t)_cfg.interval_min * 2 + 10;
  if (_cfg.lp_minutes && (uint32_t)_cfg.lp_minutes + 15 > max_min) max_min = _cfg.lp_minutes + 15;
  return (uint32_t)(millis() - at) <= max_min * 60000UL;
}

void HcExt::addTelemetry(CayenneLPP& lpp, uint8_t perm_mask) {
  if ((perm_mask & TELEM_PERM_ENVIRONMENT) == 0) return;
  if (_cfg.dht_pin >= 0 && _dht_ok && resultsFresh(_dht_at)) {
    lpp.addTemperature(HC_TELEM_CH_DHT, _dht_t);
    lpp.addRelativeHumidity(HC_TELEM_CH_DHT, _dht_h);
  }
  if (_cfg.ds_pin >= 0 && resultsFresh(_ds_at)) {
    for (uint8_t i = 0; i < _ds_cnt && i < HC_DS18B20_MAX_DEVICES; i++) {
      if (_ds_ok[i]) lpp.addTemperature(HC_TELEM_CH_DS + i, _ds_t[i]);
    }
  }
}

// ------------------------------------------------------------------ lowpower

void HcExt::scheduleSleep(uint32_t delay_ms) {
  _lp_sleep_at = millis() + delay_ms;
  if (_lp_sleep_at == 0) _lp_sleep_at = 1;
}

void HcExt::enterSleep() {
  uint32_t ms = (uint32_t)_cfg.lp_minutes * 60000UL;
#if defined(NRF52_PLATFORM)
  Serial.printf("HCX: lowpower sleep %u min (any key on USB serial wakes)\n", (unsigned)_cfg.lp_minutes);
#else
  Serial.printf("HCX: lowpower sleep %u min\n", (unsigned)_cfg.lp_minutes);
#endif

  if (_st != ST_IDLE) endSession();          // félbehagyott mérés lezárása (amennyi minta megvan)
  sensorsPower(false);
#ifdef DISPLAY_CLASS
  display.turnOff();
#endif
  radio_driver.lpSleep();                     // SX126x alvás, a beállítások megmaradnak (HcRadioSleep.h)
#ifdef HC_LP_FEM
  board.loRaFEMControl.setSleepModeEnable();  // LoRa erősítő / LNA ki
#endif
  Serial.flush();

  uint32_t start = millis();
  bool woke_by_serial = false;
  while ((uint32_t)(millis() - start) < ms) {
    uint32_t left = ms - (uint32_t)(millis() - start);
#if defined(NRF52_PLATFORM)
    delay(left > 1000 ? 1000 : left);         // FreeRTOS tickless idle: a CPU alszik
    if (NRF_WDT->RUNSTATUS) {                 // ha egy korábbi FUOTA-próbaindítás óta fut a hardveres watchdog
      for (int i = 0; i < 8; i++) if (NRF_WDT->RREN & (1u << i)) NRF_WDT->RR[i] = 0x6E524635u;
    }
#elif defined(ESP32)
    uint32_t chunk = left > 60000 ? 60000 : left;
    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);   // a rádió IRQ-ja se ébressze
    esp_sleep_enable_timer_wakeup((uint64_t)chunk * 1000ULL);
    esp_light_sleep_start();                  // light sleep: a RAM és az állapot megmarad
#else
    delay(left > 1000 ? 1000 : left);
#endif
    if (Serial.available()) { woke_by_serial = true; break; }
  }

#ifdef HC_LP_FEM
  board.loRaFEMControl.setRxModeEnable();
#endif
  if (!radio_driver.lpWake()) {               // rádió ébresztése, a következő körben újra vételre áll
    Serial.println("HCX: radio lost its settings during sleep, rebooting");
    Serial.flush();
    board.reboot();                           // újraindulás után is 5 percig ébren van, tehát elérhető
  }
  scheduleSleep(HC_LP_AWAKE_MS);
  if (_st == ST_IDLE && hc_due(millis(), _next_at)) _next_at = millis() + 5000;   // ébredés után mérjen
  Serial.printf("HCX: awake for %u min%s\n", (unsigned)(HC_LP_AWAKE_MS / 60000UL),
                woke_by_serial ? " (woken from USB serial)" : "");
}

bool HcExt::parseLowpower(const char* s, uint16_t* minutes) {
  static const uint16_t allowed[] = { 5, 10, 15, 30, 60, 180, 300, 600 };
  while (*s == ' ') s++;
  if (strcmp(s, "off") == 0 || strcmp(s, "0") == 0) { *minutes = 0; return true; }
  char* end;
  long v = strtol(s, &end, 10);
  if (end == s) return false;
  if (*end == 'h' || *end == 'H') { v *= 60; end++; }
  else if (*end == 'm' || *end == 'M') end++;
  while (*end == ' ') end++;
  if (*end != 0) return false;
  for (unsigned i = 0; i < sizeof(allowed) / sizeof(allowed[0]); i++) {
    if (v == allowed[i]) { *minutes = (uint16_t)v; return true; }
  }
  return false;
}

void HcExt::fmtMinutes(char* out, uint16_t m) {
  if (m >= 60 && m % 60 == 0) sprintf(out, "%uh", (unsigned)(m / 60));
  else sprintf(out, "%um", (unsigned)m);
}

void HcExt::fmtPin(char* out, int8_t pin) {
  if (pin < 0) strcpy(out, "off"); else sprintf(out, "%d", (int)pin);
}

// ------------------------------------------------------------------ fő ciklus

void HcExt::loop(bool queue_busy, bool fuota_trial) {
  _trial = fuota_trial;
  uint32_t now = millis();

  if (_st != ST_IDLE) {
    stepSession();
  } else if (_force || hc_due(now, _next_at)) {
    beginSession();
  }

  if (_cfg.lp_minutes == 0 || _lp_sleep_at == 0 || !hc_due(now, _lp_sleep_at)) return;
  if (fuota_trial) {                           // FUOTA próbaindítás alatt nem alszik (rádióforgalom kell hozzá)
    scheduleSleep(60000);
    return;
  }
  uint32_t over = (uint32_t)(now - _lp_sleep_at);
  if (queue_busy && over < HC_QUEUE_GRACE_MS) return;    // a kimenő csomagok még menjenek ki
  if (busy() && over < HC_SESSION_GRACE_MS) return;      // a mérés fejeződjön be
  enterSleep();
}

// ------------------------------------------------------------------ CLI

static bool hc_parse_pin(const char* s, int* pin, bool* low) {
  while (*s == ' ') s++;
  *low = false;
  if (strncmp(s, "off", 3) == 0 && (s[3] == 0 || s[3] == ' ')) { *pin = -1; return true; }
  char* end;
  long v = strtol(s, &end, 10);
  if (end == s) return false;
  while (*end == ' ') end++;
  if (strcmp(end, "low") == 0) { *low = true; end += 3; }
  else if (strcmp(end, "high") == 0) end += 4;
  if (*end != 0) return false;
  if (v < -1 || v > 127) return false;
  *pin = (int)v;
  return true;
}

bool HcExt::handleCommand(const char* command, char* reply) {
  char a[8], b[8], c[8];

  if (strncmp(command, "set sensor.", 11) == 0) {
    const char* key = command + 11;
    const char* val = strchr(key, ' ');
    if (val == NULL) { strcpy(reply, "Err - missing value"); return true; }
    size_t klen = val - key;
    val++;

    int8_t* target = NULL;
    if (klen == 7 && strncmp(key, "dht_pin", 7) == 0) target = &_cfg.dht_pin;
    else if (klen == 8 && strncmp(key, "ds18_pin", 8) == 0) target = &_cfg.ds_pin;
    else if (klen == 7 && strncmp(key, "pwr_pin", 7) == 0) target = &_cfg.pwr_pin;

    if (target) {
      int pin; bool low;
      if (!hc_parse_pin(val, &pin, &low)) { strcpy(reply, "Err - use: <pin> or off"); return true; }
      if (pin >= 0) {
        const char* why;
        if (!pinAllowed(pin, &why)) { sprintf(reply, "Err - pin %d not allowed (%s)", pin, why); return true; }
        if ((target != &_cfg.dht_pin && _cfg.dht_pin == pin) || (target != &_cfg.ds_pin && _cfg.ds_pin == pin)
            || (target != &_cfg.pwr_pin && _cfg.pwr_pin == pin)) {
          sprintf(reply, "Err - pin %d already set for another sensor", pin);
          return true;
        }
      }
      if (low && target != &_cfg.pwr_pin) { strcpy(reply, "Err - 'low' only for pwr_pin"); return true; }
      if (_st != ST_IDLE) { _st = ST_IDLE; _dht.configure(false, _cfg.dht_pin); _ds.configure(false, _cfg.ds_pin); }
      sensorsPower(false);
      if (*target >= 0) pinMode(*target, INPUT);   // a régi lábat elengedi
      *target = (int8_t)pin;
      if (target == &_cfg.pwr_pin) _cfg.pwr_active_low = low ? 1 : 0;
      _fail_cnt = 0;
      if (target == &_cfg.dht_pin) _dht_ok = false, _dht_at = 0;
      if (target == &_cfg.ds_pin) _ds_cnt = 0, _ds_at = 0;
      applyPins();
      _next_at = millis() + 3000;                  // az új beállítással hamar mér egyet
      bool ok = save();
      fmtPin(a, (int8_t)pin);
      sprintf(reply, "OK - sensor.%.*s %s%s%s", (int)klen, key, a,
              (target == &_cfg.pwr_pin && pin >= 0) ? (low ? " (active low)" : " (active high)") : "",
              ok ? "" : " (not saved!)");
      return true;
    }

    if (klen == 3 && strncmp(key, "i2c", 3) == 0) {
      if (strcmp(val, "on") != 0 && strcmp(val, "off") != 0) { strcpy(reply, "Err - use: on or off"); return true; }
      _cfg.i2c_on = strcmp(val, "on") == 0;
      bool ok = save();
      sprintf(reply, "OK - sensor.i2c %s%s", _cfg.i2c_on ? "on" : "off", ok ? "" : " (not saved!)");
      return true;
    }

    long v = strtol(val, NULL, 10);
    if (klen == 8 && strncmp(key, "interval", 8) == 0) {
      if (v < 1 || v > 1440) { strcpy(reply, "Err - interval 1..1440 min"); return true; }
      _cfg.interval_min = (uint16_t)v;
      uint32_t at = millis() + (uint32_t)v * 60000UL;
      if (_st == ST_IDLE && (int32_t)(at - _next_at) < 0) _next_at = at;   // csak előbbre hozza, a függő mérést nem tolja ki
    } else if (klen == 7 && strncmp(key, "samples", 7) == 0) {
      if (v < 1 || v > 10) { strcpy(reply, "Err - samples 1..10"); return true; }
      _cfg.samples = (uint8_t)v;
    } else if (klen == 6 && strncmp(key, "warmup", 6) == 0) {
      if (v < 0 || v > 10000) { strcpy(reply, "Err - warmup 0..10000 ms"); return true; }
      _cfg.warmup_ms = (uint16_t)v;
    } else {
      strcpy(reply, "Err - keys: dht_pin ds18_pin pwr_pin i2c interval samples warmup");
      return true;
    }
    bool ok = save();
    sprintf(reply, "OK - sensor.%.*s %ld%s", (int)klen, key, v, ok ? "" : " (not saved!)");
    return true;
  }

  if (strcmp(command, "get sensor") == 0) {
    fmtPin(a, _cfg.dht_pin); fmtPin(b, _cfg.ds_pin); fmtPin(c, _cfg.pwr_pin);
    sprintf(reply, "dht:%s ds18:%s pwr:%s%s i2c:%s int:%um n:%u wu:%ums", a, b, c,
            _cfg.pwr_pin >= 0 ? (_cfg.pwr_active_low ? "(L)" : "(H)") : "", _cfg.i2c_on ? "on" : "off",
            (unsigned)_cfg.interval_min, (unsigned)_cfg.samples, (unsigned)_cfg.warmup_ms);
    return true;
  }

  if (strcmp(command, "get sensor.data") == 0) {
    char* p = reply;
    if (_st != ST_IDLE) p += sprintf(p, "measuring; ");
    if (_cfg.dht_pin >= 0) {
      if (_dht_ok) p += sprintf(p, "DHT %.1fC %.0f%% %u/%u %lum ago", _dht_t, _dht_h, (unsigned)_dht_valid_n,
                                (unsigned)_cfg.samples, (unsigned long)((millis() - _dht_at) / 60000UL));
      else p += sprintf(p, "DHT %s", _dht_at ? "no reading" : "not measured yet");
    }
    if (_cfg.ds_pin >= 0) {
      p += sprintf(p, "%sDS", p == reply ? "" : "; ");
      if (_ds_at == 0) p += sprintf(p, " not measured yet");
      else if (_ds_cnt == 0) p += sprintf(p, " no device");
      else {
        for (uint8_t i = 0; i < _ds_cnt && i < HC_DS18B20_MAX_DEVICES; i++) {
          if (_ds_ok[i]) p += sprintf(p, " %.1fC", _ds_t[i]); else p += sprintf(p, " -");
        }
        p += sprintf(p, " %lum ago", (unsigned long)((millis() - _ds_at) / 60000UL));
      }
    }
    if (p == reply) strcpy(reply, "no sensor set (set sensor.dht_pin / ds18_pin)");
    else if (_fail_cnt >= HC_FAIL_BACKOFF_CNT)
      sprintf(p, "; no answer %ux, retry every %uh", (unsigned)_fail_cnt, (unsigned)(nextIntervalMs() / 3600000UL));
    return true;
  }

  if (strcmp(command, "sensor read") == 0) {
    if (_cfg.dht_pin < 0 && _cfg.ds_pin < 0) { strcpy(reply, "Err - no sensor set"); return true; }
    if (_st != ST_IDLE) { strcpy(reply, "OK - already measuring"); return true; }
    _force = true;
    sprintf(reply, "OK - measuring (~%lus), then: get sensor.data",
            (unsigned long)((_cfg.warmup_ms + sessionTimeoutMs() / 2) / 1000UL));
    return true;
  }

  if (strcmp(command, "lowpower") == 0 || strcmp(command, "get lowpower") == 0) {
    if (_cfg.lp_minutes == 0) { strcpy(reply, "lowpower off"); return true; }
    fmtMinutes(a, _cfg.lp_minutes);
    uint32_t left = _lp_sleep_at ? (uint32_t)(_lp_sleep_at - millis()) : 0;
    if ((int32_t)left < 0) left = 0;
    sprintf(reply, "lowpower %s: sleep in %lum%02lus, then %s sleep / 5m awake", a,
            (unsigned long)(left / 60000UL), (unsigned long)((left / 1000UL) % 60), a);
    return true;
  }

  if (strncmp(command, "lowpower ", 9) == 0) {
    uint16_t m;
    if (!parseLowpower(command + 9, &m)) { strcpy(reply, "Err - lowpower 5|10|15|30|60|3h|5h|10h|off"); return true; }
    if (m != 0 && _trial) { strcpy(reply, "Err - FUOTA trial boot running, try later"); return true; }
    _cfg.lp_minutes = m;
    bool ok = save();
    if (m == 0) {
      _lp_sleep_at = 0;
      sprintf(reply, "OK - lowpower off%s", ok ? "" : " (not saved!)");
    } else {
      scheduleSleep(HC_LP_FIRST_SLEEP_MS);
      fmtMinutes(a, m);
      sprintf(reply, "OK - lowpower %s: sleeps in %lus, %s sleep / 5m awake%s", a,
              (unsigned long)(HC_LP_FIRST_SLEEP_MS / 1000UL), a, ok ? "" : " (not saved!)");
    }
    return true;
  }

  return false;
}

// ------------------------------------------------------------------ kijelző

const char* HcExt::uiStatus() {
  _ui[0] = 0;
  if (_cfg.lp_minutes && _lp_sleep_at) {
    char a[8];
    fmtMinutes(a, _cfg.lp_minutes);
    uint32_t left = (uint32_t)(_lp_sleep_at - millis());
    if ((int32_t)left < 0) left = 0;
    snprintf(_ui, sizeof(_ui), "LP %s sleep %lu:%02lu", a, (unsigned long)(left / 60000UL),
             (unsigned long)((left / 1000UL) % 60));
    return _ui;
  }
  if (_st != ST_IDLE) { strcpy(_ui, "Sensor: measuring"); return _ui; }
  char* p = _ui;
  if (_cfg.dht_pin >= 0 && _dht_ok && resultsFresh(_dht_at))
    p += snprintf(p, sizeof(_ui) - (p - _ui), "%.1fC %.0f%% ", _dht_t, _dht_h);
  if (_cfg.ds_pin >= 0 && _ds_cnt > 0 && _ds_ok[0] && resultsFresh(_ds_at))
    snprintf(p, sizeof(_ui) - (p - _ui), "D%.1fC", _ds_t[0]);
  return _ui;
}
