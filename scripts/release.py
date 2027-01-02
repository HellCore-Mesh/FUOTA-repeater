#!/usr/bin/env python3
"""A kiadás címkéje, címe, kétnyelvű leírása és a frissítőcsomagok.
A workflow (.github/workflows/release.yml) és a helyi builder (scripts/builder.py release) is ezt használja.

  python3 scripts/release.py check --build 114 [--prev 113 | --prev v1.18.0-hcfb113]
  python3 scripts/release.py tag   --build 114
  python3 scripts/release.py title --build 114
  python3 scripts/release.py mcf   --build 114 --prev 113 --dist dist --old prev --key <fájl>
  python3 scripts/release.py notes --build 114 --dist dist > notes.md
"""
import argparse, glob, json, os, re, subprocess, sys, tempfile

TOP = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PREV_FILE = os.path.join(TOP, ".prev-tag")
REPO_URL = "https://github.com/HellCore-Mesh/FUOTA-repeater"
TESTED = {"heltec_t114": ("1.19.0",)}       # eszközön kipróbálva: board -> MeshCore verziók. Sikeres teszt után bővítsd.


def cfg(folder):
    with open(os.path.join(folder, "hellcore.json"), encoding="utf-8") as f:
        return json.load(f)


def boards(folder):
    with open(os.path.join(folder, "repeater", "boards.json"), encoding="utf-8") as f:
        return json.load(f)["boards"]


def number(label):
    """Build szám: 114, vagy pontozott 18.1.2 -> 180102 (ugyanaz a szabály, mint a builderben)."""
    p = str(label).strip().lstrip("bBvV").split(".")
    if len(p) > 3 or not all(re.fullmatch(r"[0-9]+", x) for x in p) or any(int(x) > 99 for x in p[1:]):
        raise ValueError("a build szám egész (114) vagy pontozott (18.1.2) legyen: %r" % label)
    p = [int(x) for x in p]
    n = p[0] if len(p) == 1 else (p + [0])[0] * 10000 + p[1] * 100 + (p + [0])[2]
    if not 0 < n < 2 ** 31:
        raise ValueError("hibás build szám: %r" % label)
    return n


def full_tag(label):
    """Teljes kiadáscímke (v1.18.0-hcfb113) -> (MeshCore verzió, build szám); sima build számra None.
    A prev_build így másik MeshCore verzió kiadására is mutathat."""
    m = re.fullmatch(r"[vV]?([0-9]+\.[0-9]+\.[0-9]+)-hcfb([0-9]+)", str(label).strip())
    return (m.group(1), number(m.group(2))) if m else None


def tag(folder, build):
    if full_tag(build):
        return "v%s-hcfb%d" % full_tag(build)
    return "v%s-hcfb%d" % (cfg(folder)["meshcore_version"], number(build))


def title(folder, build):
    n = number(build)
    name = "HellCore %d" % (n - 100) if 113 <= n < 1000 else "HellCore FUOTA"
    return "%s – MeshCore %s (b%s)" % (name, cfg(folder)["meshcore_version"], str(build).lstrip("bBvV"))


# ------------------------------------------------------------------ leírás
def news(folder, build, hu):
    """Az adott build újdonságai a CHANGELOG.md-ből (sorok listája; üres, ha nincs hozzá szakasz)."""
    p = os.path.join(folder, "CHANGELOG.md")
    if not os.path.isfile(p):
        return []
    with open(p, encoding="utf-8") as f:
        m = re.search(r"^## %d[ \t]*\n(.*?)(?=^## |\Z)" % number(build), f.read(), re.S | re.M)
    m = m and re.search(r"^### %s[ \t]*\n(.*?)(?=^### |\Z)" % ("Magyar" if hu else "English"), m.group(1), re.S | re.M)
    return m.group(1).strip().splitlines() if m else []


def files_table(folder, dist, hu):
    ids = {b["id"]: b["name"] for b in boards(folder)}
    kind = {".uf2": ("USB install", "Telepítés USB-n"), "-ota.zip": ("Bluetooth update", "Frissítés Bluetoothon"),
            "-merged.bin": ("First USB install", "Első telepítés USB-n"), ".bin": ("WiFi update", "Frissítés WiFin"),
            ".mcf": ("LoRa update package", "Frissítőcsomag LoRára")}
    out = ["| %s | %s | %s | %s |" % (("Eszköz", "Fájl", "Mire való", "Méret") if hu else ("Device", "File", "Purpose", "Size")), "|---|---|---|---|"]
    for bid, name in ids.items():
        for p in sorted(glob.glob(os.path.join(dist, "hellcore-%s-repeater-*" % bid))):
            ext = next((e for e in ("-ota.zip", "-merged.bin", ".uf2", ".bin", ".mcf") if p.endswith(e)), None)
            if ext:
                out.append("| %s | `%s` | %s | %.0f KB |" % (name, os.path.basename(p), kind[ext][hu], os.path.getsize(p) / 1024.0))
    return out


