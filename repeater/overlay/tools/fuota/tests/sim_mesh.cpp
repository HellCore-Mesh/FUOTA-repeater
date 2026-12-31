// Host simulation: several nodes running the real FuotaManager code, connected by a
// lossy simulated LoRa channel (zero-hop broadcast, collisions ignored, airtime modelled).
//
//   sim_mesh campaign.mcf old.bin new.bin [nodes] [loss_percent] [seed]
//
// Node 0 gets the campaign over the simulated USB CLI ("fuota load ..."), all nodes start
// with old.bin in slot A. Topology is a chain 0-1-2-...-n. Success = every node ends up
// running new.bin (slot A) and seeding the campaign.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>
#include <string>
#include "FuotaManager.h"
#include "fuota_sha256.h"
extern "C" {
#include "ed_25519.h"
}

static uint32_t g_now = 0;
static uint32_t g_rng = 12345;
static uint32_t rnd() { g_rng ^= g_rng << 13; g_rng ^= g_rng >> 17; g_rng ^= g_rng << 5; return g_rng; }

#if FUOTA_MAX_PAGES > 64   // ESP32-like layout (virtual addresses, big slots)
static const FuotaLayout LAYOUT = { 0x10000000, 0x20000000, 0x300000, 0x30000000, 0x81000 };
#else                      // nRF52840 layout
static const FuotaLayout LAYOUT = { 0x26000, 0x82000, 0x5C000, 0xDE000, 0xF000 };
#endif
static char TARGET[17] = "T096-RPT";   // taken from the campaign

struct Air { uint32_t at; int to; std::vector<uint8_t> data; };
static std::vector<Air> g_air;
static int g_nodes = 4, g_loss = 10;
static long g_tx_packets = 0, g_tx_airtime = 0;

struct SimNode;
static std::vector<SimNode*> g_all;

struct SimNode : public FuotaPlatform {
  int id;
  char tgt[17];                       // this node's board target (may differ from the campaign's)
  std::vector<uint8_t> ra, rb, rs;    // slot A, slot B, store
  FuotaCfg cfg; bool has_cfg = false;
  FuotaManager* mgr = nullptr;
  uint32_t build;
  uint8_t pub[32];
  int reboots = 0, rollbacks = 0;
  bool pending_reboot = false;
  bool radio_dead = false;          // "broken firmware" simulation
  // trial record (same logic as FuotaNRF52.cpp)
  struct { int state = 0; int boots = 0; uint8_t cid[4]; uint32_t pages = 0; } tr;
  std::vector<uint8_t> old_img_ref;  // to recognise the images in the test

