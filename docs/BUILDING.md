**English** | [Magyar](BUILDING.hu.md) · [Back to the main page](../README.md)

> Using the source also requires the author's written permission: [LICENSE](../LICENSE).

# Building the firmware

You need VS Code, or just a terminal. The builder installs everything else. Its messages and task names are in Hungarian.

1. Once, in the folder of the downloaded source: `python3 scripts/builder.py ci` (creates the VS Code tasks).
   VS Code: *File → Open Folder…* → this folder. **HellCore: Telepítés (setup)** starts by itself; allow it if VS Code asks.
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
| GitHub: Újdonságok és új kiadás feltöltése | upload changes and publish the new build | `sh scripts/run.sh release` |
| GitHub: Aláíró kulcs feltöltése | store the signing key as a GitHub secret | `sh scripts/run.sh secrets` |
| HellCore: Soros konzol | serial console | `sh scripts/run.sh monitor` |
| HellCore: Lista / Tesztek / Takarítás | list / tests / clean | `sh scripts/run.sh list` / `test` / `clean` |

On Windows: `powershell -ExecutionPolicy Bypass -File scripts\run.ps1 build ...`

**Without internet:** build all devices once while online. That downloads everything; later builds work without a network.

### Key

A repeater only accepts update packages signed with the counterpart of its built-in public key (`repeater/keys/fuota_pubkey.h`). The key in
this repository is HellCore's own. To use yours, delete that file, run **FUOTA: Kulcs létrehozása**, and only then build.

`fuota_release.key` is the private key. The builder reads it from `~/.hellcore/`, outside this folder, so it cannot be uploaded by accident. Do not share it, and keep a backup: without it, deployed devices can only be updated over USB.

## Creating and spreading an update package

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

Detailed guide with troubleshooting (Hungarian): [frissitocsomag_utmutato.txt](../frissitocsomag_utmutato.txt)

## GitHub

- **FUOTA tests:** runs on every code push: tests and a trial build for every device, without secrets.
- **FUOTA release:** *Actions → FUOTA release → Run workflow*. It tests and builds the firmware, then creates a release with English and
  Hungarian notes. Use a build number higher than the previous one. If one device fails to build, nothing is published.
- **Update packages (`.mcf`):** put the number of an earlier build released here (`113`) in `prev_build`, or its full tag (`v1.18.0-hcfb113`) if it has another MeshCore version. This needs the content of
  `fuota_release.key` in the `FUOTA_SIGNING_KEY` secret (*Settings → Secrets and variables → Actions*). Never commit the key file itself.
- **Publishing a local build:** the **GitHub: Újdonságok és új kiadás feltöltése** task. It uploads only the changed files and takes the release notes from `CHANGELOG.md` (needs the [GitHub CLI](https://cli.github.com)).

The repository holds the source of one MeshCore edition at a time; the source of other releases is on the [Releases](https://github.com/HellCore-Mesh/FUOTA-repeater/releases) page, under their tag.
Do not build the same number both locally and on GitHub: an update package only fits exactly matching firmware.
