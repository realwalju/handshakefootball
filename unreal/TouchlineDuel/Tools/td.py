"""Build, measure and compare Touchline Duel from the command line.

  python Tools/td.py build
  python Tools/td.py probe [match control kicks] [--seed 7] [--seconds 60] [--fps 60] [--set td.Ball.Drag=1.1 ...]
  python Tools/td.py shots [--only broadcast,player] [--size 1600x900]
  python Tools/td.py shots hud                   graphics, menus and the pictures around a goal
  python Tools/td.py strips [--only shot,run]     frames of one action side by side
  python Tools/td.py probe sound --out RUN        a match recorded as sound.wav, without playing it aloud
  python Tools/td.py score RUN [--against BASE]
  python Tools/td.py script Tools/make_x.py [--rendering]     run a Python script in the editor

Probes are independent, so they run side by side. A machine-wide memory budget keeps the number of
Unreal processes and builds safe, even when several copies of this script are running.
"""
import argparse, ctypes, hashlib, json, msvcrt, os, re, subprocess, sys, tempfile, time

HERE = os.path.dirname(os.path.abspath(__file__))
PROJECT = os.path.dirname(HERE)
ENGINE = os.environ.get("TD_ENGINE", r"D:\Epic Games\UE_5.9\Engine")
LOCKS = os.environ.get("TD_LOCKS", os.path.join(tempfile.gettempdir(), "touchline-locks"))
BUDGET_GB = int(os.environ.get("TD_BUDGET_GB", "11"))  # shared by every Unreal process and build
MODES = ("match", "control", "kicks")
SPARE_GB = 1.5  # physical memory always left for whatever else the machine is doing
LOW = subprocess.BELOW_NORMAL_PRIORITY_CLASS  # inherited by compilers and shader workers


def free_gb():
    class Status(ctypes.Structure):
        _fields_ = [("length", ctypes.c_ulong), ("load", ctypes.c_ulong)] + [
            (n, ctypes.c_ulonglong) for n in ("total", "free", "tp", "fp", "tv", "fv", "ev")]
    s = Status()
    s.length = ctypes.sizeof(s)
    ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(s))
    return s.free / 2 ** 30


class Memory:
    """Claims part of a machine-wide memory budget, one lock file per gigabyte, after taking one of the
    named turns if there are any ("gpu", "build0"). The operating system drops the locks when the holder
    exits, so a killed run never leaves the budget short."""

    def __init__(self, gigabytes, *turns):
        self.want, self.turns, self.turn, self.held = gigabytes, turns, None, []

    @staticmethod
    def _try(name):
        f = open(os.path.join(LOCKS, name), "a+")
        try:
            f.seek(0)
            msvcrt.locking(f.fileno(), msvcrt.LK_NBLCK, 1)
            return f
        except OSError:
            f.close()

    @staticmethod
    def _drop(f):
        f.seek(0)
        msvcrt.locking(f.fileno(), msvcrt.LK_UNLCK, 1)
        f.close()

    def __enter__(self):
        os.makedirs(LOCKS, exist_ok=True)
        while self.turns and not self.turn:
            self.turn = next(filter(None, (self._try(t + ".lock") for t in self.turns)), None)
            if not self.turn:
                time.sleep(0.7)
        while True:
            gate = self._try("gate.lock")
            if gate:
                for i in range(BUDGET_GB):
                    f = self._try(f"gb{i}.lock") if len(self.held) < self.want else None
                    if f:
                        self.held.append(f)
                ready = len(self.held) == self.want and free_gb() > self.want + SPARE_GB
                if ready:
                    time.sleep(1.5)  # let this one claim its memory before the next one looks
                self._drop(gate)
                if ready:
                    return self
                self._release()
            time.sleep(0.7)

    def _release(self):
        while self.held:
            self._drop(self.held.pop())

    def __exit__(self, *_):
        self._release()
        if self.turn:
            self._drop(self.turn)
            self.turn = None


