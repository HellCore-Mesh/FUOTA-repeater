// MeshCore FUOTA - firmware updates over LoRa (independent implementation).
//
// Platform independent: everything hardware specific goes through FuotaPlatform,
// so the same code runs in the host simulator (tools/tests) and on the nRF52840.
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include "FuotaFormat.h"
#include "fuota_patch.h"

struct FuotaLayout {
  uint32_t slot_a;       // running application (0x26000)
  uint32_t slot_b;       // new image is rebuilt here
  uint32_t slot_size;
  uint32_t store;        // manifest page + compressed patch
  uint32_t store_size;
};

struct FuotaCfg {
  uint32_t magic;
  uint8_t  auto_apply;          // 1 = install automatically after auto_delay_min (+ random spread)
  uint8_t  reserved;
  uint16_t auto_delay_min;
  uint16_t offer_interval_min;  // 0 = never offer on its own
  uint16_t duty_permille;       // airtime budget for FUOTA traffic (70 = 7 %)
  uint8_t  bad_cid[4];          // campaign that was rolled back - never install / spread it again
};

// trial boot: a freshly installed image must prove itself, otherwise the old one comes back
#ifndef FUOTA_TRIAL_BOOTS
  #define FUOTA_TRIAL_BOOTS     3                    // boots without confirmation before rollback
#endif
#ifndef FUOTA_CONFIRM_MS
  #define FUOTA_CONFIRM_MS      (10UL * 60 * 1000)   // must run this long AND receive a radio packet
#endif
#ifndef FUOTA_TRIAL_DEADLINE_MS
  #define FUOTA_TRIAL_DEADLINE_MS (90UL * 60 * 1000) // no packet by then -> reboot (counts as a failed boot)
#endif
enum { FUOTA_TRIAL_NONE = 0, FUOTA_TRIAL_ACTIVE = 1, FUOTA_TRIAL_ROLLED_BACK = 2, FUOTA_TRIAL_CONFIRMED = 3 };

#ifndef FUOTA_ROLLBACK_DELAY_MS
  #define FUOTA_ROLLBACK_DELAY_MS 10000                // remote rollback: time for the CLI reply to go out first
#endif

// A relay node keeps a foreign campaign until a deeper node confirms it (FUOTA_T_DONE) or, if it
// never manages to forward it, this long without serving a single data packet.
#ifndef FUOTA_RELAY_GC_MS
  #define FUOTA_RELAY_GC_MS (2UL * 24 * 3600 * 1000)   // 2 days
#endif
#ifndef FUOTA_LOAD_TIMEOUT_MS
  #define FUOTA_LOAD_TIMEOUT_MS (2UL * 60 * 1000)      // USB load without a new line for this long -> dropped
#endif
#ifndef FUOTA_AUTO_MAX_MIN
  #define FUOTA_AUTO_MAX_MIN 10080u                    // longest "fuota auto <min>": 7 days
#endif

class FuotaPlatform {
public:
  virtual uint32_t millis() = 0;
  virtual uint32_t random32() = 0;
  virtual bool sendRaw(const uint8_t* data, int len, uint32_t delay_ms) = 0;
  // irányított csomag útvonalon (path_len MeshCore-kódolással: felső 2 bit = hash méret - 1, alsó 6 = darabszám)
  virtual bool sendRawPath(const uint8_t* data, int len, const uint8_t* path, uint8_t path_len, uint32_t delay_ms) { return false; }
  virtual uint32_t airtimeMs(int len) = 0;
  virtual bool verifySig(const uint8_t* pub, const uint8_t* sig, const uint8_t* msg, int msg_len) = 0;
  virtual const uint8_t* flashPtr(uint32_t addr) = 0;
  // addr page aligned, len <= 4096; the page is erased first, unused rest becomes 0xFF
  virtual bool flashWritePage(uint32_t addr, const uint8_t* data, uint32_t len) = 0;
  virtual bool flashErasePage(uint32_t addr) = 0;
  // copies len bytes src->dst (slot B -> slot A) and reboots. Must not return on hardware.
  virtual void installAndReboot(uint32_t src, uint32_t dst, uint32_t len) = 0;
  // last check before installing (e.g. bootloader would reject the copied image)
  virtual bool canInstall(char* why) { return true; }
  // manual switch back to the previous firmware (the old image is kept in the other slot)
  // canRollback: ugyanaz az ellenőrzés visszaállítás nélkül (távoli parancsnál előbb a válasz megy ki)
  virtual bool canRollback(char* why) { strcpy(why, "not supported on this platform"); return false; }
  virtual bool rollback(char* why) { strcpy(why, "not supported on this platform"); return false; }
  // trial boot record (see FUOTA_TRIAL_*); written right before installAndReboot
  virtual int  trialState(uint8_t* cid, uint8_t* boots) { return FUOTA_TRIAL_NONE; }
  virtual bool trialBegin(const uint8_t* cid, const FuotaManifestHdr* h) { return true; }
  virtual void trialConfirm() { }
  virtual void trialClear() { }
  virtual void trialReboot() { }
  virtual void feedWatchdog() { }
  virtual bool loadCfg(FuotaCfg& cfg) { return false; }
  virtual bool saveCfg(const FuotaCfg& cfg) { return false; }
  virtual void log(const char* msg) { }
  virtual ~FuotaPlatform() { }
};

