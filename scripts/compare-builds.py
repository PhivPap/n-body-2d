#!/usr/bin/env python3
# /// script
# requires-python = ">=3.10"
# ///
"""Whether two builds simulate and draw the same, for a change that should alter neither.

It runs each case on both and compares the results exactly:
  simulation  a scenario without a window, with each algorithm and the realism options: the final
              state of every body, with its spin and its pole
  view        the app on a texture (n-body-drive), driven by scripts that use every key, the mouse
              and every move of the camera (view_scripts.py): each frame, and what the app says of
              itself after each step
Where they differ it says where first and by how much, and leaves the files. It exits with 1 then.

A build is a folder with n-body, n-body-drive and assets/: a build folder, or a copy of those three
made before the change.

  mkdir /tmp/before && cp -r build/n-body build/n-body-drive build/assets /tmp/before
  python3 scripts/compare-builds.py /tmp/before build        # the views of five scenarios
  python3 scripts/compare-builds.py /tmp/before build --all  # and of all the others
  python3 scripts/compare-builds.py /tmp/before build --scenario kepler-16 --script follow

Only the scenarios that are in scenarios/ are compared: scenario-generator.py makes them."""

import argparse
import itertools
import json
import math
import shutil
import subprocess
import sys
import tempfile
import zlib
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from typing import NamedTuple

sys.path.insert(0, str(Path(__file__).resolve().parent))  # with PYTHONSAFEPATH it isn't there

from view_scripts import HEIGHT, SCRIPTS, VIEWS, WIDTH

SCENARIOS_DIR = Path(__file__).resolve().parents[1] / "scenarios"
QUICK = ("solar-system", "kepler-16", "saturn-rings", "tidal-disruption",
        "three-body-figure-eight")

EXTRA_FORCES = ("relativity", "oblateness", "precessing_poles", "tesseral", "tides")
CPU_TREE, GPU_TREE = "Barnes-Hut", "Barnes-Hut GPU"


class Run(NamedTuple):
    """A run without a window: a scenario, its steps, and what it changes of its config."""
    name: str
    scenario: str
    steps: int
    realism: tuple = ()  # the options that are on
    extra_force_interval: int = 1
    algorithm: str | None = None  # the scenario's own


RUNS = (
    Run("plain", "solar-system", 300_000),
    Run("fourth order", "solar-system", 100_000, ("fourth_order",)),
    Run("relativity and oblateness", "solar-system", 200_000, EXTRA_FORCES[:2]),
    Run("every extra force", "solar-system", 60_000, EXTRA_FORCES),
    Run("every extra force, every 16 steps", "solar-system", 100_000, EXTRA_FORCES, 16),
    Run("every pair's relativity", "solar-system", 30_000, ("relativity", "all_pairs_relativity")),
    Run("every extra force, CPU tree", "solar-system", 20_000, EXTRA_FORCES, algorithm=CPU_TREE),
    Run("CPU tree", "kepler-16", 3_000, algorithm=CPU_TREE),
    Run("CPU tree", "solar-system-belts", 60, algorithm=CPU_TREE),
    Run("plain", "kepler-16", 20_000),
    Run("oblateness", "saturn-rings", 5_000, ("oblateness",)),
    Run("plain", "binary-black-hole", 5_000),
    Run("relativity every 8 steps, GPU", "sgr-a-star", 5_000, ("relativity",), 8, GPU_TREE),
    Run("plain", "galaxy-collision", 400),
    Run("plain", "protoplanetary-disk", 1_500))


class Result(NamedTuple):
    differences: list  # a line each
    frames: int = 0
    states: int = 0


def run(command, **options):
    done = subprocess.run([str(part) for part in command], capture_output=True, text=True,
            **options)
    if done.returncode:
        said = (done.stderr.strip() or done.stdout.strip()).splitlines()
        raise RuntimeError(f"{command[0]} failed: {' / '.join(said[-3:])}")
    return done.stdout


def final_state(build, case, scenario, out):
    """The files that a run ends with: the bodies' CSV, and their spins and poles, if any have."""
    config = json.loads(scenario.read_text())
    config["IO"].update(universe_infile=str(scenario.parent / config["IO"]["universe_infile"]),
            universe_outfile=str(out / "final.csv"), echo_config=False)
    config["Graphics"]["enabled"] = False
    sim = config["Simulation"]
    sim["iterations"] = case.steps
    sim["algorithm"] = case.algorithm or sim["algorithm"]
    for option in sim["realism"]:
        sim["realism"][option] = option in case.realism
    sim["realism"]["extra_force_interval"] = case.extra_force_interval
    out.mkdir(parents=True, exist_ok=True)
    (out / "config.json").write_text(json.dumps(config, indent=4))
    run([build / "n-body", out / "config.json"])
    bodies = out / "final.bodies.json"
    return (out / "final.csv").read_bytes(), bodies.read_bytes() if bodies.exists() else b""


