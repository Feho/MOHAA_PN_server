#!/usr/bin/env python3
"""Isolated test bench: bot-only rounds, a filmed spectator client, and a comparison of versions.

See README.md next to this file. Usually started from the justfile:
  just bench m5l3                         play rounds with the scripts of this checkout
  just bench m5l3 --rev HEAD --label old  the same with the scripts and game.so of a commit
  just bench-compare old new              compare two labels
  just film m5l3                          record a spectator, in real time
"""
import argparse
import collections
import glob
import math
import os
import re
import shutil
import signal
import subprocess
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parent.parent
BENCH = Path(os.environ.get("BENCH_DIR", Path.home() / ".cache/mohaa-bench"))
OPENMOHAA = Path(os.environ.get("OPENMOHAA_DIR", REPO.parent / "openmohaa"))
SCRIPT_DIRS = ("global", "maps", "bots", "ubersound", "squadmaker_config", "supportgun_config")
PAK_PLACES = (os.environ.get("MOHAA_PAKS"), "/mnt/user-data/uploads/*", "/mnt/user-data/uploads",
              str(REPO / "main"), str(Path.home() / "dev/main"))


# --- set-up ---------------------------------------------------------------------------------------

def find_paks():
    """The stock Pak0-Pak5 of the game, which are not in the repository."""
    found = {}
    for place in filter(None, PAK_PLACES):
        for path in glob.glob(place + "/[Pp]ak[0-5].pk3"):
            found.setdefault(Path(path).name.capitalize(), Path(path).resolve())
    missing = [f"Pak{i}.pk3" for i in range(6) if f"Pak{i}.pk3" not in found]
    if missing:
        sys.exit(f"missing {', '.join(missing)}: set MOHAA_PAKS to the folder that holds them")
    return found


def link_paks(folder):
    folder.mkdir(parents=True, exist_ok=True)
    paks = dict(find_paks())
    paks.update({p.name: p for p in (REPO / "main").glob("*.pk3")})
    for name, target in paks.items():
        link = folder / name
        if link.is_symlink() and link.resolve() == target:
            continue
        link.unlink(missing_ok=True)
        link.symlink_to(target)


def source_tree(rev):
    """This checkout, or a copy of a commit."""
    if not rev:
        return REPO
    commit = subprocess.check_output(["git", "-C", REPO, "rev-parse", rev + "^{commit}"], text=True).strip()
    tree = BENCH / "trees" / commit
    if not tree.exists():
        part = tree.with_suffix(".part")
        shutil.rmtree(part, ignore_errors=True)
        part.mkdir(parents=True)
        git = subprocess.Popen(["git", "-C", REPO, "archive", commit, "game.so", "omohaaded", "main/server.cfg",
                                *[f"main/{d}" for d in SCRIPT_DIRS]], stdout=subprocess.PIPE)
        subprocess.run(["tar", "x", "-C", part], stdin=git.stdout, check=True)
        if git.wait():
            sys.exit(f"cannot read {rev}")
        part.rename(tree)
    return tree


def map_script(main, name):
    """maps/<name>.scr, whatever its case."""
    for path in (main / "maps").rglob("*.scr"):
        if str(path.relative_to(main / "maps"))[:-4].lower() == name.lower():
            return path
    sys.exit(f"no main/maps/{name}.scr in the repository: the recorder needs one")


def server_config(tree, extra):
    """server.cfg without what reaches the outside or changes the map."""
    text = (tree / "main/server.cfg").read_text(errors="replace")
    text = re.sub(r"(?mi)^\s*map\s.*$", "", text)
    text = re.sub(r"(?mi)^\s*sets?a?\s+(sv_gamespy|sv_mapRotation|rconpassword)\b.*$", "", text)
    lines = ["set sv_gamespy 0", 'set sv_mapRotation ""', "set rush_debug 1", "set bot_stuck_debug 1"]
    return text + "\n" + "\n".join(lines + [f'set {k} "{v}"' for k, v in extra]) + "\n"


