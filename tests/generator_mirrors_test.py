#!/usr/bin/env python3
"""generator_mirrors_test.py <simulator-facts>: whether the scenario generator
(scripts/scenario_generator/) still has what the simulator's code has, where it repeats it: names
and limits, the bodies' groups and the legend's keys, and the speed that realism options leave. The
executable (SimulatorFacts.cpp) says what the code has."""

import json
import math
import subprocess
import sys
from itertools import combinations
from pathlib import Path
from types import SimpleNamespace

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))

from scenario_generator import simulator, units
from scenario_generator.realism import realism_speed
from scenario_generator.scenarios.solar_system import SOLAR_SYSTEM_OPTIONS

CONSTANTS = {
    "G": units.G,
    "SPEED_OF_LIGHT": units.C,
    "TIMESTEP_RANGE": simulator.TIMESTEP_RANGE,
    "THREADS_RANGE": simulator.THREADS_RANGE,
    "GPU_DIRECT_MASSIVE_MAX": simulator.DIRECT_MASSIVE_MAX,
    "ALBEDO_MAX": simulator.ALBEDO_MAX,
    "CAMERA_DISTANCE_RANGE": simulator.CAMERA_DISTANCE_RANGE,
    "GROUP_BRIGHTNESS_RANGE": simulator.GROUP_BRIGHTNESS_RANGE,
    "NAMED_GROUP_MAX_SIZE": simulator.NAMED_GROUP_MAX_SIZE,
    "NAMED_SEQUENCE_MAX_SIZE": simulator.NAMED_SEQUENCE_MAX_SIZE,
    "LEGEND_GROUPS_MAX": simulator.LEGEND_GROUPS_MAX,
}
ALGORITHMS = (simulator.ALL_PAIRS, simulator.BH_CPU, simulator.BH_GPU)
REALISM_OPTIONS = [{"name": option, "needs": simulator.REALISM_NEEDS.get(option, ""),
        "extra_force": option not in simulator.INTEGRATOR_OPTIONS}
        for option in simulator.REALISM_OPTIONS]

# A number, one after '-' or '_', none, nothing else, and those that only look like one
IDS = ("ring-12", "S55", "ring_7", "G1-d123", "TRAPPIST-1", "Kepler-16b", "Sgr A*", "123", "-7",
        "ring-", "a--1", "a-_2", "1a-2", "Ŋ-42", "S٣", "")


def numbered(prefix, count, step=1):
    return [f"{prefix}{step * k}" for k in range(count)]


GROUP, SEQUENCE = simulator.NAMED_GROUP_MAX_SIZE, simulator.NAMED_SEQUENCE_MAX_SIZE
UNIVERSES = {
    "a group either side of each limit": ["Sun", *numbered("S", GROUP, 2),
            *numbered("HD", GROUP + 1, 2), *numbered("planet-", SEQUENCE),
            *numbered("moonlet-", SEQUENCE + 1)],
    "a sequence but for one body": ["probe", *numbered("probe-", SEQUENCE + 1),
            *numbered("rock_", SEQUENCE + 1), "rock_0", *numbered("gas-", SEQUENCE + 1), "gas-99"],
    "groups of a size, and more than the legend has rows for": [i for k in reversed(range(
            simulator.LEGEND_GROUPS_MAX + 2)) for i in numbered(f"p{k}-", 100 + k // 3)],
}

# Every choice of the Solar System's options with those that they refine, at a few intervals
RUNS = [{"on": on, "interval": interval} for interval in (1, 4, 16)
        for size in range(len(SOLAR_SYSTEM_OPTIONS) + 1)
        for on in combinations((o.option for o in SOLAR_SYSTEM_OPTIONS), size)
        if all(simulator.REALISM_NEEDS.get(option, option) in on for option in on)]


def legend(ids):
    """The groups with a row of their own, by the number keys that legend_key() gives them"""
    bodies, keys = SimpleNamespace(ids=np.array(ids)), {}
    for group in {simulator.id_group(i) for i in ids}:
        try:
            keys[simulator.legend_key(bodies, group)] = group
        except ValueError:
            pass
    return keys


def main():
    asked = {"ids": IDS, "universes": list(UNIVERSES.values()),
            "offers": [{"option": o.option, "speed": o.speed,
                    "interval_speed": o.interval_speed or o.speed} for o in SOLAR_SYSTEM_OPTIONS],
            "runs": RUNS}
    facts = json.loads(subprocess.run([sys.argv[1]], input=json.dumps(asked), check=True,
            stdout=subprocess.PIPE, encoding="utf-8").stdout)
    differing = []

    def compare(what, ours, theirs):
        if json.loads(json.dumps(ours)) != theirs:
            differing.append(what)
            print(f"{what}: the generator has {ours!r}, the simulator {theirs!r}")

    for name in sorted(CONSTANTS.keys() | facts["constants"].keys()):
        compare(name, CONSTANTS.get(name), facts["constants"].get(name))
    compare("the algorithms", ALGORITHMS, facts["algorithms"])
    compare("the colour modes", simulator.COLOR_MODES, facts["color_modes"])
    compare("the realism options", REALISM_OPTIONS, facts["realism_options"])
    for i, group in zip(IDS, facts["id_groups"]):
        compare(f"the group of the id {i!r}", simulator.id_group(i), group)
    for (what, ids), rows in zip(UNIVERSES.items(), facts["legends"]):
        rows = rows[:simulator.LEGEND_GROUPS_MAX]  # the next one is "Other"
        compare(f"the legend's keys, {what}", sorted(legend(ids).items()),
                [[key, group] for key, group in enumerate(rows, 1)])
    for run, speed in zip(RUNS, facts["realism_speeds"]):
        ours = realism_speed(SOLAR_SYSTEM_OPTIONS, run["on"], run["interval"])
        if not math.isclose(ours, speed, rel_tol=1e-12):  # Python's sum() rounds less
            compare(f"the speed with {run}", ours, speed)
    return 1 if differing else 0


if __name__ == "__main__":
    sys.exit(main())