  SimNode(int i, uint32_t b, const uint8_t* pk) : id(i), ra(LAYOUT.slot_size, 0xFF), rb(LAYOUT.slot_size, 0xFF),
      rs(LAYOUT.store_size, 0xFF), build(b) { memcpy(pub, pk, 32); strncpy(tgt, TARGET, 16); tgt[16] = 0; }
  uint8_t* at(uint32_t a, bool writable) {
    if (a >= LAYOUT.slot_a && a < LAYOUT.slot_a + LAYOUT.slot_size) { if (writable) { printf("WRITE TO SLOT A\n"); exit(1); } return &ra[a - LAYOUT.slot_a]; }
    if (a >= LAYOUT.slot_b && a < LAYOUT.slot_b + LAYOUT.slot_size) return &rb[a - LAYOUT.slot_b];
    if (a >= LAYOUT.store && a < LAYOUT.store + LAYOUT.store_size) return &rs[a - LAYOUT.store];
    printf("BAD ADDRESS %x\n", a); exit(1);
  }
  void boot() {
    delete mgr;
    mgr = new FuotaManager(*this, LAYOUT, tgt, build, pub);
    mgr->begin();
  }
  uint32_t millis() override { return g_now; }
  uint32_t random32() override { return rnd(); }
  uint32_t airtimeMs(int len) override { return 40 + len * 6; }   // ~SF8/BW62.5-ish
  bool sendRaw(const uint8_t* d, int len, uint32_t delay) override {
    uint32_t at = g_now + delay + airtimeMs(len);
    g_tx_packets++; g_tx_airtime += airtimeMs(len);
    for (int n : {id - 1, id + 1}) {
      if (n < 0 || n >= g_nodes) continue;
      if ((int)(rnd() % 100) < g_loss) continue;
      g_air.push_back({at, n, std::vector<uint8_t>(d, d + len)});
    }
    return true;
  }
  bool verifySig(const uint8_t* pk, const uint8_t* sig, const uint8_t* msg, int len) override {
    return ed25519_verify(sig, msg, len, pk) == 1;
  }
  const uint8_t* flashPtr(uint32_t a) override { return at(a, false); }
  bool flashWritePage(uint32_t a, const uint8_t* d, uint32_t len) override {
    if (a % 4096 || len > 4096) { printf("BAD WRITE %x\n", a); exit(1); }
    uint8_t* p = at(a, true); memset(p, 0xFF, 4096); memcpy(p, d, len); return true;
  }
  bool flashErasePage(uint32_t a) override { memset(at(a, true), 0xFF, 4096); return true; }
  void swapSlots(uint32_t pages) {
    for (uint32_t i = 0; i < pages * 4096 && i < ra.size(); i++) std::swap(ra[i], rb[i]);
  }
  void installAndReboot(uint32_t src, uint32_t dst, uint32_t len) override {
    swapSlots(tr.pages);              // nRF52: swap A<->B; ESP32 switches partitions - same result
    pending_reboot = true;
  }
  int trialState(uint8_t* cid, uint8_t* boots) override { memcpy(cid, tr.cid, 4); *boots = tr.boots; return tr.state; }
  bool trialBegin(const uint8_t* cid, const FuotaManifestHdr* h) override {
    tr.state = FUOTA_TRIAL_ACTIVE; tr.boots = 0; memcpy(tr.cid, cid, 4);
    uint32_t big = h->old_size > h->new_size ? h->old_size : h->new_size;
    tr.pages = (big + 4095) / 4096; return true;
  }
  void trialConfirm() override { tr.state = FUOTA_TRIAL_CONFIRMED; }
  void trialClear() override { if (tr.state == FUOTA_TRIAL_ROLLED_BACK) tr.state = FUOTA_TRIAL_NONE; }
  void trialReboot() override { pending_reboot = true; }
  bool canRollback(char* why) override {
    if (tr.state != FUOTA_TRIAL_CONFIRMED && tr.state != FUOTA_TRIAL_ACTIVE) { strcpy(why, "none"); return false; }
    return true;
  }
  bool rollback(char* why) override {
    if (!canRollback(why)) return false;
    tr.state = FUOTA_TRIAL_ROLLED_BACK; swapSlots(tr.pages); pending_reboot = true; return true;
  }
  void earlyBoot() {                  // fuota_early_boot()
    if (tr.state != FUOTA_TRIAL_ACTIVE) return;
    if (++tr.boots > FUOTA_TRIAL_BOOTS) {
      tr.state = FUOTA_TRIAL_ROLLED_BACK; swapSlots(tr.pages); rollbacks++;
      log("*** early boot: trial failed -> swapped back to the old image ***");
    }
  }
  bool loadCfg(FuotaCfg& c) override { if (has_cfg) c = cfg; return has_cfg; }
  bool saveCfg(const FuotaCfg& c) override { cfg = c; has_cfg = true; return true; }
  void log(const char* m) override { printf("[%7.1fs] node%d: %s\n", g_now / 1000.0, id, m); }
};