def make_server(run, tree, name, game_so, extra):
    base, home = run / "base", run / "home"
    shutil.rmtree(run, ignore_errors=True)
    link_paks(base / "main")
    shutil.copy(tree / "omohaaded", base)
    shutil.copy(game_so or tree / "game.so", base / "game.so")
    (home / "main").mkdir(parents=True)
    for folder in SCRIPT_DIRS:
        if (tree / "main" / folder).is_dir():
            shutil.copytree(tree / "main" / folder, home / "main" / folder)
    shutil.copy(HERE / "recorder.scr", home / "main/global/bench_recorder.scr")
    script = map_script(home / "main", name)
    text = script.read_text(encoding="latin-1", newline="")
    text, count = re.subn(r"(?m)^([ \t]*main[^\n:]*:[^\n]*\n)", r"\1exec global/bench_recorder.scr\n", text, count=1)
    if not count:
        sys.exit(f"{script}: no main label")
    script.write_text(text, encoding="latin-1", newline="")
    (home / "main/bench.cfg").write_text(server_config(tree, extra))


def server_command(run, port, name, timescale):
    base, home = run / "base", run / "home"
    return ["./omohaaded", "+set", "com_target_game", "0", "+set", "dedicated", "1", "+set", "net_ip", "127.0.0.1",
            "+set", "net_port", str(port), "+set", "sv_gamespy", "0", "+set", "fs_basepath", str(base),
            "+set", "fs_homepath", str(home), "+set", "fs_homedatapath", str(home), "+set", "developer", "1",
            "+set", "cheats", "1", "+set", "thereisnomonkey", "1", "+exec", "bench.cfg", "+map", name,
            "+set", "timescale", str(timescale)]


def start(command, log, **more):
    return subprocess.Popen(command, stdout=open(log, "wb"), stderr=subprocess.STDOUT, start_new_session=True, **more)


def stop(process):
    if process and process.poll() is None:
        os.killpg(process.pid, signal.SIGTERM)
        try:
            process.wait(5)
        except subprocess.TimeoutExpired:
            os.killpg(process.pid, signal.SIGKILL)


def extra_cvars(args):
    extra = [] if args.no_rush else [("g_rush", 1)]
    if args.sector:
        extra.append(("bench_sector", args.sector))
    return extra + [tuple(s.split("=", 1)) for s in args.set]


# --- rounds ---------------------------------------------------------------------------------------

def play(args):
    tree = source_tree(args.rev)
    label = args.label or (args.rev or "new").replace("/", "_")
    out = BENCH / "logs" / label
    out.mkdir(parents=True, exist_ok=True)
    done = len(list(out.glob(f"{Path(args.map).name}-*.log")))
    todo = list(range(done + 1, done + args.rounds + 1))
    running = []
    print(f"{args.rounds} rounds of {args.map}, logs in {out}")
    try:
        while todo or running:
            while todo and len(running) < args.parallel:
                number = todo.pop(0)
                port = args.port + number
                run = BENCH / "runs" / f"{label}-{Path(args.map).name}-{number}"
                make_server(run, tree, args.map, args.game_so, extra_cvars(args))
                log = out / f"{Path(args.map).name}-{number}.log"
                server = start(server_command(run, port, args.map, args.timescale), log, cwd=run / "base",
                               stdin=subprocess.DEVNULL)
                running.append((server, log, run, time.time() + args.secs))
            time.sleep(1)
            for item in list(running):
                server, log, run, end = item
                over = re.search(rb"(?m)^\[rush\] over winner=\w", log.read_bytes())
                if server.poll() is None and not over and time.time() < end:
                    continue
                if server.poll() is not None:
                    print(f"{log.name}: the server stopped by itself, exit code {server.returncode}")
                stop(server)
                running.remove(item)
                shutil.rmtree(run, ignore_errors=True)
                print(f"{log.name}: {summary(log)}", flush=True)
    finally:
        for server, *_ in running:
            stop(server)


# --- film -----------------------------------------------------------------------------------------