class FuotaManager {
public:
  enum State : uint8_t { IDLE, FETCH_MANIFEST, FETCH_PAGES, READY, APPLYING, FAILED_APPLY };

  FuotaManager(FuotaPlatform& pf, const FuotaLayout& layout, const char* target,
               uint32_t own_build, const uint8_t* pubkey32);

  void begin();
  void loop();
  // returns true if the raw packet was a FUOTA packet
  bool onRawData(const uint8_t* data, int len);
  // elárasztva érkezett csomag (a GRP_DATA burkolat nélkül) és az útvonal, amelyen idáig jött
  void onFloodData(const uint8_t* data, int len, const uint8_t* path, uint8_t path_len);
  // a repeater nyilvános kulcsa (az első 6 bájt azonosítja az irányított csomagokban)
  void setNodeId(const uint8_t* pubkey) { memcpy(_id, pubkey, 6); }
  // CLI: "fuota ..." commands. from_serial=false for remote admin.
  bool handleCommand(const char* cmd, char* reply, bool from_serial);
  const char* uiStatus();

  // for tests / diagnostics
  State state() const { return _state; }
  bool hasCompleteCampaign() const { return _complete; }
  // true while FUOTA has timed work to do (keeps the node from deep sleep)
  bool busy() const;
  // call for every received radio packet (proves the radio works during a trial boot)
  void notePacket() { _pkts++; }
  bool inTrial() const { return _trial; }
  uint32_t campaignBuildTo() const { return _store_valid ? hdr()->build_to : 0; }
  void setCfg(const FuotaCfg& c) { _cfg = c; }
  const FuotaCfg& cfg() const { return _cfg; }
  bool startApply(char* why);

private:
  bool doRollback(char* why);
  struct ServeJob { uint8_t type; uint16_t idx; uint32_t mask; uint32_t due; };
  enum { MAX_JOBS = 4 };

  FuotaPlatform* _pf;
  FuotaLayout _lay;
  char _target[FUOTA_TARGET_LEN];
  uint32_t _own_build;
  const uint8_t* _pubkey;
  FuotaCfg _cfg;

  State _state;
  // store
  bool _store_valid, _complete;
  bool _relay;              // the stored campaign is for another board: carry & forward, never install
  uint8_t _depth;          // relay hops from the seed to this node (0 = seed / USB-loaded)
  uint32_t _relay_fwd_at;  // last time we served a data packet for a relayed campaign (GC timer)
  bool _fetch_relay;        // same two, for the campaign whose manifest is being fetched
  uint8_t _fetch_depth;
  uint8_t _cid[4];
  uint32_t _pages_ok[(FUOTA_MAX_PAGES + 31) / 32];
  uint32_t _mlen;
  // fetch
  uint8_t _fetch_cid[4];
  uint8_t _mbuf[FUOTA_MANIFEST_MAX];
  uint16_t _fetch_mlen;
  uint16_t _mparts;           // bitmask of received manifest parts
  uint16_t _cur_page;
  uint32_t _chunk_mask;       // received chunks of _cur_page
  uint8_t _pagebuf[FUOTA_PAGE_SIZE];
  uint32_t _next_req, _last_progress;
  uint8_t _tries;
  // ban list (failed campaigns)
  uint8_t _ban_cid[4][4];
  uint32_t _ban_until[4];
  // own image hash cache
  uint32_t _hash_size[2];
  uint8_t _hash[2][32];
  // serving
  ServeJob _jobs[MAX_JOBS];
  int32_t _tokens_ms;
  uint32_t _tokens_at;
  uint32_t _next_offer;
  uint32_t _auto_at;
  uint32_t _rollback_at;    // távoli "fuota rollback": a válasz elküldése után (0 = nincs)
  // USB load of a campaign
  bool _load_active;
  uint32_t _load_size, _load_pos, _load_at;   // _load_at: last line received
  // applying
  fuota_patch_t _patch;
  uint32_t _apply_pos;
  char _ui[24];
  // trial boot
  bool _trial, _rolled_back;
  uint8_t _trial_boots;
  uint32_t _pkts, _boot_ms;
  bool isBad(const uint8_t* cid) const { return memcmp(cid, _cfg.bad_cid, 4) == 0; }
  void trialLoop(uint32_t now);

