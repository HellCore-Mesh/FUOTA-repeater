#!/usr/bin/env python3
"""
HellCore FUOTA builder 1.2.10 – LoRán frissíthető MeshCore repeaterek (a VS Code taskok ezt hívják, terminálból is megy).
Csak Python 3.8+ kell; a többit magától telepíti:
  * .venv/ PlatformIO-val (+ numpy, cryptography, pyserial, esptool)
  * a MeshCore forrás (meshcore-dev/MeshCore, a hellcore.json meshcore_ref szerint: v1.19.0) -> .build/meshcore
  * a fordítókat / SDK-kat a PlatformIO tölti le az első buildnél (~/.platformio)

  python3 scripts/builder.py setup
  python3 scripts/builder.py list
  python3 scripts/builder.py build --target heltec_t096:repeater --build 124      (all:all = minden eszköz egymás után)
        [--ref <meshcore commit/tag/branch>] [--mcf ask|prev|all|no]
        --mcf: frissítőcsomag is készüljön-e az out/repeater régi buildjeiből: ask = kérdezze meg (alap), prev = az előző
        buildről, all = minden régiről, no = ne. Az nRF52-es eszközökhöz OTA .zip is készül (scripts/ota_zip.py).
  python3 scripts/builder.py flash --target heltec_t096:repeater --build 124 [--port COM5]
  python3 scripts/builder.py keygen
  python3 scripts/builder.py campaign --board heltec_t096 --from 123 --to 124
  python3 scripts/builder.py upload --board heltec_t096 --from 123 --to 124 [--port /dev/ttyACM0]
  python3 scripts/builder.py monitor [--port COM5]
  python3 scripts/builder.py release --build 124          (a helyben készült firmware feltöltése GitHub release-be)
  python3 scripts/builder.py secrets                      (az aláíró kulcs feltöltése a GitHub repó titkai közé)
  python3 scripts/builder.py ci                           (VS Code taskok létrehozása: .vscode)
  python3 scripts/builder.py test | clean
"""
import argparse, contextlib, copy, glob, hashlib, json, os, re, shutil, subprocess, sys, time, urllib.request, zipfile

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
VENV = os.path.join(REPO, ".venv")
BUILD = os.path.join(REPO, ".build")
MC = os.path.join(BUILD, "meshcore")          # --target esetén: .build/work/fuota-<board>-<szerep> (use_workdir)
WORK = os.path.join(BUILD, "work")
OUT = os.path.join(REPO, "out")               # out/repeater/b<szám>
WIN = os.name == "nt"
sys.path.insert(0, os.path.join(REPO, "scripts"))
from boards import load_boards  # noqa: E402
from ota_zip import make_zip  # noqa: E402
PY_PKGS = ["platformio", "numpy", "cryptography", "pyserial", "esptool"]
CFG = json.load(open(os.path.join(REPO, "hellcore.json"), encoding="utf-8"))
VERSION = CFG["version"]


def say(msg):
    print("\n==> " + msg, flush=True)


def die(msg):
    print("\nHIBA: " + msg, flush=True)
    sys.exit(1)


def run(cmd, cwd=None, check=True, env=None):
    print("$ " + " ".join(str(c) for c in cmd), flush=True)
    r = subprocess.run([str(c) for c in cmd], cwd=cwd, env=env)
    if check and r.returncode != 0:
        die("a parancs hibával állt le (%d): %s" % (r.returncode, " ".join(str(c) for c in cmd)))
    return r.returncode


@contextlib.contextmanager
def lock(name, wait_msg=None):
    """Zár a párhuzamosan futó buildek között (.build/locks/<név>). A folyamat végén magától megszűnik."""
    d = os.path.join(BUILD, "locks")
    os.makedirs(d, exist_ok=True)
    f = open(os.path.join(d, name + ".lock"), "a+")
    try:
        told = False
        while True:
            try:
                if WIN:
                    import msvcrt
                    f.seek(0)
                    msvcrt.locking(f.fileno(), msvcrt.LK_NBLCK, 1)
                else:
                    import fcntl
                    fcntl.flock(f, fcntl.LOCK_EX | fcntl.LOCK_NB)
                break
            except OSError:
                if wait_msg and not told:
                    say(wait_msg)
                    told = True
                time.sleep(0.5)
        yield
    finally:
        f.close()


def use_workdir(a):
    """Egy eszköz buildje saját mappában fut, így egyszerre több build is mehet. Visszaadja a zár nevét."""
    global MC
    if not a.target:
        return "meshcore"
    name = "-".join(["fuota", a.board, a.role]).replace(",", "+")
    MC = os.path.join(WORK, name)
    return name


def vbin(name):
    return os.path.join(VENV, "Scripts" if WIN else "bin", name + (".exe" if WIN else ""))


def vpy():
    return vbin("python")


def boards():
    return load_boards()


def out_dir_of(role, build_no):
    """A szerep kimeneti mappája, pl. out/repeater/b112"""
    return os.path.join(OUT, role, "b%s" % build_no)


def board(bid):
    for b in boards()["boards"]:
        if b["id"] == bid:
            return b
    die("ismeretlen board '%s' (ismert: %s)" % (bid, ", ".join(b["id"] for b in boards()["boards"])))


# ------------------------------------------------------------------ környezet
def ensure_venv():
    with lock("venv", "Egy másik build épp a Python környezetet készíti, megvárom…"):
        _ensure_venv()


