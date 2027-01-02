#pragma once
// SX126x alvás és ébresztés a lowpower módhoz (HcExt::enterSleep).
// A CustomSX1262Wrapper lpSleep() / lpWake() hívja; ezeket a scripts/integrate.py teszi bele.
//
// "Meleg" alvás (sleep(true)): a rádió megtartja a csomagtípust, frekvenciát, SF-et, sávszélességet és a sync wordöt.
// A MeshCore powerOff() hívása hideg alvás (sleep(false)), utána a rádió újraindításig nem venne semmit.
#include <RadioLib.h>

// A LoRa sync word két regisztere (0x12, "private"), ahogy a RadioLib begin() beírja.
#define HC_SYNC_MSB  0x14
#define HC_SYNC_LSB  0x24

// Megvannak-e a rádió beállításai? Hideg indulás után a csomagtípus GFSK, a sync word pedig az alapérték.
template <class R> bool hcRadioConfigOk(R* r) {
  uint8_t s[2] = { 0, 0 };
  if (r->getPacketType() != RADIOLIB_SX126X_PACKET_TYPE_LORA) return false;
  if (r->readRegister(RADIOLIB_SX126X_REG_LORA_SYNC_WORD_MSB, s, 2) != RADIOLIB_ERR_NONE) return false;
  return s[0] == HC_SYNC_MSB && s[1] == HC_SYNC_LSB;
}
