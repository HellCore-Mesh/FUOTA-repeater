#include "FuotaManager.h"
#include "fuota_sha256.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>

#define CFG_MAGIC 0x46435546u   // "FUCF"

static inline bool isDue(uint32_t now, uint32_t t) { return (int32_t)(now - t) >= 0; }
static inline void wr16(uint8_t* p, uint16_t v) { p[0] = v; p[1] = v >> 8; }
static inline void wr32(uint8_t* p, uint32_t v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }
static inline uint16_t rd16(const uint8_t* p) { return p[0] | (p[1] << 8); }
static inline uint32_t rd32(const uint8_t* p) { return p[0] | (p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
static uint32_t fullMask(uint32_t len) {
  uint32_t n = (len + FUOTA_CHUNK - 1) / FUOTA_CHUNK;
  return n >= 32 ? 0xFFFFFFFFu : ((1u << n) - 1);
}
static int popcount32(uint32_t v) { int c = 0; while (v) { v &= v - 1; c++; } return c; }

FuotaManager::FuotaManager(FuotaPlatform& pf, const FuotaLayout& layout, const char* target,
                           uint32_t own_build, const uint8_t* pubkey32)
  : _pf(&pf), _lay(layout), _own_build(own_build), _pubkey(pubkey32) {
  memset(_target, 0, sizeof(_target));
  for (size_t i = 0; i < sizeof(_target) && target[i]; i++) _target[i] = target[i];
  _cfg.magic = CFG_MAGIC; _cfg.auto_apply = 1; _cfg.reserved = 0;
  _cfg.auto_delay_min = 30; _cfg.offer_interval_min = 10; _cfg.duty_permille = 70;
  memset(_cfg.bad_cid, 0, 4);
  _trial = _rolled_back = false; _trial_boots = 0; _pkts = 0; _boot_ms = 0;
  _state = IDLE; _store_valid = _complete = false; clearPages(); _mlen = 0;
  memset(_cid, 0, 4); memset(_fetch_cid, 0, 4);
  _fetch_mlen = 0; _mparts = 0; _cur_page = 0; _chunk_mask = 0;
  _next_req = _last_progress = 0; _tries = 0;
  memset(_ban_cid, 0, sizeof(_ban_cid)); memset(_ban_until, 0, sizeof(_ban_until));
  _hash_size[0] = _hash_size[1] = 0xFFFFFFFFu;
  memset(_jobs, 0, sizeof(_jobs));
  _tokens_ms = 0; _tokens_at = 0; _next_offer = 0; _auto_at = 0; _rollback_at = 0;
  _load_active = false; _load_size = _load_pos = 0; _load_at = 0;
  _relay = false; _depth = 0; _relay_fwd_at = 0;
  _fetch_relay = false; _fetch_depth = 0;
  _apply_pos = 0; _ui[0] = 0;
  initDirect();
}

void FuotaManager::log(const char* fmt, ...) {
  char buf[120];
  va_list ap; va_start(ap, fmt);
  vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
  _pf->log(buf);
}

// ------------------------------------------------------------------ store

const FuotaManifestHdr* FuotaManager::hdr() const {
  return (const FuotaManifestHdr*)(_pf->flashPtr(_lay.store) + 8);
}
const uint8_t* FuotaManager::storePatch() const { return _pf->flashPtr(_lay.store + FUOTA_PAGE_SIZE); }

uint32_t FuotaManager::pageLen(const FuotaManifestHdr* h, uint16_t p) const {
  uint32_t rem = h->patch_size - (uint32_t)p * FUOTA_PAGE_SIZE;
  return rem > FUOTA_PAGE_SIZE ? FUOTA_PAGE_SIZE : rem;
}

bool FuotaManager::ownHash(uint32_t size, uint8_t out[32]) {
  if (size == 0 || size > _lay.slot_size) return false;
  for (int i = 0; i < 2; i++) {
    if (_hash_size[i] == size) { memcpy(out, _hash[i], 32); return true; }
  }
  fuota_sha256(_pf->flashPtr(_lay.slot_a), size, out);
  int slot = (_hash_size[0] == 0xFFFFFFFFu) ? 0 : 1;
  if (_hash_size[0] != 0xFFFFFFFFu && _hash_size[1] != 0xFFFFFFFFu) {  // evict older
    _hash_size[0] = _hash_size[1]; memcpy(_hash[0], _hash[1], 32); slot = 1;
  }
  _hash_size[slot] = size; memcpy(_hash[slot], out, 32);
  return true;
}

bool FuotaManager::imageIsOld(const FuotaManifestHdr* h) {
  uint8_t d[32];
  return ownHash(h->old_size, d) && memcmp(d, h->old_sha, 32) == 0;
}
bool FuotaManager::imageIsNew(const FuotaManifestHdr* h) {
  uint8_t d[32];
  return ownHash(h->new_size, d) && memcmp(d, h->new_sha, 32) == 0;
}

bool FuotaManager::validateManifest(const uint8_t* m, uint32_t mlen, char* why, bool relay) {
  const FuotaManifestHdr* h = (const FuotaManifestHdr*)m;
  if (mlen < sizeof(FuotaManifestHdr) + FUOTA_SIG_LEN || mlen > FUOTA_MANIFEST_MAX) { strcpy(why, "size"); return false; }
  if (h->magic != FUOTA_MANIFEST_MAGIC || h->version != 1 || h->page_size != FUOTA_PAGE_SIZE) { strcpy(why, "format"); return false; }
  if (h->num_pages > FUOTA_MAX_PAGES || h->num_pages != (h->patch_size + FUOTA_PAGE_SIZE - 1) / FUOTA_PAGE_SIZE) { strcpy(why, "pages"); return false; }
  if (mlen != sizeof(FuotaManifestHdr) + (uint32_t)h->num_pages * FUOTA_PAGE_HASH_LEN + FUOTA_SIG_LEN) { strcpy(why, "length"); return false; }
  if (!relay) {   // a relayed campaign is for another board: we carry the bytes but never install, so target/image size are not ours to check
    if (memcmp(h->target, _target, FUOTA_TARGET_LEN) != 0) { strcpy(why, "target"); return false; }
    if (h->new_size > _lay.slot_size || h->old_size > _lay.slot_size) { strcpy(why, "image too big"); return false; }
  }
  if (h->patch_size + FUOTA_PAGE_SIZE > _lay.store_size) { strcpy(why, "patch too big"); return false; }
  if (!_pf->verifySig(_pubkey, m + mlen - FUOTA_SIG_LEN, m, mlen - FUOTA_SIG_LEN)) { strcpy(why, "signature"); return false; }
  return true;
}

void FuotaManager::loadStore() {
  _store_valid = _complete = false;
  clearPages();
  const uint8_t* p0 = _pf->flashPtr(_lay.store);
  if (rd32(p0) != FUOTA_STORE_MAGIC) return;
  uint32_t mlen = rd32(p0 + 4);
  char why[24];
  if (mlen > FUOTA_MANIFEST_MAX || !validateManifest(p0 + 8, mlen, why, true)) {   // relay-tolerant: accept a foreign campaign too
    log("FUOTA: stored campaign invalid (%s)", mlen > FUOTA_MANIFEST_MAX ? "size" : why);
    return;
  }
  uint8_t d[32];
  fuota_sha256(p0 + 8, mlen, d);
  memcpy(_cid, d, 4);
  _mlen = mlen;
  _store_valid = true;
  _relay = !targetMatches((const FuotaManifestHdr*)(p0 + 8));   // foreign target -> carry only
  if (_depth == 0 && _relay) _depth = 1;                        // reboot lost the exact hop; assume >=1
  const FuotaManifestHdr* h = hdr();
  const uint8_t* ph = p0 + 8 + sizeof(FuotaManifestHdr);
  for (uint16_t p = 0; p < h->num_pages; p++) {
    fuota_sha256(storePatch() + (uint32_t)p * FUOTA_PAGE_SIZE, pageLen(h, p), d);
    if (memcmp(d, ph + p * FUOTA_PAGE_HASH_LEN, FUOTA_PAGE_HASH_LEN) == 0) setPageOk(p);
  }
  if (countPages() == h->num_pages) {
    fuota_sha256(storePatch(), h->patch_size, d);
    _complete = memcmp(d, h->patch_sha, 32) == 0;
  }
}

bool FuotaManager::writeStoreHeader(const uint8_t* m, uint32_t mlen) {
  // the page buffer is free while the manifest is being stored
  memset(_pagebuf, 0xFF, sizeof(_pagebuf));
  wr32(_pagebuf, FUOTA_STORE_MAGIC);
  wr32(_pagebuf + 4, mlen);
  memcpy(_pagebuf + 8, m, mlen);
  if (!_pf->flashWritePage(_lay.store, _pagebuf, FUOTA_PAGE_SIZE)) return false;
  return memcmp(_pf->flashPtr(_lay.store), _pagebuf, 8 + mlen) == 0;
}

void FuotaManager::eraseStore() {
  _pf->flashErasePage(_lay.store);   // invalidating the manifest page is enough
  _store_valid = _complete = false;
  _relay = false; _depth = 0; _relay_fwd_at = 0;
  clearPages();
  _auto_at = 0;
  memset(_jobs, 0, sizeof(_jobs));
}

int FuotaManager::countPages() const {
  int c = 0;
  for (unsigned i = 0; i < sizeof(_pages_ok) / 4; i++) c += popcount32(_pages_ok[i]);
  return c;
}

bool FuotaManager::isBanned(const uint8_t* cid) {
  uint32_t now = _pf->millis();
  for (int i = 0; i < 4; i++)
    if (_ban_until[i] && memcmp(_ban_cid[i], cid, 4) == 0 && !isDue(now, _ban_until[i])) return true;
  return false;
}
void FuotaManager::ban(const uint8_t* cid, uint32_t ms) {
  int slot = 0;
  for (int i = 0; i < 4; i++) if (_ban_until[i] == 0 || isDue(_pf->millis(), _ban_until[i])) { slot = i; break; }
  memcpy(_ban_cid[slot], cid, 4);
  _ban_until[slot] = _pf->millis() + ms;
  if (_ban_until[slot] == 0) _ban_until[slot] = 1;
}

void FuotaManager::abortFetch(const char* why, uint32_t ban_ms) {
  log("FUOTA: fetch aborted (%s)", why);
  if (ban_ms) ban(_state == FETCH_MANIFEST ? _fetch_cid : _cid, ban_ms);
  _state = _complete ? READY : IDLE;
}

// ------------------------------------------------------------------ lifecycle

void FuotaManager::begin() {
  FuotaCfg c;
  if (_pf->loadCfg(c) && c.magic == CFG_MAGIC) _cfg = c;
  _tokens_at = _pf->millis();
  _tokens_ms = 3000;
  _boot_ms = _pf->millis();
  uint8_t tcid[4], boots = 0;
  int ts = _pf->trialState(tcid, &boots);
  if (ts == FUOTA_TRIAL_ROLLED_BACK) {
    memcpy(_cfg.bad_cid, tcid, 4);
    _pf->saveCfg(_cfg);
    _pf->trialClear();
    _rolled_back = true;
    log("FUOTA: *** new firmware failed its trial, ROLLED BACK; campaign %02x%02x%02x%02x blocked ***",
        tcid[0], tcid[1], tcid[2], tcid[3]);
  } else if (ts == FUOTA_TRIAL_ACTIVE) {
    _trial = true; _trial_boots = boots;
    log("FUOTA: trial boot %u/%u - confirms after %u min with radio traffic", boots, FUOTA_TRIAL_BOOTS,
        (unsigned)(FUOTA_CONFIRM_MS / 60000));
  }
  loadStore();
  if (_store_valid && isBad(_cid)) {
    log("FUOTA: stored campaign is blocked (rolled back), deleting it");
    eraseStore();
  }
  if (_store_valid) {
    const FuotaManifestHdr* h = hdr();
    bool is_new = imageIsNew(h), is_old = imageIsOld(h);
    log("FUOTA: campaign %02x%02x%02x%02x b%u->b%u %s, pages %d/%d, image is %s",
        _cid[0], _cid[1], _cid[2], _cid[3], (unsigned)h->build_from, (unsigned)h->build_to,
        _complete ? "complete" : "partial", countPages(), h->num_pages,
        _relay ? "relayed (other board)" : (is_new ? "NEW" : (is_old ? "old" : "unrelated")));
    if (_relay) _relay_fwd_at = _pf->millis();
    if (_complete) {
      _state = READY;
      _next_offer = _pf->millis() + 60000 + _pf->random32() % 120000;
      if (is_old) scheduleAuto();
    }
  }
}

void FuotaManager::scheduleAuto() {
  _auto_at = 0;
  if (!_cfg.auto_apply) return;
  uint32_t mins = _cfg.auto_delay_min > FUOTA_AUTO_MAX_MIN ? FUOTA_AUTO_MAX_MIN : _cfg.auto_delay_min;
  uint32_t base = mins * 60000u;
  _auto_at = _pf->millis() + base + _pf->random32() % (base / 2 + 1);
  if (_auto_at == 0) _auto_at = 1;
  log("FUOTA: auto install in ~%u min", (unsigned)((_auto_at - _pf->millis()) / 60000));
}

void FuotaManager::trialLoop(uint32_t now) {
  uint32_t up = now - _boot_ms;
  if (up >= FUOTA_CONFIRM_MS && _pkts > 0) {
    _pf->trialConfirm();
    _trial = false;
    _next_offer = now + 10000 + _pf->random32() % 60000;
    log("FUOTA: new firmware confirmed (%u radio packets received)", (unsigned)_pkts);
  } else if (up >= FUOTA_TRIAL_DEADLINE_MS) {
    log("FUOTA: trial - no radio traffic for %u min, rebooting", (unsigned)(up / 60000));
    _pf->trialReboot();
  }
}

void FuotaManager::loop() {
  uint32_t now = _pf->millis();
  _pf->feedWatchdog();
  if (_trial) trialLoop(now);
  dirLoop(now);
  if (_state == APPLYING) { applyStep(); return; }
  if (_rollback_at && isDue(now, _rollback_at)) {
    _rollback_at = 0;
    char why[40];
    if (!doRollback(why)) log("FUOTA: rollback failed (%s)", why);
    return;
  }
  if (_load_active) {
    if ((uint32_t)(now - _load_at) < (uint32_t)FUOTA_LOAD_TIMEOUT_MS) return;
    log("FUOTA: USB load interrupted, dropped");   // cable pulled / tool stopped: go back to normal work
    _load_active = false;
    eraseStore();
  }
  fetchStep();
  processJobs();
  if (_complete && !_trial && _cfg.offer_interval_min && isDue(now, _next_offer)) {
    sendOffer();
    uint32_t iv = (uint32_t)_cfg.offer_interval_min * 60000u;
    _next_offer = now + iv - iv / 5 + _pf->random32() % (iv * 2 / 5 + 1);
  }
  if (_auto_at && isDue(now, _auto_at)) {
    _auto_at = 0;
    char why[40];
    if (!startApply(why)) log("FUOTA: auto install skipped (%s)", why);
  }
  // a carried (relayed) campaign we never managed to forward is dropped so our own update has room
  if (_relay && _store_valid && (uint32_t)(now - _relay_fwd_at) >= (uint32_t)FUOTA_RELAY_GC_MS) {
    log("FUOTA: relayed campaign not forwarded for 2 days, freeing store");
    ban(_cid, 24UL * 3600 * 1000);
    eraseStore();
    if (_state != FETCH_MANIFEST) _state = IDLE;
  }
}

bool FuotaManager::doRollback(char* why) {
  FuotaCfg old = _cfg;
  _cfg.auto_apply = 0;           // otherwise the node would install the same update again
  if (_store_valid && imageIsNew(hdr())) memcpy(_cfg.bad_cid, _cid, 4);
  _auto_at = 0;
  _pf->saveCfg(_cfg);
  if (_pf->rollback(why)) return true;
  _cfg = old;
  _pf->saveCfg(_cfg);
  return false;
}

bool FuotaManager::busy() const {
  if (_rollback_at || _dir || _dir_apply_at) return true;
  if (_state == APPLYING || _state == FETCH_MANIFEST || _state == FETCH_PAGES || _load_active) return true;
  for (int i = 0; i < MAX_JOBS; i++) if (_jobs[i].mask) return true;
  return false;
}

// ------------------------------------------------------------------ radio

bool FuotaManager::budgetAllows(int len) {
  uint32_t now = _pf->millis();
  uint32_t el = now - _tokens_at;
  _tokens_at = now;
  int32_t add = (int32_t)((uint64_t)el * _cfg.duty_permille / 1000);
  _tokens_ms += add;
  if (_tokens_ms > 10000) _tokens_ms = 10000;
  int32_t cost = (int32_t)_pf->airtimeMs(len + 2);
  if (_tokens_ms < cost) return false;
  _tokens_ms -= cost;
  return true;
}

bool FuotaManager::send(uint8_t type, const uint8_t* cid, const uint8_t* body, int body_len, uint32_t delay_ms) {
  uint8_t pkt[FUOTA_PKT_HDR + 176];
  if (body_len > 176) return false;
  pkt[0] = 'F'; pkt[1] = 'U'; pkt[2] = type; pkt[3] = (uint8_t)_pf->random32();
  memcpy(pkt + 4, cid, 4);
  memcpy(pkt + FUOTA_PKT_HDR, body, body_len);
  return _pf->sendRaw(pkt, FUOTA_PKT_HDR + body_len, delay_ms);
}

void FuotaManager::sendOffer() {
  if (!_complete) return;
  const FuotaManifestHdr* h = hdr();
  uint8_t b[25], t[32];
  if (!budgetAllows(FUOTA_PKT_HDR + 25)) return;
  wr32(b, h->build_to);
  wr32(b + 4, h->old_size);
  memcpy(b + 8, h->old_sha, 8);
  fuota_sha256(h->target, FUOTA_TARGET_LEN, t);   // the campaign's target (ours, or the one we relay)
  memcpy(b + 16, t, 4);
  wr16(b + 20, (uint16_t)_mlen);
  wr16(b + 22, h->num_pages);
  b[24] = _depth;                                 // relay hops from the seed
  send(FUOTA_T_OFFER, _cid, b, 25, _pf->random32() % 2000);
}

bool FuotaManager::onRawData(const uint8_t* d, int len) {
  if (len < FUOTA_PKT_HDR || d[0] != 'F' || d[1] != 'U') return false;
  const uint8_t* cid = d + 4;
  const uint8_t* b = d + FUOTA_PKT_HDR;
  int bl = len - FUOTA_PKT_HDR;
  if (_load_active) return true;
  switch (d[2]) {
    case FUOTA_T_OFFER: onOffer(cid, b, bl); break;
    case FUOTA_T_DONE:  onDone(cid, b, bl); break;
    case FUOTA_T_MREQ:  onMReq(cid, b, bl); break;
    case FUOTA_T_MDATA: onMData(cid, b, bl); break;
    case FUOTA_T_PREQ:  onPReq(cid, b, bl); break;
    case FUOTA_T_PDATA: onPData(cid, b, bl); break;
    case FUOTA_T_DQUERY: case FUOTA_T_DOFFER: case FUOTA_T_DMAN: case FUOTA_T_DPAGE: case FUOTA_T_DINSTALL:
      onDirected(d[2], d[3], cid, b, bl, false); break;
    default: break;
  }
  return true;
}

void FuotaManager::onOffer(const uint8_t* cid, const uint8_t* b, int len) {
  if (len < 24 || _state == APPLYING) return;
  uint32_t build_to = rd32(b), old_size = rd32(b + 4);
  uint16_t mlen = rd16(b + 20);
  uint8_t depth = (len >= 25) ? b[24] : 0;             // relay hops from the seed so far (older peers send 24 bytes -> 0)
  uint8_t t[32];
  fuota_sha256(_target, FUOTA_TARGET_LEN, t);
  bool for_us = (memcmp(t, b + 16, 4) == 0);
  if (!for_us && depth >= FUOTA_MAX_RELAY_HOPS) return;   // another board, already at the relay-hop limit (also safe if depth is garbage)
  if (for_us && build_to <= _own_build) return;         // no downgrade / same build (only matters for our own board)
  if (isBanned(cid) || isBad(cid)) return;
  uint32_t now = _pf->millis();
  if (_store_valid && memcmp(cid, _cid, 4) == 0) {     // the campaign we already hold or relay
    if (!_complete && _state == IDLE) {                // resume a paused download
      _state = FETCH_PAGES; _tries = 0; _chunk_mask = 0;
      for (_cur_page = 0; _cur_page < hdr()->num_pages && pageOk(_cur_page); _cur_page++) ;
      _next_req = now + 300 + _pf->random32() % 2500;
      log("FUOTA: resuming download");
    }
    return;
  }
  if (_state == FETCH_MANIFEST || _state == FETCH_PAGES) return;
  if (for_us) {
    if (_complete && !_relay && hdr()->build_to >= build_to) return;   // a relayed campaign has another board's build number
    uint8_t own[32];
    if (!ownHash(old_size, own) || memcmp(own, b + 8, 8) != 0) return;  // patch is not for our image
  } else {
    if (_store_valid) return;             // one campaign at a time: keep what we carry, don't grab another
  }
  if (mlen < sizeof(FuotaManifestHdr) + FUOTA_SIG_LEN || mlen > FUOTA_MANIFEST_MAX) return;
  memcpy(_fetch_cid, cid, 4);
  _fetch_mlen = mlen;
  _mparts = 0; _tries = 0;
  // only describes the campaign being fetched: _relay/_depth keep describing the stored one until it is replaced
  _dir = false;                         // szomszédtól töltünk, nem a telepítő programtól
  _fetch_relay = !for_us; _fetch_depth = (uint8_t)(depth + 1);
  _state = FETCH_MANIFEST;
  _next_req = now + 300 + _pf->random32() % 2500;
  log("FUOTA: %s %02x%02x%02x%02x for b%u, fetching manifest", _fetch_relay ? "relaying campaign" : "offer accepted",
      cid[0], cid[1], cid[2], cid[3], (unsigned)build_to);
}

void FuotaManager::onDone(const uint8_t* cid, const uint8_t* b, int len) {
  // a strictly deeper node reports it has the whole campaign -> we no longer need to carry it
  if (len < 1 || !_store_valid || !_relay || memcmp(cid, _cid, 4) != 0) return;
  if (b[0] <= _depth) return;
  log("FUOTA: relayed campaign %02x%02x%02x%02x taken over downstream, freeing store", cid[0], cid[1], cid[2], cid[3]);
  ban(_cid, 24UL * 3600 * 1000);     // done carrying this one; don't re-grab it from an upstream re-offer
  eraseStore();
  if (_state != FETCH_MANIFEST) _state = IDLE;   // a running manifest fetch is for another campaign
}

void FuotaManager::addJob(uint8_t type, uint16_t idx, uint32_t mask) {
  if (!mask) return;
  uint32_t now = _pf->millis();
  int free_slot = -1;
  for (int i = 0; i < MAX_JOBS; i++) {
    if (_jobs[i].mask && _jobs[i].type == type && _jobs[i].idx == idx) { _jobs[i].mask |= mask; return; }
    if (!_jobs[i].mask && free_slot < 0) free_slot = i;
  }
  if (free_slot < 0) return;
  _jobs[free_slot].type = type; _jobs[free_slot].idx = idx; _jobs[free_slot].mask = mask;
  _jobs[free_slot].due = now + 150 + _pf->random32() % 1200;
}

void FuotaManager::suppress(uint8_t type, const uint8_t* cid, uint16_t idx, uint8_t bit) {
  if (!_store_valid || memcmp(cid, _cid, 4) != 0 || bit >= 32) return;
  for (int i = 0; i < MAX_JOBS; i++)
    if (_jobs[i].mask && _jobs[i].type == type && _jobs[i].idx == idx) _jobs[i].mask &= ~(1u << bit);
}

void FuotaManager::processJobs() {
  if (!_store_valid || _trial) return;
  uint32_t now = _pf->millis();
  for (int i = 0; i < MAX_JOBS; i++) {
    ServeJob& j = _jobs[i];
    if (!j.mask || !isDue(now, j.due)) continue;
    int bit = 0;
    while (!(j.mask & (1u << bit))) bit++;
    uint8_t body[176];
    int bl;
    if (j.type == FUOTA_T_MDATA) {
      uint32_t off = (uint32_t)bit * FUOTA_MDATA_CHUNK;
      if (off >= _mlen) { j.mask = 0; continue; }
      uint32_t n = _mlen - off; if (n > FUOTA_MDATA_CHUNK) n = FUOTA_MDATA_CHUNK;
      wr16(body, (uint16_t)off); wr16(body + 2, (uint16_t)_mlen);
      memcpy(body + 4, _pf->flashPtr(_lay.store + 8 + off), n);
      bl = 4 + n;
    } else {
      const FuotaManifestHdr* h = hdr();
      uint32_t plen = pageLen(h, j.idx), off = (uint32_t)bit * FUOTA_CHUNK;
      if (j.idx >= h->num_pages || off >= plen || !pageOk(j.idx)) { j.mask = 0; continue; }
      uint32_t n = plen - off; if (n > FUOTA_CHUNK) n = FUOTA_CHUNK;
      wr16(body, j.idx); body[2] = (uint8_t)bit;
      memcpy(body + 3, storePatch() + (uint32_t)j.idx * FUOTA_PAGE_SIZE + off, n);
      bl = 3 + n;
    }
    if (!budgetAllows(FUOTA_PKT_HDR + bl)) { j.due = now + 1000; continue; }
    send(j.type, _cid, body, bl);
    if (_relay) _relay_fwd_at = now;          // we are actively forwarding -> reset the GC timer
    j.mask &= ~(1u << bit);
    j.due = now + _pf->airtimeMs(FUOTA_PKT_HDR + bl + 2) + 40 + _pf->random32() % 200;
    return;   // one packet per loop
  }
}

void FuotaManager::onMReq(const uint8_t* cid, const uint8_t* b, int len) {
  if (len < 2 || !_store_valid || memcmp(cid, _cid, 4) != 0) return;
  uint16_t off = rd16(b);
  uint32_t parts = (_mlen + FUOTA_MDATA_CHUNK - 1) / FUOTA_MDATA_CHUNK;
  uint32_t first = off / FUOTA_MDATA_CHUNK;
  if (first >= parts) return;
  uint32_t mask = ((parts >= 32) ? 0xFFFFFFFFu : ((1u << parts) - 1)) & ~((1u << first) - 1);
  addJob(FUOTA_T_MDATA, 0, mask);
}

void FuotaManager::onPReq(const uint8_t* cid, const uint8_t* b, int len) {
  if (len < 6 || !_store_valid || memcmp(cid, _cid, 4) != 0) return;
  uint16_t page = rd16(b);
  const FuotaManifestHdr* h = hdr();
  if (page >= h->num_pages || !pageOk(page)) return;
  addJob(FUOTA_T_PDATA, page, rd32(b + 2) & fullMask(pageLen(h, page)));
}

void FuotaManager::onMData(const uint8_t* cid, const uint8_t* b, int len) {
  if (len < 5) return;
  uint16_t off = rd16(b), total = rd16(b + 2);
  suppress(FUOTA_T_MDATA, cid, 0, off / FUOTA_MDATA_CHUNK);
  if (_state != FETCH_MANIFEST || memcmp(cid, _fetch_cid, 4) != 0) return;
  int n = len - 4;
  if (total != _fetch_mlen || off % FUOTA_MDATA_CHUNK || off + n > total || n > FUOTA_MDATA_CHUNK) return;
  if (n != FUOTA_MDATA_CHUNK && off + n != total) return;
  memcpy(_mbuf + off, b + 4, n);
  _mparts |= (1u << (off / FUOTA_MDATA_CHUNK));
  _tries = 0;
  _next_req = _pf->millis() + 2500 + 2 * _pf->airtimeMs(FUOTA_PKT_HDR + 4 + FUOTA_MDATA_CHUNK);
  uint32_t parts = (_fetch_mlen + FUOTA_MDATA_CHUNK - 1) / FUOTA_MDATA_CHUNK;
  if (_mparts != (1u << parts) - 1) return;
  manifestReady();
}

uint8_t FuotaManager::manifestReady() {
  uint8_t d[32];
  char why[24];
  fuota_sha256(_mbuf, _fetch_mlen, d);
  if (memcmp(d, _fetch_cid, 4) != 0) { abortFetch("manifest id", 3600000); return FUOTA_DC_BAD; }
  if (!validateManifest(_mbuf, _fetch_mlen, why, _fetch_relay)) { abortFetch(why, 3600000); return FUOTA_DC_BAD; }
  const FuotaManifestHdr* mh = (const FuotaManifestHdr*)_mbuf;
  if (!_fetch_relay) {   // a relayed campaign is for another board, so these checks are not ours to make
    if (mh->build_to <= _own_build) { abortFetch("old build", 3600000); return FUOTA_DC_OLD_BUILD; }
    if (!ownHash(mh->old_size, d) || memcmp(d, mh->old_sha, 32) != 0) { abortFetch("not for this image", 3600000); return FUOTA_DC_IMAGE; }
  }

  // accepted: replace whatever campaign we held before (eraseStore clears the relay flags)
  eraseStore();
  if (!writeStoreHeader(_mbuf, _fetch_mlen)) { abortFetch("flash write", 600000); return FUOTA_DC_BUSY; }
  memcpy(_cid, _fetch_cid, 4);
  _mlen = _fetch_mlen;
  _store_valid = true; _complete = false; clearPages();
  _relay = _fetch_relay; _depth = _fetch_depth; _relay_fwd_at = _pf->millis();
  _cur_page = 0; _chunk_mask = 0; _tries = 0;
  _state = FETCH_PAGES;
  _next_req = _pf->millis() + 200 + _pf->random32() % 1200;
  log("FUOTA: manifest OK, b%u -> b%u, %u pages", (unsigned)mh->build_from, (unsigned)mh->build_to, mh->num_pages);
  return FUOTA_DC_OK;
}

void FuotaManager::onPData(const uint8_t* cid, const uint8_t* b, int len) {
  if (len < 4) return;
  uint16_t page = rd16(b);
  uint8_t chunk = b[2];
  suppress(FUOTA_T_PDATA, cid, page, chunk);
  if (_state != FETCH_PAGES || memcmp(cid, _cid, 4) != 0 || page != _cur_page || chunk >= FUOTA_CHUNKS_PER_PAGE) return;
  const FuotaManifestHdr* h = hdr();
  uint32_t plen = pageLen(h, page), off = (uint32_t)chunk * FUOTA_CHUNK;
  int n = len - 3;
  uint32_t expect = plen - off > FUOTA_CHUNK ? FUOTA_CHUNK : plen - off;
  if (off >= plen || (uint32_t)n != expect) return;
  memcpy(_pagebuf + off, b + 3, n);
  _chunk_mask |= (1u << chunk);
  _tries = 0;
  _next_req = _pf->millis() + 2500 + 2 * _pf->airtimeMs(FUOTA_PKT_HDR + 3 + FUOTA_CHUNK);
  if ((_chunk_mask & fullMask(plen)) == fullMask(plen)) pageComplete();
}

void FuotaManager::pageComplete() {
  const FuotaManifestHdr* h = hdr();
  uint32_t plen = pageLen(h, _cur_page);
  const uint8_t* ph = _pf->flashPtr(_lay.store + 8 + sizeof(FuotaManifestHdr)) + _cur_page * FUOTA_PAGE_HASH_LEN;
  uint8_t d[32];
  fuota_sha256(_pagebuf, plen, d);
  _chunk_mask = 0;
  if (memcmp(d, ph, FUOTA_PAGE_HASH_LEN) != 0) { log("FUOTA: page %u hash mismatch, retry", _cur_page); return; }
  uint32_t addr = _lay.store + FUOTA_PAGE_SIZE * (1 + (uint32_t)_cur_page);
  if (!_pf->flashWritePage(addr, _pagebuf, plen) || memcmp(_pf->flashPtr(addr), _pagebuf, plen) != 0) {
    log("FUOTA: flash write failed page %u", _cur_page); return;
  }
  setPageOk(_cur_page);
  while (_cur_page < h->num_pages && pageOk(_cur_page)) _cur_page++;
  if (_cur_page >= h->num_pages) {
    for (_cur_page = 0; _cur_page < h->num_pages && pageOk(_cur_page); _cur_page++) ;
  }
  if (_cur_page >= h->num_pages) campaignComplete();
  else _next_req = _pf->millis() + 100 + _pf->random32() % 400;
}

void FuotaManager::campaignComplete() {
  const FuotaManifestHdr* h = hdr();
  uint8_t d[32];
  fuota_sha256(storePatch(), h->patch_size, d);
  if (memcmp(d, h->patch_sha, 32) != 0) {
    log("FUOTA: patch hash mismatch, campaign dropped");
    ban(_cid, 3600000);
    eraseStore();
    _state = IDLE;
    return;
  }
  _complete = true;
  _state = READY;
  _relay_fwd_at = _pf->millis();
  uint8_t db[1] = { _depth };
  send(FUOTA_T_DONE, _cid, db, 1);     // let an upstream relay free its store
  _next_offer = _pf->millis() + 20000 + _pf->random32() % 70000;
  log("FUOTA: campaign %02x%02x%02x%02x complete (b%u), %s", _cid[0], _cid[1], _cid[2], _cid[3],
      (unsigned)h->build_to, _relay ? "relaying to neighbours" : "now seeding");
  if (!_relay && imageIsOld(h)) scheduleAuto();
}

void FuotaManager::fetchStep() {
  if (dirActive()) return;              // a telepítő program küldi a darabokat, nem kérünk
  uint32_t now = _pf->millis();
  if (_state == FETCH_MANIFEST) {
    if (!isDue(now, _next_req)) return;
    if (_tries >= 8) { abortFetch("no manifest", 600000); return; }
    uint8_t b[2];
    uint16_t off = 0;
    while (_mparts & (1u << (off / FUOTA_MDATA_CHUNK))) off += FUOTA_MDATA_CHUNK;
    wr16(b, off);
    if (budgetAllows(FUOTA_PKT_HDR + 2)) { send(FUOTA_T_MREQ, _fetch_cid, b, 2); _tries++; }
    _next_req = now + 4000 + 6 * _pf->airtimeMs(FUOTA_PKT_HDR + 4 + FUOTA_MDATA_CHUNK) + _pf->random32() % 1500;
  } else if (_state == FETCH_PAGES) {
    if (!isDue(now, _next_req)) return;
    if (_tries >= 10) {
      log("FUOTA: no answer, download paused at page %u", _cur_page);
      _state = IDLE;   // resumes with the next offer
      return;
    }
    const FuotaManifestHdr* h = hdr();
    uint32_t missing = fullMask(pageLen(h, _cur_page)) & ~_chunk_mask;
    uint8_t b[6];
    wr16(b, _cur_page); wr32(b + 2, missing);
    if (budgetAllows(FUOTA_PKT_HDR + 6)) { send(FUOTA_T_PREQ, _cid, b, 6); _tries++; }
    int nmiss = popcount32(missing);
    _next_req = now + 3000 + nmiss * (_pf->airtimeMs(FUOTA_PKT_HDR + 3 + FUOTA_CHUNK + 2) + 300) + _pf->random32() % 1500;
  }
}

// ------------------------------------------------------------------ install

bool FuotaManager::startApply(char* why) {
  if (_state == APPLYING) { strcpy(why, "already running"); return false; }
  if (_rollback_at) { strcpy(why, "rolling back"); return false; }
  if (!_complete) { strcpy(why, "no complete campaign"); return false; }
  if (_relay) { strcpy(why, "relay only (campaign is for another board)"); return false; }
  if (_trial) { strcpy(why, "current firmware not confirmed yet"); return false; }
  if (isBad(_cid)) { strcpy(why, "campaign blocked (rolled back)"); return false; }
  const FuotaManifestHdr* h = hdr();
  if (imageIsNew(h)) { strcpy(why, "already on this build"); return false; }
  if (!imageIsOld(h)) { strcpy(why, "patch not for this image"); return false; }
  if (!_pf->canInstall(why)) return false;
  if (_lay.slot_b + h->new_size > _lay.store || _lay.slot_b < _lay.slot_a + _lay.slot_size) { strcpy(why, "layout"); return false; }
  fuota_patch_init(&_patch, _pf->flashPtr(_lay.slot_a), h->old_size, storePatch(), h->patch_size, h->new_size);
  _apply_pos = 0;
  _auto_at = 0;
  _state = APPLYING;
  log("FUOTA: installing b%u -> b%u", (unsigned)h->build_from, (unsigned)h->build_to);
  return true;
}

void FuotaManager::applyStep() {
  const FuotaManifestHdr* h = hdr();
  int32_t n = fuota_patch_run(&_patch, _pagebuf, FUOTA_PAGE_SIZE);
  if (n < 0) { log("FUOTA: patch error %d", _patch.error); _state = FAILED_APPLY; return; }
  if (n > 0) {
    if (!_pf->flashWritePage(_lay.slot_b + _apply_pos, _pagebuf, (uint32_t)n)) {
      log("FUOTA: slot B write failed"); _state = FAILED_APPLY; return;
    }
    _apply_pos += (uint32_t)n;
    if (_apply_pos < h->new_size) return;
  }
  if (_apply_pos != h->new_size) { log("FUOTA: size mismatch"); _state = FAILED_APPLY; return; }
  uint8_t d[32];
  fuota_sha256(_pf->flashPtr(_lay.slot_b), h->new_size, d);
  if (memcmp(d, h->new_sha, 32) != 0) { log("FUOTA: new image hash mismatch"); _state = FAILED_APPLY; return; }
  if (!_pf->trialBegin(_cid, h)) { log("FUOTA: could not write trial record"); _state = FAILED_APPLY; return; }
  log("FUOTA: new image verified, installing and rebooting (trial boot follows)");
  _pf->installAndReboot(_lay.slot_b, _lay.slot_a, h->new_size);
  _state = READY;   // only reached in the simulator
}

// ------------------------------------------------------------------ CLI / UI

static bool hexToBytes(const char* s, uint8_t* out, int max, int* n) {
  int i = 0;
  while (s[0] && s[1] && i < max) {
    char t[3] = { s[0], s[1], 0 };
    char* e;
    long v = strtol(t, &e, 16);
    if (*e) return false;
    out[i++] = (uint8_t)v; s += 2;
  }
  if (*s && *s != ' ' && *s != '\r' && *s != '\n') return false;
  *n = i;
  return true;
}

bool FuotaManager::handleCommand(const char* cmd, char* reply, bool from_serial) {
  if (strncmp(cmd, "fuota", 5) != 0) return false;
  const char* a = cmd + 5;
  while (*a == ' ') a++;
  reply[0] = 0;

  if (*a == 0 || strcmp(a, "status") == 0) {
    if (!_store_valid) {
      sprintf(reply, "FUOTA b%u %s, no campaign, auto=%s", (unsigned)_own_build, _target, _cfg.auto_apply ? "on" : "off");
    } else {
      const FuotaManifestHdr* h = hdr();
      static const char* names[] = { "idle", "manifest", "download", "ready", "installing", "install-failed" };
      sprintf(reply, "FUOTA b%u %s %02x%02x%02x%02x b%u->b%u pg %d/%d %s",
              (unsigned)_own_build, names[_state], _cid[0], _cid[1], _cid[2], _cid[3],
              (unsigned)h->build_from, (unsigned)h->build_to, countPages(), h->num_pages,
              _relay ? "relaying" : (imageIsNew(h) ? "seed(new)" : (imageIsOld(h) ? "old-image" : "other-image")));
      if (!_complete) {
        int have, need, pct = progress(&have, &need);
        sprintf(reply + strlen(reply), " %d%%", pct);
        if (need) sprintf(reply + strlen(reply), " (%d/%d)", have, need);
      }
    }
    if (_trial) sprintf(reply + strlen(reply), " TRIAL %u/%u", _trial_boots, FUOTA_TRIAL_BOOTS);
    else if (_rolled_back) strcat(reply, " ROLLED-BACK");
  } else if (strcmp(a, "apply") == 0) {
    char why[40];
    if (startApply(why)) strcpy(reply, "OK - installing, node reboots when done");
    else sprintf(reply, "Err - %s", why);
  } else if (strncmp(a, "auto", 4) == 0) {
    const char* v = a + 4; while (*v == ' ') v++;
    bool new_delay = false;
    if (strcmp(v, "on") == 0) _cfg.auto_apply = 1;
    else if (strcmp(v, "off") == 0) { _cfg.auto_apply = 0; _auto_at = 0; _dir_apply_at = 0; }
    else if (*v >= '0' && *v <= '9') {
      char* e;
      unsigned long m = strtoul(v, &e, 10);
      if (*e || m > FUOTA_AUTO_MAX_MIN) { sprintf(reply, "Err - delay in minutes 0..%u", (unsigned)FUOTA_AUTO_MAX_MIN); return true; }
      _cfg.auto_apply = 1; _cfg.auto_delay_min = (uint16_t)m; new_delay = true;
    } else if (*v) { strcpy(reply, "Err - fuota auto on|off|<min>"); return true; }
    if (*v) _pf->saveCfg(_cfg);
    // an update that is already downloaded follows the new setting too ("on" does not restart a running countdown)
    if (*v && _cfg.auto_apply && (new_delay || !_auto_at) && _state == READY && _complete && !_relay && !_trial
        && !isBad(_cid) && imageIsOld(hdr())) scheduleAuto();
    sprintf(reply, "OK - auto install %s, delay %u min", _cfg.auto_apply ? "on" : "off", _cfg.auto_delay_min);
    if (_auto_at) {
      int32_t left = (int32_t)(_auto_at - _pf->millis());
      sprintf(reply + strlen(reply), ", b%u in ~%u min", (unsigned)hdr()->build_to, left > 0 ? (unsigned)((left + 59999) / 60000) : 0u);
    }
  } else if (strncmp(a, "offer", 5) == 0) {
    const char* v = a + 5; while (*v == ' ') v++;
    if (strcmp(v, "now") == 0) {
      if (!_complete) { strcpy(reply, "Err - no complete campaign"); return true; }
      _next_offer = _pf->millis();
      if (!_cfg.offer_interval_min) { sendOffer(); }
      strcpy(reply, "OK - offering");
      return true;
    }
    if (strcmp(v, "off") == 0) _cfg.offer_interval_min = 0;
    else if (*v >= '0' && *v <= '9') _cfg.offer_interval_min = (uint16_t)atoi(v);
    _pf->saveCfg(_cfg);
    sprintf(reply, "OK - offer every %u min", _cfg.offer_interval_min);
  } else if (strncmp(a, "duty ", 5) == 0) {
    int v = atoi(a + 5);
    if (v < 1 || v > 100) { strcpy(reply, "Err - duty in permille 1..100"); return true; }
    _cfg.duty_permille = (uint16_t)v;
    _pf->saveCfg(_cfg);
    sprintf(reply, "OK - duty %d permille", v);
  } else if (strcmp(a, "confirm") == 0) {
    if (!_trial) { strcpy(reply, "Err - no trial running"); return true; }
    _pf->trialConfirm();
    _trial = false;
    strcpy(reply, "OK - firmware confirmed");
  } else if (strcmp(a, "rollback") == 0) {
    char why[40];
    if (_state == APPLYING) { strcpy(reply, "Err - installing"); return true; }
    if (!from_serial) {          // over the mesh: the reply must leave the node before the reboot
      if (!_pf->canRollback(why)) { sprintf(reply, "Err - %s", why); return true; }
      _rollback_at = _pf->millis() + FUOTA_ROLLBACK_DELAY_MS;
      if (_rollback_at == 0) _rollback_at = 1;
      sprintf(reply, "OK - rolling back in %u s, node reboots", (unsigned)(FUOTA_ROLLBACK_DELAY_MS / 1000));
    } else if (doRollback(why)) strcpy(reply, "OK - rolling back");
    else sprintf(reply, "Err - %s", why);
  } else if (strcmp(a, "cancel") == 0) {
    if (_state == APPLYING) { strcpy(reply, "Err - installing"); return true; }
    _load_active = false; _dir = false; _dir_apply_at = 0;
    bool was_relay = _store_valid && _relay;
    if (was_relay) ban(_cid, 24UL * 3600 * 1000);   // dropped on purpose -> don't re-fetch it from an upstream offer
    eraseStore();
    _state = IDLE;
    strcpy(reply, was_relay ? "OK - relayed campaign dropped (not re-fetched for a while)" : "OK - campaign deleted");
  } else if (strncmp(a, "hash ", 5) == 0) {
    uint8_t d[32];
    if (!ownHash((uint32_t)strtoul(a + 5, NULL, 0), d)) { strcpy(reply, "Err - size"); return true; }
    char* p = reply;
    for (int i = 0; i < 32; i++) p += sprintf(p, "%02x", d[i]);
  } else if (strcmp(a, "pubkey") == 0) {
    char* p = reply + sprintf(reply, "pubkey ");
    for (int i = 0; i < 32; i++) p += sprintf(p, "%02x", _pubkey[i]);
  } else if (!from_serial) {
    strcpy(reply, "Err - command only on USB serial");
  } else if (strncmp(a, "load begin ", 11) == 0) {
    uint32_t sz = (uint32_t)strtoul(a + 11, NULL, 0);
    if (_state == APPLYING) { strcpy(reply, "Err - installing"); return true; }
    if (sz < FUOTA_PAGE_SIZE || sz > _lay.store_size) { strcpy(reply, "Err - size"); return true; }
    eraseStore();
    _state = IDLE;
    _dir = false; _dir_apply_at = 0;
    _load_active = true; _load_size = sz; _load_pos = 0; _load_at = _pf->millis();
    memset(_pagebuf, 0xFF, sizeof(_pagebuf));
    strcpy(reply, "OK");
  } else if (strncmp(a, "w ", 2) == 0) {
    if (!_load_active) { strcpy(reply, "Err - no load"); return true; }
    _load_at = _pf->millis();
    char* e;
    uint32_t off = (uint32_t)strtoul(a + 2, &e, 16);
    while (*e == ' ') e++;
    uint8_t buf[80]; int n;
    if (off != _load_pos || !hexToBytes(e, buf, sizeof(buf), &n) || n == 0 || off + n > _load_size) {
      sprintf(reply, "Err - expected offset %X", (unsigned)_load_pos); return true;
    }
    for (int i = 0; i < n; i++) {
      _pagebuf[_load_pos % FUOTA_PAGE_SIZE] = buf[i];
      _load_pos++;
      if (_load_pos % FUOTA_PAGE_SIZE == 0 || _load_pos == _load_size) {
        uint32_t page_start = (_load_pos - 1) / FUOTA_PAGE_SIZE * FUOTA_PAGE_SIZE;
        if (!_pf->flashWritePage(_lay.store + page_start, _pagebuf, _load_pos - page_start)) {
          _load_active = false; strcpy(reply, "Err - flash"); return true;
        }
        memset(_pagebuf, 0xFF, sizeof(_pagebuf));
      }
    }
    strcpy(reply, "OK");
  } else if (strcmp(a, "load end") == 0) {
    if (!_load_active) { strcpy(reply, "Err - no load"); return true; }
    _load_active = false;
    if (_load_pos != _load_size) { eraseStore(); strcpy(reply, "Err - incomplete"); return true; }
    loadStore();
    if (!_store_valid) { eraseStore(); strcpy(reply, "Err - campaign rejected (key/target?)"); return true; }
    if (!_complete) { eraseStore(); strcpy(reply, "Err - patch data corrupt"); return true; }
    _depth = 0;                                   // loaded here = seed (0 relay hops)
    if (_relay) _relay_fwd_at = _pf->millis();
    const FuotaManifestHdr* h = hdr();
    bool is_new = imageIsNew(h), is_old = imageIsOld(h);
    _state = READY;
    _next_offer = _pf->millis() + 5000;
    if (!_relay && is_old) scheduleAuto();
    sprintf(reply, "OK - campaign b%u->b%u loaded, this node %s",
            (unsigned)h->build_from, (unsigned)h->build_to,
            _relay ? "relays it (other board), will not install" :
                     (is_new ? "runs the NEW image" : (is_old ? "runs the OLD image" : "image UNRELATED")));
  } else {
    strcpy(reply, "Err - fuota [status|apply|auto on/off/<min>|offer now/off/<min>|duty <permille>|cancel|confirm|rollback|hash|pubkey]");
  }
  return true;
}

// a letöltés állása: százalék, és a most töltött lap megérkezett / összes darabja
int FuotaManager::progress(int* have, int* need) const {
  const FuotaManifestHdr* h = hdr();
  uint32_t total = 0, done = 0;
  *have = *need = 0;
  for (int p = 0; p < h->num_pages; p++) {
    uint32_t n = (pageLen(h, p) + FUOTA_CHUNK - 1) / FUOTA_CHUNK;
    total += n;
    if (pageOk(p)) done += n;
    else if (_state == FETCH_PAGES && p == _cur_page) { *have = popcount32(_chunk_mask); *need = n; done += *have; }
  }
  return total ? (int)(done * 100 / total) : 0;
}

const char* FuotaManager::uiStatus() {
  int have, need, pct;
  if (_trial && _state != APPLYING) {
    snprintf(_ui, sizeof(_ui), "FUOTA: trial %u/%u", _trial_boots, FUOTA_TRIAL_BOOTS);
    return _ui;
  }
  if (_rolled_back && (_state == IDLE || _state == READY)) {
    snprintf(_ui, sizeof(_ui), "FUOTA: rolled back");
    return _ui;
  }
  switch (_state) {
    case FETCH_MANIFEST: snprintf(_ui, sizeof(_ui), "FUOTA: manifest"); break;
    case FETCH_PAGES: pct = progress(&have, &need); snprintf(_ui, sizeof(_ui), "%d%% dl %d/%d %d/%d", pct, countPages(), hdr()->num_pages, have, need); break;
    case APPLYING: snprintf(_ui, sizeof(_ui), "FUOTA: install %u%%",
                            (unsigned)(_apply_pos * 100ull / (hdr()->new_size ? hdr()->new_size : 1))); break;
    case FAILED_APPLY: snprintf(_ui, sizeof(_ui), "FUOTA: install ERR"); break;
    case READY: {
      const FuotaManifestHdr* h = hdr();
      if (imageIsNew(h)) snprintf(_ui, sizeof(_ui), "FUOTA: seed b%u", (unsigned)h->build_to);
      else snprintf(_ui, sizeof(_ui), "FUOTA: ready b%u", (unsigned)h->build_to);
      break;
    }
    default:
      if (_store_valid && !_complete) snprintf(_ui, sizeof(_ui), "FUOTA: paused %d/%d", countPages(), hdr()->num_pages);
      else if (_own_build >= 113 && _own_build < 1000) snprintf(_ui, sizeof(_ui), "HellCore %u (b%u)", (unsigned)_own_build - 100, (unsigned)_own_build);
      else snprintf(_ui, sizeof(_ui), "FUOTA: b%u", (unsigned)_own_build);
  }
  return _ui;
}