  const FuotaManifestHdr* hdr() const;
  const uint8_t* storePatch() const;
  uint32_t pageLen(const FuotaManifestHdr* h, uint16_t p) const;
  bool ownHash(uint32_t size, uint8_t out[32]);
  bool imageIsOld(const FuotaManifestHdr* h);
  bool imageIsNew(const FuotaManifestHdr* h);
  bool validateManifest(const uint8_t* m, uint32_t mlen, char* why, bool relay = false);
  bool targetMatches(const FuotaManifestHdr* h) const { return memcmp(h->target, _target, FUOTA_TARGET_LEN) == 0; }
  void loadStore();
  bool writeStoreHeader(const uint8_t* m, uint32_t mlen);
  void eraseStore();
  bool pageOk(uint16_t p) const { return (_pages_ok[p >> 5] >> (p & 31)) & 1; }
  void setPageOk(uint16_t p) { _pages_ok[p >> 5] |= (1u << (p & 31)); }
  void clearPages() { for (unsigned i = 0; i < sizeof(_pages_ok) / 4; i++) _pages_ok[i] = 0; }
  int countPages() const;
  int progress(int* have, int* need) const;   // százalék + az épp töltött lap darabjai
  bool isBanned(const uint8_t* cid);
  void ban(const uint8_t* cid, uint32_t ms);
  void abortFetch(const char* why, uint32_t ban_ms);

  bool budgetAllows(int len);
  bool send(uint8_t type, const uint8_t* cid, const uint8_t* body, int body_len, uint32_t delay_ms = 0);
  void sendOffer();
  void addJob(uint8_t type, uint16_t idx, uint32_t mask);
  void processJobs();
  void suppress(uint8_t type, const uint8_t* cid, uint16_t idx, uint8_t bit);

  void onOffer(const uint8_t* cid, const uint8_t* b, int len);
  void onDone(const uint8_t* cid, const uint8_t* b, int len);
  void onMReq(const uint8_t* cid, const uint8_t* b, int len);
  void onMData(const uint8_t* cid, const uint8_t* b, int len);
  void onPReq(const uint8_t* cid, const uint8_t* b, int len);
  void onPData(const uint8_t* cid, const uint8_t* b, int len);

  void fetchStep();
  void pageComplete();
  void campaignComplete();
  void applyStep();
  void scheduleAuto();
  void log(const char* fmt, ...);

  // irányított átvitel (FuotaDirect.cpp)
  uint8_t _id[6];
  bool _dir;                  // a futó letöltést a telepítő program vezérli (nem kérünk magunktól)
  uint32_t _dir_until;
  uint16_t _dir_sid;
  uint16_t _dm_off;           // manifest: ennyi bájt van meg
  uint8_t _rp[FUOTA_RP_MAX], _rp_len;
  uint32_t _dir_apply_at;
  uint8_t _dup[8][2]; uint8_t _dup_pos;   // utoljára elárasztva kapott csomagok (típus, nonce)
  void initDirect();
  bool dirActive() const { return _dir; }
  void dirLoop(uint32_t now);
  void onDirected(uint8_t type, uint8_t nonce, const uint8_t* cid, const uint8_t* b, int len, bool flood);
  bool setReturnPath(const uint8_t* p, int len);
  uint8_t dirOffer(const uint8_t* cid, const uint8_t* b);
  uint8_t dirManifest(const uint8_t* cid, const uint8_t* b, int len);
  uint8_t dirPage(const uint8_t* cid, const uint8_t* b, int len);
  uint8_t dirInstall(const uint8_t* cid);
  void dirAck(uint16_t sid, uint8_t type, uint8_t nonce, uint8_t code, uint32_t delay_ms);
  uint8_t manifestReady();    // a teljes manifest az _mbuf-ban van: ellenőrzés és a letöltés indítása
};
