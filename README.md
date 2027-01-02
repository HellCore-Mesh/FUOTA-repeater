**English** | [Magyar](README.hu.md)

## Support
If you like my work, buy me a coffee: **[wise.com/pay/me/istvane132](https://wise.com/pay/me/istvane132)**

# HellCore FUOTA repeater

**MeshCore repeater** firmware that updates over LoRa, node to node, and the builder that makes it.
This repository holds the source of the edition based on [MeshCore](https://github.com/meshcore-dev/MeshCore) 1.19.0. Finished firmware: [Releases](https://github.com/HellCore-Mesh/FUOTA-repeater/releases).

> **Not open source.** Use requires the author's written permission; commercial use is prohibited: [LICENSE](LICENSE).

<!-- kiadas -->
## Latest release

**[HellCore 17 – MeshCore 1.19.0 (b117)](https://github.com/HellCore-Mesh/FUOTA-repeater/releases/tag/v1.19.0-hcfb117)**

- **Fixed: a repeater could stay deaf after `lowpower` sleep.** The SX1262 radio lost its frequency and modem settings while asleep, so the repeater heard nothing until it was restarted. The settings are now kept, checked on waking, and the device restarts by itself if they were lost.
- A packet being transmitted is no longer cut off by going to sleep.
- Logging in while an update is spreading is more reliable: login and command replies are sent before update data.
- ⚠️ The sleep fix has been checked in simulation, not yet on real hardware. On build 116 and older keep `lowpower` turned off.
<!-- /kiadas -->

## Features

```
  PC ──USB──> first repeater ──LoRa──> neighbour ──LoRa──> next ...
```

- **Updates over LoRa:** only the difference between the old and the new firmware is sent, in a signed package (`.mcf`). You upload it over USB to one repeater; the others pass it on.
- **Signature check:** only updates signed with the matching key are accepted.
- **Automatic rollback:** if the new firmware does not work, the repeater returns to the old one by itself.
- **Directed update:** a chosen repeater can be updated remotely over several hops, with the Linux program **[HellCore FUOTA](https://github.com/HellCore-Mesh/HellCore-FUOTA-App)** ([download](https://github.com/HellCore-Mesh/HellCore-FUOTA-App/releases)).
- **Sensors and deep sleep:** DHT11, DS18B20 and I2C sensors and a `lowpower` mode, configured with commands.

**Tested on hardware:** on the Heltec T114, both updates spreading over LoRa and directed remote updates were successful. The Heltec T096 was tested successfully too.

## Devices

| Device | ID | Maximum package size |
|---|---|---|
| Heltec T096 ✅ tested | `heltec_t096` | 52 KB |
| Heltec T114 ✅ tested | `heltec_t114` | 52 KB |
| RAK3401 + RAK13302 (1 W) + RAK19007 | `rak3401` | 52 KB |
| Heltec V4 (OLED) | `heltec_v4` | 512 KB |

## Download and install

The files are on the [Releases](https://github.com/HellCore-Mesh/FUOTA-repeater/releases) page. The name tells what they are for: `v1.19.0-hcfb114` = MeshCore 1.19.0, build 114, which is **HellCore 14**.

| File | Use |
|---|---|
| `.uf2` | T096, T114, RAK3401: first install over USB |
| `-merged.bin` | V4: first install over USB |
| `-ota.zip` | T096, T114, RAK3401: update over Bluetooth, after `start ota`, with a Nordic DFU app |
| `.bin` | V4: update over WiFi, after `start ota` |
| `.mcf` | update over LoRa, from exactly one old version |

The first install is always over USB:

- **T096, T114, RAK3401:** press RESET twice quickly and copy the `.uf2` file to the drive that appears.
- **V4:** write the `-merged.bin` file to address `0x0`, for example with esptool.

**After installing, change the admin password** (`password <new>`): the MeshCore default is `password` on every device.

## Updating over LoRa

1. Check what the device runs: `fuota status`
2. Download the `.mcf` file for that device and the build running on it. `b113-to-b114` updates build 113 (MeshCore 1.18.0) to 114 (MeshCore 1.19.0).
3. Upload it over USB to a single repeater, from the source folder: `sh scripts/run.sh upload --board heltec_t114 --file <file>.mcf`
4. The rest happens by itself. Check with `fuota status`

## Good to know

- **It installs by itself:** a repeater installs a signed update 30–45 minutes after downloading it, or at once when a directed update asks for it. Turn this off with `fuota auto off`; then only `fuota apply` installs.
- **It passes the update on:** an updated repeater offers the package to its neighbours too. Turn this off with `fuota offer off`.
- **Whose updates it accepts:** the released firmware accepts packages signed with the HellCore key. Your own key needs your own firmware build.
- ⚠️ On T096, T114 and RAK3401, do not lose power during the install, which takes about 20 seconds: recovery is then only possible over USB.

## Documentation

- [Commands](docs/COMMANDS.md): every command of the repeater
- [Building the firmware](docs/BUILDING.md): builder, key, update packages, releasing on GitHub
- [Update package guide](frissitocsomag_utmutato.txt): detailed, with troubleshooting (Hungarian)

## Licence

All rights reserved: [LICENSE](LICENSE). MeshCore and the other third-party software remain under their own licences:
[THIRD-PARTY-LICENSES.txt](THIRD-PARTY-LICENSES.txt).

Copyright © 2026 HellCore-Mesh. To ask for permission: [hellcore@zohomail.eu](mailto:hellcore@zohomail.eu)
