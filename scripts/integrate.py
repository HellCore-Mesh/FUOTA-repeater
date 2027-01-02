#!/usr/bin/env python3
"""
HellCore FUOTA builder – beépítés egy tiszta meshcore-dev/MeshCore checkoutba:
  * FUOTA (src/helpers/fuota), külső érzékelők és lowpower (src/helpers/hcext) a repeaterbe;
  * minden boardra egy 'hc_<board>_fuota' PlatformIO env;
  * a verzió: <MeshCore verzió>-hcfb<build>, pl. v1.19.0-hcfb111.

  python3 scripts/integrate.py --meshcore .build/meshcore --build 124 [--only heltec_v4,rak3401]
A végén minden env-hez kiír egy sort:  ENV <board> <szerep> <env> <platform> <verzió>
"""
import argparse
import configparser, glob, json, os, re, shutil, sys

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
sys.path.insert(0, HERE)
from boards import load_boards  # noqa: E402
VERSION = json.load(open(os.path.join(REPO, "hellcore.json"), encoding="utf-8"))["version"]


def die(msg):
    sys.exit("integrate.py: HIBA: " + msg)


def edit(path, old, new):
    s = open(path, encoding="utf-8").read()
    if old not in s:
        die("beillesztési pont nem található: %s (változott a MeshCore? tegyél régebbi commitot a hellcore.json meshcore_ref-be):\n%s"
            % (path, old[:140]))
    open(path, "w", encoding="utf-8").write(s.replace(old, new, 1))


def resub(path, pattern, repl, what, count=1):
    s = open(path, encoding="utf-8").read()
    s2, n = re.subn(pattern, repl, s, count=count)
    if n == 0:
        die("beillesztési pont nem található: %s – %s (változott a MeshCore?)" % (path, what))
    open(path, "w", encoding="utf-8").write(s2)


def func_end(s, sig_regex, path):
    """A függvény záró '}' indexe (kapcsos zárójel párosítással)."""
    m = re.search(sig_regex, s)
    if not m:
        die("függvény nem található: %s (%s)" % (sig_regex, path))
    depth, i = 0, s.index("{", m.start())
    while True:
        if s[i] == "{":
            depth += 1
        elif s[i] == "}":
            depth -= 1
            if depth == 0:
                return i
        i += 1


# =============================================================== források
def ui_file(mc):
    """A repeater kijelzőjének forrása: MeshCore 1.18-ban a simple_repeater mappában, 1.19-től a szerverek közös mappájában."""
    p = os.path.join(mc, "examples/simple_repeater/UITask.cpp")
    return p if os.path.isfile(p) else os.path.join(mc, "src/helpers/ui/server/UITask.cpp")


def copy_into(src, dst):
    shutil.rmtree(dst, ignore_errors=True)
    shutil.copytree(os.path.join(REPO, *src.split("/")), dst)


def install_sources(mc, pubkey):
    copy_into("repeater/overlay/hcobs_src", os.path.join(mc, "src/helpers/hcobs"))      # verziójelzés a hirdetésben
    copy_into("repeater/overlay/fuota_src", os.path.join(mc, "src/helpers/fuota"))
    shutil.copy(pubkey, os.path.join(mc, "src/helpers/fuota", "fuota_pubkey.h"))
    copy_into("repeater/overlay/hcext_src", os.path.join(mc, "src/helpers/hcext"))
    copy_into("repeater/overlay/tools/fuota", os.path.join(mc, "tools/fuota"))


# =============================================================== FUOTA (a meshcore-fuota scriptből)
FUOTA_IF = "#if " + " || ".join("defined(%s)" % b["fuota"]["device"] for b in
                                load_boards()["boards"] if b.get("fuota"))


def check_fuota_boards(b):
    """A FuotaBoards.h eszközblokkja egyezzen a boards.json-nal (célnév, slot, lapok száma)."""
    f, p = b["fuota"], os.path.join(REPO, "repeater", "overlay", "fuota_src", "FuotaBoards.h")
    m = re.search(r"^#(?:el)?if defined\(%s\)\n((?:  #define [^\n]*\n)+)" % re.escape(f["device"]), open(p, encoding="utf-8").read(), re.M)
    if not m:
        die("nincs #if defined(%s) blokk a FuotaBoards.h-ban" % f["device"])
    got = dict(re.findall(r"#define (\w+)\s+(\S+)", m.group(1)))
    want = {"FUOTA_TARGET": '"%s"' % f["target"], "FUOTA_MAX_PAGES": str(f["max_pages"])}
    if b["platform"] == "nrf52":
        want.update(FUOTA_SLOT_A=f["slot_a"], FUOTA_SLOT_SIZE=f["slot_size"])
    if got != want:
        die("%s: a FuotaBoards.h (%s) és a boards.json (%s) eltér" % (f["device"], got, want))