def build_client():
    """The OpenMoHAA client, built once. It needs no sound card and no graphics card."""
    build = BENCH / "client-build"
    if (build / "Release/openmohaa").exists():
        return build / "Release"
    if subprocess.run(["dpkg", "-s", "libsdl2-dev", "libopenal-dev"], capture_output=True).returncode:
        sys.exit("missing packages: apt-get install -y libsdl2-dev libopenal-dev libcurl4-openssl-dev xvfb ffmpeg")
    build.mkdir(parents=True, exist_ok=True)
    print(f"building the client in {build}, a few minutes")
    # Without its own OpenAL loader the client lacks these two functions.
    (build / "stub.c").write_text("int QAL_Init(const char *l) { return 1; }\nvoid QAL_Shutdown(void) {}\n")
    steps = (["gcc", "-c", "-fPIC", "stub.c", "-o", "stub.o"],
             ["cmake", "-G", "Ninja", str(OPENMOHAA), "-DBUILD_SERVER=OFF", "-DUSE_OPENAL_DLOPEN=OFF",
              "-DUSE_OPENAL=OFF", "-DUSE_HTTP=OFF", "-DUSE_VOIP=OFF",
              f"-DCMAKE_EXE_LINKER_FLAGS={build}/stub.o -Wl,--no-as-needed -lopenal"],
             ["ninja", "openmohaa", "cgame", "renderer_opengl1"])
    with open(build / "build.log", "w") as log:
        for step in steps:
            if subprocess.run(step, cwd=build, stdout=log, stderr=subprocess.STDOUT).returncode:
                sys.exit(f"the client build failed, see {build}/build.log")
    return build / "Release"


def film(args):
    release = build_client()
    width, height = args.size.split("x")
    run = BENCH / "runs" / "film"
    make_server(run, source_tree(args.rev), args.map, args.game_so, extra_cvars(args))
    client = run / "client"
    link_paks(client / "main")
    for name in ("openmohaa", "cgame.so", "renderer_opengl1.so"):
        shutil.copy(release / name, client)
    out = Path(args.out).resolve()
    display = next(n for n in range(80, 200) if not Path(f"/tmp/.X11-unix/X{n}").exists())
    env = dict(os.environ, DISPLAY=f":{display}", ALSOFT_DRIVERS="null", SDL_AUDIODRIVER="dummy",
               LIBGL_ALWAYS_SOFTWARE="1")
    screen = server = game = camera = None
    try:
        screen = start(["Xvfb", f":{display}", "-screen", "0", f"{width}x{height}x24"], run / "xvfb.log")
        server = start(server_command(run, args.port, args.map, 1), run / "server.log", cwd=run / "base",
                       stdin=subprocess.DEVNULL)
        time.sleep(8)
        game = start(["./openmohaa", "+set", "com_target_game", "0", "+set", "fs_basepath", str(client),
                      "+set", "fs_homepath", str(run / "client-home"), "+set", "fs_homedatapath",
                      str(run / "client-home"), "+set", "r_fullscreen", "0", "+set", "r_mode", "-1",
                      "+set", "r_customwidth", width, "+set", "r_customheight", height, "+set", "s_initsound", "1",
                      "+set", "cl_playintro", "0", "+set", "com_maxfps", "25", "+set", "snaps", "20",
                      "+set", "rate", "25000", "+set", "name", "Spectator", "+connect", f"127.0.0.1:{args.port}"],
                     run / "client.log", cwd=client, env=env, stdin=subprocess.PIPE)
        camera = start(["ffmpeg", "-v", "error", "-y", "-f", "x11grab", "-framerate", str(args.fps),
                        "-video_size", args.size, "-i", f":{display}", "-t", str(args.secs), "-c:v", "libx264",
                        "-preset", "ultrafast", "-crf", "20", "-pix_fmt", "yuv420p", str(out)], run / "ffmpeg.log")

        def type_in(text, pause):
            game.stdin.write((text + "\n").encode())
            game.stdin.flush()
            time.sleep(pause)

        time.sleep(12)
        type_in("spectator", 2)
        for _ in range(6):
            type_in("popmenu 0", 1.5)
        # Follow another player every 12 s. +attack would open the team menu again.
        while camera.poll() is None:
            if game.poll() is not None or server.poll() is not None:
                sys.exit(f"the client or the server stopped, see {run}/*.log")
            type_in("+use", 0.3)
            type_in("-use", 11.7)
    finally:
        for process in (camera, game, server, screen):
            stop(process)
    print(f"{out}\nserver log: {run}/server.log, client log: {run}/client.log")


