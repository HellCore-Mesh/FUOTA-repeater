// MeshCore FUOTA - irányított, csomagonként visszaigazolt átvitel (a FUOTA Installer programhoz).
// A formátum leírása: FuotaFormat.h. A repeater itt csak válaszol: a sorrendet, az ismétlést és az időzítést a program végzi.
#include "FuotaManager.h"
#include "fuota_sha256.h"
#include <string.h>

static inline void wr16(uint8_t* p, uint16_t v) { p[0] = v; p[1] = v >> 8; }
static inline void wr32(uint8_t* p, uint32_t v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }
static inline uint16_t rd16(const uint8_t* p) { return p[0] | (p[1] << 8); }
static inline uint32_t rd32(const uint8_t* p) { return p[0] | (p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
static inline bool isDue(uint32_t now, uint32_t t) { return (int32_t)(now - t) >= 0; }
static uint32_t fullMask(uint32_t len) {
  uint32_t n = (len + FUOTA_CHUNK - 1) / FUOTA_CHUNK;
  return n >= 32 ? 0xFFFFFFFFu : ((1u << n) - 1);
}

#define DIR_IDLE_MS     (30UL * 60 * 1000)   // ennyi csend után a letöltést visszaveszi a régi (szomszédoktól kérő) mód
#define DIR_APPLY_MS    8000                 // a telepítés előtt legyen idő elküldeni a visszaigazolást

void FuotaManager::initDirect() {
  memset(_id, 0, sizeof(_id)); memset(_rp, 0, sizeof(_rp)); memset(_dup, 0, sizeof(_dup));
  _rp_len = 0; _dup_pos = 0; _dir = false; _dir_until = 0; _dir_sid = 0; _dm_off = 0; _dir_apply_at = 0;
}

void FuotaManager::dirLoop(uint32_t now) {
  if (_dir && isDue(now, _dir_until)) {
    _dir = false;
    log("FUOTA: installer went silent");
    if (_state == FETCH_MANIFEST) _state = _complete ? READY : IDLE;
    else if (_state == FETCH_PAGES) { _tries = 0; _next_req = now + _pf->random32() % 5000; }   // a szomszédoktól folytatja
  }
  if (_dir_apply_at && isDue(now, _dir_apply_at)) {
    _dir_apply_at = 0;
    char why[40];
    if (!startApply(why)) log("FUOTA: install refused (%s)", why);
  }
}

// len bájt hely van p-ben: rp_len u8 + hash-ek (a visszaút első ugrása elöl)
bool FuotaManager::setReturnPath(const uint8_t* p, int len) {
  if (len < 1) return false;
  int n = (p[0] & 63) * ((p[0] >> 6) + 1);
  if ((p[0] >> 6) == 3 || n > FUOTA_RP_MAX || n > len - 1) return false;
  _rp_len = p[0];
  memcpy(_rp, p + 1, n);
  return true;
}

void FuotaManager::onFloodData(const uint8_t* d, int len, const uint8_t* path, uint8_t path_len) {
  if (len < FUOTA_PKT_HDR + FUOTA_DIR_HDR || d[0] != 'F' || d[1] != 'U' || _load_active) return;
  for (int i = 0; i < 8; i++) if (_dup[i][0] == d[2] && _dup[i][1] == d[3]) return;   // több úton is megérkezik
  int sz = (path_len >> 6) + 1, n = path_len & 63;
  if (sz > 3 || n * sz > FUOTA_RP_MAX) return;
  _dup[_dup_pos][0] = d[2]; _dup[_dup_pos][1] = d[3]; _dup_pos = (_dup_pos + 1) & 7;
  const uint8_t* b = d + FUOTA_PKT_HDR;
  static const uint8_t zero[6] = { 0, 0, 0, 0, 0, 0 };
  bool all = memcmp(b, zero, 6) == 0;
  if (!all && memcmp(b, _id, 6) != 0) return;
  // a visszaút a megtett út fordítva
  for (int i = 0; i < n; i++) memcpy(_rp + i * sz, path + (n - 1 - i) * sz, sz);
  _rp_len = path_len;
  onDirected(d[2], d[3], d + 4, b, len - FUOTA_PKT_HDR, true);
}

void FuotaManager::onDirected(uint8_t type, uint8_t nonce, const uint8_t* cid, const uint8_t* b, int len, bool flood) {
  if (len < FUOTA_DIR_HDR) return;
  static const uint8_t zero[6] = { 0, 0, 0, 0, 0, 0 };
  bool all = memcmp(b, zero, 6) == 0;
  if (!all && memcmp(b, _id, 6) != 0) return;            // más repeaternek szól
  uint16_t sid = rd16(b + 6);
  b += FUOTA_DIR_HDR; len -= FUOTA_DIR_HDR;
  uint8_t code = FUOTA_DC_OK;
  uint32_t spread = 0;                                   // ha többen válaszolnak, ne egyszerre
  uint16_t old_sid = _dir_sid;
  _dir_sid = sid;
  switch (type) {
    case FUOTA_T_DQUERY:
      if (!flood && !setReturnPath(b, len)) { _dir_sid = old_sid; return; }
      if (all) spread = 8000;
      if (_dir && sid == old_sid) _dir_until = _pf->millis() + DIR_IDLE_MS;
      else if (_dir) _dir_sid = old_sid;                 // a lekérdezés nem veszi át a futó letöltést
      break;
    case FUOTA_T_DOFFER:
      if (len < 24 || (!flood && !setReturnPath(b + 24, len - 24))) { _dir_sid = old_sid; return; }
      code = dirOffer(cid, b);
      // mindenkinek szóló ajánlatra csak az válaszol, akit érint
      if (all && (code == FUOTA_DC_TARGET || code == FUOTA_DC_IMAGE || code == FUOTA_DC_OLD_BUILD)) { _dir_sid = old_sid; return; }
      if (all) spread = 8000;
      break;
    case FUOTA_T_DMAN:
    case FUOTA_T_DPAGE:
      if (!_dir || sid != old_sid) {
        _dir_sid = old_sid;
        if (!all) dirAck(sid, type, nonce, FUOTA_DC_NO_SESSION, 100);     // pl. újraindult: új ajánlat kell
        return;
      }
      _dir_until = _pf->millis() + DIR_IDLE_MS;
      code = type == FUOTA_T_DMAN ? dirManifest(cid, b, len) : dirPage(cid, b, len);
      if (all) spread = 2500;
      break;
    case FUOTA_T_DINSTALL:
      if (!flood && !setReturnPath(b, len)) { _dir_sid = old_sid; return; }
      code = dirInstall(cid);
      if (all) spread = 8000;
      break;
  }
  dirAck(sid, type, nonce, code, 80 + (spread ? _pf->random32() % spread : 0));
}

uint8_t FuotaManager::dirOffer(const uint8_t* cid, const uint8_t* b) {
  uint32_t build_to = rd32(b), old_size = rd32(b + 4), now = _pf->millis();
  uint16_t mlen = rd16(b + 20);
  uint8_t h[32];
  if (_state == APPLYING || _dir_apply_at || _rollback_at) return FUOTA_DC_BUSY;
  fuota_sha256(_target, FUOTA_TARGET_LEN, h);
  if (memcmp(h, b + 16, 4) != 0) return FUOTA_DC_TARGET;
  if (isBad(cid)) return FUOTA_DC_BLOCKED;               // ezt a frissítőcsomagot már vissza kellett vonni
  bool same = _store_valid && memcmp(cid, _cid, 4) == 0;
  if (same && _complete) return FUOTA_DC_OK;             // megvan (vagy már fut is): a jelzőkben látszik
  if (build_to <= _own_build) return FUOTA_DC_OLD_BUILD;
  if (_trial) return FUOTA_DC_TRIAL;
  if (same) {                                            // félbemaradt letöltés folytatása
    if (_state != FETCH_PAGES) {
      _state = FETCH_PAGES; _chunk_mask = 0;
      for (_cur_page = 0; _cur_page < hdr()->num_pages && pageOk(_cur_page); _cur_page++) ;
    }
    _dir = true; _dir_until = now + DIR_IDLE_MS;
    return FUOTA_DC_OK;
  }
  if (_complete && !_relay && hdr()->build_to >= build_to && !imageIsNew(hdr())) return FUOTA_DC_BUSY;
  if (!ownHash(old_size, h) || memcmp(h, b + 8, 8) != 0) return FUOTA_DC_IMAGE;
  if (mlen < sizeof(FuotaManifestHdr) + FUOTA_SIG_LEN || mlen > FUOTA_MANIFEST_MAX) return FUOTA_DC_BAD;
  if (!(_dir && _state == FETCH_MANIFEST && memcmp(cid, _fetch_cid, 4) == 0 && _fetch_mlen == mlen)) {
    memcpy(_fetch_cid, cid, 4);
    _fetch_mlen = mlen; _dm_off = 0; _mparts = 0; _tries = 0;
    _fetch_relay = false; _fetch_depth = 0;
    _state = FETCH_MANIFEST;
    log("FUOTA: installer offers %02x%02x%02x%02x for b%u", cid[0], cid[1], cid[2], cid[3], (unsigned)build_to);
  }
  _dir = true; _dir_until = now + DIR_IDLE_MS;
  return FUOTA_DC_OK;
}

uint8_t FuotaManager::dirManifest(const uint8_t* cid, const uint8_t* b, int len) {
  if (len < 3) return FUOTA_DC_BAD;
  if (_store_valid && memcmp(cid, _cid, 4) == 0 && _state != FETCH_MANIFEST) return FUOTA_DC_OK;   // már túl vagyunk rajta
  if (_state != FETCH_MANIFEST || memcmp(cid, _fetch_cid, 4) != 0) return FUOTA_DC_NO_SESSION;
  uint16_t off = rd16(b);
  int n = len - 2, want = _fetch_mlen - _dm_off;
  if (want > FUOTA_CHUNK) want = FUOTA_CHUNK;
  if (off != _dm_off || n != want) return FUOTA_DC_OK;   // ismétlés vagy kimaradás: a visszaigazolás megmondja, mi kell
  memcpy(_mbuf + off, b + 2, n);
  _dm_off += n;
  if (_dm_off < _fetch_mlen) return FUOTA_DC_OK;
  uint8_t r = manifestReady();
  if (r != FUOTA_DC_OK) _dir = false;
  return r;
}

uint8_t FuotaManager::dirPage(const uint8_t* cid, const uint8_t* b, int len) {
  if (len < 4) return FUOTA_DC_BAD;
  if (!_store_valid || memcmp(cid, _cid, 4) != 0) return FUOTA_DC_NO_SESSION;
  if (_state == FETCH_PAGES) onPData(cid, b, len);       // ugyanaz az ellenőrzés és írás, mint a régi módban
  if (_state == IDLE && !_store_valid) { _dir = false; return FUOTA_DC_BAD; }   // a teljes patch hash-e nem stimmelt
  return FUOTA_DC_OK;
}

uint8_t FuotaManager::dirInstall(const uint8_t* cid) {
  if (_state == APPLYING || _dir_apply_at) return FUOTA_DC_OK;
  if (!_store_valid || memcmp(cid, _cid, 4) != 0) return FUOTA_DC_NO_SESSION;
  const FuotaManifestHdr* h = hdr();
  if (h->build_to == _own_build && imageIsNew(h)) return FUOTA_DC_OK;      // már fut
  if (!_complete) return FUOTA_DC_INCOMPLETE;
  if (isBad(_cid)) return FUOTA_DC_BLOCKED;
  if (_trial) return FUOTA_DC_TRIAL;
  if (_rollback_at) return FUOTA_DC_BUSY;
  if (!_cfg.auto_apply) return FUOTA_DC_AUTO_OFF;        // a tulajdonos kikapcsolta: ahhoz jelszó (fuota apply) kell
  char why[40];
  if (_relay || !imageIsOld(h) || !_pf->canInstall(why)) return FUOTA_DC_INSTALL;
  _dir_apply_at = _pf->millis() + DIR_APPLY_MS;
  if (!_dir_apply_at) _dir_apply_at = 1;
  return FUOTA_DC_OK;
}

void FuotaManager::dirAck(uint16_t sid, uint8_t type, uint8_t nonce, uint8_t code, uint32_t delay_ms) {
  uint8_t p[FUOTA_PKT_HDR + 32 + FUOTA_RP_MAX];
  bool man = _state == FETCH_MANIFEST;
  p[0] = 'F'; p[1] = 'U'; p[2] = FUOTA_T_DACK; p[3] = (uint8_t)_pf->random32();
  memset(p + 4, 0, 4);
  if (man) memcpy(p + 4, _fetch_cid, 4); else if (_store_valid) memcpy(p + 4, _cid, 4);
  uint8_t* b = p + FUOTA_PKT_HDR;
  const FuotaManifestHdr* h = _store_valid ? hdr() : NULL;
  memcpy(b, _id, 6);
  wr16(b + 6, sid);
  b[8] = type; b[9] = nonce; b[10] = code; b[11] = (uint8_t)_state;
  b[12] = (_complete ? FUOTA_DF_COMPLETE : 0) | (_trial ? FUOTA_DF_TRIAL : 0) | (_rolled_back ? FUOTA_DF_ROLLEDBACK : 0)
        | (_cfg.auto_apply ? FUOTA_DF_AUTO : 0) | (h && imageIsNew(h) ? FUOTA_DF_NEW_IMAGE : 0)
        | (_dir_apply_at || _state == APPLYING ? FUOTA_DF_PENDING : 0);
  wr32(b + 13, _own_build);
  wr32(b + 17, h ? h->build_to : 0);
  wr16(b + 21, h ? (uint16_t)countPages() : 0);
  wr16(b + 23, h ? h->num_pages : 0);
  wr16(b + 25, man ? _dm_off : _cur_page);
  wr32(b + 27, h && _state == FETCH_PAGES && _cur_page < h->num_pages ? fullMask(pageLen(h, _cur_page)) & ~_chunk_mask : 0);
  int len = FUOTA_PKT_HDR + 31;
  if (type == FUOTA_T_DQUERY || type == FUOTA_T_DOFFER) {   // a visszaút is: ebből tudja meg a program az útvonalat
    int n = (_rp_len & 63) * ((_rp_len >> 6) + 1);
    p[len++] = _rp_len;
    memcpy(p + len, _rp, n); len += n;
  }
  budgetAllows(0);                                       // a keretbe beszámít, de a visszaigazolás nem maradhat el miatta
  _tokens_ms -= (int32_t)_pf->airtimeMs(len + 2);
  if (_tokens_ms < -10000) _tokens_ms = -10000;
  _pf->sendRawPath(p, len, _rp, _rp_len, delay_ms);
}
