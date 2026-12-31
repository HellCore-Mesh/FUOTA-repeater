# Repeater FUOTA-val

Build: **Ctrl+Shift+B → FUOTA: Build (repeater)**, vagy `sh scripts/run.sh build --target heltec_t096:repeater --build 114`
Kimenet: `out/repeater/b<szám>/hellcore-<eszköz>-repeater-v1.18.0-hcfb<szám>.uf2`, V4-en `.bin` és `-merged.bin`.
Eszközök: `repeater/boards.json` (V4, T114, T096, T1000-E, RAK3401). Első telepítés USB-n, utána LoRán frissül: `frissitocsomag_utmutato.txt`.

## Eszközjelzők
Minden eszköznek saját jelzője van; a beállításaik a `FuotaBoards.h`-ban vannak (`repeater/overlay/fuota_src`):

```
#if defined(HAS_FUOTA_T096) || defined(HAS_FUOTA_T114)
  ...
#endif
```

`HAS_FUOTA_T096`, `HAS_FUOTA_T114`, `HAS_FUOTA_T1000E`, `HAS_FUOTA_RAK3401`, `HAS_FUOTA_V4`.
A `HAS_T096`, `HAS_T114` ... magát a lapot jelöli.

## Parancsok
**FUOTA-s repeater parancsai:** `fuota status`, `set sensor.dht_pin <láb|off>`, `set sensor.ds18_pin <láb|off>`, `set sensor.i2c on|off`,
`set sensor.pwr_pin <láb|off> [low]`, `set sensor.interval <perc>`, `get sensor`, `get sensor.data`, `sensor read`,
`lowpower <5|10|15|30|60|3h|5h|10h|off>`. A teljes lista: [README.hu.md](../README.hu.md). Amíg nincs beállítva érzékelő, csak az akku és a processzor hőmérséklete megy.

## FUOTA (repeaterek)
Egyszer: **FUOTA: Kulcs létrehozása** (privát kulcs: `fuota_release.key` a builder mappájában vagy eggyel feljebb, a `.gitignore` kizárja, ne add tovább; `repeater/keys/fuota_pubkey.h` commitolható).
A kint lévő eszköz build számát add meg `--from`-nak; az új szám legyen nagyobb. Az `out` mappát ne töröld, a régi firmware kell a frissítőcsomaghoz.
Frissítéshez: build az új számmal -> **FUOTA: Frissítőcsomag készítése** (régi -> új; előtte ellenőrzi, hogy a kulcs a `fuota_pubkey.h` párja) -> **Frissítőcsomag feltöltése** egy csomópontra, onnan LoRa-n terjed.