def wire_fuota_repeater(mc):
    rp = os.path.join(mc, "examples/simple_repeater")
    H, C = os.path.join(rp, "MyMesh.h"), os.path.join(rp, "MyMesh.cpp")
    M, U = os.path.join(rp, "main.cpp"), ui_file(mc)
    if "fuota/FuotaBoard.h" in open(H, encoding="utf-8").read():
        print("repeater already wired, skipping")
        return
    edit(H, '#include "RateLimiter.h"\n',
         '#include "RateLimiter.h"\n\n#ifdef MESHCORE_FUOTA\n  #include <helpers/fuota/FuotaBoard.h>\n#endif\n')
    edit(H, '  void onControlDataRecv(mesh::Packet* packet) override;\n',
         '  void onControlDataRecv(mesh::Packet* packet) override;\n'
         '#ifdef MESHCORE_FUOTA\n  void onRawDataRecv(mesh::Packet* packet) override;\n#endif\n')
    edit(H, '  bool hasPendingWork() const;\n',
         '  bool hasPendingWork() const;\n\n#ifdef MESHCORE_FUOTA\n'
         '  FuotaBoardPlatform* fuota_pf = NULL;\n  FuotaManager* fuota = NULL;\n'
         '  const char* getFuotaStatus() { return fuota ? fuota->uiStatus() : ""; }\n#endif\n')

    # MyMesh::begin(): create the manager at the end of the function
    s = open(C, encoding="utf-8").read()
    m = re.search(r"void MyMesh::begin\(FILESYSTEM \*\s*fs\)\s*\{", s)
    if not m:
        die("MyMesh::begin not found")
    depth, i = 0, m.end() - 1
    while True:
        if s[i] == "{":
            depth += 1
        elif s[i] == "}":
            depth -= 1
            if depth == 0:
                break
        i += 1
    s = s[:i] + ('\n#ifdef MESHCORE_FUOTA\n'
                 '  fuota_pf = new FuotaBoardPlatform(*this, radio_driver, *getRNG());\n'
                 '  fuota = new FuotaManager(*fuota_pf, fuota_pf->layout(), FUOTA_TARGET, FUOTA_BUILD, fuota_pubkey());\n'
                 '  fuota->setNodeId(self_id.pub_key);\n'
                 '  fuota->begin();\n#endif\n') + s[i:i + 1] + (
                 '\n\n#ifdef MESHCORE_FUOTA\nvoid MyMesh::onRawDataRecv(mesh::Packet* packet) {\n'
                 '  if (fuota) fuota->onRawData(packet->payload, packet->payload_len);\n}\n#endif') + s[i + 1:]
    open(C, "w", encoding="utf-8").write(s)

    edit(C, '  // handle ACL related commands\n',
         '#ifdef MESHCORE_FUOTA\n'
         '  if (fuota && memcmp(command, "fuota", 5) == 0 && (command[5] == 0 || command[5] == \' \')) {\n'
         '    fuota->handleCommand(command, reply, sender_timestamp == 0);   // load/write only via USB serial\n'
         '    return;\n  }\n#endif\n\n  // handle ACL related commands\n')
    s = open(C, encoding="utf-8").read()
    m = re.search(r"void MyMesh::loop\(\)\s*\{\n", s)
    if not m:
        die("MyMesh::loop not found")
    s = s[:m.end()] + '#ifdef MESHCORE_FUOTA\n  if (fuota) fuota->loop();\n#endif\n' + s[m.end():]
    m = re.search(r"bool MyMesh::hasPendingWork\(\) const\s*\{\n", s)
    if not m:
        die("MyMesh::hasPendingWork not found")
    s = s[:m.end()] + '#ifdef MESHCORE_FUOTA\n  if (fuota && fuota->busy()) return true;\n#endif\n' + s[m.end():]
    m = re.search(r"mesh::DispatcherAction MyMesh::onRecvPacket\(mesh::Packet\s*\*\s*pkt\)\s*\{\n", s)
    if not m:
        die("MyMesh::onRecvPacket not found")
    s = s[:m.end()] + ('#ifdef MESHCORE_FUOTA\n  if (fuota) fuota->notePacket();   // radio works (trial boot)\n'
                        '  if (fuota && pkt->isRouteFlood() && pkt->getPayloadType() == PAYLOAD_TYPE_GRP_DATA && pkt->payload_len > FUOTA_FLOOD_HDR\n'
                        "      && pkt->payload[0] == FUOTA_FLOOD_CH && pkt->payload[1] == 'H' && pkt->payload[2] == 'C') {\n"
                        '    fuota->onFloodData(&pkt->payload[FUOTA_FLOOD_HDR], pkt->payload_len - FUOTA_FLOOD_HDR, pkt->path, (uint8_t)pkt->path_len);\n'
                        '  }\n#endif\n') + s[m.end():]
    open(C, "w", encoding="utf-8").write(s)

    s = open(M, encoding="utf-8").read()
    m = re.search(r"MyMesh the_mesh\([^;]*\);\n", s)
    if not m:
        die("the_mesh not found in main.cpp")
    s = s[:m.end()] + '\n#ifdef MESHCORE_FUOTA\nconst char* fuota_ui_status() { return the_mesh.getFuotaStatus(); }\n#endif\n' + s[m.end():]
    m = re.search(r"void setup\(\)\s*\{\n", s)
    if not m:
        die("setup() not found in main.cpp")
    s = s[:m.end()] + '#ifdef MESHCORE_FUOTA\n  fuota_early_boot();   // trial boot counter / automatic rollback\n#endif\n' + s[m.end():]
    open(M, "w", encoding="utf-8").write(s)

    s = open(U, encoding="utf-8").read()
    m = re.search(r"^\w+ UITask::renderCurrScreen", s, re.M)      # 1.18-ig void, 1.19-től long
    if not m:
        die("UITask::renderCurrScreen not found")
    i = m.start()
    s = s[:i] + "#ifdef MESHCORE_FUOTA\nextern const char* fuota_ui_status();\n#endif\n\n" + s[i:]
    open(U, "w", encoding="utf-8").write(s)
    edit(U, '    sprintf(tmp, "BW: %03.2f CR: %d", _node_prefs->bw, _node_prefs->cr);\n    _display->print(tmp);\n',
         '    sprintf(tmp, "BW: %03.2f CR: %d", _node_prefs->bw, _node_prefs->cr);\n    _display->print(tmp);\n'
         '\n#ifdef MESHCORE_FUOTA\n    _display->setCursor(0, 40);   // FUOTA state line\n'
         '    _display->print(fuota_ui_status());\n#endif\n')