def _ensure_venv():
    if not os.path.isfile(vpy()):
        say("Python környezet (.venv)")
        if subprocess.run([sys.executable, "-m", "venv", VENV]).returncode != 0:
            die("hiányzik a python venv. Debian/Ubuntu: sudo apt install python3-venv  (a scripts/run.sh ezt megcsinálja)")
    stamp = os.path.join(VENV, ".hc_pkgs")
    want = " ".join(PY_PKGS)
    if not os.path.isfile(stamp) or open(stamp).read() != want or not os.path.isfile(vbin("pio")):
        say("Python csomagok telepítése: " + want)
        run([vpy(), "-m", "pip", "install", "--upgrade", "pip"])
        run([vpy(), "-m", "pip", "install", "--upgrade"] + PY_PKGS)
        open(stamp, "w").write(want)


def resolve_ref(ref):
    """'main' / tag / branch -> pontos commit (hogy a build visszakereshető legyen)."""
    if len(ref) == 40 and all(c in "0123456789abcdef" for c in ref):
        return ref
    url = "https://api.github.com/repos/%s/commits/%s" % (CFG["meshcore_repo"], ref)
    try:
        req = urllib.request.Request(url, headers={"Accept": "application/vnd.github.sha", "User-Agent": "hellcore-builder"})
        with urllib.request.urlopen(req, timeout=30) as r:
            sha = r.read().decode().strip()
        if len(sha) == 40:
            return sha
    except Exception as e:  # noqa: BLE001
        print("figyelem: a(z) '%s' MeshCore verzió nem kérdezhető le (%s)" % (ref, e))
    cached = sorted(glob.glob(os.path.join(BUILD, "cache", "meshcore-*.zip")), key=os.path.getmtime)
    if cached:
        sha = os.path.basename(cached[-1])[9:-4]
        print("  -> a legutóbb letöltött verziót használom: " + sha)
        return sha
    print("  -> a tesztelt verziót használom: " + CFG["tested_ref"])
    return CFG["tested_ref"]


def download_meshcore(sha, zpath):
    if not os.path.isfile(zpath):
        url = "https://codeload.github.com/%s/zip/%s" % (CFG["meshcore_repo"], sha)
        say("MeshCore letöltése %s (%s)" % (sha[:12], url))
        with urllib.request.urlopen(url, timeout=180) as r:
            data = r.read()
        open(zpath + ".tmp", "wb").write(data)
        os.replace(zpath + ".tmp", zpath)


def sync_meshcore(ref):
    sha = resolve_ref(ref)
    os.makedirs(os.path.join(BUILD, "cache"), exist_ok=True)
    zpath = os.path.join(BUILD, "cache", "meshcore-%s.zip" % sha)
    with lock("download", "Egy másik build épp letölti a MeshCore-t, megvárom…"):
        download_meshcore(sha, zpath)
    marker = os.path.join(MC, ".hc_ref")
    # mindig tiszta forrásból indulunk (a beépítés fájlokat módosít), a .pio marad (gyors újrafordítás)
    pio_dir = os.path.join(MC, ".pio")
    keep = MC + ".pio_keep"
    if os.path.isdir(pio_dir) and os.path.isfile(marker) and open(marker).read() == sha:
        shutil.rmtree(keep, ignore_errors=True)
        shutil.move(pio_dir, keep)
    shutil.rmtree(MC, ignore_errors=True)
    os.makedirs(MC)
    with zipfile.ZipFile(zpath) as z:
        for info in z.infolist():
            parts = info.filename.split("/", 1)
            if len(parts) < 2 or not parts[1] or info.is_dir():
                continue
            dst = os.path.join(MC, *parts[1].split("/"))
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            with open(dst, "wb") as f:
                f.write(z.read(info))
    if os.path.isdir(keep):
        shutil.move(keep, pio_dir)
    open(marker, "w").write(sha)
    print("MeshCore %s kész" % sha[:12])
    return sha


def preinstall_platforms():
    """A fordítók / SDK-k / könyvtárak előre letöltése (ESP32 + nRF52 + natív tesztek), hogy az első build ne akadjon el."""
    envs, seen = [], set()
    for b in boards()["boards"]:
        if b["platform"] in seen:
            continue
        env = b["roles"].get("repeater") or next(iter(b["roles"].values()))
        seen.add(b["platform"])
        envs.append(env)
    envs.append("native")
    say("Fordítók és könyvtárak letöltése (%s) – első alkalommal több perc" % ", ".join(envs))
    cmd = [vbin("pio"), "pkg", "install", "-d", MC]
    for e in envs:
        cmd += ["-e", e]
    if run(cmd, check=False) != 0:
        print("figyelem: nem minden csomag töltődött le (hálózat?) – az első build újra megpróbálja")


WORKSPACE = os.path.join(REPO, "HellCore-FUOTA.code-workspace")


def write_if_changed(path, data):
    if os.path.isfile(path) and open(path, "rb").read() == data:
        return
    os.makedirs(os.path.dirname(path), exist_ok=True)
    open(path, "wb").write(data)
    print("frissítve: " + os.path.relpath(path, REPO))


def install_ci_files():
    """scripts/ci -> .vscode (taskok, beállítások, bővítmények) és HellCore-FUOTA.code-workspace.
    A workspace fájl a .vscode-ot használja, ezért a mappa és a workspace megnyitása ugyanazt adja."""
    ci = os.path.join(REPO, "scripts", "ci")
    part = {n: open(os.path.join(ci, n + ".json"), "rb").read() for n in ("tasks", "settings", "extensions")}
    for n in part:
        write_if_changed(os.path.join(REPO, ".vscode", n + ".json"), part[n])
    ws = {"folders": [{"path": "."}], "settings": json.loads(part["settings"].decode("utf-8"))}
    write_if_changed(WORKSPACE, (json.dumps(ws, ensure_ascii=False, indent=2) + "\n").encode("utf-8"))


