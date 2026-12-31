[English](COMMANDS.md) | **Magyar** · [Vissza a főoldalra](../README.hu.md)

# Parancsok

Kiadhatók USB-s soros konzolon (115200 baud), vagy a MeshCore appból, a repeater adminjaként belépve.
A 🔌 jelűek csak soros konzolon mennek. A `<...>` kötelező, a `[...]` elhagyható érték. A legtöbb `set` beállítás `get` paranccsal
kérdezhető le, pl. `get name`.

## Általános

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
| `start ota` | Frissítés telefonról: T096, T114, RAK3401 Bluetooth-on (`-ota.zip`), V4 WiFi-n (`.bin`) |
| `erase` 🔌 | ⚠️ Minden beállítást töröl |

## Beállítások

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

## Rádió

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

## Régiók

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

## GPS (ha van)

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

## Érzékelők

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

## Mély alvás

| Parancs | Mit csinál |
|---|---|
| `lowpower 5\|10\|15\|30\|60\|3h\|5h\|10h` | 60 mp múlva elalszik ennyi időre (perc vagy óra), aztán 5 percig ébren van, és ismétli |
| `lowpower off` | Kikapcsolás, az ébren töltött 5 percben |
| `lowpower` / `get lowpower` | Állapot |

## FUOTA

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

**Láb száma:** T096, T114, RAK3401: P0.x = x, P1.x = 32 + x. V4: a GPIO száma. A már használt lábakat a firmware nem engedi beállítani.