def wire_hcext(mc):
    """FUOTA repeater: érzékelők és lowpower a CLI-ből, telemetria, kijelző sor (repeater/overlay/hcext_src/HcExt.h)."""
    rp = os.path.join(mc, "examples/simple_repeater")
    H, C = os.path.join(rp, "MyMesh.h"), os.path.join(rp, "MyMesh.cpp")
    M, U = os.path.join(rp, "main.cpp"), ui_file(mc)
    if "hcext/HcExt.h" in open(H, encoding="utf-8").read():
        print("hcext already wired, skipping")
        return
    edit(H, '#include "RateLimiter.h"\n',
         '#include "RateLimiter.h"\n\n#ifdef MESHCORE_HCEXT\n  #include <helpers/hcext/HcExt.h>\n#endif\n')
    edit(H, '  bool hasPendingWork() const;\n',
         '  bool hasPendingWork() const;\n\n#ifdef MESHCORE_HCEXT\n  HcExt hcx;\n'
         '  const char* getHcStatus() { return hcx.uiStatus(); }\n#endif\n')

    s = open(C, encoding="utf-8").read()
    m = re.search(r"void MyMesh::begin\(FILESYSTEM \*\s*fs\)\s*\{", s)
    if not m:
        die("MyMesh::begin not found")
    depth, i = 0, m.end() - 1
    while True:
        if s[i] == "{":
            depth += 1
        elif s[i] == "}":
            depth -= 1
            if depth == 0:
                break
        i += 1
    s = s[:i] + '\n#ifdef MESHCORE_HCEXT\n  hcx.begin(_fs);\n#endif\n' + s[i:]
    open(C, "w", encoding="utf-8").write(s)

    edit(C, '  // handle ACL related commands\n',
         '#ifdef MESHCORE_HCEXT\n'
         '  if (hcx.handleCommand(command, reply)) return;   // set sensor.* / get sensor* / sensor read / lowpower\n'
         '#endif\n\n  // handle ACL related commands\n')
    s = open(C, encoding="utf-8").read()
    m = re.search(r"void MyMesh::loop\(\)\s*\{\n", s)
    if not m:
        die("MyMesh::loop not found")
    s = s[:m.end()] + ('#ifdef MESHCORE_HCEXT\n  {\n    bool fuota_trial = false;\n'
                       '  #ifdef MESHCORE_FUOTA\n    fuota_trial = fuota && fuota->inTrial();\n  #endif\n'
                       '    // lowpower: here it may sleep; a packet still on air counts as queued too\n'
                       '    hcx.loop(_mgr->getOutboundTotal() > 0 || !_radio->isInRecvMode(), fuota_trial);\n  }\n#endif\n') + s[m.end():]
    m = re.search(r"bool MyMesh::hasPendingWork\(\) const\s*\{\n", s)
    if not m:
        die("MyMesh::hasPendingWork not found")
    s = s[:m.end()] + '#ifdef MESHCORE_HCEXT\n  if (hcx.busy()) return true;   // sensor measurement in progress\n#endif\n' + s[m.end():]
    open(C, "w", encoding="utf-8").write(s)
    # no sensor data until enabled from the CLI: I2C sensors only after 'set sensor.i2c on',
    # DHT11 / DS18B20 only after their pin is set; battery + MCU temperature always
    edit(C, '    sensors.querySensors(perm_mask, telemetry);\n',
         '#ifdef MESHCORE_HCEXT\n    sensors.querySensors(hcx.i2cMask(perm_mask), telemetry);\n'
         '    hcx.addTelemetry(telemetry, perm_mask);\n#else\n    sensors.querySensors(perm_mask, telemetry);\n#endif\n')
    if "REQ_TYPE_SUBSCRIBE" in open(C, encoding="utf-8").read():      # telemetria-előfizetés: MeshCore 1.19-től
        edit(C, '    sensors.querySensors(0xFF, telemetry);  // allow all telemetry permissions\n',
             '#ifdef MESHCORE_HCEXT\n    sensors.querySensors(hcx.i2cMask(0xFF), telemetry);\n'
             '    hcx.addTelemetry(telemetry, 0xFF);\n#else\n'
             '    sensors.querySensors(0xFF, telemetry);  // allow all telemetry permissions\n#endif\n')

    # display line (cosmetic, like the FUOTA line): skipped when the UI moved
    if not os.path.isfile(U):
        print("note: repeater UITask.cpp not found; skipping the sensor / lowpower display line")
        return
    s = open(M, encoding="utf-8").read()
    m = re.search(r"MyMesh the_mesh\([^;]*\);\n", s)
    if not m:
        die("the_mesh not found in main.cpp")
    s = s[:m.end()] + '\n#ifdef MESHCORE_HCEXT\nconst char* hc_ui_status() { return the_mesh.getHcStatus(); }\n#endif\n' + s[m.end():]
    open(M, "w", encoding="utf-8").write(s)
    s = open(U, encoding="utf-8").read()
    m = re.search(r"^\w+ UITask::renderCurrScreen", s, re.M)
    if not m:
        die("UITask::renderCurrScreen not found")
    s = s[:m.start()] + "#ifdef MESHCORE_HCEXT\nextern const char* hc_ui_status();\n#endif\n\n" + s[m.start():]
    open(U, "w", encoding="utf-8").write(s)
    edit(U, '    sprintf(tmp, "BW: %03.2f CR: %d", _node_prefs->bw, _node_prefs->cr);\n    _display->print(tmp);\n',
         '    sprintf(tmp, "BW: %03.2f CR: %d", _node_prefs->bw, _node_prefs->cr);\n    _display->print(tmp);\n'
         '\n#ifdef MESHCORE_HCEXT\n    _display->setCursor(0, 50);   // sensor values / lowpower state\n'
         '    _display->print(hc_ui_status());\n#endif\n')