# --- logs -----------------------------------------------------------------------------------------

Player = collections.namedtuple("Player", "team alive at bot")
Round = collections.namedtuple("Round", "text states players kills spawns")


def load(path):
    # What follows the end of the round belongs to the next map.
    text = Path(path).read_text(errors="replace")
    over = re.search(r"(?m)^\[rush\] over winner=\w+.*\n", text)
    text = text[:over.end()] if over else text
    states, players, kills, spawns = [], collections.defaultdict(dict), [], []
    for line in text.splitlines():
        a = line.split()
        try:
            if line.startswith("[S] "):
                states.append((float(a[1]), a[2], int(a[3])))
            elif line.startswith("[P] "):
                players[float(a[1])][int(a[2])] = Player(a[3], a[4] == "1", tuple(map(int, a[5:8])), a[10] == "bot1")
            elif line.startswith("[K] "):
                kills.append((float(a[1]), int(a[2]), a[3], tuple(map(int, a[4:7])), a[-1]))
            elif line.startswith("[N] "):
                spawns.append((float(a[1]), int(a[2]), a[3]))
        except (ValueError, IndexError):
            continue  # two console lines mixed up
    return Round(text, states, players, kills, spawns)


def events(text):
    return [(m[1], float(m[2])) for m in re.finditer(r"(?m)^\[rush\] (armed|defused|exploded) .*?\bt=([\d.]+)", text)]


def summary(log):
    r = load(log)
    over = re.search(r"(?m)^\[rush\] over (winner=\w.*)", r.text)
    count = collections.Counter(e for e, _ in events(r.text))
    last = r.states[-1] if r.states else (0, "none", 0)
    result = over[1] if over else f"not over, sector={last[2]} t={last[0]}"
    return f"{result} armed={count['armed']} exploded={count['exploded']} kills={len(r.kills)}"


def objectives(name):
    """Sector -> objective positions, from the Rush preset of the map."""
    preset = next((p for p in (REPO / "main/global/feho/rush_presets").rglob("*.scr") if p.stem == name), None)
    found = collections.defaultdict(list)
    if preset:
        text = preset.read_text(errors="replace")
        sector = dict(re.findall(r'rush_def\[(\d+)\]\["sector"\]\s*=\s*(\d+)', text))
        for n, x, y, z in re.findall(r'rush_def\[(\d+)\]\["stand"\]\s*=\s*\(\s*(\S+)\s+(\S+)\s+(\S+)\s*\)', text):
            found[int(sector[n])].append((float(x), float(y), float(z)))
    return found


def spread(values):
    if not values:
        return "-"
    mean = sum(values) / len(values)
    error = math.sqrt(sum((v - mean) ** 2 for v in values) / max(1, len(values) - 1) / len(values))
    return f"{mean:.1f} +-{error:.1f}"


