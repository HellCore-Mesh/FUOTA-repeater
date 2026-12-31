**English** | [Magyar](README.hu.md)

## Support
Ifbyou like my work, buy mena coffee: **[wise.com/pay/me/istvane132](https://wise.com/pay/me/istvane132)**

# HellCore FUOTA – MeshCore 1.19.0

**MeshCore repeater** firmware that updates over LoRa, node to node, and the builder that makes it.
Based on [MeshCore](https://github.com/meshcore-dev/MeshCore) 1.19.0.

> **Not open source.** Use requires the author's written permission; commercial use is prohibited: [LICENSE](LICENSE).

```
  PC ──USB──> first repeater ──LoRa──> neighbour ──LoRa──> next ...
```

- The PC builds a signed package (an update package, `.mcf`) from the difference between the old and the new firmware.
- You upload it over USB to a single repeater. The others pass it on over LoRa, verify it and install it.
- Only updates signed with the matching key are accepted.
- If the new firmware does not work, the repeater returns to the old one by itself.
- A chosen repeater can also be updated remotely over several hops (directed update). The PC program for it is not in this repository.
- Signed updates are installed automatically by default; turn this off with `fuota auto off`.
- External sensors (DHT11, DS18B20, I2C) and deep sleep, configured with commands.

**Tested on hardware:** on the Heltec T114, both updates spreading over LoRa and directed remote updates were successful.

## Devices

| Device | ID | Maximum package size |
|---|---|---|
| Heltec T096 | `heltec_t096` | 52 KB |
| Heltec T114 ✅ tested | `heltec_t114` | 52 KB |
| RAK3401 + RAK13302 (1 W) + RAK19007 | `rak3401` | 52 KB |
| Heltec V4 (OLED) | `heltec_v4` | 512 KB |

## Installing on a device

The first install is always over USB. After that the device can be updated over LoRa.

- **T096, T114, RAK3401:** press RESET twice quickly and copy the `.uf2` file to the drive that appears.
- **V4:** write the `-merged.bin` file to address `0x0` (esptool, or the **FUOTA: Flash (repeater)** task).

**After installing, change the admin password** (`password <new>`): the MeshCore default is `password` on every device.

> ⚠️ On T096, T114 and RAK3401, do not lose power during the install, which takes about 20 seconds: recovery is then only possible over USB.

## Building the firmware

You need VS Code, or just a terminal. The builder installs everything else. Its messages and task names are in Hungarian.

1. Once, in this folder: `python3 scripts/builder.py ci` (creates the VS Code tasks).
   VS Code: *File → Open Folder…* → this folder (`1.19`). **HellCore: Telepítés (setup)** starts by itself; allow it if VS Code asks.
2. For your own network, create your own key (see [Key](#key)).
3. **Ctrl+Shift+B → FUOTA: Build (repeater)** → device → build number. Output: `out/repeater/b<number>/`
4. Before compiling, the builder asks whether to create update packages too. It finds the old versions in `out/repeater`:
   `i` = from the previous version, `m` = from every old version there, `n` = no. From a terminal: `--mcf prev`, `all` or `no`.

| Output file | Use |
|---|---|
| `.uf2` | T096, T114, RAK3401: install over USB |
| `-ota.zip` | the same devices: update over Bluetooth, after `start ota`, with a Nordic DFU app |
| `-merged.bin` | V4: first install over USB |
| `.bin` | V4: update over WiFi, after `start ota` |
| `.mcf` | update over LoRa, from exactly one old version |

OTA `.zip` for an older build: `python3 scripts/ota_zip.py out/repeater/b<number>/<file>.uf2`

| Task (*Terminal → Run Task*) | What it does | Command line |
|---|---|---|
| FUOTA: Build (repeater) | build one device | `sh scripts/run.sh build --target heltec_t114:repeater --build 112` |
| same, choose MIND | build all devices | `sh scripts/run.sh build --target all:all --build 112` |
| FUOTA: Flash (repeater) | install over USB | `sh scripts/run.sh flash --target heltec_t114:repeater --build 112` |
| FUOTA: Kulcs létrehozása | create a key | `sh scripts/run.sh keygen` |
| FUOTA: Frissítőcsomag készítése | create an update package | `sh scripts/run.sh campaign --board heltec_t114 --from 111 --to 112` |
| FUOTA: Frissítőcsomag feltöltése (seed) | upload an update package | `sh scripts/run.sh upload --board heltec_t114 --from 111 --to 112` |
| GitHub: Release a kész buildből | publish a local build | `sh scripts/run.sh release --build 112` |
| HellCore: Soros konzol | serial console | `sh scripts/run.sh monitor` |
| HellCore: Lista / Tesztek / Takarítás | list / tests / clean | `sh scripts/run.sh list` / `test` / `clean` |

On Windows: `powershell -ExecutionPolicy Bypass -File scripts\run.ps1 build ...`

**Without internet:** build all devices once while online. That downloads everything; later builds work without a network.

### Key

A repeater only accepts update packages signed with the counterpart of its built-in public key (`repeater/keys/fuota_pubkey.h`). The key in
this repository is HellCore's own. To use yours, delete that file, run **FUOTA: Kulcs létrehozása**, and only then build.

`fuota_release.key` is the private key. It lives in this folder or one level above it; `.gitignore` excludes it. Do not share it, and keep a backup: without it, deployed devices can only be updated over USB.

## Updating over LoRa

**Release name and build number:** b113 is **HellCore 13**, b114 is HellCore 14, and so on. Always give the builder the full build number
(113), because repeaters only accept a number higher than their own.

Example: updating T114 repeaters from b111 to b112.

1. Check what the devices run: `fuota status`
2. Build the new firmware with number **112**.
3. The build also creates the update package if you answer `i`. Separately: **FUOTA: Frissítőcsomag készítése:** 111 → 112. The old build must still be in `out/repeater/b111`.
4. **FUOTA: Frissítőcsomag feltöltése (seed):** over USB, to a single repeater.
5. The rest happens by itself. Check each device with `fuota status`

Important:

- The new build number must always be higher, and never build the same number twice.
- Do not delete `out/repeater`: the next update package needs exactly the firmware running on the devices.
- Each device type needs its own update package.
- An update package fits exactly one old version: create one for every old version still in use.
- A repeater installs a downloaded update after 30–45 minutes, or immediately on `fuota apply`.

Detailed guide with troubleshooting (Hungarian): [frissitocsomag_utmutato.txt](frissitocsomag_utmutato.txt)

## Commands

Send them on the USB serial console (115200 baud), or from the MeshCore app when logged in as the repeater's admin.
Commands marked 🔌 only work on the serial console. `<...>` is required, `[...]` is optional. Most `set` settings can be read with
`get`, e.g. `get name`.

### General

| Command | What it does |
|---|---|
| `ver` | Firmware version and build date |
| `board` | Board name |
| `power` | USB and solar power state |
| `reboot` | Restart |
| `clkreboot` | Reset the clock, then restart |
| `poweroff` / `shutdown` | Power off (wakes by button or USB) |
| `advert` | Send an advert to the whole mesh |
| `advert.zerohop` | Send an advert to direct neighbours only |
| `clock` | Current time (UTC) |
| `clock sync` | Set the clock from the app |
| `time <epoch>` | Set the clock to Unix time |
| `neighbors` | List neighbours |
| `neighbor.remove <pubkey>` | Remove a neighbour |
| `discover.neighbors` | Search for neighbours |
| `tempradio <freq>,<bw>,<sf>,<cr>,<min>` | Temporary radio settings for this many minutes |
| `password <new>` | Change the admin password |
| `clear stats` | Reset statistics |
| `setperm <pubkey> <perm>` | Client permission (0 = remove) |
| `get acl` 🔌 | Permission list |
| `stats-packets` / `stats-radio` / `stats-core` 🔌 | Statistics |
| `log start` / `log stop` / `log erase` | Packet log on / off / erase |
| `log` 🔌 | Print the packet log |
| `powersaving [on\|off]` | MeshCore power saving mode; without a value, shows its state |
| `start ota` | Update from a phone: T096, T114, T1000-E, RAK3401 over Bluetooth (`-ota.zip`), V4 over WiFi (`.bin`) |
| `erase` 🔌 | ⚠️ Erases all settings |

### Settings

| Command | What it does |
|---|---|
| `set name <name>` | Node name |
| `set lat <deg>` / `set lon <deg>` | Coordinates |
| `set advert.loc none\|share\|prefs` | Advertised position: none / GPS / the configured coordinates |
| `set advert.interval <min>` | Local advert, 60–240 minutes (0 = off) |
| `set flood.advert.interval <h>` | Mesh-wide advert, 3–168 hours |
| `set repeat on\|off` | Repeating on / off |
| `set flood.max <0-64>` | Maximum hops for flood packets |
| `set flood.max.unscoped <0-64>` | Hop limit for packets without a region |
| `set flood.max.advert <0-64>` | Hop limit for adverts |
| `set loop.detect off\|minimal\|moderate\|strict` | Loop detection strictness |
| `set guest.password <pw>` | Guest password |
| `set ro.password [pw]` | Read-only password (empty = off) |
| `set allow.read.only on\|off` | Allow read-only login |
| `set owner.info <text>` | Owner information |
| `set prv.key <hex>` | Replace the private key (restart afterwards) |
| `get prv.key` 🔌 | Print the private key |
| `set adc.multiplier <n>` | Battery voltage calibration |
| `set extra.sf <sf>[,<sf>...]` | Receive additional SFs if the radio supports it |
| `get public.key` / `get role` / `get bootloader.ver` | Read-only information |
| `get pwrmgt.support` / `.source` / `.bootreason` / `.bootmv` | Power management information |

### Radio

| Command | What it does |
|---|---|
| `get radio` | Frequency, bandwidth, SF, CR |
| `set radio <freq>,<bw>,<sf>,<cr>` | Radio settings, e.g. `869.525,250,11,5` (restart afterwards) |
| `get freq` | Frequency |
| `set freq <MHz>` 🔌 | Frequency only |
| `set tx <dBm>` | Transmit power |
| `set af <0-9>` | Airtime factor |
| `set dutycycle <1-100>` | Airtime limit, % |
| `set int.thresh <n>` | Interference threshold |
| `set cad on\|off` | Check the channel before transmitting |
| `set radio.rxgain on\|off` | Boosted receive gain |
| `set radio.fem.rxgain on\|off` | Receive stage of the LoRa front end (T096 / V4) |
| `set rxdelay <0-20>` | Receive delay |
| `set txdelay <0-2>` / `set direct.txdelay <0-2>` | Retransmit delay |
| `set agc.reset.interval <s>` | AGC reset interval |
| `set path.hash.mode 0\|1\|2` | Path hash size |
| `set multi.acks <n>` | Multiple acknowledgements |

### Regions

| Command | What it does |
|---|---|
| `region` | Region table |
| `region def <definition>` | Define regions on one line |
| `region load` 🔌 | Multi-line load, ends with an empty line |
| `region save` | Save |
| `region put <name> [parent]` / `region remove <name>` | Add / remove a region |
| `region allowf <name>` / `region denyf <name>` | Allow / deny flooding in the region |
| `region get <name>` | Show a region |
| `region home [name]` | Home region |
| `region default [name\|<null>]` | Default scope |
| `region list allowed\|denied` | Allowed / denied regions |

### GPS (if fitted)

| Command | What it does |
|---|---|
| `gps` / `gps on` / `gps off` / `gps once` | State / on / off / single fix |
| `gps fix` / `gps fix_stats` | Last position / statistics |
| `gps period [min]` | Periodic mode |
| `gps firstfix [s]` | Time limit for the first fix |
| `gps sync` | Set the clock from GPS |
| `gps setloc` | Save the GPS position as the node position |
| `gps advert [none\|share\|prefs]` | Source of the advertised position |
| `gps guard [on\|off\|accept]` / `gps fence [m]` / `gps ref` | Movement guard |
| `gps diag` | Diagnostics |

### Sensors

| Command | What it does |
|---|---|
| `set sensor.dht_pin <pin>\|off` | DHT11 pin |
| `set sensor.ds18_pin <pin>\|off` | DS18B20 pin, up to 4 thermometers |
| `set sensor.i2c on\|off` | Include I2C sensors (BME280, SHT4x …) in telemetry |
| `set sensor.pwr_pin <pin>\|off` | Sensor power pin, on only while measuring |
| `set sensor.pwr_pin <pin> low` | Same, active low |
| `set sensor.interval <1-1440>` | Interval in minutes (default: 30) |
| `set sensor.samples <1-10>` | Samples per measurement (default: 5) |
| `set sensor.warmup <0-10000>` | Delay after power-on, ms (default: 2000) |
| `get sensor` / `get sensor.data` | Settings / last measurement |
| `sensor read` | Measure now (about half a minute) |
| `sensor list` / `sensor get <key>` / `sensor set <key> <value>` | MeshCore's own sensor settings |

### Deep sleep

| Command | What it does |
|---|---|
| `lowpower 5\|10\|15\|30\|60\|3h\|5h\|10h` | Sleeps after 60 s for this long (minutes or hours), stays awake for 5 minutes, then repeats |
| `lowpower off` | Turn off, during the 5 awake minutes |
| `lowpower` / `get lowpower` | State |

### FUOTA

| Command | What it does |
|---|---|
| `fuota status` | Build, update package, downloaded pages, role, download percentage |
| `fuota apply` | Install the downloaded update now |
| `fuota auto on\|off\|<min>` | Automatic install / its delay (default: 30 minutes) |
| `fuota offer now\|off\|<min>` | Offer now / never / every so many minutes (default: 10) |
| `fuota duty <1-100>` | Airtime limit in per mille (default: 70 = 7 %) |
| `fuota cancel` | Delete the stored update package |
| `fuota confirm` | Confirm a trial boot manually |
| `fuota rollback` | Return to the previous firmware; also turns automatic install off |
| `fuota hash <size>` | Checksum of the running firmware |
| `fuota pubkey` | The built-in public key |

**Pin numbers:** T096, T114, T1000-E, RAK3401: P0.x = x, P1.x = 32 + x. V4: the GPIO number. The firmware refuses pins that are already in use.

## GitHub

- **FUOTA tests:** runs on every code push: tests and a trial build for every device, without secrets.
- **FUOTA release:** *Actions → FUOTA release → Run workflow*. It tests and builds the firmware, then creates a release with English and
  Hungarian notes. Use a build number higher than the previous one. If one device fails to build, nothing is published.
- **Update packages (`.mcf`):** put the number of an earlier build released here (`113`) in `prev_build`, or its full tag (`v1.18.0-hcfb113`) if it has another MeshCore version. This needs the content of
  `fuota_release.key` in the `FUOTA_SIGNING_KEY` secret (*Settings → Secrets and variables → Actions*). Never commit the key file itself.
- **Publishing a local build:** the **GitHub: Release a kész buildből** task (needs the [GitHub CLI](https://cli.github.com)).

The repository holds the source of one MeshCore edition at a time; the source of other releases is on the [Releases](https://github.com/HellCore-Mesh/FUOTA-repeater/releases) page, under their tag.
Do not build the same number both locally and on GitHub: an update package only fits exactly matching firmware.

## Licence

All rights reserved: [LICENSE](LICENSE). MeshCore and the other third-party software remain under their own licences:
[THIRD-PARTY-LICENSES.txt](THIRD-PARTY-LICENSES.txt).

Copyright © 2026 HellCore-Mesh. To ask for permission: [hellcore@zohomail.eu](mailto:hellcore@zohomail.eu)