def wire_radio_sleep(mc):
    """lowpower: alvás a rádió beállításainak megtartásával, ébredéskor ellenőrzéssel (repeater/overlay/hcext_src/HcRadioSleep.h)."""
    p = os.path.join(mc, "src/helpers/radiolib/CustomSX1262Wrapper.h")
    if "lpWake" in open(p, encoding="utf-8").read():
        return
    edit(p, '#include "SX126xReset.h"\n',
         '#include "SX126xReset.h"\n#ifdef MESHCORE_HCEXT\n  #include <helpers/hcext/HcRadioSleep.h>\n#endif\n')
    edit(p, '  virtual void powerOff() override {\n',
         '#ifdef MESHCORE_HCEXT\n'
         '  bool _lp_boost = false;\n'
         '  void lpSleep() {\n'
         '    _lp_boost = getRxBoostedGainMode();      // ezt a regisztert az alvás nem őrzi meg\n'
         '    idle();\n'
         '    ((CustomSX1262 *)_radio)->sleep(true);   // meleg alvás: a beállítások megmaradnak\n'
         '  }\n'
         '  // false: a rádió elvesztette a beállításait, a hívónak újra kell indítania az eszközt\n'
         '  bool lpWake() {\n'
         '    CustomSX1262 *r = (CustomSX1262 *)_radio;\n'
         '    r->standby();\n'
         '    sx126xResetAGC(r, _lp_boost);\n'
         '    bool ok = hcRadioConfigOk(r);\n'
         '    if (ok) setParams(r->freqMHz, r->bandwidthKhz, r->spreadingFactor, r->codingRate + 4);\n'
         '    idle();                                  // a következő körben újra vételre áll\n'
         '    _noise_floor = 0; _num_floor_samples = 0; _floor_sample_sum = 0;\n'
         '    return ok;\n'
         '  }\n#endif\n'
         '  virtual void powerOff() override {\n')


