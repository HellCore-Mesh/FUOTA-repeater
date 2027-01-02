[English](BUILDING.md) | **Magyar** · [Vissza a főoldalra](../README.hu.md)

> A forrás felhasználásához is a szerző írásos engedélye kell: [LICENSE](../LICENSE).

# Firmware készítése

Kell hozzá: VS Code, vagy csak egy terminál. A többit a builder telepíti.

1. Egyszer, a letöltött forrás mappájában: `python3 scripts/builder.py ci` (létrehozza a VS Code taskokat).
   VS Code: *File → Open Folder…* → ez a mappa. A **HellCore: Telepítés (setup)** magától elindul; ha a VS Code rákérdez, engedélyezd.
2. Saját hálózathoz készíts saját kulcsot (lásd: [Kulcs](#kulcs)).
3. **Ctrl+Shift+B → FUOTA: Build (repeater)** → eszköz → build szám. A kész fájl: `out/repeater/b<szám>/`
4. A builder a fordítás előtt megkérdezi, készüljön-e frissítőcsomag is. A régi verziót az `out/repeater` mappából keresi ki:
   `i` = az előző verzióról, `m` = minden ott lévő régi verzióról, `n` = nem. Nem VS Code-ból: `--mcf prev`, `all` vagy `no`.

| Kész fájl | Mire jó |
|---|---|
| `.uf2` | T096, T114, RAK3401: telepítés USB-n |
| `-ota.zip` | ugyanezek: frissítés Bluetooth-on, a `start ota` parancs után, Nordic DFU appal |
| `-merged.bin` | V4: első telepítés USB-n |
| `.bin` | V4: frissítés WiFi-n, a `start ota` parancs után |
| `.mcf` | frissítés LoRán, egyetlen régi verzióról |

Régebbi buildhez OTA `.zip`: `python3 scripts/ota_zip.py out/repeater/b<szám>/<fájl>.uf2`

| Task (*Terminal → Run Task*) | Parancssor |
|---|---|
| FUOTA: Build (repeater) | `sh scripts/run.sh build --target heltec_t114:repeater --build 112` |
| ugyanez, minden eszközre | `sh scripts/run.sh build --target all:all --build 112` |
| FUOTA: Flash (repeater) | `sh scripts/run.sh flash --target heltec_t114:repeater --build 112` |
| FUOTA: Kulcs létrehozása | `sh scripts/run.sh keygen` |
| FUOTA: Frissítőcsomag készítése | `sh scripts/run.sh campaign --board heltec_t114 --from 111 --to 112` |
| FUOTA: Frissítőcsomag feltöltése (seed) | `sh scripts/run.sh upload --board heltec_t114 --from 111 --to 112` |
| GitHub: Újdonságok és új kiadás feltöltése | `sh scripts/run.sh release` |
| GitHub: Aláíró kulcs feltöltése | `sh scripts/run.sh secrets` |
| HellCore: Soros konzol | `sh scripts/run.sh monitor` |
| HellCore: Lista / Tesztek / Takarítás | `sh scripts/run.sh list` / `test` / `clean` |

Windowson: `powershell -ExecutionPolicy Bypass -File scripts\run.ps1 build ...`

**Internet nélkül:** egyszer, internettel fordítsd le az összes eszközt. Ez mindent letölt, utána hálózat nélkül is megy.

### Kulcs

A repeater csak a beépített nyilvános kulcs (`repeater/keys/fuota_pubkey.h`) párjával aláírt frissítőcsomagot fogadja el. A repóban lévő
kulcs a HellCore sajátja. Saját kulcshoz töröld ezt a fájlt, futtasd a **FUOTA: Kulcs létrehozása** taskot, és csak utána fordíts.

A `fuota_release.key` a privát kulcs. A builder a `~/.hellcore/` mappából olvassa, tehát nem ebben a mappában van, és véletlenül sem tölthető fel. Ne add tovább, és készíts róla mentést: nélküle a kint lévő eszközök csak USB-n frissíthetők.

## Frissítőcsomag készítése és terjesztése

**Kiadás neve és build szám:** a b113 a **HellCore 13**, a b114 a HellCore 14, és így tovább. A buildernek mindig a teljes build számot add
meg (113), mert a repeaterek csak a sajátjuknál nagyobb számot fogadják el.

Példa: T114-es repeaterek frissítése b111-ről b112-re.

1. Nézd meg, mi fut az eszközökön: `fuota status`
2. Fordítsd le az új firmware-t **112**-es számmal.
3. A frissítőcsomagot a build is elkészíti, ha a kérdésre `i`-vel felelsz. Külön: **FUOTA: Frissítőcsomag készítése:** 111 → 112. A régi build fájljának is meg kell lennie az `out/repeater/b111` mappában.
4. **FUOTA: Frissítőcsomag feltöltése (seed):** USB-n egyetlen repeaterre.
5. A többi magától megy. Ellenőrzés minden eszközön: `fuota status`

Fontos:

- Az új build száma mindig nagyobb legyen, és egy számot ne fordíts le kétszer.
- Az `out/repeater` mappát ne töröld: a következő frissítőcsomaghoz pontosan a kint futó firmware kell.
- Minden eszköztípushoz külön frissítőcsomag kell.
- Egy frissítőcsomag csak egyetlen régi verzióról jó: minden kint futó régi verzióhoz készíts egyet.
- A letöltött frissítést a repeater 30–45 perc múlva telepíti, vagy azonnal a `fuota apply` parancsra.

Részletesen, hibakereséssel: [frissitocsomag_utmutato.txt](../frissitocsomag_utmutato.txt)

## GitHub

- **FUOTA tests:** minden kódfeltöltésnél lefut: tesztek és próbafordítás minden eszközre, titkok nélkül.
- **FUOTA release:** *Actions → FUOTA release → Run workflow*. Teszteli és lefordítja a firmware-t, majd release-t készít angol és magyar
  leírással. A build szám legyen nagyobb az előzőnél. Ha egy eszköz nem fordul le, semmi sem jelenik meg.
- **Frissítőcsomag (`.mcf`):** a `prev_build` mezőbe írd egy korábbi, itt kiadott build számát (`113`), másik MeshCore verziónál a teljes címkéjét (`v1.18.0-hcfb113`). Ehhez a `fuota_release.key` tartalma
  kerüljön a `FUOTA_SIGNING_KEY` secretbe (*Settings → Secrets and variables → Actions*). Magát a kulcsfájlt soha ne töltsd fel.
- **Helyben fordított firmware kiadása:** a **GitHub: Újdonságok és új kiadás feltöltése** task. Csak a megváltozott fájlokat tölti fel, a leírást a `CHANGELOG.md`-ből veszi ([GitHub CLI](https://cli.github.com) kell hozzá).

A repó mindig egy MeshCore verzió forrását tartalmazza; a többi kiadás forrása a [Releases](https://github.com/HellCore-Mesh/FUOTA-repeater/releases) oldalon, a címkéje alatt található.
Ugyanazt a build számot ne fordítsd le helyben és a GitHubon is: a frissítőcsomag csak a pontosan egyező firmware-hez jó.