class Project:
    """Runs of one copy of the project may overlap; a build needs it alone, or files are swapped under a running game."""
    SHARES = 16

    def __init__(self, project, alone=False):
        self.name = "project_" + hashlib.md5(os.path.abspath(project).lower().encode()).hexdigest()[:10] + ".lock"
        self.tries = [(0, self.SHARES)] if alone else [(i, 1) for i in range(self.SHARES)]

    def __enter__(self):
        os.makedirs(LOCKS, exist_ok=True)
        self.file = open(os.path.join(LOCKS, self.name), "a+")
        while True:
            for self.held in self.tries:
                try:
                    self._lock(msvcrt.LK_NBLCK)
                    return self
                except OSError:
                    pass
            time.sleep(0.7)

    def _lock(self, mode):
        self.file.seek(self.held[0])
        msvcrt.locking(self.file.fileno(), mode, self.held[1])

    def __exit__(self, *_):
        self._lock(msvcrt.LK_UNLCK)
        self.file.close()


def uproject(project):
    return os.path.join(project, "TouchlineDuel.uproject")


def build(project):
    start = time.time()
    log = os.path.join(project, "Saved", "Logs", "td_build.txt")
    os.makedirs(os.path.dirname(log), exist_ok=True)
    with Project(project, alone=True), Memory(3, "build0", "build1"), open(log, "w", encoding="utf-8", errors="replace") as out:
        start = time.time()
        # What Build.bat does, minus its lock, so that two copies of the project can build side by side.
        dotnet = os.path.join(ENGINE, r"Binaries\ThirdParty\DotNet\10.0\win-x64")
        env = dict(os.environ, DOTNET_ROOT=dotnet, DOTNET_MULTILEVEL_LOOKUP="0", DOTNET_ROLL_FORWARD="LatestMajor", DOTNET_gcServer="0",
                   PATH=dotnet + os.pathsep + os.environ["PATH"])
        code = subprocess.call([os.path.join(dotnet, "dotnet.exe"), r"..\Binaries\DotNET\UnrealBuildTool\UnrealBuildTool.dll",
                                "TouchlineDuelEditor", "Win64", "Development", "-Project=" + uproject(project), "-NoMutex",
                                "-MaxParallelActions=10", "-Log=" + os.path.join(project, "Saved", "Logs", "ubt.txt")],
                               cwd=os.path.join(ENGINE, "Source"), env=env, stdout=out, stderr=out, creationflags=LOW)
    text = open(log, encoding="utf-8", errors="replace").read()
    for line in sorted(set(re.findall(r"^.*(?:error|warning) (?:C|LNK|:)\d*.*$", text, re.M)))[:40]:
        print(line.strip())
    print(f"build {'ok' if code == 0 else 'FAILED'} in {time.time() - start:.0f}s  ({log})")
    return code


def script(project, path, rendering):
    """Runs a Python script inside the editor, for generating assets."""
    log = os.path.join(project, "Saved", "Logs", "td_script.txt")
    with Project(project), Memory(4, "gpu") if rendering else Memory(3):
        start = time.time()
        proc = subprocess.Popen(
            [os.path.join(ENGINE, r"Binaries\Win64\UnrealEditor-Cmd.exe"), uproject(project), "-run=pythonscript",
             "-script=" + os.path.abspath(path), "-EnablePlugins=PythonScriptPlugin,GeometryScripting,EditorScriptingUtilities",
             "-DisablePlugins=AndroidFileServer",  # it writes a random token into DefaultEngine.ini
             "-unattended", "-nosplash", "-nosound", "-abslog=" + log,
             "-AllowCommandletRendering" if rendering else "-nullrhi"],
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, creationflags=LOW)
        ok = wait(proc, 900, "script", log) and proc.returncode == 0
    for line in open(log, encoding="utf-8", errors="replace"):
        if "LogPython" in line or "Error:" in line:
            print(re.sub(r"^\[[^\]]*\]\[[^\]]*\]", "", line.rstrip())[:400])
    print(f"script {'ok' if ok else 'FAILED'} in {time.time() - start:.0f}s  ({log})")
    return ok