def fuota_device_guards(mc):
    """A bekötött részek feltétele: #if defined(HAS_FUOTA_T096) || defined(HAS_FUOTA_T114) || ..."""
    rp = os.path.join(mc, "examples/simple_repeater")
    for p in [os.path.join(rp, f) for f in ("MyMesh.h", "MyMesh.cpp", "main.cpp")] + [
            ui_file(mc), os.path.join(mc, "src/helpers/radiolib/CustomSX1262Wrapper.h")]:
        s = open(p, encoding="utf-8").read()
        open(p, "w", encoding="utf-8").write(re.sub(r"#ifdef MESHCORE_(?:FUOTA|HCEXT)\b", FUOTA_IF, s))


def make_ldscript(mc, bid, f):
    src = open(os.path.join(mc, f["ldscript"]), encoding="utf-8").read()
    m = re.search(r"FLASH \(rx\)\s*:\s*ORIGIN\s*=\s*(0x[0-9A-Fa-f]+)\s*,\s*LENGTH\s*=\s*[^\n]+", src)
    if not m:
        die("FLASH region not found in " + f["ldscript"])
    if int(m.group(1), 16) != int(f["slot_a"], 16):
        die("%s: linker origin %s != slot_a %s" % (bid, m.group(1), f["slot_a"]))
    out = src[:m.start()] + "FLASH (rx)     : ORIGIN = %s, LENGTH = %s   /* FUOTA slot A */" % (
        m.group(1), f["slot_size"]) + src[m.end():]
    name = "boards/fuota_%s.ld" % bid
    open(os.path.join(mc, name), "w", encoding="utf-8").write(out)
    return name



# =============================================================== MeshCore javítások
def fix_meshcore(mc):
    """A LocationProvider::sendSentence() csak deklarálva van, törzs nélkül (vtable linkelési hiba lehet)."""
    p = os.path.join(mc, "src/helpers/sensors/LocationProvider.h")
    if not os.path.isfile(p):
        return
    s = open(p, encoding="utf-8").read()
    t = re.sub(r"(virtual void sendSentence\(const char\s*\*\s*sentence\))\s*;", r"\1 { }", s)
    if t != s:
        open(p, "w", encoding="utf-8").write(t)
        print("javítva: LocationProvider::sendSentence() törzs nélkül volt")


def fix_undef_flags(mc, variant):
    """'-U NÉV' szóközzel: a PlatformIO az '-U'-t a névtől elválasztva adja a fordítónak ('macro names must be identifiers').
    Egybeírva ('-UNÉV') jól kezeli. A MeshCore 1.19.0 T096 / T114 kiss_modem env-jeiben van ilyen; ahol nincs, nem csinál semmit."""
    p = os.path.join(mc, "variants", variant, "platformio.ini")
    s = open(p, encoding="utf-8").read()
    t = re.sub(r"(?m)^([ \t]+)-U[ \t]+(\w+)", r"\1-U\2", s)
    if t != s:
        open(p, "w", encoding="utf-8").write(t)


