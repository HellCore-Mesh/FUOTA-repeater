**English** | [Magyar](COMMANDS.hu.md) · [Back to the main page](../README.md)

# Commands

Send them on the USB serial console (115200 baud), or from the MeshCore app when logged in as the repeater's admin.
Commands marked 🔌 only work on the serial console. `<...>` is required, `[...]` is optional. Most `set` settings can be read with
`get`, e.g. `get name`.

## General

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
| `start ota` | Update from a phone: T096, T114, RAK3401 over Bluetooth (`-ota.zip`), V4 over WiFi (`.bin`) |
| `erase` 🔌 | ⚠️ Erases all settings |

## Settings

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

## Radio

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

## Regions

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

## GPS (if fitted)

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

## Sensors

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

## Deep sleep

| Command | What it does |
|---|---|
| `lowpower 5\|10\|15\|30\|60\|3h\|5h\|10h` | Sleeps after 60 s for this long (minutes or hours), stays awake for 5 minutes, then repeats |
| `lowpower off` | Turn off, during the 5 awake minutes |
| `lowpower` / `get lowpower` | State |

## FUOTA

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

**Pin numbers:** T096, T114, RAK3401: P0.x = x, P1.x = 32 + x. V4: the GPIO number. The firmware refuses pins that are already in use.
