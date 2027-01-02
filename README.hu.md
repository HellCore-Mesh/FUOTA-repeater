[English](README.md) | **Magyar**

## Támogatás
Ha tetszik a munkám, fizess egy kávét: **[wise.com/pay/me/istvane132](https://wise.com/pay/me/istvane132)**

# HellCore FUOTA repeater

LoRán, node-ról node-ra frissíthető **MeshCore repeater** firmware és a hozzá tartozó builder.
A repóban a [MeshCore](https://github.com/meshcore-dev/MeshCore) 1.19.0-ra épülő változat forrása van. Kész firmware: [Releases](https://github.com/HellCore-Mesh/FUOTA-repeater/releases).

> **Nem nyílt forráskódú.** Használat csak a szerző írásos engedélyével, üzleti célra tilos: [LICENSE](LICENSE).

<!-- kiadas -->
## Legújabb kiadás

**[HellCore 17 – MeshCore 1.19.0 (b117)](https://github.com/HellCore-Mesh/FUOTA-repeater/releases/tag/v1.19.0-hcfb117)**

- **Javítva: `lowpower` alvás után süket maradhatott a repeater.** Az SX1262 rádió alvás közben elvesztette a frekvenciát és a modem beállításait, ezért újraindításig semmit nem hallott. A beállítások most megmaradnak, ébredéskor a firmware ellenőrzi őket, és ha mégis elvesztek, az eszköz magától újraindul.
- Az elalvás már nem szakítja félbe az éppen adott csomagot.
- Frissítés terjedése közben biztosabb a bejelentkezés: a belépés és a parancsok válasza a frissítés adatai előtt megy ki.
- ⚠️ Az alvás javítása szimulációban ellenőrzött, valódi eszközön még nem. A 116-os és régebbi buildeken maradjon kikapcsolva a `lowpower`.
<!-- /kiadas -->

## Mit tud

```
  PC ──USB──> első repeater ──LoRa──> szomszéd ──LoRa──> következő ...
```

- **Frissítés LoRán:** csak a régi és az új firmware különbsége megy át, aláírt csomagban (`.mcf`). USB-n egyetlen repeaterre kell feltölteni, a többi egymásnak adja tovább.
- **Aláírás-ellenőrzés:** csak a megfelelő kulccsal aláírt frissítést fogadja el.
- **Automatikus visszaállás:** ha az új firmware nem működik, a repeater magától visszatér a régire.
- **Irányított frissítés:** egy kiválasztott repeater távolról, több ugráson át is frissíthető, a **[HellCore FUOTA](https://github.com/HellCore-Mesh/HellCore-FUOTA-App)** linuxos programmal ([letöltés](https://github.com/HellCore-Mesh/HellCore-FUOTA-App/releases)).
- **Érzékelők és mély alvás:** DHT11, DS18B20 és I2C érzékelők, `lowpower` mód, parancsból beállítva.

**Eszközön tesztelve:** Heltec T114-en sikeres a LoRán terjedő és a távoli, irányított frissítés is. A Heltec T096 szintén sikeresen tesztelve.

## Eszközök

| Eszköz | Azonosító | Frissítőcsomag legfeljebb |
|---|---|---|
| Heltec T096 ✅ tesztelve | `heltec_t096` | 52 KB |
| Heltec T114 ✅ tesztelve | `heltec_t114` | 52 KB |
| RAK3401 + RAK13302 (1 W) + RAK19007 | `rak3401` | 52 KB |
| Heltec V4 (OLED) | `heltec_v4` | 512 KB |

## Letöltés és telepítés

A fájlok a [Releases](https://github.com/HellCore-Mesh/FUOTA-repeater/releases) oldalon vannak. A névből látszik, mihez valók: `v1.19.0-hcfb114` = MeshCore 1.19.0, 114-es build, azaz **HellCore 14**.

| Fájl | Mire jó |
|---|---|
| `.uf2` | T096, T114, RAK3401: első telepítés USB-n |
| `-merged.bin` | V4: első telepítés USB-n |
| `-ota.zip` | T096, T114, RAK3401: frissítés Bluetoothon, a `start ota` parancs után, Nordic DFU appal |
| `.bin` | V4: frissítés WiFin, a `start ota` parancs után |
| `.mcf` | frissítés LoRán, pontosan egy régi verzióról |

Az első telepítés mindig USB-n megy:

- **T096, T114, RAK3401:** nyomd meg kétszer gyorsan a RESET gombot, és másold a `.uf2` fájlt a megjelenő meghajtóra.
- **V4:** írd a `-merged.bin` fájlt a `0x0` címre, például esptool-lal.

**Telepítés után cseréld le az admin jelszót** (`password <új>`): a MeshCore alapjelszava minden eszközön `password`.

## Frissítés LoRán

1. Nézd meg, mi fut az eszközön: `fuota status`
2. Töltsd le az eszközhöz és a rajta futó buildhez való `.mcf` fájlt. A `b113-to-b114` a 113-asról (MeshCore 1.18.0) a 114-esre (MeshCore 1.19.0) frissít.
3. USB-n töltsd fel egyetlen repeaterre, a forrás mappájából: `sh scripts/run.sh upload --board heltec_t114 --file <fájl>.mcf`
4. A többi magától megy. Ellenőrzés: `fuota status`

## Amit tudni kell

- **Magától telepít:** az aláírt frissítést a repeater a letöltés után 30–45 perccel telepíti, irányított frissítésnél a kérésre azonnal. Kikapcsolás: `fuota auto off`; ezután csak a `fuota apply` telepít.
- **Továbbadja a frissítést:** a frissült repeater a szomszédainak is felajánlja a csomagot. Kikapcsolás: `fuota offer off`.
- **Kinek a frissítését fogadja el:** a kiadott firmware a HellCore kulcsával aláírt csomagokat. Saját kulcshoz saját firmware kell.
- ⚠️ T096, T114 és RAK3401 eszközön ne menjen el a táp a kb. 20 másodperces telepítés közben: utána csak USB-n javítható.

## Leírások

- [Parancsok](docs/COMMANDS.hu.md): a repeater összes parancsa
- [Firmware készítése](docs/BUILDING.hu.md): builder, kulcs, frissítőcsomag, kiadás GitHubon
- [Frissítőcsomag-útmutató](frissitocsomag_utmutato.txt): részletesen, hibakereséssel

## Licenc

Minden jog fenntartva: [LICENSE](LICENSE). A MeshCore és a többi átvett szoftver a saját licence alatt marad:
[THIRD-PARTY-LICENSES.txt](THIRD-PARTY-LICENSES.txt).

Copyright © 2026 HellCore-Mesh. Engedély kérése: [hellcore@zohomail.eu](mailto:hellcore@zohomail.eu)