def cmd_ci(a):
    install_ci_files()
    say("Kész. VS Code: File -> Open Folder (vagy a HellCore-FUOTA.code-workspace), majd Ctrl+Shift+B = Build.")


def cmd_setup(a):
    install_ci_files()
    ensure_venv()
    sync_meshcore(a.ref or CFG["meshcore_ref"])
    run([vbin("pio"), "--version"])
    if not shutil.which("git"):
        print("figyelem: nincs git – néhány MeshCore könyvtárhoz kell (telepítsd)")
    preinstall_platforms()
    say("Kész. Következő: 'FUOTA: Build (repeater)' (Ctrl+Shift+B).")


# ------------------------------------------------------------------ build
SIZES = []


def hex_size(path):
    lo, hi, base = None, 0, 0
    for line in open(path):
        line = line.strip()
        if not line.startswith(":"):
            continue
        n, addr, typ = int(line[1:3], 16), int(line[3:7], 16), int(line[7:9], 16)
        if typ == 4:
            base = int(line[9:13], 16) << 16
        elif typ == 2:
            base = int(line[9:13], 16) << 4
        elif typ == 0:
            ad = base + addr
            if ad >= 0x10000000:
                continue
            lo = ad if lo is None else min(lo, ad)
            hi = max(hi, ad + n)
    return hi - (lo or 0)


def build_label(v):
    """Build szám: egész (124) vagy pontozott verzió (18.1.2 -> 180102 = 18*10000 + 1*100 + 2).
    A fájlnevekben a megadott alak marad (b18.1.2), a firmware-be (FUOTA összehasonlítás) az egész szám kerül."""
    v = str(v).strip().lstrip("bBvV")
    parts = v.split(".")
    if not v or len(parts) > 3 or not all(x.isdigit() for x in parts):
        raise argparse.ArgumentTypeError("'%s' nem jó build szám – egész (pl. 124) vagy verzió (pl. 18.1.2)" % v)
    if len(parts) > 1 and any(int(x) > 99 for x in parts[1:]):
        raise argparse.ArgumentTypeError("'%s': a pont utáni részek 0-99 közöttiek lehetnek" % v)
    return v


def build_int(label):
    parts = [int(x) for x in str(label).split(".")]
    if len(parts) == 1:
        n = parts[0]
    else:
        parts += [0] * (3 - len(parts))
        n = parts[0] * 10000 + parts[1] * 100 + parts[2]
    if not 0 < n < 2 ** 31:
        die("a build szám (%s = %d) 1 és 2147483647 között legyen" % (label, n))
    return n


def fw_name(bid, role, ver):
    """A kimeneti fájl neve a teljes verzióval, pl. hellcore-heltec_t096-repeater-v1.19.0-hcfb111"""
    return "hellcore-%s-%s-%s" % (bid, role, ver)


def find_out(bid, role, build_no, ext):
    """A kész firmware (…-v1.19.0-hcfb111, vagy korábbi builderrel készült …-hcf111, …-v1.2.6-b111); None, ha nincs."""
    pat = re.compile(r"hellcore-%s-%s-v[0-9.]+-(?:hcfb?%d|b%s)%s" % (re.escape(bid), re.escape(role), build_int(build_no),
                                                                     re.escape(str(build_no)), re.escape(ext)))
    found = [f for f in glob.glob(os.path.join(out_dir_of(role, build_no), "hellcore-*")) if pat.fullmatch(os.path.basename(f))]
    return max(found, key=os.path.getmtime) if found else None


def build_one(bid, role, env, platform, build_no, ver):
    b = board(bid)
    say("Build: %s – %s – %s (%s)" % (b["name"], role, ver, env))
    pio = vbin("pio")
    if run([pio, "run", "-d", MC, "-e", env], check=False) != 0:
        if platform == "nrf52":
            print("\nTipp: 'region FLASH overflowed' = nem fér el a FUOTA slotban. Lehetőségek: a repeater/boards.json "
                  "-> %s -> fuota.extra_unflags (nem használt szenzor-driverek elhagyása)." % bid)
        return None
    out_dir = os.path.join(MC, ".pio", "build", env)
    dst = out_dir_of(role, build_no)
    os.makedirs(dst, exist_ok=True)
    name = fw_name(bid, role, ver)
    if platform == "nrf52":
        uf2 = os.path.join(dst, name + ".uf2")
        run([vpy(), os.path.join(MC, "bin", "uf2conv", "uf2conv.py"), os.path.join(out_dir, "firmware.hex"),
             "-c", "-f", "0xADA52840", "-o", uf2])
        files = [uf2]
        try:
            files.append(make_zip(uf2, b))         # .uf2 USB-hez, -ota.zip Bluetooth-os frissítéshez
        except (ValueError, OSError) as e:
            print("FIGYELEM: az OTA .zip nem készült el: %s" % e)
        img = hex_size(os.path.join(out_dir, "firmware.hex"))
        limit = int(b["fuota"]["slot_size"], 16)
    else:
        run([pio, "run", "-d", MC, "-e", env, "-t", "mergebin"])
        shutil.copy(os.path.join(out_dir, "firmware.bin"), os.path.join(dst, name + ".bin"))
        shutil.copy(os.path.join(out_dir, "firmware-merged.bin"), os.path.join(dst, name + "-merged.bin"))
        files = [os.path.join(dst, name + ".bin"), os.path.join(dst, name + "-merged.bin")]
        img = os.path.getsize(os.path.join(out_dir, "firmware.bin"))
        limit = 0x300000
    SIZES.append((bid, role, ver, img, limit))
    for f in files:
        print("  -> " + os.path.relpath(f, REPO))
    return files


