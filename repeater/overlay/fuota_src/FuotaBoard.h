// Selects the FUOTA platform implementation for the current MCU.
#pragma once
#if defined(NRF52_PLATFORM)
  #include "FuotaNRF52.h"
  typedef FuotaNRF52Platform FuotaBoardPlatform;
#elif defined(ESP32)
  #include "FuotaESP32.h"
  typedef FuotaESP32Platform FuotaBoardPlatform;
#else
  #error "FUOTA: unsupported platform (nRF52840 and ESP32 only)"
#endif
