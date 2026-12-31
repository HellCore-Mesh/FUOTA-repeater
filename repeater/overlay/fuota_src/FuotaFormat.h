// MeshCore FUOTA - on-flash and on-air formats (shared with tools/fuota_tool.py).
// All integers little endian.
#pragma once
#include <stdint.h>
#include "FuotaBoards.h"   // HAS_FUOTA_T096, HAS_FUOTA_T114, ...

#define FUOTA_PAGE_SIZE        4096u
#define FUOTA_MANIFEST_MAGIC   0x3146434Du      // "MCF1"
#define FUOTA_STORE_MAGIC      0x5346434Du      // "MCFS"
#define FUOTA_PAGE_HASH_LEN    8
#define FUOTA_SIG_LEN          64
#ifndef FUOTA_MAX_PAGES
  #define FUOTA_MAX_PAGES      64               // max compressed patch = 256 KB (ESP32: 128)
#endif
#define FUOTA_TARGET_LEN       16

#pragma pack(push, 1)
typedef struct {
  uint32_t magic;               // FUOTA_MANIFEST_MAGIC
  uint8_t  version;             // 1
  uint8_t  flags;
  uint16_t page_size;           // 4096
  char     target[FUOTA_TARGET_LEN];  // e.g. "T096-RPT", zero padded
  uint32_t build_from;
  uint32_t build_to;            // must be > FUOTA_BUILD of the receiver
  uint32_t old_size;
  uint32_t new_size;
  uint32_t patch_size;          // compressed patch bytes (what goes over the air)
  uint32_t patch_raw_size;      // uncompressed bsdiff stream
  uint8_t  old_sha[32];
  uint8_t  new_sha[32];
  uint8_t  patch_sha[32];
  uint16_t num_pages;
  uint16_t reserved;
  uint32_t created;             // unix time, informational
  // followed by: uint8_t page_hash[num_pages][8];  uint8_t sig[64] (Ed25519 over everything before)
} FuotaManifestHdr;
#pragma pack(pop)

#define FUOTA_MANIFEST_MAX  (sizeof(FuotaManifestHdr) + FUOTA_MAX_PAGES * FUOTA_PAGE_HASH_LEN + FUOTA_SIG_LEN)

// Store area in flash:
//   page 0 : [u32 FUOTA_STORE_MAGIC][u32 manifest_len][manifest ...] (rest 0xFF)
//   page 1+: compressed patch, contiguous (memory mapped while applying)

// ---------------- on-air (PAYLOAD_TYPE_RAW_CUSTOM, zero hop) -----------------
// common header: 'F' 'U' type nonce cid[4]
#define FUOTA_PKT_HDR      8
#define FUOTA_T_OFFER      'O'   // + build_to u32, old_size u32, old_sha8[8], target4[4], mlen u16, pages u16, [depth u8]
#define FUOTA_T_DONE       'D'   // + depth u8 : "I hold the complete campaign" - lets an upstream relay free its store
// Relay (store-and-forward for other board types). A node that is NOT the campaign's target
// may still carry it to its neighbours, up to FUOTA_MAX_RELAY_HOPS relay hops from the seed.
#ifndef FUOTA_MAX_RELAY_HOPS
  #define FUOTA_MAX_RELAY_HOPS 2
#endif
#define FUOTA_T_MREQ       'm'   // + offset u16
#define FUOTA_T_MDATA      'M'   // + offset u16, total u16, data...
#define FUOTA_T_PREQ       'p'   // + page u16, missing-chunk mask u32
#define FUOTA_T_PDATA      'P'   // + page u16, chunk u8, data...

// ---------------- irányított, visszaigazolt átvitel --------------------------
// Ugyanaz a fejléc ('F' 'U' típus nonce cid[4]), utána dest[6] (a célrepeater kulcsának első 6 bájtja, csupa 0 = mindenki) és
// sid u16 (a telepítő munkamenete). A csomag vagy útvonalon megy (RAW_CUSTOM, direct: a sima repeaterek is továbbadják), vagy
// elárasztva, GRP_DATA csomagba téve (FUOTA_FLOOD_*), mert a RAW_CUSTOM-ot a MeshCore nem árasztja el.
// A repeater minden csomagra 'K' visszaigazolást küld a visszaúton (útvonalon), jelszó nem kell: a frissítőcsomagot az aláírás védi.
#define FUOTA_T_DQUERY     'Q'   // + rp_len u8, rp...                          állapotkérés
#define FUOTA_T_DOFFER     'A'   // + build_to u32, old_size u32, old_sha8[8], target4[4], mlen u16, pages u16, rp_len u8, rp...
#define FUOTA_T_DMAN       'B'   // + off u16, data (FUOTA_CHUNK)               manifest, sorban
#define FUOTA_T_DPAGE      'C'   // + page u16, chunk u8, data (FUOTA_CHUNK)
#define FUOTA_T_DINSTALL   'I'   // + rp_len u8, rp...                          telepítés most
#define FUOTA_T_DACK       'K'   // src[6], sid u16, mire u8, annak nonce-a u8, kód u8, állapot u8, jelzők u8, own_build u32,
                                 // build_to u32, kész lapok u16, összes lap u16, lap/eltolás u16, hiányzó darabok u32;
                                 // a 'Q' és 'A' válaszában még: rp_len u8, rp... (a visszaút)
#define FUOTA_DIR_HDR      8     // dest[6] + sid
#define FUOTA_RP_MAX       40    // a visszaút legfeljebb ennyi bájt
#define FUOTA_FLOOD_CH     0xF5  // elárasztás: GRP_DATA payload = F5 'H' 'C' + a fenti csomag
#define FUOTA_FLOOD_HDR    3
enum { FUOTA_DC_OK = 0, FUOTA_DC_NO_SESSION, FUOTA_DC_TARGET, FUOTA_DC_OLD_BUILD, FUOTA_DC_IMAGE, FUOTA_DC_BLOCKED, FUOTA_DC_BUSY,
       FUOTA_DC_TRIAL, FUOTA_DC_BAD, FUOTA_DC_INCOMPLETE, FUOTA_DC_AUTO_OFF, FUOTA_DC_INSTALL };
#define FUOTA_DF_COMPLETE   0x01
#define FUOTA_DF_TRIAL      0x02
#define FUOTA_DF_ROLLEDBACK 0x04
#define FUOTA_DF_AUTO       0x08
#define FUOTA_DF_NEW_IMAGE  0x10  // már a frissítőcsomag új firmware-e fut
#define FUOTA_DF_PENDING    0x20  // a telepítés pár másodpercen belül indul
#define FUOTA_CHUNK        128
#define FUOTA_CHUNKS_PER_PAGE (FUOTA_PAGE_SIZE / FUOTA_CHUNK)   // 32 -> fits a u32 mask
#define FUOTA_MDATA_CHUNK  160