def split_target(a):
    """--target <board>:<szerep> (a VS Code választója) -> --board / --role"""
    if a.target:
        if ":" not in a.target:
            die("a --target alakja <board>:<szerep>, pl. heltec_t096:repeater")
        a.board, a.role = a.target.split(":", 1)


def selected(a):
    if a.role not in ("all", "repeater"):
        die("ez a builder csak repeatert készít (a szerep: repeater)")
    bids = [b["id"] for b in boards()["boards"]] if a.board == "all" else a.board.split(",")
    for x in bids:
        board(x)
    return bids


def integrate(build_no, bids):
    cmd = [vpy(), os.path.join(REPO, "scripts", "integrate.py"), "--meshcore", MC, "--build", str(build_int(build_no)),
           "--only", ",".join(bids)]
    print("$ " + " ".join(cmd), flush=True)
    r = subprocess.run(cmd, capture_output=True, text=True, encoding="utf-8",
                       env=dict(os.environ, PYTHONIOENCODING="utf-8"))
    sys.stdout.write(r.stdout)
    sys.stderr.write(r.stderr)
    if r.returncode != 0:
        die("a beépítés nem sikerült (lásd fent)")
    envs = [l.split()[1:6] for l in r.stdout.splitlines() if l.startswith("ENV ")]
    if not envs:
        die("nincs ilyen board / szerep páros (lásd: scripts/builder.py list)")
    return envs