def notes(folder, build, _number=None, dist=None):
    c = cfg(folder)
    mv, sha = c["meshcore_version"], c["meshcore_ref"]
    tested = mv in TESTED["heltec_t114"]
    mcf = bool(glob.glob(os.path.join(dist, "*.mcf")))
    prev = ""       # melyik kiadásról indulnak a csomagok: a make_mcf írja le
    if mcf and os.path.isfile(PREV_FILE):
        with open(PREV_FILE, encoding="utf-8") as f:
            prev = f.read().strip()
    cross = bool(full_tag(prev)) and full_tag(prev)[0] != mv
    if tested:
        t_en = ("- ✅ **Heltec T114: tested successfully on real hardware**, both with updates spreading from node to node over LoRa and with "
                "a **directed remote update** aimed at a chosen repeater.\n- ✅ **Heltec T096: tested successfully on real hardware.**\n- ⚠️ RAK3401 and V4: not yet tested on hardware.")
        t_hu = ("- ✅ **Heltec T114: valódi eszközön sikeresen tesztelve**, a LoRán node-ról node-ra terjedő frissítéssel és a kiválasztott "
                "repeaterre küldött **távoli, irányított frissítéssel** is.\n- ✅ **Heltec T096: valódi eszközön sikeresen tesztelve.**\n- ⚠️ RAK3401 és V4: eszközön még nincs tesztelve.")
    else:
        t_en = ("- ✅ **Heltec T114:** updating over LoRa and **directed remote update** were tested successfully on real hardware with the "
                "MeshCore 1.19.0 edition, which uses the same FUOTA code.\n- ⚠️ This MeshCore %s edition itself has not been tested on hardware yet, "
                "on any device. Try it first on a repeater you can reach over USB." % mv)
        t_hu = ("- ✅ **Heltec T114:** a LoRás frissítés és a **távoli, irányított frissítés** valódi eszközön sikeresen tesztelve a MeshCore "
                "1.19.0-s kiadással, amely ugyanezt a FUOTA-kódot használja.\n- ⚠️ Maga ez a MeshCore %s-s kiadás eszközön még nincs tesztelve, "
                "egyik lapon sem. Először olyan repeateren próbáld ki, amelyhez USB-n hozzáférsz." % mv)
    n_en, n_hu = news(folder, build, False), news(folder, build, True)
    en = ["**[English](#english) | [Magyar](#magyar)**", "", "# English", "",
          "MeshCore **repeater** firmware that can be updated over LoRa, node to node, without visiting the site.", "",
          "- Base: [MeshCore %s](https://github.com/meshcore-dev/MeshCore/commit/%s) · build **%s** · firmware version `v%s-hcfb%d`" % (mv, sha, build, mv, number(build)),
          "- By **[HellCore-Mesh](https://github.com/HellCore-Mesh)**. Not open source: use, profit and sale only with written permission, see `LICENSE`.", "",
          *(["## What's new", ""] + n_en + [""] if n_en else []),
          "## Test status", "", t_en, "",
          "## What it does", "",
          "- **Update over LoRa:** only the difference between the old and the new firmware travels, in a signed package (`.mcf`).",
          "- **Node to node:** the package reaches the mesh over USB — uploaded to a seed repeater, or sent from a Companion radio with the HellCore FUOTA program — and the neighbours fetch it from each other.",
          "- **Directed update:** a chosen repeater can be updated through several hops, with every packet acknowledged. The PC program for this is not part of this release.",
          "- **Signature check:** only packages signed with the HellCore key are accepted.",
          "- **Automatic rollback:** if the new firmware does not start or hears no radio traffic, the old one comes back.",
          "- **Extras:** DHT11, DS18B20 and I2C sensors, deep sleep (`lowpower`), all set by command.", "",
          "## Files", ""] + files_table(folder, dist, 0) + ["",
          "`SHA256SUMS.txt` holds the checksums.", "",
          "## Installing", "",
          "1. **T096, T114, RAK3401:** press RESET twice quickly, then copy the `.uf2` file to the drive that appears.",
          "2. **V4:** write the `-merged.bin` file to address `0x0` (for example with esptool).",
          "3. **Change the admin password** right after installing: `password <new>`. The MeshCore default is `password` on every device.", "",
          "The first install is always over USB. Later: LoRa (`.mcf`), Bluetooth (`start ota` + `-ota.zip`) or, on the V4, WiFi (`start ota` + `.bin`).", "",
          "## Good to know before you install", "",
          "- Updates signed by HellCore are **installed automatically** 30–45 minutes after download, or at once when a directed update asks for it. "
          "Turn this off with `fuota auto off`; then only `fuota apply` installs.",
          "- An `.mcf` fits exactly one old build of one device type and one MeshCore edition. %s" % (
              ("Packages starting from `%s` are attached." % prev if prev else "Packages from the previous build are attached.") if mcf else "This release has none attached; use the files above."),
          ("- The attached packages move `%s` repeaters to MeshCore %s over LoRa. **This version change has not been tested on hardware yet**; "
           "try it first on a repeater you can reach over USB." % (prev, mv)) if cross else
          "- To move between MeshCore versions without a matching `.mcf`, install over USB, Bluetooth or WiFi.",
          "- On nRF52 devices do not cut the power during the install, which takes about 20 seconds.",
          "- Check the state with `fuota status`, go back with `fuota rollback`.", ""]
    hu = ["---", "", "# Magyar", "",
          "MeshCore **repeater** firmware, amely LoRán, node-ról node-ra frissíthető, helyszíni kiszállás nélkül.", "",
          "- Alap: [MeshCore %s](https://github.com/meshcore-dev/MeshCore/commit/%s) · build: **%s** · firmware-verzió: `v%s-hcfb%d`" % (mv, sha, build, mv, number(build)),
          "- Készítette: **[HellCore-Mesh](https://github.com/HellCore-Mesh)**. Nem nyílt forráskódú: felhasználni, hasznot húzni belőle és értékesíteni csak írásos engedéllyel szabad, lásd: `LICENSE`.", "",
          *(["## Újdonságok", ""] + n_hu + [""] if n_hu else []),
          "## Tesztek", "", t_hu, "",
          "## Mit tud", "",
          "- **Frissítés LoRán:** csak a régi és az új firmware különbsége megy át, aláírt csomagban (`.mcf`).",
          "- **Node-ról node-ra:** a csomag USB-n jut a hálózatba — vagy egy seed repeaterre töltve, vagy egy Companion rádióról a HellCore FUOTA programmal kiküldve —, a szomszédok pedig egymástól töltik le.",
          "- **Irányított frissítés:** egy kiválasztott repeater több ugráson át is frissíthető, csomagonkénti visszaigazolással. Az ehhez való PC-s program nem része a kiadásnak.",
          "- **Aláírás-ellenőrzés:** csak a HellCore kulcsával aláírt csomagot fogadja el.",
          "- **Automatikus visszaállás:** ha az új firmware nem indul el, vagy nem hall rádióforgalmat, visszatér a régi.",
          "- **További funkciók:** DHT11, DS18B20 és I2C érzékelők, mély alvás (`lowpower`), mind parancsból állítható.", "",
          "## Fájlok", ""] + files_table(folder, dist, 1) + ["",
          "Az ellenőrző összegek a `SHA256SUMS.txt` fájlban vannak.", "",
          "## Telepítés", "",
          "1. **T096, T114, RAK3401:** nyomd meg kétszer gyorsan a RESET gombot, majd másold az `.uf2` fájlt a megjelenő meghajtóra.",
          "2. **V4:** írd a `-merged.bin` fájlt a `0x0` címre (például esptool-lal).",
          "3. Telepítés után rögtön **cseréld le az admin jelszót**: `password <új>`. A MeshCore alapjelszava minden eszközön `password`.", "",
          "Az első telepítés mindig USB-n megy. Később: LoRán (`.mcf`), Bluetoothon (`start ota` + `-ota.zip`), V4-en WiFin (`start ota` + `.bin`).", "",
          "## Telepítés előtt tudd", "",
          "- A HellCore által aláírt frissítést a repeater a letöltés után 30–45 perccel **magától telepíti**, irányított frissítésnél a kérésre azonnal. "
          "Kikapcsolás: `fuota auto off`; ezután csak a `fuota apply` telepít.",
          "- Egy `.mcf` pontosan egy eszköztípus egy régi buildjéhez és egy MeshCore-kiadáshoz jó. %s" % (
              ("A `%s` kiadásról induló csomagok mellékelve." % prev if prev else "Az előző buildről induló csomagok mellékelve.") if mcf else "Ehhez a kiadáshoz nincs mellékelve; használd a fenti fájlokat."),
          ("- A mellékelt csomagok a `%s` kiadású repeatereket LoRán viszik át MeshCore %s-ra. **Ez a verzióváltás eszközön még nincs tesztelve**; "
           "először olyan repeateren próbáld ki, amelyhez USB-n hozzáférsz." % (prev, mv)) if cross else
          "- MeshCore verziót megfelelő `.mcf` nélkül USB-n, Bluetoothon vagy WiFin válts.",
          "- nRF52-es eszközön ne szakadjon meg a táp a kb. 20 másodperces telepítés közben.",
          "- Állapot: `fuota status`, visszalépés: `fuota rollback`.", "",
          "---", "", "© 2026 HellCore-Mesh · hellcore@zohomail.eu · %s · Third-party licences: `THIRD-PARTY-LICENSES.txt`" % REPO_URL]
    return "\n".join(en + hu) + "\n"