def launch(project, mode, out, seconds, seed, cvars, extra, log):
    args = [os.path.join(ENGINE, r"Binaries\Win64\UnrealEditor-Cmd.exe"), uproject(project), "-game", "-unattended",
            "-nosplash", "-nopause", f"-TDProbe={mode}", f"-TDOut={out}",
            f"-TDSeconds={seconds}", f"-TDSeed={seed}", f"-abslog={log}"] + extra
    # A benchmark has no sound at all. The other way renders it into memory only, in step with the game.
    args += ["-Deterministic", "-DeterministicAudio"] if mode == "sound" else ["-benchmark", "-nosound"]
    if cvars:
        args.append("-dpcvars=" + ",".join(cvars))
    return subprocess.Popen(args, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, creationflags=LOW)


def wait(proc, limit, name, log):
    try:
        proc.wait(limit)
    except subprocess.TimeoutExpired:
        proc.kill()  # only the process started above
        print(f"{name}: stopped after {limit}s, see {log}")
        return False
    return True


def probe(project, out, modes, seconds, seed, cvars, fps):
    from concurrent.futures import ThreadPoolExecutor
    os.makedirs(out, exist_ok=True)

    def one(mode):
        path, log = os.path.join(out, mode + ".json"), os.path.join(out, mode + ".log")
        if os.path.exists(path):
            os.remove(path)
        with Project(project), Memory(2):
            start = time.time()
            finished = wait(launch(project, mode, path, seconds, seed, cvars, ["-nullrhi", f"-TDFps={fps}"], log), 240, mode, log)
        ok = finished and os.path.exists(path)
        print(f"{mode}: {'ok' if ok else 'NO RESULT'} in {time.time() - start:.0f}s  ({path if ok else log})", flush=True)
        return ok

    with ThreadPoolExecutor(len(modes)) as pool:
        return all(pool.map(one, modes))


def shots(project, out, only, size, cvars, mode="visual"):
    os.makedirs(out, exist_ok=True)
    w, h = size.lower().split("x")
    log = os.path.join(out, mode + ".log")
    extra = ["-RenderOffscreen", f"-ResX={w}", f"-ResY={h}", "-ForceRes", "-windowed"]
    if only:
        extra.append("-TDShots=" + only)
    with Project(project), Memory(4, "gpu"):
        start = time.time()
        ok = wait(launch(project, mode, out, 0, 7, cvars, extra, log), 420, mode, log)
    names = sorted(f for f in os.listdir(out) if f.endswith(".png"))
    print(f"{mode}: {len(names)} pictures in {time.time() - start:.0f}s -> {out}")
    if mode == "strips" and names:
        join_strips(out, names)
    return ok and bool(names)