def read_bodies(csv):
    rows = (line.split(",") for line in csv.decode().splitlines()[1:])
    return {row[0]: [float(x) for x in row[1:]] for row in rows}


def compare_runs(builds, case, scenario, out):
    before, after = (final_state(build, case, scenario, out / label)
            for label, build in builds.items())
    if before == after:
        return Result([])
    a, b = read_bodies(before[0]), read_bodies(after[0])
    if a.keys() != b.keys():
        return Result(["they end with other bodies"])
    if a == b:
        return Result(["the bodies end where they did, but with other spins or poles"])
    apart = {body: math.dist(a[body][1:4], b[body][1:4]) for body in a}  # after the mass
    farthest = max(apart, key=apart.get)
    return Result([f"{sum(a[body] != b[body] for body in a)} of {len(a)} bodies end elsewhere, at "
            f"most {apart[farthest]:.3g} m ({farthest})"])


def drive(build, scenario, lines, out):
    return run([build / "n-body-drive", scenario, "-", "--size", f"{WIDTH}x{HEIGHT}", "--out", out],
            input="\n".join(lines) + "\n")


def check_frames(width, height):
    """A checksum's line for each frame on the standard input, raw RGBA as n-body-drive records it:
    drawing goes several times as fast as a hash of its frames would."""
    size = 4 * int(width) * int(height)
    while len(frame := sys.stdin.buffer.read(size)) == size:
        print(f"{zlib.crc32(frame):08x}")


def frames_and_states(build, scenario, lines, out):
    """What a script draws, a checksum a frame, and what the app says, a state a step."""
    def record(width, height):
        return f"record '{sys.executable}' '{__file__}' --check-frames {width} {height} >> '{out}'"

    out.unlink(missing_ok=True)
    text = [record(WIDTH, HEIGHT)]
    for line in lines:
        resizes = line.startswith("resize ")
        text += ["record off", line, record(*line.split()[1:])] if resizes else [line]
    said = drive(build, scenario, text + ["record off"], out.parent)
    return out.read_text().split(), [json.loads(line) for line in said.splitlines()]


def frame_line(lines, frame):
    """The index of the script's line that draws a frame, from 1, and how many came before it."""
    drawn = 0
    for k, line in enumerate(lines):
        if line.startswith("frames "):
            count = int(line.split()[1])
            if drawn + count >= frame:
                return k, drawn
            drawn += count
    raise ValueError(frame)


def draw_frame(build, scenario, lines, frame, out, name):
    """That frame's pixels, and its picture in `out`."""
    k, drawn = frame_line(lines, frame)
    raw = out / f"{name}.rgba"
    before = [f"frames {frame - drawn - 1}"] if frame - drawn > 1 else []
    drive(build, scenario, lines[:k] + before + [f"record cat > '{raw}'", "frames 1", "record off",
            f"shot {name}"], out)
    pixels = raw.read_bytes()
    raw.unlink()
    return pixels


def compare_views(builds, script, scenario, view, out):
    out.mkdir(parents=True, exist_ok=True)
    lines = SCRIPTS[script](scenario, view)
    (frames, states), (new_frames, new_states) = (
            frames_and_states(build, scenario, lines, out / f"{script}-{label}.frames")
            for label, build in builds.items())
    differences = []
    if len(frames) != len(new_frames):
        differences.append(f"{script}: {len(frames)} frames before, {len(new_frames)} after")
    differing = [k + 1 for k, (a, b) in enumerate(zip(frames, new_frames)) if a != b]
    if differing:
        first, k = differing[0], frame_line(lines, differing[0])[0]
        a, b = (draw_frame(build, scenario, lines, first, out, f"{script}-{label}")
                for label, build in builds.items())
        pixels = sum(a[i:i + 4] != b[i:i + 4] for i in range(0, len(a), 4))
        most = max(abs(x - y) for x, y in zip(a, b))
        differences.append(f"{script}: {len(differing)} of {len(frames)} frames, first {first}: "
                f"{pixels} pixels, by at most {most} of 255 ({script}-before.png, "
                f"{script}-after.png), after `{'`, `'.join(lines[max(0, k - 3):k + 1])}`")
    fields = {}
    for a, b in zip(states, new_states):
        for field in a.keys() | b.keys():
            if a.get(field) != b.get(field):
                fields.setdefault(field, []).append((a["state"], a.get(field), b.get(field)))
    for field, changes in sorted(fields.items()):
        state, a, b = changes[0]
        differences.append(f"{script}: `{field}` in {len(changes)} of {len(states)} states, first "
                f"in {state}: {str(a)[:70]} before, {str(b)[:70]} after")
    return Result(differences, len(frames), len(states))


