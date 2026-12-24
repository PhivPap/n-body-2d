"""The command line: --list, generating scenarios and verifying them."""

import argparse
import fnmatch
import inspect
import json
import math
import time
from pathlib import Path

from . import __doc__ as guide
from .bodies import subsystem, virial_ratio
from .config import make_config, plan, to_json, validate_bodies, write_csv
from .scenario import scenario_rng
from .scenarios import SCENARIOS
from .simulator import ALL_PAIRS, REALISM_OPTIONS
from .units import fmt_dist, fmt_time
from .verify import REPO_ROOT, SIMULATOR, verify

SCENARIOS_DIR = Path("scenarios")  # relative to the repo root


def generate(name, args):
    fn = SCENARIOS[name][2]
    t0 = time.time()
    # A scenario whose bodies depend on the physics (it takes `realism`) is built for --realism's
    if args.realism is not None and "realism" in inspect.signature(fn).parameters:
        sc = fn(scenario_rng(name, args.seed), args.scale, realism=args.realism)
    else:
        sc = fn(scenario_rng(name, args.seed), args.scale)
    if args.realism is not None:
        sc.realism = args.realism
    validate_bodies(sc.bodies)
    p = plan(sc)
    out_dir = Path(args.out_dir) if args.out_dir else REPO_ROOT / SCENARIOS_DIR
    out_dir.mkdir(parents=True, exist_ok=True)
    csv_path, json_path = out_dir / f"{name}.csv", out_dir / f"{name}.json"
    cfg = make_config(name, sc, p, csv_path)
    write_csv(csv_path, sc.bodies)
    json_path.write_text(to_json(cfg) + "\n", encoding="utf-8")

    n = len(sc.bodies)
    theta = "" if p.algorithm == ALL_PAIRS else f", theta {p.theta:g}"
    print(f"{name}: {n:,} bodies, {p.algorithm}{theta} [{time.time() - t0:.1f} s]")
    if sc.softening:
        print(f"  softening  {fmt_dist(sc.softening)}")
    else:
        print("  softening  none")
    limit = (f"limit {fmt_time(p.dt_max)} from {p.dt_limiter}" if math.isfinite(p.dt_max)
            else "no limit")
    print(f"  timestep   {fmt_time(p.dt)} ({limit})")
    print(f"  speed      ~{p.ips:,.0f} it/s -> {fmt_time(p.dt * p.ips)} per second; "
            f"{fmt_time(sc.show_period)} takes ~{sc.show_period / (p.dt * p.ips):.3g} s")
    if sc.self_gravitating:
        b = subsystem(sc.bodies, sc.virial_prefix) if sc.virial_prefix else sc.bodies
        label = f" of {sc.virial_prefix}*" if sc.virial_prefix else ""
        print(f"  virial     2T/|sum r.F|{label} = {virial_ratio(b, sc.softening):.3f} "
                "(1 = equilibrium)")
    shown = json_path.relative_to(REPO_ROOT) if json_path.is_relative_to(REPO_ROOT) else json_path
    print(f"  wrote      {shown} (+ .csv, {csv_path.stat().st_size / 1e6:.1f} MB)")
    return sc, p, cfg, csv_path


def realism_options(text):
    """--realism's options: a comma-separated list of REALISM_OPTIONS, or "none"."""
    options = () if text == "none" else tuple(text.split(","))
    unknown = [o for o in options if o not in REALISM_OPTIONS]
    if unknown:
        raise argparse.ArgumentTypeError(f"unknown realism options {', '.join(unknown)}")
    return options


def main():
    parser = argparse.ArgumentParser(description=guide.split("\n\n")[0],
            formatter_class=argparse.RawDescriptionHelpFormatter,
            epilog=guide.split("\n\n", 1)[1])
    parser.add_argument("names", nargs="*", help="scenario names or glob patterns (default: all)")
    parser.add_argument("--list", action="store_true", help="list the scenarios and exit")
    parser.add_argument("--json", action="store_true",
            help="with --list: as a JSON array of {name, group, summary}, in --list's order")
    parser.add_argument("--scale", type=float, default=1.0,
            help="multiply particle counts (e.g. 0.1 for quick tests; few-body systems ignore it)")
    parser.add_argument("--seed", type=int, default=0, help="random seed (default: 0)")
    parser.add_argument("--out-dir", help=f"output directory (default: {SCENARIOS_DIR})")
    parser.add_argument("--verify", action="store_true",
            help="run the built simulator on each generated scenario at its timestep_max_s "
            "and check that tight orbits hold, energy is conserved, etc.")
    parser.add_argument("--realism", type=realism_options, metavar="OPTIONS",
            help="the realism options the configs turn on, comma-separated, of "
            f"{', '.join(REALISM_OPTIONS)}, or 'none' (default: each scenario's, all off but "
            "where accuracy is its point)")
    parser.add_argument("--verify-time", type=float,
            help="simulated seconds for --verify (default: per scenario)")
    parser.add_argument("--simulator", type=lambda path: Path(path).resolve(), default=SIMULATOR,
            help=f"simulator that --verify runs (default: {SIMULATOR.relative_to(REPO_ROOT)})")
    args = parser.parse_args()
    if args.json and not args.list:
        parser.error("--json goes with --list")

    if args.list and args.json:
        print(json.dumps([{"name": name, "group": group, "summary": summary}
                for name, (group, summary, _) in SCENARIOS.items()], ensure_ascii=False))
        return 0
    if args.list:
        width = max(map(len, SCENARIOS))
        for name, (group, summary, _) in SCENARIOS.items():
            print(f"{name:<{width}}  {group:<10}  {summary}")
        return 0

    names = []
    for pattern in args.names or ["*"]:
        hits = [n for n in SCENARIOS if fnmatch.fnmatchcase(n, pattern)]
        if not hits:
            parser.error(f"no scenario matches '{pattern}' (see --list)")
        names += [n for n in hits if n not in names]

    failures = []
    for name in names:
        try:
            sc, p, cfg, csv_path = generate(name, args)
            if args.verify and not verify(sc, p, cfg, csv_path, args.simulator,
                    args.verify_time):
                failures.append(name)
        except Exception as e:  # keep going, report at the end
            print(f"{name}: ERROR: {e}")
            failures.append(name)
    if failures:
        print(f"\n{len(failures)} scenario(s) failed: {', '.join(failures)}")
        return 1
    return 0