# ------------------------------------------------------------------ frissítőcsomagok
def pubkey(path):
    with open(path, encoding="utf-8") as f:
        return re.findall(r"0x[0-9a-f]{2}", f.read().lower())


def make_mcf(folder, build, prev, dist, old_dir, key):
    """Aláírt csomag minden eszközhöz, amelynek megvan a régi firmware-e. A kulcsnak a firmware-be épített nyilvános kulcs párjának kell lennie."""
    tool = [sys.executable, os.path.join(folder, "repeater", "overlay", "tools", "fuota", "fuota_tool.py")]
    with tempfile.TemporaryDirectory() as t:
        h = os.path.join(t, "pub.h")
        subprocess.run(tool + ["pubkey-header", "--key", key, "--header", h], check=True, stdout=subprocess.DEVNULL)
        if pubkey(h) != pubkey(os.path.join(folder, "repeater", "keys", "fuota_pubkey.h")):
            sys.exit("a FUOTA_SIGNING_KEY nem a repeater/keys/fuota_pubkey.h párja: a repeaterek elutasítanák a csomagot")
    made = 0
    mv = cfg(folder)["meshcore_version"]
    pmv, pnum = full_tag(prev) or (mv, number(prev))
    for b in boards(folder):
        ext = ".uf2" if b["platform"] == "nrf52" else ".bin"
        name = lambda m, n: "hellcore-%s-repeater-v%s-hcfb%d%s" % (b["id"], m, n, ext)
        old, new = os.path.join(old_dir, name(pmv, pnum)), os.path.join(dist, name(mv, number(build)))
        if not os.path.isfile(old) or not os.path.isfile(new):
            print("::warning::%s: nincs régi vagy új firmware, csomag nem készül" % b["id"])
            continue
        r = subprocess.run(tool + ["make", "--key", key, "--old", old, "--new", new, "--target", b["fuota"]["target"], "--from", str(pnum),
                                   "--to", str(number(build)), "--max-patch", str(b["fuota"]["max_patch"]), "--out",
                                   os.path.join(dist, "hellcore-%s-repeater-b%s-to-b%s.mcf" % (b["id"], pnum, build))])
        if r.returncode:
            print("::warning::%s: a csomag nem készült el (túl nagy a változás?), USB-n frissítendő" % b["id"])
        else:
            made += 1
    if not made:
        sys.exit("::error::egyetlen frissítőcsomag sem készült el")
    with open(PREV_FILE, "w", encoding="utf-8") as f:
        f.write(tag(folder, prev))
    print("%d frissítőcsomag készült" % made)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("cmd", choices=["check", "tag", "title", "notes", "mcf"])
    p.add_argument("--build", required=True)
    for x in ("--prev", "--dist", "--old", "--key"):
        p.add_argument(x, default="")
    a = p.parse_args()
    try:
        if full_tag(a.build):
            if a.cmd != "tag":
                raise ValueError("a build_number csak szám legyen, pl. 114")
        else:
            number(a.build)
        if a.prev and (full_tag(a.prev) or (0, number(a.prev)))[1] >= number(a.build):
            raise ValueError("a prev_build kisebb legyen, mint a build_number")
    except ValueError as e:
        sys.exit("::error::%s" % e)
    a.build, a.prev = (x.strip() if full_tag(x) else x.strip().lstrip("bBvV") for x in (a.build, a.prev))
    folder = TOP
    if a.cmd == "check":
        print("%s: %s" % (tag(folder, a.build), title(folder, a.build)))
    elif a.cmd == "tag":
        print(tag(folder, a.build))
    elif a.cmd == "title":
        print(title(folder, a.build))
    elif a.cmd == "notes":
        sys.stdout.write(notes(folder, a.build, dist=a.dist))
    else:
        make_mcf(folder, a.build, a.prev, a.dist, a.old, a.key)


if __name__ == "__main__":
    main()
