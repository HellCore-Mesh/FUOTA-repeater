# Újdonságok / What's new

Kiadásonként egy szakasz: a build száma, alatta az angol és a magyar rész. A feltöltő ebből írja a kiadás leírását és a README elejét.

## 117

### English

- **Fixed: a repeater could stay deaf after `lowpower` sleep.** The SX1262 radio lost its frequency and modem settings while asleep, so the repeater heard nothing until it was restarted. The settings are now kept, checked on waking, and the device restarts by itself if they were lost.
- A packet being transmitted is no longer cut off by going to sleep.
- Logging in while an update is spreading is more reliable: login and command replies are sent before update data.
- ⚠️ The sleep fix has been checked in simulation, not yet on real hardware. On build 116 and older keep `lowpower` turned off.

### Magyar

- **Javítva: `lowpower` alvás után süket maradhatott a repeater.** Az SX1262 rádió alvás közben elvesztette a frekvenciát és a modem beállításait, ezért újraindításig semmit nem hallott. A beállítások most megmaradnak, ébredéskor a firmware ellenőrzi őket, és ha mégis elvesztek, az eszköz magától újraindul.
- Az elalvás már nem szakítja félbe az éppen adott csomagot.
- Frissítés terjedése közben biztosabb a bejelentkezés: a belépés és a parancsok válasza a frissítés adatai előtt megy ki.
- ⚠️ Az alvás javítása szimulációban ellenőrzött, valódi eszközön még nem. A 116-os és régebbi buildeken maradjon kikapcsolva a `lowpower`.