# =============================================================== HellCore verzió
def wire_advert(mc):
    """A HellCore verzió a hirdetésben (feature 1 / 2 mező), lásd repeater/overlay/hcobs_src/HcAdvertVersion.h."""
    p = os.path.join(mc, "src/helpers/AdvertDataHelpers.cpp")
    if "hcadv::" in open(p, encoding="utf-8").read():
        return
    edit(p, "#include <helpers/AdvertDataHelpers.h>\n",
         "#include <helpers/AdvertDataHelpers.h>\n#ifdef FIRMWARE_VERSION\n  #include <helpers/hcobs/HcAdvertVersion.h>\n#endif\n")
    edit(p, "    app_data[0] = _type;\n",
         "    app_data[0] = _type;\n#ifdef FIRMWARE_VERSION\n"
         "    if (_extra1 == 0 && _extra2 == 0) hcadv::encode(FIRMWARE_VERSION, _extra1, _extra2);\n#endif\n")


def wire_server_version(mc):
    """Repeater indítóképernyő: a gyári levágja a kötőjel utáni részt, itt a teljes verzió kell."""
    p = ui_file(mc)
    if "HellCore: teljes" in open(p, encoding="utf-8").read():
        return
    edit(p, "  free(version);\n",
         "  free(version);\n  if (strstr(firmware_version, \"-hc\") != NULL) {   // HellCore: teljes verzió, pl. v1.19.0-hcfb111\n"
         "    snprintf(_version_info, sizeof(_version_info), \"%s\", firmware_version);\n  }\n")


def firmware_version(mc, build):
    """'<MeshCore verzió>-hcfb<build>', pl. v1.19.0-hcfb111. Az alap verziót a MeshCore forrásából olvassa."""
    src = os.path.join(mc, "examples", "simple_repeater", "MyMesh.h")
    m = re.search(r'#define\s+FIRMWARE_VERSION\s+"(v?\d+(?:\.\d+)+)', open(src, encoding="utf-8").read())
    if not m:
        die("nincs FIRMWARE_VERSION ebben: " + src)
    ver = "%s-hcfb%d" % (m.group(1), build)
    if len(ver) > 19:
        die("túl hosszú firmware-verzió (legfeljebb 19 karakter): " + ver)
    return ver


# =============================================================== PlatformIO env-ek
class PioConfig:
    """A MeshCore platformio.ini + extra_configs összefésülve (az 'extends' lánc követéséhez)."""
    def __init__(self, mc):
        self.cp = configparser.ConfigParser(interpolation=None, strict=False, comment_prefixes=(";", "#"),
                                            inline_comment_prefixes=(";",))
        self.cp.optionxform = str
        root = os.path.join(mc, "platformio.ini")
        self.cp.read(root)
        extra = self.cp.get("platformio", "extra_configs", fallback="")
        for pat in [x.strip() for x in extra.split("\n") if x.strip()]:
            for f in sorted(glob.glob(os.path.join(mc, pat))):
                self.cp.read(f)

    def has(self, section, opt, seen=None):
        seen = seen or set()
        if section in seen or not self.cp.has_section(section):
            return False
        seen.add(section)
        if self.cp.has_option(section, opt):
            return True
        for parent in [x.strip() for x in self.cp.get(section, "extends", fallback="").replace("\n", ",").split(",") if x.strip()]:
            if self.has(parent if ":" in parent or self.cp.has_section(parent) else "env:" + parent, opt, seen):
                return True
        return False


