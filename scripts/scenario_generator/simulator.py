"""What the generator knows of the simulator: names, limits and rules that it repeats from the C++
code, which have to change on both sides, and how fast the algorithms run, by measurement.

tests/generator_mirrors_test.py (ctest `scenario-mirrors`) compares what is repeated with the C++
code, and units.G and C and realism.realism_speed() with it."""

import os

import numpy as np
from scipy.spatial import cKDTree

# The algorithms
ALL_PAIRS = "All Pairs"
BH_CPU = "Barnes-Hut"
BH_GPU = "Barnes-Hut GPU"

# What a config may have
TIMESTEP_RANGE = (1e-9, 31_556_952_000_000_000)
THREADS_RANGE = (1, 256)
CAMERA_DISTANCE_RANGE = (1e-9, 1e54)
COLOR_MODES = ("White", "Groups", "Speed", "Doppler", "Density")  # Graphics.render.color_mode
GROUP_BRIGHTNESS_RANGE = (0.0, 16.0)  # 0 draws a group as hidden
ALBEDO_MAX = 2.0

# The GPU sums the pulls of at most this many bodies with a mass directly, without its tree
# (BarnesHutCuda::DIRECT_MASSIVE_MAX)
DIRECT_MASSIVE_MAX = 256

# Simulation.realism's toggles (Config::Simulation::Realism::OPTIONS): what of the Bodies section
# acts, the relativistic bodies' 1PN fields (or with all_pairs_relativity, which refines it on All
# Pairs, every body's: the EIH equations) and the oblate bodies' zonal harmonics, and the
# fourth-order integrator, which isn't an extra force: each step is three leapfrog steps
# (Yoshida's), each with its force evaluations
REALISM_OPTIONS = ("relativity", "all_pairs_relativity", "oblateness", "precessing_poles",
        "tesseral", "tides", "fourth_order")
# An option that refines another: precessing poles turn the oblate bodies' spins
REALISM_NEEDS = {"all_pairs_relativity": "relativity", "precessing_poles": "oblateness"}
INTEGRATOR_OPTIONS = ("fourth_order",)

# Bodies are named unless their id group (id_group()) is a population: more than
# NAMED_GROUP_MAX_SIZE members, or more than NAMED_SEQUENCE_MAX_SIZE numbered in sequence. The
# legend's rows are the populations, largest first; past LEGEND_GROUPS_MAX they are "Other".
NAMED_GROUP_MAX_SIZE = 64
NAMED_SEQUENCE_MAX_SIZE = 8
LEGEND_GROUPS_MAX = 8


def id_group(i):
    """The id without a trailing number and one '-' or '_' before it: "ring-12" -> "ring"."""
    stem = i.rstrip("0123456789")
    return stem[:-1] if len(stem) < len(i) and stem[-1:] in ("-", "_") else stem


def legend_key(bodies, group):
    """The number key that shows or hides the id group `group` in the simulator's legend."""
    members = {}
    for i in bodies.ids.tolist():
        members.setdefault(id_group(i), []).append(i)

    def population(ids):
        if len(ids) > NAMED_GROUP_MAX_SIZE:
            return True
        digits = [i[len(i.rstrip("0123456789")):] for i in ids]
        numbers = sorted(int(d) for d in digits if d)
        in_sequence = len(numbers) == len(ids) and all(
                b == a + 1 for a, b in zip(numbers, numbers[1:]))
        return in_sequence and len(ids) > NAMED_SEQUENCE_MAX_SIZE

    rows = sorted((g for g, ids in members.items() if population(ids)),
            key=lambda g: (-len(members[g]), g))
    if group not in rows[:LEGEND_GROUPS_MAX]:
        raise ValueError(f"{group} has no legend row of its own")
    return rows.index(group) + 1


ALL_PAIRS_MAX_BODIES = 600


def choose_algorithm(n):
    """All Pairs (exact) while it keeps up with the GPU tree (they break even at ~680 bodies), the
    GPU Barnes-Hut above. The CPU Barnes-Hut is never clearly the fastest on the reference machine
    (half as fast as the exact All Pairs at 300 bodies, 1.6x slower than the GPU at 1k, 34x at
    262k), so only scenarios that ask for it use it."""
    return ALL_PAIRS if n <= ALL_PAIRS_MAX_BODIES else BH_GPU


def sums_exactly(algorithm, b):
    """Whether `algorithm` sums the pulls on the bodies of `b` with a mass pair by pair, in double
    precision: All Pairs, and the GPU while it sums directly (at most DIRECT_MASSIVE_MAX bodies
    with a mass). Their energy and angular momentum then change by rounding and the timestep's
    error alone, not by a tree's force errors."""
    return algorithm == ALL_PAIRS or (
            algorithm == BH_GPU and int((b.mass > 0).sum()) <= DIRECT_MASSIVE_MAX)


CPU_THREADS = max(THREADS_RANGE[0], min(THREADS_RANGE[1], os.cpu_count() or 1))


