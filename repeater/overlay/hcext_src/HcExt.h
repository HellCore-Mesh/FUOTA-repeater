#pragma once
// HellCore repeater-bővítés (MeshCore simple_repeater + FUOTA):
//
//  * Külső érzékelők CLI-ből megadott lábon: DHT11 (hőmérséklet, páratartalom), DS18B20 (1-Wire hőmérő, több is).
//    Ritka, ütemezett mérés: táp be (opcionális táp-láb) -> bemelegedés -> N minta -> átlag -> táp ki.
//    Az eredmény a telemetriában (LPP 10. csatorna: DHT11, 11.-től: DS18B20) és a kijelzőn látszik.
//    Amíg CLI-ből nincs beállítva láb (ill. "set sensor.i2c on"), semmilyen érzékelőt nem mér:
//    a telemetriában csak az akkufeszültség és a processzor hőmérséklete van.
//    Nem válaszoló (nem csatlakoztatott) érzékelőről nem kerül adat a telemetriába: ott csak az akkufeszültség
//    és a processzor hőmérséklete marad. 3 egymás utáni sikertelen mérés után csak 6 óránként próbálkozik.
//  * Vészhelyzeti alvó mód (lowpower): N percig alszik (rádió, kijelző, érzékelők kikapcsolva),
//    majd 5 percre felébred (normál repeater + CLI), és újra elalszik. A beállítás újraindítás után is megmarad.
//
// Parancsok (soros konzol vagy adminként a mesh-en):
//   set sensor.dht_pin <láb|off>        set sensor.ds18_pin <láb|off>
//   set sensor.i2c on|off               set sensor.pwr_pin <láb|off> [low]  set sensor.interval <perc>   set sensor.samples <db>   set sensor.warmup <ms>
//   get sensor   get sensor.data   sensor read
//   lowpower <5|10|15|30|60|3h|5h|10h|off>   lowpower   (állapot)

#include <Arduino.h>
#include <stdint.h>
#include <CayenneLPP.h>
#include <helpers/IdentityStore.h>   // FILESYSTEM
#include "HcDht11.h"
#include "HcDs18b20.h"

#ifndef HC_LP_AWAKE_MS
  #define HC_LP_AWAKE_MS        (5UL * 60UL * 1000UL)   // ébren töltött idő két alvás között
#endif
#ifndef HC_LP_FIRST_SLEEP_MS
  #define HC_LP_FIRST_SLEEP_MS  (60UL * 1000UL)         // a lowpower parancs után ennyi idő múlva alszik el először
#endif
#define HC_TELEM_CH_DHT   10
#define HC_TELEM_CH_DS    11

struct HcCfg {
  uint32_t magic;
  uint8_t  version;
  int8_t   dht_pin;        // -1 = nincs
  int8_t   ds_pin;         // -1 = nincs
  int8_t   pwr_pin;        // -1 = nincs (az érzékelő állandóan a 3V3-ról kap tápot)
  uint8_t  pwr_active_low; // 1 = a táp-láb alacsony szinttel kapcsol be (pl. P-FET kapu közvetlenül)
  uint8_t  samples;        // minták száma mérésenként (1..10)
  uint16_t interval_min;   // mérési időköz percben (1..1440)
  uint16_t warmup_ms;      // táp bekapcsolása utáni várakozás (0..10000)
  uint16_t lp_minutes;     // 0 = lowpower ki; különben az alvás hossza percben
  uint8_t  i2c_on;         // 1 = a MeshCore I2C-érzékelői (BME280, SHT4x ...) is mehetnek a telemetriába
  uint8_t  reserved[5];
};

class HcExt {
public:
  HcExt();

  void begin(FILESYSTEM* fs) { _fs = fs; load(); start(); }

  // MyMesh::loop() elején. queue_busy: van-e még kimenő csomag; fuota_trial: FUOTA próbaindítás fut.
  // Lowpower alvásnál ez a hívás blokkol (alvás), és csak ébredés után tér vissza.
  void loop(bool queue_busy, bool fuota_trial);

  // true, ha a parancsot ez a modul kezelte (reply kitöltve).
  bool handleCommand(const char* command, char* reply);

  // Mérés közben ne aludjon a beépített powersaving sem.
  bool busy() const { return _st != ST_IDLE; }

  // A MeshCore saját I2C-érzékelői csak "set sensor.i2c on" után kerülnek a telemetriába:
  // addig a környezeti jogosultságot elvesszük a lekérdezéstől (a GPS-helyzet marad).
  uint8_t i2cMask(uint8_t perm_mask) const { return _cfg.i2c_on ? perm_mask : (uint8_t)(perm_mask & ~0x04); }

  // Telemetria kiegészítése (a környezeti szenzor jogosultság kell hozzá).
  void addTelemetry(CayenneLPP& lpp, uint8_t perm_mask);

  // Egy rövid sor a kijelzőre ("" ha nincs mit mutatni).
  const char* uiStatus();

private:
  enum State : uint8_t { ST_IDLE, ST_WARMUP, ST_SAMPLING };

  HcCfg     _cfg;
  FILESYSTEM* _fs;
  HcDht11   _dht;
  HcDs18b20 _ds;

  State     _st;
  uint32_t  _st_at;          // az aktuális állapot kezdete (millis)
  uint32_t  _next_at;        // következő mérés (millis)
  bool      _force;          // "sensor read": azonnali mérés
  uint32_t  _dht_last_try;
  uint8_t   _dht_tries;
  uint8_t   _dht_n;
  float     _dht_tbuf[10], _dht_hbuf[10];
  uint8_t   _ds_n[HC_DS18B20_MAX_DEVICES];
  float     _ds_buf[HC_DS18B20_MAX_DEVICES][10];
  uint32_t  _ds_seen[HC_DS18B20_MAX_DEVICES];

  // eredmények
  bool      _dht_ok;
  float     _dht_t, _dht_h;
  uint8_t   _dht_valid_n;
  uint32_t  _dht_at;
  uint8_t   _ds_cnt;
  bool      _ds_ok[HC_DS18B20_MAX_DEVICES];
  float     _ds_t[HC_DS18B20_MAX_DEVICES];
  uint32_t  _ds_at;
  uint8_t   _fail_cnt;       // egymás utáni mérések, amikor egyik beállított érzékelő sem válaszolt

  // lowpower
  uint32_t  _lp_sleep_at;    // ekkor alszik el legközelebb (millis), 0 = nincs ütemezve
  bool      _trial;
  char      _ui[40];

  void defaults();
  void load();
  bool save();
  void start();
  void applyPins();
  bool pinAllowed(int pin, const char** why) const;

  void sensorsPower(bool on);
  void beginSession();
  void stepSession();
  void endSession();
  bool sessionDone() const;
  uint32_t sessionTimeoutMs() const;
  static float average(float* v, uint8_t n);
  bool resultsFresh(uint32_t at) const;
  bool dhtFinished() const;
  uint32_t nextIntervalMs() const;

  void scheduleSleep(uint32_t delay_ms);
  void enterSleep();
  static bool parseLowpower(const char* s, uint16_t* minutes);
  static void fmtMinutes(char* out, uint16_t m);
  static void fmtPin(char* out, int8_t pin);
};
