[English](README.md) | **Magyar**


## Támogatás
Ha tetszik a munkám, fizess egy kávét: **[wise.com/pay/me/istvane132](https://wise.com/pay/me/istvane132)**

# HellCore FUOTA – MeshCore 1.19.0

LoRán, node-ról node-ra frissíthető **MeshCore repeater** firmware és a hozzá tartozó builder.
Alap: [MeshCore](https://github.com/meshcore-dev/MeshCore) 1.19.0.

> **Nem nyílt forráskódú.** Használat csak a szerző írásos engedélyével, üzleti célra tilos: [LICENSE](LICENSE).

```
  PC ──USB──> első repeater ──LoRa──> szomszéd ──LoRa──> következő ...
```

- A PC a régi és az új firmware különbségéből aláírt csomagot (frissítőcsomagot, `.mcf`) készít.
- USB-n egyetlen repeaterre kell feltölteni. A többi LoRán adja tovább, ellenőrzi és telepíti.
- Csak a megfelelő kulccsal aláírt frissítést fogadja el.
- Ha az új firmware nem működik, a repeater magától visszaáll a régire.
- Kiválasztott repeater távolról, több ugráson át, irányítottan is frissíthető. A hozzá való PC-s program nincs ebben a repóban.
- Az aláírt frissítést alapból magától telepíti; kikapcsolás: `fuota auto off`.
- Külső érzékelők (DHT11, DS18B20, I2C) és mély alvás, parancsból beállítva.

**Eszközön tesztelve:** Heltec T114-en sikeres a LoRán terjedő és a távoli, irányított frissítés is.

## Eszközök

| Eszköz | Azonosító | Frissítőcsomag legfeljebb |
|---|---|---|
| Heltec T096 | `heltec_t096` | 52 KB |
| Heltec T114 ✅ tesztelve | `heltec_t114` | 52 KB |
| RAK3401 + RAK13302 (1 W) + RAK19007 | `rak3401` | 52 KB |
| Seeed SenseCAP T1000-E | `t1000e` | 48 KB |
| Heltec V4 (OLED) | `heltec_v4` | 512 KB |

## Telepítés az eszközre

Az első telepítés mindig USB-n megy, utána már LoRán is frissíthető.

- **T096, T114, T1000-E, RAK3401:** nyomd meg kétszer gyorsan a RESET gombot, és másold a `.uf2` fájlt a megjelenő meghajtóra.
- **V4:** írd a `-merged.bin` fájlt a `0x0` címre (esptool, vagy a **FUOTA: Flash (repeater)** task).

**Telepítés után cseréld le az admin jelszót** (`password <új>`): a MeshCore alap jelszava minden eszközön `password`.

> ⚠️ T096, T114, T1000-E és RAK3401 eszközön ne menjen el a táp a kb. 20 másodperces telepítés közben: utána csak USB-n javítható.

## Firmware készítése

Kell hozzá: VS Code, vagy csak egy terminál. A többit a builder telepíti.

1. Egyszer, ebben a mappában: `python3 scripts/builder.py ci` (létrehozza a VS Code taskokat).
   VS Code: *File → Open Folder…* → ez a mappa (`1.19`). A **HellCore: Telepítés (setup)** magától elindul; ha a VS Code rákérdez, engedélyezd.
2. Saját hálózathoz készíts saját kulcsot (lásd: [Kulcs](#kulcs)).
3. **Ctrl+Shift+B → FUOTA: Build (repeater)** → eszköz → build szám. A kész fájl: `out/repeater/b<szám>/`
4. A builder a fordítás előtt megkérdezi, készüljön-e frissítőcsomag is. A régi verziót az `out/repeater` mappából keresi ki:
   `i` = az előző verzióról, `m` = minden ott lévő régi verzióról, `n` = nem. Nem VS Code-ból: `--mcf prev`, `all` vagy `no`.

| Kész fájl | Mire jó |
|---|---|
| `.uf2` | T096, T114, T1000-E, RAK3401: telepítés USB-n |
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
| GitHub: Release a kész buildből | `sh scripts/run.sh release --build 112` |
| HellCore: Soros konzol | `sh scripts/run.sh monitor` |
| HellCore: Lista / Tesztek / Takarítás | `sh scripts/run.sh list` / `test` / `clean` |

Windowson: `powershell -ExecutionPolicy Bypass -File scripts\run.ps1 build ...`

**Internet nélkül:** egyszer, internettel fordítsd le az összes eszközt. Ez mindent letölt, utána hálózat nélkül is megy.

### Kulcs

A repeater csak a beépített nyilvános kulcs (`repeater/keys/fuota_pubkey.h`) párjával aláírt frissítőcsomagot fogadja el. A repóban lévő
kulcs a HellCore sajátja. Saját kulcshoz töröld ezt a fájlt, futtasd a **FUOTA: Kulcs létrehozása** taskot, és csak utána fordíts.

A `fuota_release.key` a privát kulcs. Helye ez a mappa vagy az eggyel feljebbi; a `.gitignore` kizárja. Ne add tovább, és készíts róla mentést: nélküle a kint lévő eszközök csak USB-n frissíthetők.

## Frissítés LoRán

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

Részletesen, hibakereséssel: [frissitocsomag_utmutato.txt](frissitocsomag_utmutato.txt)

## Parancsok

Kiadhatók USB-s soros konzolon (115200 baud), vagy a MeshCore appból, a repeater adminjaként belépve.
A 🔌 jelűek csak soros konzolon mennek. A `<...>` kötelező, a `[...]` elhagyható érték. A legtöbb `set` beállítás `get` paranccsal
kérdezhető le, pl. `get name`.

### Általános

| Parancs | Mit csinál |
|---|---|
| `ver` | Firmware-verzió és build dátuma |
| `board` | A lap neve |
| `power` | USB- és napelemes táp állapota |
| `reboot` | Újraindítás |
| `clkreboot` | Óra visszaállítása, majd újraindítás |
| `poweroff` / `shutdown` | Kikapcsolás (gombbal vagy USB-vel indul újra) |
| `advert` | Hirdetés küldése az egész hálózatra |
| `advert.zerohop` | Hirdetés csak a közvetlen szomszédoknak |
| `clock` | Pontos idő (UTC) |
| `clock sync` | Óra beállítása az app idejére |
| `time <epoch>` | Óra beállítása Unix-időre |
| `neighbors` | Szomszédok listája |
| `neighbor.remove <pubkey>` | Szomszéd törlése |
| `discover.neighbors` | Szomszédok keresése |
| `tempradio <freq>,<bw>,<sf>,<cr>,<perc>` | Ideiglenes rádióbeállítás ennyi percre |
| `password <új>` | Admin jelszó cseréje |
| `clear stats` | Statisztikák nullázása |
| `setperm <pubkey> <jog>` | Kliens jogosultsága (0 = törlés) |
| `get acl` 🔌 | Jogosultsági lista |
| `stats-packets` / `stats-radio` / `stats-core` 🔌 | Statisztikák |
| `log start` / `log stop` / `log erase` | Csomagnapló be / ki / törlés |
| `log` 🔌 | Csomagnapló kiírása |
| `powersaving [on\|off]` | A MeshCore energiatakarékos módja; érték nélkül az állapota |
| `start ota` | Frissítés telefonról: T096, T114, T1000-E, RAK3401 Bluetooth-on (`-ota.zip`), V4 WiFi-n (`.bin`) |
| `erase` 🔌 | ⚠️ Minden beállítást töröl |

### Beállítások

| Parancs | Mit csinál |
|---|---|
| `set name <név>` | A node neve |
| `set lat <fok>` / `set lon <fok>` | Koordináták |
| `set advert.loc none\|share\|prefs` | Hirdetett hely: semmi / GPS / a beállított koordináta |
| `set advert.interval <perc>` | Helyi hirdetés, 60–240 perc (0 = ki) |
| `set flood.advert.interval <óra>` | Hálózati hirdetés, 3–168 óra |
| `set repeat on\|off` | Továbbítás be / ki |
| `set flood.max <0-64>` | Csomagok legnagyobb ugrásszáma |
| `set flood.max.unscoped <0-64>` | Ugráshatár régió nélküli csomagokra |
| `set flood.max.advert <0-64>` | Ugráshatár hirdetésekre |
| `set loop.detect off\|minimal\|moderate\|strict` | Hurokfelismerés szigorúsága |
| `set guest.password <jelszó>` | Vendég jelszó |
| `set ro.password [jelszó]` | Csak olvasási jelszó (üres = ki) |
| `set allow.read.only on\|off` | Csak olvasó belépés engedése |
| `set owner.info <szöveg>` | Tulajdonos adatai |
| `set prv.key <hex>` | Privát kulcs cseréje (utána újraindítás) |
| `get prv.key` 🔌 | Privát kulcs kiírása |
| `set adc.multiplier <n>` | Akkufeszültség-mérés kalibrálása |
| `set extra.sf <sf>[,<sf>...]` | További SF-ek vétele, ha a rádió tudja |
| `get public.key` / `get role` / `get bootloader.ver` | Csak lekérdezhető adatok |
| `get pwrmgt.support` / `.source` / `.bootreason` / `.bootmv` | Tápkezelés adatai |

### Rádió

| Parancs | Mit csinál |
|---|---|
| `get radio` | Frekvencia, sávszélesség, SF, CR |
| `set radio <freq>,<bw>,<sf>,<cr>` | Rádióbeállítás, pl. `869.525,250,11,5` (utána újraindítás) |
| `get freq` | Frekvencia |
| `set freq <MHz>` 🔌 | Csak a frekvencia |
| `set tx <dBm>` | Adóteljesítmény |
| `set af <0-9>` | Adásidő-szorzó |
| `set dutycycle <1-100>` | Adásidő felső korlátja, % |
| `set int.thresh <n>` | Interferencia-küszöb |
| `set cad on\|off` | Csatorna figyelése adás előtt |
| `set radio.rxgain on\|off` | Nagyobb vételi erősítés |
| `set radio.fem.rxgain on\|off` | A LoRa-erősítő vételi fokozata (T096 / V4) |
| `set rxdelay <0-20>` | Vételi késleltetés |
| `set txdelay <0-2>` / `set direct.txdelay <0-2>` | Továbbítás késleltetése |
| `set agc.reset.interval <mp>` | AGC-visszaállítás időköze |
| `set path.hash.mode 0\|1\|2` | Útvonal-azonosító hossza |
| `set multi.acks <n>` | Többszörös nyugtázás |

### Régiók

| Parancs | Mit csinál |
|---|---|
| `region` | Régiók listája |
| `region def <definíció>` | Régiók megadása egy sorban |
| `region load` 🔌 | Betöltés több sorban, üres sor zárja |
| `region save` | Mentés |
| `region put <név> [szülő]` / `region remove <név>` | Régió felvétele / törlése |
| `region allowf <név>` / `region denyf <név>` | Továbbítás engedése / tiltása a régióban |
| `region get <név>` | Régió adatai |
| `region home [név]` | Saját régió |
| `region default [név\|<null>]` | Alapértelmezett régió |
| `region list allowed\|denied` | Engedett / tiltott régiók |

### GPS (ha van)

| Parancs | Mit csinál |
|---|---|
| `gps` / `gps on` / `gps off` / `gps once` | Állapot / be / ki / egyszeri mérés |
| `gps fix` / `gps fix_stats` | Utolsó helyzet / statisztika |
| `gps period [perc]` | Időszakos mód |
| `gps firstfix [mp]` | Az első helymeghatározás időkorlátja |
| `gps sync` | Óra beállítása GPS-ről |
| `gps setloc` | A GPS-helyzet mentése saját helyként |
| `gps advert [none\|share\|prefs]` | Hirdetett hely forrása |
| `gps guard [on\|off\|accept]` / `gps fence [m]` / `gps ref` | Elmozdulás figyelése |
| `gps diag` | Hibakeresési adatok |

### Érzékelők

| Parancs | Mit csinál |
|---|---|
| `set sensor.dht_pin <láb>\|off` | DHT11 lába |
| `set sensor.ds18_pin <láb>\|off` | DS18B20 lába, legfeljebb 4 hőmérő |
| `set sensor.i2c on\|off` | I2C-érzékelők (BME280, SHT4x …) a telemetriába |
| `set sensor.pwr_pin <láb>\|off` | Az érzékelők tápja, csak méréskor kapcsol be |
| `set sensor.pwr_pin <láb> low` | Ugyanez, alacsony szintre kapcsolva |
| `set sensor.interval <1-1440>` | Mérési időköz, perc (alap: 30) |
| `set sensor.samples <1-10>` | Minták száma mérésenként (alap: 5) |
| `set sensor.warmup <0-10000>` | Várakozás a táp bekapcsolása után, ms (alap: 2000) |
| `get sensor` / `get sensor.data` | Beállítások / utolsó mérés |
| `sensor read` | Mérés most (kb. fél perc) |
| `sensor list` / `sensor get <kulcs>` / `sensor set <kulcs> <érték>` | A MeshCore saját érzékelő-beállításai |

### Mély alvás

| Parancs | Mit csinál |
|---|---|
| `lowpower 5\|10\|15\|30\|60\|3h\|5h\|10h` | 60 mp múlva elalszik ennyi időre (perc vagy óra), aztán 5 percig ébren van, és ismétli |
| `lowpower off` | Kikapcsolás, az ébren töltött 5 percben |
| `lowpower` / `get lowpower` | Állapot |

### FUOTA

| Parancs | Mit csinál |
|---|---|
| `fuota status` | Build, frissítőcsomag, letöltött lapok, szerep, a letöltés százaléka |
| `fuota apply` | A letöltött frissítés telepítése most |
| `fuota auto on\|off\|<perc>` | Automatikus telepítés / késleltetése (alap: 30 perc) |
| `fuota offer now\|off\|<perc>` | Ajánlás most / soha / ennyi percenként (alap: 10) |
| `fuota duty <1-100>` | Adásidő-korlát ezrelékben (alap: 70 = 7 %) |
| `fuota cancel` | A tárolt frissítőcsomag törlése |
| `fuota confirm` | Próbaindítás kézi megerősítése |
| `fuota rollback` | Vissza az előző firmware-re; az automatikus telepítést is kikapcsolja |
| `fuota hash <méret>` | A futó firmware ellenőrző összege |
| `fuota pubkey` | A beépített nyilvános kulcs |

**Láb száma:** T096, T114, T1000-E, RAK3401: P0.x = x, P1.x = 32 + x. V4: a GPIO száma. A már használt lábakat a firmware nem engedi beállítani.

## GitHub

- **FUOTA tests:** minden kódfeltöltésnél lefut: tesztek és próbafordítás minden eszközre, titkok nélkül.
- **FUOTA release:** *Actions → FUOTA release → Run workflow*. Teszteli és lefordítja a firmware-t, majd release-t készít angol és magyar
  leírással. A build szám legyen nagyobb az előzőnél. Ha egy eszköz nem fordul le, semmi sem jelenik meg.
- **Frissítőcsomag (`.mcf`):** a `prev_build` mezőbe írd egy korábbi, itt kiadott build számát (`113`), másik MeshCore verziónál a teljes címkéjét (`v1.18.0-hcfb113`). Ehhez a `fuota_release.key` tartalma
  kerüljön a `FUOTA_SIGNING_KEY` secretbe (*Settings → Secrets and variables → Actions*). Magát a kulcsfájlt soha ne töltsd fel.
- **Helyben fordított firmware kiadása:** a **GitHub: Release a kész buildből** task ([GitHub CLI](https://cli.github.com) kell hozzá).

A repó mindig egy MeshCore verzió forrását tartalmazza; a többi kiadás forrása a [Releases](https://github.com/HellCore-Mesh/FUOTA-repeater/releases) oldalon, a címkéje alatt található.
Ugyanazt a build számot ne fordítsd le helyben és a GitHubon is: a frissítőcsomag csak a pontosan egyező firmware-hez jó.

## Licenc

Minden jog fenntartva: [LICENSE](LICENSE). A MeshCore és a többi átvett szoftver a saját licence alatt marad:
[THIRD-PARTY-LICENSES.txt](THIRD-PARTY-LICENSES.txt).

Copyright © 2026 HellCore-Mesh. Engedély kérése: [hellcore@zohomail.eu](mailto:hellcore@zohomail.eu)