def estimate_ips(algorithm, n, theta, massive=None, flatness=1.0):
    """Iterations per second, fitted to measurements on a Ryzen 9 9950X3D (8 cores) + RTX 5070 Ti
    in a headless session: within 0.93-1.17x for All Pairs, for the GPU tree within 0.84-1.26x of
    the generated scenarios (0.8-1.7x of the spheres and disks it was also fitted to, worst at
    small theta), for the GPU's direct summation within 0.91-1.01x of them (0.86-1.21x of a
    thousand to a million bodies of which 1 to 256 have a mass) and for the CPU tree within
    0.87-1.08x but galaxy-barred's 1.48x. `massive` bodies (default: all) pull the others; the
    trees' walks skip the cells of massless ones, so test particles among massive bodies cost
    the trees little more than their sort and build, and the GPU nothing of those while the
    massive ones are few. The trees also depend on how flat the massive bodies are
    (massive_flatness(): 0 for a plane, about 0.1 for thick disks, 0.4-0.7 for disk galaxies in
    their halos, 0.7-1 for spheroids): at the same theta, disks cost about half what spheroids
    do.

    All Pairs:   single threaded, ~0.4 ns per pair (a bit more for small systems) plus ~30 ns per
                 iteration (1.29M it/s for 44 bodies, 52k for 300, 5k for 1k).
    Barnes-Hut:  one thread per 400 bodies, up to CPU_THREADS, plus ~5 us per thread per
                 iteration. A body costs (53 ns + 106 ns (1 + 3.5 flatness) theta^-2 m) / threads
                 in large systems, less in small ones (fewer interactions), m the share of the walk
                 left by massless bodies: massive / (massive + 0.063 n). Measured with 8 threads at
                 theta = 0.6 on Plummer spheres: 26k it/s for 300 bodies, 5.6k for 1k, 2.2k for 4k,
                 24 for 262k.
    GPU:         ~37 ns per body of fixed costs, capped at ~118 us (from ~3k bodies), plus 0.73 ns
                 per body (sort, build, integration), plus the walk: 0.63 ns (1 + 0.94 flatness)
                 theta^-2 per body, at least ~68 us (a few groups' walks, one after the other),
                 times m. Measured on Plummer spheres: 14k it/s for 300 bodies, 4.2k / 5.3k / 6.0k
                 for 4k at theta = 0.5 / 0.7 / 1, 157 / 310 / 435 for 1M. With at most
                 DIRECT_MASSIVE_MAX bodies with a mass, no tree: ~7.9 us of fixed costs, plus
                 96 ns (1 + massive / 730) per body with a mass (their pulls on each other, in
                 double precision), plus per body the larger of 0.19 ns (moving it: memory) and
                 0.05 ns + 2.0 ps per body with a mass (their pulls on it). Measured: Saturn's
                 rings (250k massless particles, 16 moons) 19.3k it/s, where the tree made 3.0k;
                 a million particles among the Solar System's 44 bodies 5.4k (0.8k).
    `theta` is the opening angle of both trees: a cell's side over its distance.
    """
    if algorithm == BH_GPU and (n if massive is None else massive) <= DIRECT_MASSIVE_MAX:
        pulling = n if massive is None else massive
        return 1.0 / (7.9e-6 + 96e-9 * pulling * (1 + pulling / 730)
                      + n * max(0.19e-9, 0.05e-9 + 2.0e-12 * pulling))
    m = 1.0 if massive is None else massive / (massive + 0.063 * n)
    if algorithm == ALL_PAIRS:
        pairs = n * (n - 1) / 2
        return 1.0 / (30e-9 + 0.39e-9 * pairs * (1 + 1500 / (580 + pairs)))
    if algorithm == BH_CPU:
        threads = min(max(n // 400, 1), CPU_THREADS)
        walk = 106e-9 * (1 + 3.5 * flatness) * theta ** -2 * m
        per_body = (53e-9 + walk) * min(1.0, (n / 7100) ** 0.68)
        return 1.0 / (n * per_body / threads + 5.3e-6 * threads)
    walk = max(n * 0.63e-9 * (1 + 0.94 * flatness) * theta ** -2, 68e-6) * m
    return 1.0 / (min(118e-6, 37e-9 * n) + 0.73e-9 * n + walk)


def massive_flatness(b, share=0.1, samples=100):
    """How flat the massive bodies of `b` are at the scale of `share` of them, for estimate_ips():
    the median, around `samples` of them, of the flatness of the share of massive bodies nearest
    to each (the square root of the smallest over the largest eigenvalue of their positions'
    covariance), or of them all if there are few. Unlike the covariance of all of them, it finds
    two galaxies far apart round and a thick disk flat."""
    pos = b.pos[b.mass > 0]

    def flatness(p):
        lam = np.linalg.eigvalsh(np.cov(p.T, bias=True)) if len(p) > 1 else np.zeros(3)
        return float(np.sqrt(max(lam[0], 0.0) / lam[-1])) if lam[-1] > 0 else 0.0
    k = int(share * len(pos))
    if k < 4:
        return flatness(pos)
    tree = cKDTree(pos)
    centres = np.random.default_rng(0).choice(len(pos), min(samples, len(pos)), replace=False)
    return float(np.median([flatness(pos[tree.query(pos[i], k=k)[1]]) for i in centres]))
