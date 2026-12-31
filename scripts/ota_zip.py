#!/usr/bin/env python3
"""Bluetooth-os OTA csomag (.zip: manifest.json, firmware.dat, firmware.bin) egy nRF52-es repeater .uf2 fájljából.

  python3 scripts/ota_zip.py out/repeater/b112/hellcore-heltec_t114-repeater-v1.18.0-hcfb112.uf2 [...]

A .zip az .uf2 mellé kerül (…-ota.zip). A build magától elkészíti; ez a parancs a régebbi buildekhez kell.
Az ESP32-es eszközhöz (V4) nem készül: annak az OTA oldala (start ota) a sima .bin fájlt kéri.
Csak Python 3 kell hozzá, internet nem.
"""
import json, os, re, struct, sys, zipfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from boards import load_boards  # noqa: E402

FAMILY = 0xADA52840                              # nRF52840
DEVICE_TYPE = 0x0052                             # az Adafruit bootloader eszköztípusa
SD_REQ = {"s140_v6": 0x00B6, "s140_v7": 0x0123}   # SoftDevice azonosító (MeshCore boards/*.json: sd_fwid)


def uf2_to_bin(d, start):
    """Az .uf2 tartalma egyben; ValueError, ha sérült, hiányos, vagy nem a megadott címre való."""
    if not d or len(d) % 512:
        raise ValueError("nem ép .uf2 fájl")
    out = b""
    for i in range(0, len(d), 512):
        m0, m1, _flags, addr, size, no, total, fam = struct.unpack_from("<8I", d, i)
        if (m0, m1) != (0x0A324655, 0x9E5D5157) or struct.unpack_from("<I", d, i + 508)[0] != 0x0AB16F30 or size > 476:
            raise ValueError("nem ép .uf2 fájl")
        if fam != FAMILY or total != len(d) // 512 or no != i // 512 or addr != start + len(out):
            raise ValueError("nem ehhez az eszközhöz való, vagy hiányos .uf2 fájl")
        out += d[i + 32:i + 32 + size]
    return out


def crc16(data):
    c = 0xFFFF
    for b in data:
        c = (c >> 8 & 0xFF) | (c << 8 & 0xFF00)
        c ^= b
        c ^= (c & 0xFF) >> 4
        c ^= c << 12 & 0xFFFF
        c ^= (c & 0xFF) << 5 & 0xFFFF
    return c


def make_zip(uf2, board):
    """Elkészíti a <név>-ota.zip fájlt az .uf2 mellé, és visszaadja az útvonalát."""
    fu = board["fuota"]
    sd = next((v for k, v in SD_REQ.items() if k in fu.get("ldscript", "")), None)
    if board["platform"] != "nrf52" or sd is None:
        raise ValueError("%s: ehhez nem készül OTA .zip" % board["id"])
    with open(uf2, "rb") as f:
        fw = uf2_to_bin(f.read(), int(fu["slot_a"], 16))
    crc = crc16(fw)
    man = {"manifest": {"application": {"bin_file": "firmware.bin", "dat_file": "firmware.dat", "init_packet_data": {
        "application_version": 0xFFFFFFFF, "device_revision": 0xFFFF, "device_type": DEVICE_TYPE,
        "firmware_crc16": crc, "softdevice_req": [sd]}}, "dfu_version": 0.5}}
    dst = uf2[:-4] + "-ota.zip"
    with zipfile.ZipFile(dst + ".tmp", "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("manifest.json", json.dumps(man, indent=4))
        z.writestr("firmware.dat", struct.pack("<HHIHHH", DEVICE_TYPE, 0xFFFF, 0xFFFFFFFF, 1, sd, crc))
        z.writestr("firmware.bin", fw)
    os.replace(dst + ".tmp", dst)
    return dst


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    bad = False
    for uf2 in sys.argv[1:]:
        m = re.match(r"(?:hellcore|meshcore-fuota)-(.+?)(?:-repeater)?-v[0-9.]+-hcfb?\d+\.uf2$", os.path.basename(uf2))
        b = next((x for x in load_boards()["boards"] if m and x["id"] == m.group(1)), None)
        try:
            if not b:
                raise ValueError("a fájlnévből nem derül ki az eszköz")
            print("  -> " + make_zip(uf2, b))
        except (ValueError, OSError) as e:
            bad = True
            print("HIBA: %s: %s" % (uf2, e), file=sys.stderr)
    sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()