def join_strips(out, names):
    """Lays each action's frames out as one 4-wide picture, if Pillow is installed."""
    try:
        from PIL import Image
    except ImportError:
        return
    groups = {}
    for n in names:
        if re.fullmatch(r".+_\d\d\.png", n):
            groups.setdefault(n[:-7], []).append(n)
    for name, frames in groups.items():
        pictures = [Image.open(os.path.join(out, f)).convert("RGB") for f in frames]
        w, h = pictures[0].size
        scale = min(1.0, 520 / w)
        w, h = int(w * scale), int(h * scale)
        sheet = Image.new("RGB", (w * 4, h * ((len(pictures) + 3) // 4)))
        for i, pic in enumerate(pictures):
            sheet.paste(pic.resize((w, h), Image.LANCZOS), (i % 4 * w, i // 4 * h))
        sheet.save(os.path.join(out, f"strip_{name}.jpg"), quality=88)


# ------------------------------------------------------------------------------------------------
# Scorecard. Every entry: (group, name, weight, lookup, low, high, tolerance). Inside [low, high] is
# full marks; outside, marks fall to zero over `tolerance`. Ranges are real football values, or for
# the control group what responsive football games feel like.
# ------------------------------------------------------------------------------------------------
def k(case, field):
    return lambda r: r["kicks"][case][field]


def c(step, field):
    return lambda r: r["control"][step][field]


def m(field):
    return lambda r: r["match"][field]


CARD = [
    # The complaint: the ball must not cross the pitch, and nobody kicks harder than a person can.
    ("flight", "fastest ball in play, m/s", 3, m("ball_speed_max"), 16, 34, 4),
    ("flight", "cross-field flights (>55 m)", 3, m("cross_field_flights"), 0, 0, 2),
    ("flight", "sideways curl in play, g", 2, m("curl_g_max"), 0, 1.0, 0.8),
    ("flight", "35 m lob launch, m/s", 2, k("lob_35m", "launch_speed"), 19, 25.5, 4),
    ("flight", "50 m lob launch, m/s", 2, k("lob_50m", "launch_speed"), 24, 31.5, 4),
    ("flight", "68 m lob launch, m/s", 2, k("lob_68m", "launch_speed"), 24, 32.5, 4),
    ("flight", "68 m lob distance, m", 2, k("lob_68m", "carry"), 40, 62, 8),
    ("flight", "90 m shot carry, m", 3, k("shot_90m_p75", "carry"), 12, 58, 10),
    ("flight", "90 m shot apex, m", 2, k("shot_90m_p75", "apex"), 0.3, 9, 4),
    ("flight", "90 m full-power launch, m/s", 2, k("shot_90m_p100", "launch_speed"), 26, 33.5, 3),
    ("flight", "16 m full-power launch, m/s", 2, k("shot_16m_p100", "launch_speed"), 26, 33.5, 3),
    ("flight", "25 m power shot at goal line, m/s", 2, k("shot_25m_p100", "goal_line_speed"), 18, 27.5, 4),
    ("flight", "25 m power shot apex, m", 1, k("shot_25m_p100", "apex"), 0.3, 3.6, 1.5),
    ("flight", "finesse bend over 20 m, m", 1, k("finesse_20m", "curl_offset"), 0.7, 3.2, 1.0),
    ("flight", "finesse curl, g", 2, k("finesse_20m", "curl_g"), 0.25, 1.1, 0.7),
    ("flight", "air drag at shooting speed, m/s2", 3, k("shot_25m_p75", "air_drag"), 5.5, 11, 3),
    ("flight", "8 m pass launch, m/s", 2, k("pass_08m", "launch_speed"), 6, 12.5, 4),
    ("flight", "15 m pass arrival, m/s", 2, k("pass_15m", "arrival_speed"), 4.5, 10.5, 3),
    ("flight", "25 m pass arrival, m/s", 2, k("pass_25m", "arrival_speed"), 4.5, 12, 3),
    ("flight", "35 m pass arrival, m/s", 1, k("pass_35m", "arrival_speed"), 3.5, 12, 3),
    # Ball reacts to touches instead of being glued on or teleported.
    ("touch", "ball teleports per minute", 3, m("teleports_per_min"), 0, 0.2, 3),
    ("touch", "dribble touches per second", 3, lambda r: r["control"]["ball_touches_per_s"], 1.6, 4.2, 1.4),
    ("touch", "gap between feet and ball, p10-p90 cm", 2,
     lambda r: r["control"]["ball_gap_p90"] - r["control"]["ball_gap_p10"], 28, 150, 28),
    ("touch", "largest dribble gap, cm", 1, lambda r: r["control"]["ball_gap_max"], 90, 320, 90),
    ("touch", "ball lost while dribbling alone", 3, lambda r: r["control"]["ball_lost_fraction"], 0, 0.04, 0.2),
    # Contact happens at the foot or body, and a harder ball is harder to kill.
    ("touch", "distance at which a pass is grabbed, cm", 3, k("feed_firm", "contact_gap"), 20, 80, 50),
    ("touch", "hard ball runs away further, m", 2,
     lambda r: r["kicks"]["feed_hard"]["max_away"] - r["kicks"]["feed_soft"]["max_away"], 0.25, 3.5, 0.5),
    ("touch", "soft pass settled in, s", 2, k("feed_soft", "settle"), 0.03, 0.6, 0.5),
    ("touch", "ball 2.2 m up taken at height, cm", 2,
     lambda r: 0 if r["kicks"]["feed_overhead"]["contact_time"] < 0 else r["kicks"]["feed_overhead"]["contact_height"]
     if r["kicks"]["feed_overhead"]["speed_after"] < 3 else 0, 0, 140, 60),
    ("touch", "body blocks a drive: pace kept", 3,
     lambda r: 9 if r["kicks"]["feed_block"]["contact_time"] < 0 or r["kicks"]["feed_block"]["contact_gap"] > 90
     else r["kicks"]["feed_block"]["speed_after"] / max(0.1, r["kicks"]["feed_block"]["speed_before"]), 0.1, 0.65, 0.4),
    ("touch", "loose-ball share of play", 1, m("loose_fraction"), 0.18, 0.5, 0.15),
    # Movement.
    ("control", "input response, s", 3, c("free_jog_start", "response"), 0, 0.07, 0.1),
    ("control", "jog start to 90%, s", 2, c("free_jog_start", "t90"), 0.25, 0.55, 0.4),
    ("control", "sprint start to 90%, s", 2, c("free_sprint_start", "t90"), 0.8, 1.6, 0.6),
    ("control", "jog stop, s", 2, c("free_jog_stop", "stop_time"), 0.15, 0.45, 0.35),
    ("control", "sprint stop, s", 2, c("free_sprint_stop", "stop_time"), 0.45, 0.95, 0.5),
    ("control", "jog 180 turn, s", 3, c("free_jog_turn180", "turn_time"), 0.15, 0.55, 0.4),
    ("control", "jog 90 turn, s", 2, c("free_jog_turn90", "turn_time"), 0.08, 0.35, 0.3),
    ("control", "sprint 90 turn, s", 2, c("free_sprint_turn90", "turn_time"), 0.25, 0.75, 0.5),
    ("control", "sprint 180 turn, s", 2, c("free_sprint_turn180", "turn_time"), 0.5, 1.05, 0.6),
    ("control", "half stick gives half speed", 2,
     lambda r: r["control"]["free_half_stick"]["end"] / max(0.1, r["control"]["free_jog_start"]["peak"]), 0.42, 0.62, 0.2),
    ("control", "zigzag speed kept", 2,
     lambda r: r["control"]["free_zigzag4"]["mean"] / max(0.1, r["control"]["free_jog_start"]["peak"]), 0.72, 1.0, 0.3),
    ("control", "peak acceleration, m/s2", 1, lambda r: r["control"]["free_max_accel"], 6, 22, 15),
    ("control", "jog 180 turn with ball, s", 2, c("ball_jog_turn180", "turn_time"), 0.2, 0.75, 0.4),
    ("control", "pass goes where it is aimed, deg off", 3, k("pass_aimed_away", "aim_error"), 0, 25, 40),
    ("control", "lob goes where it is aimed, deg off", 1, k("lob_aimed_away", "aim_error"), 0, 25, 40),
    ("control", "kick latency, s", 3, k("pass_15m", "latency"), 0, 0.11, 0.12),
    # Boots grip the turf and meet the ball.
    ("anim", "jog: planted boot slides (share of speed)", 3, c("free_jog_start", "foot_slide"), 0, 0.15, 0.45),
    ("anim", "sprint: planted boot slides", 3, c("free_sprint_start", "foot_slide"), 0, 0.18, 0.45),
    ("anim", "turning: planted boot slides", 2, c("free_jog_turn180", "foot_slide"), 0, 0.25, 0.5),
    ("anim", "boot to ball when passing, cm", 3, k("pass_15m", "foot_gap"), 0, 10, 40),
    ("anim", "boot to ball when shooting, cm", 3, k("shot_25m_p100", "foot_gap"), 0, 10, 40),
    ("anim", "boot to ball on dribble touches, cm", 3, lambda r: r["control"]["touch_foot_gap"], 0, 10, 40),
    ("anim", "boot speed in a full shot, m/s", 2, k("shot_25m_p100", "foot_speed"), 13, 28, 10),
    # The match still has to be a football match.
    ("match", "passes per minute", 2, m("passes_per_min"), 7, 26, 6),
    ("match", "pass completion", 3, m("pass_completion"), 0.66, 0.92, 0.25),
    ("match", "shots per minute", 2, lambda r: r["match"]["shots"] / (r["match"]["sim_seconds"] / 60), 0.7, 4.5, 2),
    ("match", "time with ball dead", 1, m("dead_fraction"), 0.02, 0.3, 0.2),
    ("match", "invalid positions", 3, m("bad_numbers"), 0, 0, 1),
]


def load(run):
    data = {}
    for mode in MODES:
        path = os.path.join(run, mode + ".json")
        if os.path.exists(path):
            data[mode] = json.load(open(path, encoding="utf-8"))
    return data


def marks(data):
    rows = []
    for group, name, weight, get, low, high, tol in CARD:
        try:
            value = float(get(data))
        except (KeyError, ZeroDivisionError, TypeError):
            rows.append((group, name, weight, None, low, high, 0.0))
            continue
        miss = max(low - value, value - high, 0.0)
        failed = value == -1.0 and low >= 0  # the probe writes -1 when the thing never happened
        rows.append((group, name, weight, value, low, high, 0.0 if failed else max(0.0, 1.0 - miss / tol)))
    return rows


def totals(rows):
    groups = {}
    for group, _, weight, _, _, _, mark in rows:
        got, of = groups.get(group, (0.0, 0.0))
        groups[group] = (got + weight * mark, of + weight)
    out = {g: 100 * a / b for g, (a, b) in groups.items()}
    out["total"] = 100 * sum(a for a, _ in groups.values()) / sum(b for _, b in groups.values())
    return out


def score(run, against=None):
    rows, base = marks(load(run)), marks(load(against)) if against else None
    for i, (group, name, weight, value, low, high, mark) in enumerate(rows):
        shown = "missing" if value is None else f"{value:8.2f}"
        before = "" if not base else ("  was  missing" if base[i][3] is None else f"  was {base[i][3]:8.2f}")
        print(f"{group:8} {name:40} {shown}  want {low:g}..{high:g}{before}   {'ok' if mark == 1 else f'{mark:.2f}'}")
    now, old = totals(rows), totals(base) if base else {}
    print("  ".join(f"{g} {v:.1f}" + (f" (was {old[g]:.1f})" if old else "") for g, v in now.items()))
    return now


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("command", choices=("build", "probe", "shots", "strips", "score", "script"))
    p.add_argument("names", nargs="*")
    p.add_argument("--project", default=PROJECT)
    p.add_argument("--out")
    p.add_argument("--seed", type=int, default=7)
    p.add_argument("--seconds", type=int, default=60)
    p.add_argument("--fps", type=int, default=60)
    p.add_argument("--set", nargs="*", default=[], metavar="CVAR=VALUE")
    p.add_argument("--only", default="")
    p.add_argument("--size", default="1600x900")
    p.add_argument("--against")
    p.add_argument("--rendering", action="store_true", help="script needs the GPU")
    a = p.parse_args()
    out = os.path.abspath(a.out or os.path.join(a.project, "Saved", "Probe"))
    if a.command == "build":
        return build(a.project)
    if a.command == "probe":
        ok = probe(a.project, out, a.names or list(MODES), a.seconds, a.seed, a.set, a.fps)
        if ok and not a.names:
            score(out, a.against)
        return 0 if ok else 1
    if a.command == "shots":
        return 0 if shots(a.project, out, a.only, a.size, a.set, a.names[0] if a.names else "visual") else 1
    if a.command == "strips":
        return 0 if shots(a.project, out, a.only, "960x720" if a.size == "1600x900" else a.size, a.set, "strips") else 1
    if a.command == "script":
        return 0 if script(a.project, a.names[0], a.rendering) else 1
    score(a.names[0] if a.names else out, a.against)
    return 0


if __name__ == "__main__":
    sys.exit(main())