def attempt(comparison, *args):
    """What it finds, or that a build failed."""
    try:
        return comparison(*args)
    except RuntimeError as error:
        return Result([str(error)])


def report(name, results):
    """A line, and one for each difference. Whether there are any."""
    differences = [line for result in results for line in result.differences]
    frames, states = sum(r.frames for r in results), sum(r.states for r in results)
    print(f"  {name}: {'DIFFERENT' if differences else 'the same'}"
            + (f" ({frames} frames, {states} states)" if frames else ""),
            *(f"      {line}" for line in differences), sep="\n", flush=True)
    return bool(differences)


def chosen(args):
    """The runs to compare, the views, each a scenario and a script, and the scenarios' files."""
    runs = [] if args.part == "view" else [
            case for case in RUNS if case.scenario in (args.scenario or VIEWS)]
    names = [] if args.part == "simulation" else (args.scenario or (VIEWS if args.all else QUICK))
    files = {name: args.scenarios_dir.resolve() / f"{name}.json" for name in VIEWS}
    missing = [name for name in dict.fromkeys([case.scenario for case in runs] + list(names))
            if not files[name].exists()]
    if missing:
        print(f"Left out, not in {args.scenarios_dir}: {', '.join(missing)}")
    runs = [case for case in runs if case.scenario not in missing]
    views = [(name, script) for name in names if name not in missing
            for script in args.script or SCRIPTS]
    if not runs and not views:
        raise SystemExit("There is nothing to compare")
    return runs, views, files


def compare(builds, runs, views, files, out, jobs):
    """How many cases differ."""
    different = 0
    with ThreadPoolExecutor(jobs) as pool:
        if runs:
            print("simulation")
            results = pool.map(lambda case: attempt(compare_runs, builds, case,
                    files[case.scenario], out / f"{case.scenario}, {case.name}"), runs)
            for case, result in zip(runs, results):
                different += report(f"{case.scenario}, {case.name}", [result])
        if views:
            print("view")
            results = pool.map(lambda case: attempt(compare_views, builds, case[1], files[case[0]],
                    VIEWS[case[0]], out / case[0]), views)
            for name, group in itertools.groupby(zip(views, results), lambda pair: pair[0][0]):
                different += report(name, [result for _, result in group])
    return different


def main():
    if sys.argv[1:2] == ["--check-frames"]:  # as frames_and_states() has n-body-drive run it
        return check_frames(*sys.argv[2:])
    parser = argparse.ArgumentParser(description=__doc__,
            formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("before", type=Path, help="the build to compare with")
    parser.add_argument("after", type=Path, help="the changed one")
    parser.add_argument("--all", action="store_true",
            help=f"every scenario's views, not only those of {', '.join(QUICK)}")
    parser.add_argument("--part", choices=("simulation", "view"), help="only this part")
    parser.add_argument("--scenario", action="append", choices=VIEWS, metavar="NAME",
            help="only this scenario (again for more)")
    parser.add_argument("--script", action="append", choices=SCRIPTS,
            help="only this script of the views (again for more)")
    parser.add_argument("--scenarios-dir", type=Path, default=SCENARIOS_DIR, metavar="DIR",
            help="where the scenarios are (default: the repository's scenarios/)")
    parser.add_argument("--out", type=Path, metavar="DIR", help="folder of the files that the runs "
            "write (default: a temporary one, which is left if anything differs)")
    parser.add_argument("--jobs", type=int, default=4, help="cases at a time (default: 4)")
    args = parser.parse_args()

    builds = {"before": args.before.resolve(), "after": args.after.resolve()}
    needed = [name for part, names in (("view", ("n-body-drive", "assets")),
            ("simulation", ("n-body",))) if args.part in (None, part) for name in names]
    for build, name in itertools.product(builds.values(), needed):
        if not (build / name).exists():
            raise SystemExit(f"{build} has no {name}")
    cases = chosen(args)
    out = args.out.resolve() if args.out else Path(tempfile.mkdtemp(prefix="compare-builds-"))
    different = compare(builds, *cases, out, args.jobs)
    print(f"{different} differ: the files are in {out}" if different else "All the same")
    if not different and not args.out:
        shutil.rmtree(out)
    return 1 if different else 0


if __name__ == "__main__":
    sys.exit(main())