def print_sizes(rows):
    if not rows:
        return
    print("  %-18s %-20s %-19s %10s %11s" % ("board", "szerep", "verzió", "méret", "FUOTA limit"))
    for bid, role, ver, img, limit in rows:
        warn = "  <-- kevés hely!" if img > limit * 0.95 else ""
        print("  %-18s %-20s %-19s %7.0f KB %11s%s" % (bid, role, ver, img / 1024.0, "%d KB" % (limit // 1024), warn))


def build_all(a):
    """--target all:all: minden eszköz egymás után, mindegyik a saját (külön buildnél is használt) mappájában.
    Egy hibás build után a többivel folytatja, a végén kiírja, mi nem sikerült."""
    want = a.target.split(":", 1)[1]
    targets = [(b["id"], r) for b in boards()["boards"] for r in b["roles"] if want in ("all", r)]
    if not targets:
        die("nincs ilyen build: " + a.target)
    os.makedirs(BUILD, exist_ok=True)
    ask_mcf(a, [t[0] for t in targets])
    print("%d build következik egymás után. Szabad hely: %.0f GB" % (len(targets), shutil.disk_usage(BUILD).free / 1e9))
    t0, rows, failed, done = time.time(), [], [], {}
    for i, (bid, role) in enumerate(targets, 1):
        say("[%d/%d] %s:%s" % (i, len(targets), bid, role))
        b = copy.copy(a)
        b.target, b.board, b.role = "%s:%s" % (bid, role), bid, role
        del SIZES[:]
        try:
            made, versions, sha = build_locked(b)
            for f in made:
                done.setdefault(os.path.dirname(f), ([], {}))
                done[os.path.dirname(f)][0].append(f)
            for dst in done:
                done[dst][1].update({k: v for k, v in versions.items() if os.path.join(dst, k) in made})
            rows += SIZES
        except (SystemExit, subprocess.CalledProcessError, OSError) as e:
            failed.append("%s:%s" % (bid, role))
            if not isinstance(e, SystemExit):
                print("HIBA: %s" % e, file=sys.stderr)
            if shutil.disk_usage(BUILD).free < 200e6:
                failed += ["%s:%s" % t for t in targets[i:]]
                print("HIBA: elfogyott a szabad hely, a többi build kimarad", file=sys.stderr)
                break
    for dst, (files, versions) in done.items():     # az összes fájl egy build-info.json-ban
        with lock("out"):
            write_out_info(a, dst, files, versions, sha)
    say("Összesen: %d / %d kész, %d perc -> %s" % (len(targets) - len(failed), len(targets), (time.time() - t0) / 60,
                                                   ", ".join(os.path.relpath(d, REPO) for d in done) or "-"))
    print_sizes(rows)
    print_mcfs()
    if failed:
        die("nem sikerült: " + ", ".join(failed))


def cmd_build(a):
    if a.target and a.target.split(":", 1)[0] == "all":
        if ":" not in a.target:
            a.target = "all:all"
        return build_all(a)
    split_target(a)
    ask_mcf(a, selected(a))
    build_locked(a)


def build_locked(a):
    split_target(a)
    name = use_workdir(a)
    with lock("build-" + name, "Ez az eszköz (%s) épp buildelődik egy másik ablakban, megvárom…" % name):
        return do_build(a)


def write_out_info(a, dst, made, versions, sha):
    with open(os.path.join(dst, "SHA256SUMS.txt"), "w") as f:
        for p in sorted(glob.glob(os.path.join(dst, "hellcore-*"))):
            f.write("%s  %s\n" % (hashlib.sha256(open(p, "rb").read()).hexdigest(), os.path.basename(p)))
    json.dump({"hellcore": VERSION, "build": a.build, "build_number": build_int(a.build), "meshcore": sha,
               "files": [os.path.basename(x) for x in made], "versions": versions},
              open(os.path.join(dst, "build-info.json"), "w"), indent=2)


def do_build(a):
    ensure_venv()
    print("Build: %s (a firmware-ben: %d)" % (a.build, build_int(a.build)))
    sha = sync_meshcore(a.ref or CFG["meshcore_ref"])
    envs = integrate(a.build, selected(a))
    made, failed, versions = [], [], {}
    for bid, role, env, platform, ver in envs:
        files = build_one(bid, role, env, platform, a.build, ver)
        if files:
            made += files
            versions.update({os.path.basename(f): ver for f in files})
            make_mcfs(a, bid)
        else:
            failed.append(env)
            if not a.keep_going:
                die("a build nem sikerült: " + env)
    dirs = sorted({os.path.dirname(f) for f in made})
    for dst in dirs:
        here = [f for f in made if os.path.dirname(f) == dst]
        with lock("out"):
            write_out_info(a, dst, here, {os.path.basename(f): versions[os.path.basename(f)] for f in here}, sha)
    say("Kész: %d fájl -> %s  (MeshCore %s)" % (len(made), ", ".join(os.path.relpath(d, REPO) for d in dirs) or "-", sha[:12]))
    print_sizes(SIZES)
    print_mcfs()
    if failed:
        die("nem sikerült: " + ", ".join(failed))
    return made, versions, sha


def cmd_list(a):
    for b in boards()["boards"]:
        print("%-14s %s  (%s)" % (b["id"], b["name"], b["fuota"]["target"]))


# ------------------------------------------------------------------ frissítőcsomag a build végén
MCFS = []            # (board, honnan, hova, eredmény) a build végi összesítéshez


def old_builds(bid, build_no):
    """Az eszköz régi buildjei az out/repeater mappában, a legújabb elöl (csak a most készülőnél kisebb számúak)."""
    out = []
    for d in glob.glob(os.path.join(OUT, "repeater", "b*")):
        lab = os.path.basename(d)[1:]
        if re.fullmatch(r"\d+(\.\d{1,2}){0,2}", lab) and 0 < build_int(lab) < build_int(build_no) and find_old(bid, lab):
            out.append(lab)
    return sorted(out, key=build_int, reverse=True)


def ask_mcf(a, bids):
    """A build elején megkérdezi, készüljön-e frissítőcsomag, így a hosszú build közben már nem kell ott ülni."""
    if a.mcf != "ask":
        return
    have = [(bid, old_builds(bid, a.build)) for bid in bids]
    if not any(o for _, o in have):
        print("\nFrissítőcsomag (.mcf) nem készül: az out/repeater mappában nincs régebbi build ehhez.")
        a.mcf = "no"
        return
    if not os.path.isfile(default_key()):
        print("\nFrissítőcsomag (.mcf) nem készül: nincs itt az aláíró kulcs (fuota_release.key).")
        a.mcf = "no"
        return
    if not sys.stdin or not sys.stdin.isatty():
        print("\nFrissítőcsomag (.mcf) nem készül: itt nem lehet kérdezni (kérd így: --mcf prev vagy --mcf all).")
        a.mcf = "no"
        return
    print("\nElőző buildek az out/repeater mappában:")
    for bid, o in have:
        print("  %-12s %s" % (bid, "b%s -> b%s%s" % (o[0], a.build, "   (régebbiek: %s)" % ", ".join("b" + x for x in o[1:]) if o[1:] else "")
                              if o else "nincs előző, ehhez nem készül"))
    print("\nElkészítsem a frissítőcsomagot (.mcf) is a build után?\n"
          "  i = igen, az előző verzióról (Enter)\n  m = igen, minden itt lévő régi verzióról\n  n = nem")
    while True:
        try:
            v = input("Válasz [i/m/n] > ").strip().lower()
        except EOFError:
            v = "n"
        if v in ("", "i", "igen", "m", "mind", "n", "nem"):
            break
    a.mcf = {"m": "all", "n": "no"}.get(v[:1], "prev")


def make_mcfs(a, bid):
    """Frissítőcsomagok a most elkészült buildhez. Ha egy nem sikerül, a firmware attól még kész."""
    olds = old_builds(bid, a.build)
    olds = olds[:1] if a.mcf == "prev" else olds if a.mcf == "all" else []
    for o in olds:
        say("Frissítőcsomag: %s, b%s -> b%s" % (bid, o, a.build))
        try:
            make_campaign(bid, o, a.build)
            MCFS.append((bid, o, a.build, "kész"))
        except SystemExit:
            MCFS.append((bid, o, a.build, "NEM SIKERÜLT (lásd fent) – ezt USB-n vagy OTA-val frissítsd"))
    # ugyanezzel a számmal készült korábbi csomag az újrafordított firmware-hez már nem biztos, hogy jó
    fresh = {campaign_path(bid, o, a.build) for b, o, _, r in MCFS if b == bid and r == "kész"}
    for p in sorted(glob.glob(os.path.join(out_dir_of("repeater", a.build), "hellcore-%s-repeater-b*-to-b%s.mcf" % (bid, a.build)))):
        if p not in fresh:
            print("FIGYELEM: %s egy korábbi fordításból maradt, az új firmware-hez nem biztos, hogy jó. Töröld, vagy készítsd el újra."
                  % os.path.relpath(p, REPO))


def print_mcfs():
    for bid, o, n, r in MCFS:
        print("  frissítőcsomag  %-12s b%s -> b%s: %s" % (bid, o, n, r))


# ------------------------------------------------------------------ FUOTA
def tool(args):
    t = os.path.join(REPO, "repeater", "overlay", "tools", "fuota", "fuota_tool.py")
    run([vpy(), t] + args)


def default_key():
    """A frissítőcsomag aláíró (privát) kulcsa: ebben a mappában, vagy eggyel feljebb (így a két verzió közösen használhatja).
    A .gitignore kizárja a git-ből."""
    top = os.path.join(os.path.dirname(REPO), "fuota_release.key")
    here = os.path.join(REPO, "fuota_release.key")
    return top if os.path.isfile(top) and not os.path.isfile(here) else here


def check_key(key):
    """A kulcs a repeaterekbe épített nyilvános kulcs párja-e: másik kulccsal a csomópontok elutasítanák a frissítőcsomagot."""
    if not os.path.isfile(key):
        die("nincs meg az aláíró kulcs: %s\nMásold ide a meglévő fuota_release.key fájlt (vagy add meg: --key <fájl>)." % key)
    os.makedirs(BUILD, exist_ok=True)
    tmp = os.path.join(BUILD, "kulcs_ellenorzes_%d.h" % os.getpid())
    try:
        tool(["pubkey-header", "--key", key, "--header", tmp])
        hexes = [re.findall(r"0x[0-9a-fA-F]{2}", open(p, encoding="utf-8").read().lower())
                 for p in (tmp, os.path.join(REPO, "repeater", "keys", "fuota_pubkey.h"))]
    finally:
        if os.path.isfile(tmp):
            os.remove(tmp)
    if len(hexes[0]) != 32 or hexes[0] != hexes[1]:
        die("ez a kulcs (%s) NEM a repeater/keys/fuota_pubkey.h párja – a kint lévő repeaterek elutasítanák a frissítőcsomagot." % key)
    print("aláíró kulcs: %s (rendben, a repeater/keys/fuota_pubkey.h párja)" % key)


def cmd_keygen(a):
    ensure_venv()
    pub = os.path.join(REPO, "repeater", "keys", "fuota_pubkey.h")
    key = a.key or default_key()
    if os.path.isfile(pub) and os.path.isfile(key):
        die("a kulcs már létezik: %s és repeater/keys/fuota_pubkey.h – nem írom felül." % key)
    if os.path.isfile(pub):
        die("a repeater/keys/fuota_pubkey.h már megvan, de a hozzá tartozó privát kulcs nincs itt: %s\n"
            "Másold ide a meglévő fuota_release.key fájlt. Új kulccsal a kint lévő repeaterek nem fogadnák el a frissítést." % key)
    if os.path.isfile(key):
        tool(["pubkey-header", "--key", key, "--header", pub])
    else:
        tool(["keygen", "--key", key, "--header", pub])
    say("Privát kulcs: %s -> készíts róla mentést, NE add oda senkinek! Nyilvános: repeater/keys/fuota_pubkey.h -> commitold." % key)


def find_old(bid, build_no):
    """Az eszköz kész firmware-e az out/repeater/b<szám> mappában, vagy None."""
    b = board(bid)
    ext = ".uf2" if b["platform"] == "nrf52" else ".bin"
    p = find_out(bid, "repeater", build_no, ext)
    if not p:       # a meshcore-builder (b104-b107) fájljai: meshcore-fuota-<board>-b104 / -v1.19.0-hcf106
        n = build_int(build_no)
        pat = re.compile(r"meshcore-fuota-%s-(?:v[0-9.]+-hcf%d|b%d)%s" % (re.escape(bid), n, n, re.escape(ext)))
        old = [f for f in glob.glob(os.path.join(out_dir_of("repeater", build_no), "meshcore-fuota-*")) if pat.fullmatch(os.path.basename(f))]
        p = old[0] if old else None
    return p


def find_fw(bid, build_no):
    if not board(bid).get("fuota"):
        die("a(z) %s boardon nincs FUOTA" % bid)
    p = find_old(bid, build_no)
    if not p:
        die("nincs %s repeater firmware az out/repeater/b%s mappában – buildeld le előbb (vagy másold / töltsd le ide)." % (bid, build_no))
    return p


def campaign_path(bid, f, t):
    return os.path.join(out_dir_of("repeater", t), "hellcore-%s-repeater-b%s-to-b%s.mcf" % (bid, f, t))


def cmd_campaign(a):
    ensure_venv()
    if build_int(a.frm) >= build_int(a.to):
        die("a --from (%s) kisebb legyen, mint a --to (%s)" % (a.frm, a.to))
    make_campaign(a.board, a.frm, a.to, a.key)


def make_campaign(bid, frm, to, key=None):
    b, mcf, key = board(bid), campaign_path(bid, frm, to), key or default_key()
    check_key(key)
    tool(["make", "--key", key, "--old", find_fw(bid, frm), "--new", find_fw(bid, to), "--target", b["fuota"]["target"],
          "--from", str(build_int(frm)), "--to", str(build_int(to)), "--max-patch", str(b["fuota"]["max_patch"]), "--out", mcf])
    print("  -> " + os.path.relpath(mcf, REPO))


def pick_port(port):
    if port:
        return port
    found = subprocess.run([vpy(), "-c", "import serial.tools.list_ports as l;[print(p.device) for p in l.comports() if p.vid]"],
                           capture_output=True, text=True).stdout.split()
    if len(found) == 1:
        print("port: " + found[0])
        return found[0]
    die("nem egyértelmű a soros port (%s). Add meg: --port COM5 vagy /dev/ttyACM0" % (", ".join(found) or "nincs eszköz"))


def cmd_upload(a):
    ensure_venv()
    mcf = a.file or campaign_path(a.board, a.frm, a.to)
    if not os.path.isfile(mcf):
        die("nincs frissítőcsomag: %s" % mcf)
    tool(["upload", mcf, "--port", pick_port(a.port)])


def uf2_drives():
    cands = ["%s:\\" % chr(c) for c in range(ord("D"), ord("Z") + 1)] if WIN else \
        sum([glob.glob(p) for p in ["/media/*/*", "/run/media/*/*", "/Volumes/*", "/mnt/*"]], [])
    return [d for d in cands if os.path.isfile(os.path.join(d, "INFO_UF2.TXT"))]


def cmd_flash(a):
    split_target(a)
    if not a.board or not a.role:
        die("add meg: --target <board>:<szerep> (lásd: list)")
    ensure_venv()
    b = board(a.board)
    fw = find_out(a.board, a.role, a.build, ".uf2" if b["platform"] == "nrf52" else "-merged.bin")
    if not fw:
        die("nincs kész firmware: %s, %s, b%s – előbb futtasd a Buildet" % (a.board, a.role, a.build))
    print("firmware: " + os.path.relpath(fw, REPO))
    if b["platform"] == "nrf52":
        uf2 = fw
        say("Nyomd meg kétszer gyorsan a RESET gombot (UF2 meghajtó). Max. 90 mp-et várok…")
        for _ in range(90):
            d = uf2_drives()
            if d:
                print("UF2 meghajtó: " + d[0])
                try:
                    shutil.copy(uf2, d[0])
                except OSError:
                    pass
                say("Kész, az eszköz újraindul.")
                return
            time.sleep(1)
        die("nem találtam UF2 meghajtót (INFO_UF2.TXT)")
    merged = fw
    run([vpy(), "-m", "esptool", "--chip", "esp32s3", "--port", pick_port(a.port), "--baud", "921600", "write_flash", "0x0", merged])


# ------------------------------------------------------------------ GitHub
def need_gh():
    """A GitHub parancssori program (gh), bejelentkezve, ehhez a repóhoz. Visszaadja a repó nevét, vagy None-t és kiírja a teendőt."""
    if not shutil.which("gh"):
        print("Hiányzik a GitHub parancssori programja (gh). Telepítés: https://cli.github.com  – utána egyszer: gh auth login")
        return None
    r = subprocess.run(["gh", "repo", "view", "--json", "nameWithOwner,visibility", "--jq", '.nameWithOwner + " " + .visibility'],
                       cwd=REPO, capture_output=True, text=True)
    if r.returncode != 0 or not r.stdout.strip():
        print("A gh nem éri el a repót: %s\nEgyszer kell: gh auth login; és a mappa legyen feltöltve GitHubra." % r.stderr.strip())
        return None
    return r.stdout.split()


def cmd_release(a):
    d = out_dir_of("repeater", a.build)
    files = sorted(os.path.basename(f) for f in glob.glob(os.path.join(d, "hellcore-*")) if f.endswith((".uf2", ".bin", ".mcf", "-ota.zip")))
    if not any(f.endswith((".uf2", ".bin")) for f in files):
        die("nincs kész firmware: %s – előbb: FUOTA: Build (repeater)" % os.path.relpath(d, REPO))
    with open(os.path.join(d, "SHA256SUMS.txt"), "w") as f:
        for n in files:
            f.write("%s  %s\n" % (hashlib.sha256(open(os.path.join(d, n), "rb").read()).hexdigest(), n))
    os.makedirs(BUILD, exist_ok=True)
    notes = os.path.join(BUILD, "release-b%s.md" % a.build)
    import release      # scripts/release.py: ugyanazt a kétnyelvű leírást használja a workflow is
    open(notes, "w", encoding="utf-8").write(release.notes(REPO, a.build, build_int(a.build), d))
    up = [os.path.join(d, n) for n in files + ["SHA256SUMS.txt"]] + [os.path.join(REPO, n) for n in ("LICENSE", "THIRD-PARTY-LICENSES.txt")]
    tag = release.tag(REPO, a.build)
    say("Ezek kerülnek a(z) %s release-be:" % tag)
    for f in up:
        print("  %8.0f KB  %s" % (os.path.getsize(f) / 1024.0, os.path.relpath(f, REPO)))
    repo = need_gh()
    if not repo:
        say("Kézzel is feltöltheted: a GitHubon Releases -> Draft a new release, tag: %s; húzd be a fenti fájlokat.\n"
            "A leírás szövege: %s" % (tag, os.path.relpath(notes, REPO)))
        sys.exit(1)
    print("\nRepó: %s (%s)" % (repo[0], "NYILVÁNOS – bárki letöltheti" if repo[1] == "PUBLIC" else "nem nyilvános"))
    if input("Közzéteszem? Írd be: igen > ").strip().lower() != "igen":
        die("megszakítva, semmi sem került fel")
    cmd = ["gh", "release", "create", tag] + up + ["--title", release.title(REPO, a.build), "--notes-file", notes]
    if a.prerelease == "igen":
        cmd.append("--prerelease")
    run(cmd, cwd=REPO)
    say("Kész: https://github.com/%s/releases/tag/%s" % (repo[0], tag))


def cmd_secrets(a):
    ensure_venv()
    repo = need_gh()
    if not repo:
        sys.exit(1)
    key = default_key()
    check_key(key)
    say("A frissítőcsomag aláíró kulcsa ide kerül: %s -> Settings -> Secrets -> FUOTA_SIGNING_KEY\n"
        "Csak akkor kell, ha a GitHubon is akarsz frissítőcsomagot készíteni. Feltöltés után ott sem olvasható vissza." % repo[0])
    if input("Feltöltsem? (igen/nem) > ").strip().lower() != "igen":
        die("megszakítva, semmi sem került fel")
    r = subprocess.run(["gh", "secret", "set", "FUOTA_SIGNING_KEY"], cwd=REPO, input=open(key, encoding="utf-8").read().strip(), text=True)
    if r.returncode != 0:
        die("nem sikerült")
    say("Kész.")


def cmd_monitor(a):
    ensure_venv()
    run([vbin("pio"), "device", "monitor", "-b", "115200", "--echo", "--eol", "CRLF", "--port", pick_port(a.port)], check=False)


def cmd_test(a):
    ensure_venv()
    sync_meshcore(a.ref or CFG["meshcore_ref"])
    tkey, tpub = os.path.join(BUILD, "test.key"), os.path.join(BUILD, "test_pubkey.h")
    if not os.path.isfile(tpub):
        tool(["keygen", "--key", tkey, "--header", tpub])
    run([vpy(), os.path.join(REPO, "scripts", "integrate.py"), "--meshcore", MC, "--build", "1", "--pubkey", tpub])
    say("Natív egységtesztek (MeshCore)")
    run([vbin("pio"), "test", "-d", MC, "-e", "native"])
    if not WIN and shutil.which("sh") and (shutil.which("cc") or shutil.which("gcc")):
        say("FUOTA PC-s tesztek")
        env = dict(os.environ, PATH=os.path.dirname(vpy()) + os.pathsep + os.environ["PATH"])
        run(["sh", "tools/fuota/tests/run_tests.sh"], cwd=MC, env=env)


def cmd_clean(a):      # futó build közben ne indítsd
    shutil.rmtree(os.path.join(MC, ".pio"), ignore_errors=True)
    shutil.rmtree(WORK, ignore_errors=True)
    say("Törölve: .build/meshcore/.pio és .build/work (az out/ kész firmware-jei megmaradnak, a FUOTA frissítőcsomagokhoz kellenek)")


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sp = p.add_subparsers(dest="cmd", required=True)
    k = sp.add_parser("setup"); k.add_argument("--ref"); k.set_defaults(fn=cmd_setup)
    sp.add_parser("secrets", help="az aláíró kulcs feltöltése a GitHub titkai közé").set_defaults(fn=cmd_secrets)
    k = sp.add_parser("release", help="a helyben készült firmware feltöltése GitHub release-be")
    k.add_argument("--build", type=build_label, required=True); k.add_argument("--prerelease", choices=["igen", "nem"], default="nem")
    k.set_defaults(fn=cmd_release)
    sp.add_parser("ci", help="VS Code taskok létrehozása (scripts/ci -> .vscode)").set_defaults(fn=cmd_ci)
    sp.add_parser("list").set_defaults(fn=cmd_list)
    k = sp.add_parser("build")
    k.add_argument("--mode", choices=["fuota", "repeater"], default="fuota", help="elhagyható, csak repeater készül")
    k.add_argument("--target", help="<board>:repeater, pl. heltec_t096:repeater; all:all = minden eszköz egymás után")
    k.add_argument("--board", default="all"); k.add_argument("--role", default="all"); k.add_argument("--build", type=build_label, required=True)
    k.add_argument("--ref", help="MeshCore commit / tag / branch (alap: hellcore.json)")
    k.add_argument("--mcf", choices=["ask", "prev", "all", "no"], default="ask", help="frissítőcsomag a régi buildekről")
    k.add_argument("--keep-going", action="store_true", help="egy hibás build után is folytatja")
    k.set_defaults(fn=cmd_build)
    k = sp.add_parser("keygen"); k.add_argument("--key"); k.set_defaults(fn=cmd_keygen)
    for name, fn in (("campaign", cmd_campaign), ("upload", cmd_upload)):
        k = sp.add_parser(name); k.add_argument("--board", required=True)
        k.add_argument("--from", dest="frm", type=build_label); k.add_argument("--to", type=build_label)
        k.add_argument("--key"); k.add_argument("--port"); k.add_argument("--file"); k.set_defaults(fn=fn)
    k = sp.add_parser("flash"); k.add_argument("--mode", choices=["fuota", "repeater"], default="fuota", help="elhagyható, csak repeater készül")
    k.add_argument("--target"); k.add_argument("--board"); k.add_argument("--role")
    k.add_argument("--build", type=build_label, required=True); k.add_argument("--port"); k.set_defaults(fn=cmd_flash)
    k = sp.add_parser("monitor"); k.add_argument("--port"); k.set_defaults(fn=cmd_monitor)
    k = sp.add_parser("test"); k.add_argument("--ref"); k.set_defaults(fn=cmd_test)
    sp.add_parser("clean").set_defaults(fn=cmd_clean)
    a = p.parse_args()
    if a.cmd == "campaign" and (a.frm is None or a.to is None):
        die("--from és --to kell")
    if a.cmd == "upload" and not a.file and (a.frm is None or a.to is None):
        die("--from és --to (vagy --file) kell")
    a.fn(a)


if __name__ == "__main__":
    main()