static std::vector<uint8_t> load(const char* fn) {
  FILE* f = fopen(fn, "rb"); if (!f) { perror(fn); exit(2); }
  std::vector<uint8_t> v; uint8_t b[4096]; size_t n;
  while ((n = fread(b, 1, sizeof b, f)) > 0) v.insert(v.end(), b, b + n);
  fclose(f); return v;
}

static std::string cli(SimNode* n, const std::string& c) {
  char cmd[200], reply[200];
  snprintf(cmd, sizeof cmd, "%s", c.c_str());
  n->mgr->handleCommand(cmd, reply, true);
  return reply;
}

int main(int argc, char** argv) {
  if (argc < 4) { fprintf(stderr, "usage\n"); return 2; }
  auto mcf = load(argv[1]); auto oldb = load(argv[2]); auto newb = load(argv[3]);
  if (argc > 4) g_nodes = atoi(argv[4]);
  if (argc > 5) g_loss = atoi(argv[5]);
  if (argc > 6) g_rng = (uint32_t)atoi(argv[6]);
  int tamper = argc > 7 ? atoi(argv[7]) : 0;
  bool bad = argc > 8 && strcmp(argv[8], "bad") == 0;   // new firmware has a dead radio

  // public key = derive from manifest signature check: read fuota_pubkey.h-style hex from env
  const char* pkhex = getenv("FUOTA_PUBKEY_HEX");
  if (!pkhex || strlen(pkhex) != 64) { fprintf(stderr, "set FUOTA_PUBKEY_HEX\n"); return 2; }
  uint8_t pk[32];
  for (int i = 0; i < 32; i++) { char t[3] = { pkhex[2*i], pkhex[2*i+1], 0 }; pk[i] = (uint8_t)strtol(t, 0, 16); }

  // build numbers from the manifest
  FuotaManifestHdr h; memcpy(&h, &mcf[8], sizeof h);
  memcpy(TARGET, h.target, 16); TARGET[16] = 0;

  // Relay scenario: FUOTA_NODE_TARGETS="T096-RPT,T114-RPT,HV4-RPT,T096-RPT" gives each node its own
  // board. Nodes whose target != the campaign's target only carry (relay) it; they never install.
  std::vector<std::string> ntl;
  if (const char* nt = getenv("FUOTA_NODE_TARGETS")) {
    std::string s = nt; size_t p = 0, q;
    while ((q = s.find(',', p)) != std::string::npos) { ntl.push_back(s.substr(p, q - p)); p = q + 1; }
    ntl.push_back(s.substr(p));
    g_nodes = (int)ntl.size();
  }
  bool relay_mode = !ntl.empty();

  for (int i = 0; i < g_nodes; i++) {
    SimNode* n = new SimNode(i, h.build_from, pk);
    if (i < (int)ntl.size()) { strncpy(n->tgt, ntl[i].c_str(), 16); n->tgt[16] = 0; }
    memcpy(n->ra.data(), oldb.data(), oldb.size());
    FuotaCfg c = { 0x46435546u, 1, 0, 1, 10, 100 };  // auto 1 min, offer every 10 min, 10 % duty (bench)
    n->saveCfg(c);
    n->boot();
    g_all.push_back(n);
  }
  if (tamper == 1) mcf[8 + 40] ^= 1;               // corrupt manifest -> must be rejected
  if (tamper == 2) mcf[4096 + 100] ^= 1;           // corrupt patch -> must be rejected

  SimNode* s = g_all[0];
  auto check = [](bool ok, const char* what) { printf("%s: %s\n", ok ? "ok" : "FAIL", what); return ok; };
  auto run = [&](uint32_t sec) { for (uint32_t i = 0; i < sec * 100; i++) { g_now += 10; s->mgr->loop(); } };
  auto w32 = [](uint8_t* q, uint32_t v) { for (int i = 0; i < 4; i++) q[i] = v >> (8 * i); };
  // an offer for this node's own board and image
  auto offerOwn = [&](uint32_t build_to) {
    uint8_t p[8 + 25] = { 'F', 'U', FUOTA_T_OFFER, 0, 1, 2, 3, 4 }, d[32];
    w32(p + 8, build_to); w32(p + 12, (uint32_t)oldb.size());
    fuota_sha256(oldb.data(), oldb.size(), d); memcpy(p + 16, d, 8);
    char t16[16] = { 0 }; memcpy(t16, s->tgt, strnlen(s->tgt, 16));
    fuota_sha256((const uint8_t*)t16, 16, d); memcpy(p + 24, d, 4);
    uint32_t ml = sizeof(FuotaManifestHdr) + 8 + FUOTA_SIG_LEN; p[28] = ml; p[29] = ml >> 8; p[30] = 1;
    s->mgr->onRawData(p, sizeof p);
  };
  // interrupted USB load: the node must return to normal work by itself
  if (getenv("FUOTA_TEST_LOAD_ABORT")) {
    bool ok = true;
    std::string part = "fuota w 0 ";
    for (int i = 0; i < 64; i++) { char t[3]; snprintf(t, 3, "%02x", mcf[i]); part += t; }
    cli(s, "fuota load begin " + std::to_string(mcf.size()));
    ok &= check(cli(s, part) == "OK", "load started");
    run(60); offerOwn(h.build_to);
    ok &= check(s->mgr->state() == FuotaManager::IDLE, "offers ignored while loading");
    run(90); offerOwn(h.build_to);
    ok &= check(s->mgr->state() == FuotaManager::FETCH_MANIFEST, "offer accepted after the load timed out");
    ok &= check(cli(s, "fuota w 40 00") == "Err - no load", "late line refused");
    run(600);
    cli(s, "fuota load begin " + std::to_string(mcf.size())); cli(s, part);
    cli(s, "fuota cancel"); offerOwn(h.build_to + 5);
    ok &= check(!s->mgr->busy() || s->mgr->state() == FuotaManager::FETCH_MANIFEST, "cancel ends the load");
    ok &= check(cli(s, "fuota w 40 00") == "Err - no load", "line refused after cancel");
    printf(ok ? "LOAD ABORT TEST PASS\n" : "LOAD ABORT TEST FAIL\n");
    return ok ? 0 : 1;
  }

  // USB load into node 0
  std::string r = cli(s, "fuota load begin " + std::to_string(mcf.size()));
  for (size_t off = 0; off < mcf.size(); off += 64) {
    char line[200]; int p = snprintf(line, sizeof line, "fuota w %X ", (unsigned)off);
    for (size_t i = off; i < off + 64 && i < mcf.size(); i++) p += snprintf(line + p, sizeof line - p, "%02x", mcf[i]);
    r = cli(s, line);
    if (r != "OK") { printf("load failed: %s\n", r.c_str()); return 1; }
  }
  r = cli(s, "fuota load end");
  printf("node0 load end -> %s\n", r.c_str());
  if (tamper) {
    bool rejected = r.rfind("Err", 0) == 0;
    printf("TAMPER TEST %d: %s\n", tamper, rejected ? "PASS (rejected)" : "FAIL (accepted)");
    return rejected ? 0 : 1;
  }

  // "fuota auto" must also act on the update that is already downloaded
  if (getenv("FUOTA_TEST_AUTO")) {
    bool ok = true;
    auto installing = [&]() { return s->mgr->state() == FuotaManager::APPLYING; };
    r = cli(s, "fuota auto 30"); printf("%s\n", r.c_str());
    run(29 * 60);
    ok &= check(!installing(), "longer delay applies to the stored update");
    r = cli(s, "fuota auto now");
    ok &= check(r.rfind("Err", 0) == 0 && !installing() && s->mgr->cfg().auto_delay_min == 30, "auto now is not a command");
    for (const char* c : { "fuota auto 99999", "fuota auto 5x", "fuota auto x" })
      ok &= check(cli(s, c).rfind("Err", 0) == 0 && s->mgr->cfg().auto_delay_min == 30, c);
    r = cli(s, "fuota auto off"); printf("%s\n", r.c_str());
    run(60 * 60);
    ok &= check(!installing(), "off: not installed");
    r = cli(s, "fuota auto"); 
    ok &= check(r == "OK - auto install off, delay 30 min", "query changes nothing");
    r = cli(s, "fuota auto on"); printf("%s\n", r.c_str());
    run(28 * 60);
    ok &= check(!installing(), "on: waits for the delay");
    cli(s, "fuota auto on");
    bool seen = false;
    for (int i = 0; i < 18 * 60 && !seen; i++) { run(1); seen = installing() || s->pending_reboot; }
    ok &= check(seen, "on: installed, a repeated 'on' does not restart the countdown");
    if (!seen) { printf("AUTO TEST FAIL\n"); return 1; }
    s->pending_reboot = false; s->tr.state = 0; s->swapSlots(s->tr.pages); s->boot();   // back to the old image
    cli(s, "fuota auto 300"); r = cli(s, "fuota auto 2"); printf("%s\n", r.c_str());
    seen = false;
    for (int i = 0; i < 4 * 60 && !seen; i++) { run(1); seen = installing() || s->pending_reboot; }
    ok &= check(seen, "shorter delay applies to the stored update");
    printf(ok ? "AUTO TEST PASS\n" : "AUTO TEST FAIL\n");
    return ok ? 0 : 1;
  }

  // A node relaying another board's campaign must take its own update even if its build number is not higher
  if (getenv("FUOTA_TEST_RELAY_OWN")) {
    bool ok = check(cli(s, "fuota status").find("relaying") != std::string::npos, "relaying a foreign campaign");
    offerOwn(h.build_to);
    ok &= check(s->mgr->state() == FuotaManager::FETCH_MANIFEST, "own update with the same build number accepted");
    printf(ok ? "RELAY OWN TEST PASS\n" : "RELAY OWN TEST FAIL\n");
    return ok ? 0 : 1;
  }

  // A node that carries a foreign campaign is offered its own update, but the manifest never arrives.
  // It must still know that the stored campaign is foreign, and free it on DONE from downstream.
  if (getenv("FUOTA_TEST_RELAY_ABORT")) {
    uint8_t d[32];
    std::string before = cli(s, "fuota status");
    offerOwn(h.build_to + 1);
    bool fetching = cli(s, "fuota status").find(" manifest ") != std::string::npos;
    for (int i = 0; i < 60000; i++) { g_now += 10; s->mgr->loop(); }        // 10 min without an answer
    std::string after = cli(s, "fuota status"), ap = cli(s, "fuota apply");
    uint8_t dn[9] = { 'F', 'U', FUOTA_T_DONE, 0, 0, 0, 0, 0, 5 };
    fuota_sha256(&mcf[8], *(uint32_t*)&mcf[4], d); memcpy(dn + 4, d, 4);
    s->mgr->onRawData(dn, sizeof dn);
    bool freed = !s->mgr->hasCompleteCampaign();
    bool ok = before.find("relaying") != std::string::npos && fetching && after.find("ready") != std::string::npos
              && after.find("relaying") != std::string::npos && ap.find("relay only") != std::string::npos && freed;
    printf("before: %s\nafter:  %s\napply:  %s\nfreed:  %d\n", before.c_str(), after.c_str(), ap.c_str(), freed);
    printf(ok ? "RELAY ABORT TEST PASS\n" : "RELAY ABORT TEST FAIL\n");
    return ok ? 0 : 1;
  }

  const uint32_t END = 12u * 3600u * 1000u;
  uint32_t done_at = 0, amb = 0;
  while (g_now < END) {
    g_now += 10;
    // ambient mesh traffic: a live repeater hears other nodes' packets all the time, so notePacket()
    // fires on every received packet (not just FUOTA). A dead radio hears nothing -> still rolls back.
    if (g_now - amb >= 60000) { amb = g_now; for (auto n : g_all) if (!n->radio_dead) n->mgr->notePacket(); }
    // deliver packets
    for (size_t i = 0; i < g_air.size();) {
      if ((int32_t)(g_now - g_air[i].at) >= 0) {
        Air a = g_air[i]; g_air.erase(g_air.begin() + i);
        SimNode* t = g_all[a.to];
        if (!t->radio_dead) {
          t->mgr->notePacket();
          t->mgr->onRawData(a.data.data(), (int)a.data.size());
        }
      } else i++;
    }
    for (auto n : g_all) {
      n->mgr->loop();
      if (n->pending_reboot) {
        n->pending_reboot = false; n->reboots++;
        n->earlyBoot();
        bool is_new = memcmp(n->ra.data(), newb.data(), newb.size()) == 0;
        n->build = is_new ? h.build_to : h.build_from;   // FUOTA_BUILD of whatever runs now
        n->radio_dead = bad && is_new;
        n->log(is_new ? "*** booted the NEW image ***" : "*** booted the OLD image ***");
        n->boot();
      }
    }
    bool all = true;
    for (auto n : g_all)
      all &= memcmp(n->ra.data(), newb.data(), newb.size()) == 0 && n->mgr->hasCompleteCampaign()
             && !n->mgr->inTrial();
    if (!bad && all) { done_at = g_now; break; }
  }
  printf("\n--- result: %d nodes, %d%% loss ---\n", g_nodes, g_loss);
  bool ok = true;
  for (auto n : g_all) {
    bool img = memcmp(n->ra.data(), newb.data(), newb.size()) == 0;
    char reply[200]; n->mgr->handleCommand("fuota status", reply, true);
    printf("node%d: image %s, reboots %d | %s | %s\n", n->id, img ? "NEW" : "old", n->reboots, reply, n->mgr->uiStatus());
    ok &= img;
  }
  printf("tx packets %ld, airtime %.1f s total\n", g_tx_packets, g_tx_airtime / 1000.0);
  if (relay_mode) {
    // targets must end up NEW and complete; relays must have forwarded then freed their store
    bool pass = true; int downstream_targets_new = 0;
    for (auto n : g_all) {
      bool is_target = strcmp(n->tgt, TARGET) == 0;
      bool img_new = memcmp(n->ra.data(), newb.data(), newb.size()) == 0;
      if (is_target) {
        pass &= img_new && n->mgr->hasCompleteCampaign();
        if (img_new && n->id > 0) downstream_targets_new++;
      } else {
        bool freed = !n->mgr->hasCompleteCampaign();
        pass &= freed;
        printf("relay node%d (%s): %s\n", n->id, n->tgt, freed ? "forwarded & freed store" : "STILL HOLDING");
      }
    }
    pass &= downstream_targets_new >= 1;   // the update reached a target on the far side of the relays
    printf(pass ? "RELAY SIM PASS: update crossed foreign relays; relays freed their store for their own fw\n"
                : "RELAY SIM FAIL\n");
    return pass ? 0 : 1;
  }
  if (bad) {
    // broken firmware: the seed must roll back by itself and the update must not spread
    bool pass = true;
    for (auto n : g_all) {
      bool old_img = memcmp(n->ra.data(), oldb.data(), oldb.size()) == 0;
      pass &= old_img && !n->mgr->hasCompleteCampaign();
    }
    pass &= g_all[0]->rollbacks == 1;
    printf(pass ? "SIM PASS: broken firmware rolled back, not spread\n" : "SIM FAIL (rollback)\n");
    return pass ? 0 : 1;
  }
  if (ok) printf("SIM PASS: all nodes updated and confirmed after %.1f min\n", done_at / 60000.0);
  else printf("SIM FAIL\n");
  return ok ? 0 : 1;
}
