// MeshCore FUOTA - the parts of the platform that only depend on MeshCore (radio, RNG, crypto).
#pragma once
#include <Arduino.h>
#include <Mesh.h>
#include <Identity.h>
#include "FuotaManager.h"

#ifndef FUOTA_TARGET
  #error "define FUOTA_TARGET (e.g. -D FUOTA_TARGET='\"T096-RPT\"')"
#endif
#ifndef FUOTA_BUILD
  #error "define FUOTA_BUILD (increase it for every release, e.g. -D FUOTA_BUILD=100)"
#endif

// 0 = elsőként megy ki; a bejelentkezés válasza elárasztással 2-es, közvetlen úton 0-s, a hirdetés 3-as
#define FUOTA_TX_PRIORITY 3

const uint8_t* fuota_pubkey();   // FuotaPubkey.cpp (from fuota_pubkey.h)

class FuotaMeshPlatform : public FuotaPlatform {
protected:
  mesh::Mesh* _mesh;
  mesh::Radio* _radio;
  mesh::RNG* _rng;
public:
  FuotaMeshPlatform(mesh::Mesh& mesh, mesh::Radio& radio, mesh::RNG& rng)
    : _mesh(&mesh), _radio(&radio), _rng(&rng) { }

  uint32_t millis() override { return ::millis(); }
  uint32_t random32() override {
    uint32_t v;
    _rng->random((uint8_t*)&v, sizeof(v));
    return v;
  }
  bool sendRaw(const uint8_t* data, int len, uint32_t delay_ms) override {
    mesh::Packet* pkt = _mesh->createRawData(data, len);
    if (!pkt) return false;
    // mint a sendZeroHop(), de nem a legfontosabb (0) sorban: a bejelentkezések és parancsok válasza menjen előbb
    pkt->header = (pkt->header & ~PH_ROUTE_MASK) | ROUTE_TYPE_DIRECT;
    pkt->path_len = 0;
    _mesh->sendPacket(pkt, FUOTA_TX_PRIORITY, delay_ms);
    return true;
  }
  bool sendRawPath(const uint8_t* data, int len, const uint8_t* path, uint8_t path_len, uint32_t delay_ms) override {
    mesh::Packet* pkt = _mesh->createRawData(data, len);
    if (!pkt) return false;
    if ((path_len & 63) == 0) _mesh->sendZeroHop(pkt, delay_ms);
    else _mesh->sendDirect(pkt, path, path_len, delay_ms);
    return true;
  }
  uint32_t airtimeMs(int len) override { return _radio->getEstAirtimeFor(len); }
  bool verifySig(const uint8_t* pub, const uint8_t* sig, const uint8_t* msg, int msg_len) override {
    mesh::Identity id(pub);
    return id.verify(sig, msg, msg_len);
  }
  void log(const char* msg) override { Serial.println(msg); }
};