def report(label, name):
    logs = sorted((BENCH / "logs" / label).glob(f"{name}-*.log"))
    if not logs:
        sys.exit(f"no round of {name} for {label}")
    where = objectives(name)
    rows = collections.OrderedDict(rounds=str(len(logs)))
    results, stuck, errors = collections.Counter(), collections.Counter(), collections.Counter()
    per_sector, stuck_count, blast = collections.defaultdict(list), [], collections.Counter()
    for log in logs:
        r = load(log)
        over = re.search(r"(?m)^\[rush\] over winner=(\w+) reason=(\w+) sector=(\d)", r.text)
        results[f"{over[1]} by {over[2]} in s{over[3]}" if over else "not over"] += 1
        places = re.findall(r"\[bot_stuck\] respawn .*origin=\( (\S+) (\S+) (\S+) \)", r.text)
        stuck_count.append(len(places))
        stuck.update(tuple(round(float(v) / 100) * 100 for v in p) for p in places)
        errors.update(re.findall(r"(?m)^\(((?:global|maps)/[^,)]+, \d+)\):", r.text))
        seen = events(r.text)
        for event, at in seen:
            if event == "exploded":
                blast["explosions"] += 1
                blast.update(k[2] for k in r.kills if abs(k[0] - at) < 1.5 and k[4] == "9")
        for sector in sorted({s for _, phase, s in r.states if phase == "live"}):
            times = [t for t, phase, s in r.states if phase == "live" and s == sector]
            inside = lambda t: times[0] <= t <= times[-1] + 1
            minutes = len(times) / 60
            if minutes < 0.5:
                continue
            add = lambda key, value: per_sector[(sector, key)].append(value)
            add("minutes", minutes)
            add("bombs armed per 10 min", 10 * sum(e == "armed" and inside(t) for e, t in seen) / minutes)
            for team in ("allies", "axis"):
                add(f"{team} deaths per min", sum(k[2] == team and inside(k[0]) for k in r.kills) / minutes)
                if where.get(sector):
                    away = [min(math.dist(p.at, o) for o in where[sector]) for t in times
                            for p in r.players.get(t, {}).values() if p.alive and p.team == team]
                    if away:
                        add(f"{team} near objectives, %", 100 * sum(d < 600 for d in away) / len(away))
                        add(f"{team} far away, %", 100 * sum(d > 2500 for d in away) / len(away))
    rows["results"] = ", ".join(f"{n}x {k}" for k, n in results.most_common())
    rows["blast victims"] = (f"{blast['allies']} allies, {blast['axis']} axis "
                             f"in {blast['explosions']} explosions")
    rows["watchdog respawns per round"] = spread(stuck_count)
    for (sector, key), values in sorted(per_sector.items(), key=lambda i: i[0][0]):
        rows[f"s{sector} {key}"] = f"{spread(values)} ({len(values)})"
    notes = [f"{label}: bots stuck near " + (", ".join(f"{p} x{n}" for p, n in stuck.most_common(5)) or "nowhere"),
             f"{label}: script errors " + (", ".join(f"{e} x{n}" for e, n in errors.most_common(8)) or "none")]
    return rows, notes


def compare(args):
    reports = [report(label, args.map) for label in args.labels]
    keys = list(collections.OrderedDict.fromkeys(k for rows, _ in reports for k in rows))
    keys.sort(key=lambda k: k[:2] if re.match(r"s\d ", k) else "")
    widths = [max(map(len, [label, *rows.values()])) + 3 for label, (rows, _) in zip(args.labels, reports)]
    print(" " * 34 + "".join(label.ljust(w) for label, w in zip(args.labels, widths)))
    for key in keys:
        print(f"{key:34}" + "".join(rows.get(key, "-").ljust(w) for (rows, _), w in zip(reports, widths)))
    print("(mean +- standard error, number of rounds in brackets)")
    print("\n".join(note for _, notes in reports for note in notes))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(dest="command", required=True)
    for name, action, secs in (("play", play, 240), ("film", film, 300)):
        p = commands.add_parser(name)
        p.set_defaults(action=action)
        p.add_argument("map")
        p.add_argument("--rev", help="scripts and game.so of this commit instead of the checkout")
        p.add_argument("--game-so", help="another game module, e.g. a new build of the engine")
        p.add_argument("--sector", type=int, default=0, help="Rush: open this sector at once")
        p.add_argument("--no-rush", action="store_true")
        p.add_argument("--set", action="append", default=[], metavar="CVAR=VALUE")
        p.add_argument("--secs", type=int, default=secs, help="real seconds at most")
        p.add_argument("--port", type=int, default=12500 if action is play else 12490)
    p = commands.choices["play"]
    p.add_argument("--label", help="name of the group of rounds; more rounds are added to it")
    p.add_argument("--rounds", type=int, default=3)
    p.add_argument("--parallel", type=int, default=max(1, min(3, (os.cpu_count() or 2) - 1)))
    p.add_argument("--timescale", type=float, default=5)
    p = commands.choices["film"]
    p.add_argument("--size", default="1920x1080")
    p.add_argument("--fps", type=int, default=10)
    p.add_argument("--out", default="film.mkv")
    p = commands.add_parser("compare")
    p.set_defaults(action=compare)
    p.add_argument("map")
    p.add_argument("labels", nargs="+")
    args = parser.parse_args()
    args.action(args)


if __name__ == "__main__":
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(1))
    main()