def add_env(mc, pio, b, role, base, fuota, ld, build):
    path = os.path.join(mc, "variants", b["variant"], "platformio.ini")
    name = "hc_%s_fuota" % b["id"]
    text = open(path, encoding="utf-8").read()
    if "[env:%s]" % name in text:
        return name
    sec = "env:" + base
    if not pio.cp.has_section(sec):
        die("env:%s nincs a %s fájlban (boards.json roles)" % (base, path))
    if not b.get("device"):
        die("%s: hiányzik a \"device\" (boards.json), pl. [\"HAS_T096\"]" % b["id"])
    flags = ["-D HELLCORE_VERSION='\"%s\"'" % VERSION, "-D HC_BUILD_NUMBER=%d" % build,
             "-D FIRMWARE_VERSION='\"%s\"'" % firmware_version(mc, build)]      # pl. v1.19.0-hcfb111
    flags += ["-D %s=1" % x for x in b["device"]]      # eszközjelző: #if defined(HAS_T096) ...
    flags += ["-D %s=1" % fuota["device"],             # FUOTA build: #if defined(HAS_FUOTA_T096) ... (FuotaBoards.h)
              "-D FUOTA_BUILD=%d" % build]             # a többi beállítás: repeater/overlay/fuota_src/FuotaBoards.h
    src = ["+<helpers/fuota/*.cpp>", "+<helpers/fuota/*.c>", "+<helpers/hcext/*.cpp>"]
    unflags = []
    extra = []
    if fuota.get("optimize"):
        unflags += ["-Ofast", "-O2", "-O3"]
        flags.append(fuota["optimize"])
    unflags += fuota.get("extra_unflags", [])
    flags += fuota.get("extra_flags", [])
    if b["platform"] == "nrf52":
        extra += ["board_build.ldscript = %s" % ld, "board_upload.maximum_size = %d" % int(fuota["slot_size"], 16)]
    else:                                              # esp32: nagyobb OTA partíció, hogy a FUOTA tár is elférjen
        if fuota.get("partitions"):
            extra.append("board_build.partitions = " + fuota["partitions"])
        if fuota.get("flash_size"):
            extra.append("board_upload.flash_size = " + fuota["flash_size"])
    lines = ["", "; ---- HellCore FUOTA builder %s (scripts/integrate.py) ----" % VERSION, "[env:%s]" % name, "extends = env:%s" % base]
    lines.append("build_flags =")
    if pio.has(sec, "build_flags"):
        lines.append("  ${env:%s.build_flags}" % base)
    lines += ["  " + f for f in flags]
    lines.append("build_src_filter =")
    if pio.has(sec, "build_src_filter"):
        lines.append("  ${env:%s.build_src_filter}" % base)
    else:
        lines.append("  +<*>")
    lines += ["  " + f for f in src]
    if unflags:
        lines.append("build_unflags =")
        if pio.has(sec, "build_unflags"):
            lines.append("  ${env:%s.build_unflags}" % base)
        lines += ["  " + f for f in unflags]
    lines += extra
    open(path, "a", encoding="utf-8").write("\n".join(lines) + "\n")
    return name


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--meshcore", required=True)
    ap.add_argument("--pubkey", default=os.path.join(REPO, "repeater", "keys", "fuota_pubkey.h"))
    ap.add_argument("--build", type=int, required=True, help="build szám (FUOTA_BUILD is)")
    ap.add_argument("--only", help="board id-k vesszővel")
    a = ap.parse_args()
    mc = os.path.abspath(a.meshcore)
    if not os.path.isfile(os.path.join(mc, "examples/simple_repeater/MyMesh.cpp")):
        die("nem MeshCore checkout: " + mc)
    boards = load_boards()["boards"]
    only = set(a.only.split(",")) if a.only else None
    sel = [b for b in boards if not only or b["id"] in only]
    if only and len(sel) != len(only):
        die("ismeretlen board: %s" % ", ".join(only - {b["id"] for b in boards}))
    if not os.path.isfile(a.pubkey):
        die("hiányzik a %s (FUOTA kulcs). Készítsd el: scripts/run.sh keygen" % a.pubkey)

    install_sources(mc, a.pubkey)
    fix_meshcore(mc)
    wire_advert(mc)
    wire_server_version(mc)
    for b in sel:
        check_fuota_boards(b)
    wire_fuota_repeater(mc)
    wire_hcext(mc)
    wire_radio_sleep(mc)
    fuota_device_guards(mc)
    for v in sorted({b["variant"] for b in sel}):
        fix_undef_flags(mc, v)
    pio = PioConfig(mc)
    for b in sel:
        for role, base in b["roles"].items():
            ld = make_ldscript(mc, b["id"], b["fuota"]) if b["platform"] == "nrf52" else None
            env = add_env(mc, pio, b, role, base, b["fuota"], ld, a.build)
            print("ENV %s %s %s %s %s" % (b["id"], role, env, b["platform"], firmware_version(mc, a.build)))


if __name__ == "__main__":
    main()
