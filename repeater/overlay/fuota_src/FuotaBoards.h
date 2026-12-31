#pragma once
// ==================================================
// FUOTA – eszközönkénti beállítások (csak a FUOTA-s repeater)
//
//   Heltec T096 ......... HAS_FUOTA_T096
//   Heltec T114 ......... HAS_FUOTA_T114
//   Seeed T1000-E ....... HAS_FUOTA_T1000E
//   RAK3401 ............. HAS_FUOTA_RAK3401
//   Heltec V4 (OLED) .... HAS_FUOTA_V4
//
// A jelzőt a builder adja a FUOTA buildnek (boards.json -> fuota.device). Ami csak bizonyos FUOTA-s
// eszközökre vonatkozik, az a kódban így van elkülönítve:
//
//   #if defined(HAS_FUOTA_T096) || defined(HAS_FUOTA_T114)
//     ...
//   #endif
//
// FUOTA_TARGET / FUOTA_SLOT_*: kint lévő eszköznél NEM változtatható, különben nem fogadja a frissítést.
// Az értékeknek egyezniük kell a boards.json-nal; a builder ezt minden buildnél ellenőrzi.
// ==================================================

#if defined(HAS_FUOTA_T096)
  #define FUOTA_TARGET     "T096-RPT"
  #define FUOTA_MAX_PAGES  64
  #define FUOTA_SLOT_A     0x26000
  #define FUOTA_SLOT_SIZE  0x5C000
#elif defined(HAS_FUOTA_T114)
  #define FUOTA_TARGET     "T114-RPT"
  #define FUOTA_MAX_PAGES  64
  #define FUOTA_SLOT_A     0x26000
  #define FUOTA_SLOT_SIZE  0x5C000
#elif defined(HAS_FUOTA_T1000E)
  #define FUOTA_TARGET     "T1000E-RPT"
  #define FUOTA_MAX_PAGES  64
  #define FUOTA_SLOT_A     0x27000
  #define FUOTA_SLOT_SIZE  0x5C000
#elif defined(HAS_FUOTA_RAK3401)
  #define FUOTA_TARGET     "RAK3401-RPT"
  #define FUOTA_MAX_PAGES  64
  #define FUOTA_SLOT_A     0x26000
  #define FUOTA_SLOT_SIZE  0x5C000
#elif defined(HAS_FUOTA_V4)
  #define FUOTA_TARGET     "HV4-RPT"
  #define FUOTA_MAX_PAGES  128
#endif

// LoRa végfokos (FEM) lap: a lowpower alvás a végfokot is lekapcsolja
#if defined(HAS_FUOTA_T096) || defined(HAS_FUOTA_V4)
  #define HC_LP_FEM 1
#endif
