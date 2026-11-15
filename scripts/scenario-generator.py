#!/usr/bin/env python3
# /// script
# requires-python = ">=3.10"
# dependencies = ["numpy", "scipy"]
# ///
"""Scenario generator for n-body.

Every scenario writes two files into scenarios/ (at the repo root):
    <name>.csv    initial conditions (id,mass,x,y,z,vel_x,vel_y,vel_z in SI units)
    <name>.json   config that runs it (algorithm, timestep, softening, theta, camera, trails, ...)
The config refers to the CSV by file name (the simulator resolves it next to the config), and the
simulator writes the final state to output.csv in the same folder when it exits.

Usage (from anywhere; paths are resolved against the repo root). Needs numpy and scipy
(`pip install numpy scipy`), or let uv install them: `uv run scripts/scenario-generator.py`.
    python3 scripts/scenario-generator.py --list
    python3 scripts/scenario-generator.py --list --json      # as JSON, for the simulator's hub
    python3 scripts/scenario-generator.py                    # generate every scenario
    python3 scripts/scenario-generator.py solar-system 'galaxy-*'
    python3 scripts/scenario-generator.py --scale 0.1 ...    # 10x fewer particles (quick tests)
    python3 scripts/scenario-generator.py --verify solar-system
    python3 scripts/scenario-generator.py --realism relativity --verify sgr-a-star
    ./build/n-body scenarios/solar-system.json

How the configs are chosen (this mirrors the simulator, see src/Simulation/):
  * Algorithm by body count: All Pairs (exact) up to ALL_PAIRS_MAX_BODIES, the GPU Barnes-Hut
    above that, which needs no tree while at most DIRECT_MASSIVE_MAX bodies have a mass: every
    body then sums their pulls directly. The CPU Barnes-Hut is never clearly the fastest
    (measured on a Ryzen 9 9950X3D + RTX 5070 Ti, see estimate_ips() and choose_algorithm()).
  * Softening: each scenario asks for an absolute Plummer length epsilon [m], which the config
    gives as `softening_length_m`. Systems with tight orbits (planets, moons, stars around a black
    hole) use epsilon = 0, or an epsilon far below their closest approaches.
  * Timestep: the largest step that keeps the tightest orbit healthy (`timestep_max_s`, at least
    STEPS_PER_ORBIT steps per orbit and fine steps through every periapsis) caps the default
    timestep, which is otherwise picked so the scenario plays at a watchable speed. You can speed a
    scenario up at runtime (Right arrow) up to `timestep_max_s` without breaking its tight orbits.
  * Opening angle (a cell's side over its distance, for both trees): 0.6 where one dominant body
    sets the forces; for self-gravitating systems the one that gives them the median force error
    their razor-thin predecessors had at 0.3 (0.43-0.57%): 0.5-0.7 for galaxies, 0.5 for the
    near-uniform toy universe, 0.85-0.9 for the dwarf galaxy and the star of the tidal scenarios
    (and 0.62 for the thick protoplanetary disk, which gives it a razor-thin disk's force errors
    at 0.6). The trees are monopole-only, and their errors slowly puff up hot components: in a
    razor-thin galaxy, with median force errors of 0.45% at 0.3 and 2.5% at 0.7, the dark halo's
    half-mass radius grew by an extra ~13% * theta^2 over two rotations, while a 3x smaller
    timestep changed nothing. A 3D galaxy's errors are far smaller at the same theta, the more so
    the more its halo dominates: at 0.7 the 300k-body galaxy-spiral's median is 0.43% (its 99th
    percentile 1.5%, the razor-thin version's 0.85% at 0.3), and its halo's half-mass radius
    grows by 0.8% in two rotations (0.6% at 0.5); the disk-dominated galaxy-barred's median is
    1.1% at 0.7 and 0.46% at 0.5 (p99 1.0%, razor-thin 0.76%). In a near-uniform sphere they pull
    its inside in: the toy universe turns around 0.6% smaller at 0.5 than at 0.3, 1.4% at 0.7.
  * The look (Graphics.render): each scenario's colours and brightnesses (`styles`), colour mode
    and reference radius. Bodies with a real size have their radius in the Bodies section (RADII
    and the harmonics' reference radii for the Solar System, published radii for the other
    systems' stars and planets), which makes them (R / reference_radius)^2 as bright, and draws
    them at their real size once their discs on screen are wider than their splats, their light
    spread over their solid angles: every surface is as bright per pixel from any distance, as
    light falls with the square of the distance from the eye; black holes have none, as a radius
    would floor their relativity's distances (the renderer gives them their horizon's, dark). A
    style may give its group's particles a radius and an albedo too: solar-system-full's ring
    particles each stand for their share of the area their ring covers (the ring's area times
    1 - exp(-optical depth)), so that the rings are as bright against their planets as the real
    ones, and in the stars' light the renderer measures them as rings that shadow their planets
    and each other; its starting exposure (`exposure_ev`) is two stops under the automatic one,
    which its main belt would otherwise fill to white.
  * The simulator integrates with a fixed global timestep, so a scenario can only contain orbits
    whose periods are within a few orders of magnitude of each other (a moon around a planet inside
    a galaxy would need ~1e10 steps per galactic orbit). Scenarios are designed around that: the
    timestep is always capped by the tightest orbit, and the generator refuses a scenario whose
    softening would weaken an orbit that has to hold.

Physics notes:
  * Bodies are Newtonian point masses, moved by a kick-drift-kick leapfrog, unless the realism
    options (Simulation.realism: relativity, all_pairs_relativity, oblateness, precessing_poles,
    tesseral, tides, fourth_order, the extra forces' interval) turn on what the configs' Bodies
    section gives them: the Solar System's Sun its general relativity, the Sun and the planets their
    zonal harmonics about their spin axes (ZONAL_HARMONICS; the axes from the IAU's rotation models
    at the scenario's epoch, IAU_ROTATION, which also give Pluto the axis the inspector measures its
    moons' inclinations from), Mars its tesseral harmonics in a frame that turns with it
    (TESSERAL_HARMONICS), the Earth and Mars their moments of inertia, whose spins take the
    harmonics' and tides' torques with precessing poles (MOMENTS_OF_INERTIA), and their tides
    (TIDES), saturn-rings' Saturn its J2 to J6 about +z, and Sgr A* its relativity; relativity
    between all pairs (the EIH equations, on All Pairs) makes every body relativistic instead, and
    the fourth-order integrator (Yoshida's composition of three leapfrog steps) is more accurate for
    3 times the cost. Precessing poles, tesseral harmonics and tides need a CPU algorithm. The
    options are off in every config but solar-system-1976's, which is about accuracy; --realism sets
    them instead. The scenarios that they change measurably list them in their configs' Scenario
    block (realism: each option's label, its speed alone and its effect there, and the extra forces'
    intervals with their effects), which the simulator's hub offers for a run, with the speed they
    make together (realism_speed(): their extra forces add their time to a step's, which the
    integrator multiplies). With them on, --verify adds the extra forces' terms to the energy (the
    zonal potential, the 1PN terms, between all pairs those of the EIH Lagrangian) and to the
    angular momentum (the 1PN terms, the spins whose poles precess, from the simulator's
    .bodies.json), allows for the torques that the bodies' fixed poles don't take up, measures the
    satellites of oblate planets against their Laplace planes, and checks what the forces do: S2's
    relativistic precession, Mimas' nodal regression, and solar-system-1976's planets against JPL
    Horizons after 50 years and its moons after one, Mars' too with its tesseral harmonics, and the
    poles that precess against the IAU's. A scenario whose bodies depend on the physics is built for
    its options: saturn-rings' rings and moons start on the circles of Saturn's oblate field with
    oblateness, else on Newton's.
  * Positions and velocities are 3D, in a right-handed frame whose x-y plane is the scenario's
    reference plane: the ecliptic of J2000 for the Solar System, a binary's or a disk's orbital
    plane, the sky for the S-stars. Orbits are placed from their elements, oriented by their
    inclination, ascending node and argument of periapsis against that plane; the Solar System
    comes from JPL Horizons' positions and velocities at J2000.
  * Disks around a dominant mass (rings, belts, debris) are massless test particles, which the
    trees' walks skip, on orbits inclined by a Rayleigh distribution with random nodes, which
    makes their RMS thickness the distribution's width times the radius. Self-gravitating disks
    are isothermal in z, in vertical equilibrium in their own pull and their central mass's or
    spheroids' (VerticalProfile).
  * Galaxies (make_galaxy()) have spherical Hernquist bulges and halos, isotropic, with
    Eddington's f(E) in the potential averaged over spheres (exact without a disk, the usual
    approximation with one), and exponential disks as thick as an isothermal sheet of 0.15 scale
    lengths would be. A thick disk's mid-plane field and its share of the spheres' potential come
    from rings at its heights; on the generated bodies the radial forces are within 0.3% of exact
    sums, the vertical ones within a few per cent. The encounters tilt their disks to the orbit
    by Toomre & Toomre's (1972) angles (disk_tilt()).
  * Other spheres are sampled the same way: the tidal scenarios' host, dwarf galaxy (Plummer) and
    star (an n = 1.5 polytrope, whose f(E) is constant). The toy universe of cosmic-web is a
    uniform sphere, a closed Friedmann universe seeded with Zel'dovich's displacements and its
    growing mode's velocities (growth_rate()).
  * The rotation curves of disks are computed exactly (elliptic integrals over rings, with the
    simulator's Plummer softening) instead of using spherical M(<r)/r formulas. Cold disks get
    Toomre-Q based velocity dispersions and asymmetric-drift corrected rotation, each particle
    rotating as the central mass, the spheroids and the disk pull it at its height.
"""

import argparse
import fnmatch
import inspect
import json
import math
import os
import re
import subprocess
import sys
import tempfile
import time
import zlib
from dataclasses import dataclass, field
from datetime import datetime
from pathlib import Path

import numpy as np
from scipy.integrate import quad, solve_ivp
from scipy.ndimage import map_coordinates
from scipy.optimize import brentq
from scipy.spatial import cKDTree
from scipy.special import ellipe, ellipkm1, eval_legendre

REPO_ROOT = Path(__file__).resolve().parent.parent
SCENARIOS_DIR = Path("scenarios")  # relative to the repo root
SIMULATOR = REPO_ROOT / "build" / "n-body"

# ------------------------------------------------------------------------------------------------
# Units & constants (SI)
# ------------------------------------------------------------------------------------------------
G = 6.67430e-11  # must match Constants::Simulation::G
C = 299_792_458.0  # the speed of light, Constants::Simulation::SPEED_OF_LIGHT
AU = 1.495978707e11
KM = 1e3
DAY = 86400.0
J2000_EPOCH = "2000-01-01T12:00:00"  # TDB
YEAR = 365.25 * DAY
MYR = 1e6 * YEAR
PC = 3.0856775814913673e16
KPC = 1e3 * PC
R_SUN = 6.957e8
DEG = math.pi / 180


def mass_from_gm(gm_km3_s2):
    """Mass [kg] from a GM value [km^3/s^2]. GMs are known far better than G, so dividing by the
    simulator's G makes orbits come out exactly as intended."""
    return gm_km3_s2 * 1e9 / G


M_SUN = mass_from_gm(1.32712440041e11)
M_EARTH = mass_from_gm(398600.435507)
M_JUPITER = mass_from_gm(126686531.9)
R_EARTH = 6371.0 * KM  # mean
R_JUPITER = 71492.0 * KM  # equatorial, at 1 bar

# ------------------------------------------------------------------------------------------------
# Simulator model (keep in sync with src/common_lib/Constants and src/Simulation)
# ------------------------------------------------------------------------------------------------
ALL_PAIRS = "All Pairs"
BH_CPU = "Barnes-Hut"
BH_GPU = "Barnes-Hut GPU"

TIMESTEP_RANGE = (1e-9, 31_556_952_000_000_000)
THREADS_RANGE = (1, 256)
CAMERA_DISTANCE_RANGE = (1e-9, 1e54)

ALL_PAIRS_MAX_BODIES = 600
# The GPU sums the pulls of at most this many bodies with a mass directly, without its tree
# (BarnesHutCuda::DIRECT_MASSIVE_MAX)
DIRECT_MASSIVE_MAX = 256
# Simulation.realism's toggles (Config::Simulation::Realism::OPTIONS): what of the Bodies section
# acts, the relativistic bodies' 1PN fields (or with all_pairs_relativity, which refines it on All
# Pairs, every body's: the EIH equations) and the oblate bodies' zonal harmonics, and the
# fourth-order integrator, which isn't an extra force: each step is FOURTH_ORDER_STEPS leapfrog
# steps (Yoshida's), every step's force evaluations
REALISM_OPTIONS = ("relativity", "all_pairs_relativity", "oblateness", "precessing_poles",
        "tesseral", "tides", "fourth_order")
# An option that refines another: precessing poles turn the oblate bodies' spins
REALISM_NEEDS = {"all_pairs_relativity": "relativity", "precessing_poles": "oblateness"}
INTEGRATOR_OPTIONS = ("fourth_order",)
FOURTH_ORDER_STEPS = 3
# The Solar System's physics, which solar-system-1976's checks against JPL need: the Sun's
# relativity and the bodies' zonal harmonics; and what it turns on, with the precessing poles of
# the Earth and Mars, Mars' tesseral harmonics and their tides
SOLAR_SYSTEM_PHYSICS = ("relativity", "oblateness")
SOLAR_SYSTEM_1976_REALISM = SOLAR_SYSTEM_PHYSICS + ("precessing_poles", "tesseral", "tides")
CPU_THREADS = max(THREADS_RANGE[0], min(THREADS_RANGE[1], os.cpu_count() or 1))

STEPS_PER_ORBIT = 300  # minimum steps per orbit of the tightest bound pair (timestep_max_s)
PERIAPSIS_STEP_FRACTION = 0.03  # max step as a fraction of sqrt(r_p^3 / GM) of eccentric orbits

RESOLUTION = (1600, 900)
VIEW_FILL = 0.92  # fraction of the window's height the requested view's diameter occupies
FOV_DEG = 45.0  # the camera's vertical field of view

COLOR_MODES = ("White", "Groups", "Speed", "Doppler", "Density")  # Graphics.render.color_mode
EXPOSURE_EV_RANGE = (-10.0, 10.0)
GROUP_BRIGHTNESS_RANGE = (0.0, 16.0)  # 0 draws a group as hidden
ALBEDO_MAX = 2.0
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


def sums_exactly(algorithm, b):
    """Whether `algorithm` sums the pulls on the bodies of `b` with a mass pair by pair, in double
    precision: All Pairs, and the GPU while it sums directly (at most DIRECT_MASSIVE_MAX bodies
    with a mass). Their energy and angular momentum then change by rounding and the timestep's
    error alone, not by a tree's force errors."""
    return algorithm == ALL_PAIRS or (
            algorithm == BH_GPU and int((b.mass > 0).sum()) <= DIRECT_MASSIVE_MAX)


def choose_algorithm(n):
    """All Pairs (exact) while it keeps up with the GPU tree (they break even at ~680 bodies), the
    GPU Barnes-Hut above. The CPU Barnes-Hut is never clearly the fastest on the reference machine
    (half as fast as the exact All Pairs at 300 bodies, 1.6x slower than the GPU at 1k, 34x at
    262k), so only scenarios that ask for it use it."""
    return ALL_PAIRS if n <= ALL_PAIRS_MAX_BODIES else BH_GPU


# ------------------------------------------------------------------------------------------------
# Bodies
# ------------------------------------------------------------------------------------------------
@dataclass
class Bodies:
    ids: np.ndarray  # str
    mass: np.ndarray  # (n,)
    pos: np.ndarray  # (n, 3)
    vel: np.ndarray  # (n, 3)

    @staticmethod
    def single(name, mass, pos=(0.0, 0.0, 0.0), vel=(0.0, 0.0, 0.0)):
        return Bodies(np.array([name]), np.array([float(mass)]), np.array([pos], float),
                np.array([vel], float))

    @staticmethod
    def group(prefix, mass, pos, vel):
        n = len(pos)
        ids = np.char.add(prefix, np.arange(n).astype(str))
        return Bodies(ids, np.broadcast_to(np.asarray(mass, float), (n,)).copy(),
                np.asarray(pos, float), np.asarray(vel, float))

    @staticmethod
    def concat(*parts):
        parts = [p for p in parts if len(p)]
        return Bodies(np.concatenate([p.ids for p in parts]),
                np.concatenate([p.mass for p in parts]),
                np.concatenate([p.pos for p in parts]), np.concatenate([p.vel for p in parts]))

    def __len__(self):
        return len(self.mass)

    @property
    def total_mass(self):
        return float(self.mass.sum())

    def com(self):
        m = self.mass[:, None]
        return (m * self.pos).sum(0) / self.total_mass, (m * self.vel).sum(0) / self.total_mass

    def moved(self, dpos=(0.0, 0.0, 0.0), dvel=(0.0, 0.0, 0.0)):
        return Bodies(self.ids, self.mass, self.pos + np.asarray(dpos, float),
                self.vel + np.asarray(dvel, float))

    def in_com_frame(self):
        p, v = self.com()
        return self.moved(-p, -v)

    def turned(self, rot):
        """Turned by the rotation matrix `rot`."""
        return Bodies(self.ids, self.mass, self.pos @ rot.T, self.vel @ rot.T)

    def index(self, name):
        hits = np.flatnonzero(self.ids == name)
        if len(hits) != 1:
            raise KeyError(name)
        return int(hits[0])


def planar(xy):
    """2D vectors (..., 2) as 3D vectors in the x-y plane."""
    xy = np.asarray(xy, float)
    return np.concatenate([xy, np.zeros(xy.shape[:-1] + (1,))], -1)


# ------------------------------------------------------------------------------------------------
# Orbits
# ------------------------------------------------------------------------------------------------
def euler_rotation(node, inclination, arg_periapsis):
    """The rotations R_z(node) R_x(inclination) R_z(arg_periapsis), broadcast over arrays of angles
    (shape (..., 3, 3)): from an orbit's perifocal frame to the reference frame. Their columns are
    the unit vectors towards the periapsis (P), a right angle ahead of it in the direction of
    motion (Q) and along the angular momentum (the orbit's pole)."""
    cn, sn, ci, si, cw, sw = np.broadcast_arrays(np.cos(node), np.sin(node), np.cos(inclination),
            np.sin(inclination), np.cos(arg_periapsis), np.sin(arg_periapsis))
    return np.stack([np.stack([cn * cw - sn * ci * sw, -cn * sw - sn * ci * cw, sn * si], -1),
            np.stack([sn * cw + cn * ci * sw, -sn * sw + cn * ci * cw, -cn * si], -1),
            np.stack([si * sw, si * cw, ci], -1)], -2)


def true_anomaly(mean_anomaly, e):
    """Solve Kepler's equation (vectorized) and return the true anomaly of an ellipse."""
    M = np.remainder(np.asarray(mean_anomaly, float) + np.pi, 2 * np.pi) - np.pi
    e = np.asarray(e, float)
    E = M + 0.85 * e * np.sign(M)  # Danby's starter: Newton converges for every e < 1
    for _ in range(60):
        dE = (E - e * np.sin(E) - M) / (1 - e * np.cos(E))
        E = E - dE
        if np.all(np.abs(dE) < 1e-15):
            break
    return 2 * np.arctan2(np.sqrt(1 + e) * np.sin(E / 2), np.sqrt(1 - e) * np.cos(E / 2))


def conic_state(mu, periapsis, e, nu, arg_periapsis=0.0, inclination=0.0, node=0.0):
    """Relative position & velocity on any conic (e < 1, = 1 or > 1) at true anomaly `nu`, in the
    orbital plane of `inclination` with its ascending node at `node` (from the x axis), and the
    periapsis `arg_periapsis` past the node in the direction of motion. At inclination 0 the orbit
    is in the x-y plane, counter-clockwise seen from +z, its periapsis `node + arg_periapsis` from
    the x axis."""
    p = np.asarray(periapsis * (1 + e), float)
    nu = np.asarray(nu, float)
    r = p / (1 + e * np.cos(nu))
    rot = euler_rotation(node, inclination, arg_periapsis)
    P, Q = rot[..., 0], rot[..., 1]
    v = np.sqrt(mu / p)
    pos = (r * np.cos(nu))[..., None] * P + (r * np.sin(nu))[..., None] * Q
    vel = (-v * np.sin(nu))[..., None] * P + (v * (e + np.cos(nu)))[..., None] * Q
    return pos, vel


def orbit_state(mu, a, e, arg_periapsis, mean_anomaly, inclination=0.0, node=0.0):
    return conic_state(mu, np.asarray(a) * (1 - np.asarray(e)), e, true_anomaly(mean_anomaly, e),
            arg_periapsis, inclination, node)


def orbital_period(mu, a):
    return 2 * math.pi * math.sqrt(a ** 3 / mu)


def periapsis_time_scale(mu, r_periapsis):
    return math.sqrt(r_periapsis ** 3 / mu)


def orbit_dt_limit(mu, a, e):
    """Largest timestep that keeps an orbit healthy under the simulator's leapfrog."""
    return min(orbital_period(mu, a) / STEPS_PER_ORBIT,
            PERIAPSIS_STEP_FRACTION * periapsis_time_scale(mu, a * (1 - e)))


def parabolic_true_anomaly(mu, periapsis, time_to_periapsis):
    """True anomaly (< 0, approaching) on a parabola `time_to_periapsis` before periapsis:
    Barker's equation D + D^3/3 = -2 t sqrt(mu / p^3), D = tan(nu / 2), solved with Cardano."""
    p = 2 * periapsis
    w = 3 * time_to_periapsis * math.sqrt(mu / p ** 3)
    s = math.sqrt(w * w + 1)
    return 2 * math.atan(float(np.cbrt(s - w) - np.cbrt(s + w)))


def place_parabolic(b1, b2, periapsis, time_to_periapsis, arg_periapsis=0.0, inclination=0.0,
        node=0.0):
    """Two systems (treated as point masses) on a parabolic orbit, oriented as in conic_state()
    (by default in the x-y plane, counter-clockwise seen from +z), that reaches periapsis after
    `time_to_periapsis`."""
    m1, m2 = b1.total_mass, b2.total_mass
    mu = G * (m1 + m2)
    r, v = conic_state(mu, periapsis, 1.0, parabolic_true_anomaly(mu, periapsis,
            time_to_periapsis), arg_periapsis, inclination, node)
    f = m2 / (m1 + m2)
    return Bodies.concat(b1.moved(-f * r, -f * v), b2.moved((1 - f) * r, (1 - f) * v))


def disk_tilt(inclination, arg_pericentre, pericentre):
    """The rotation that turns a disk spinning about +z to Toomre & Toomre's (1972) orientation
    towards a companion whose orbit lies in the x-y plane (counter-clockwise seen from +z, its
    pericentre at the angle `pericentre` from the x axis): seen from the disk, the companion's
    orbit is inclined by `inclination` (0: prograde in the disk's plane, pi: retrograde) and
    reaches pericentre `arg_pericentre` past its ascending node, where it rises through the disk's
    plane on the side the spin points to."""
    return euler_rotation(pericentre - arg_pericentre + math.pi, inclination, 0.0)


@dataclass
class Orbiter:
    """A body (with its own satellites) on a Keplerian orbit; angles in radians, oriented as in
    conic_state(). Orbits are Jacobi orbits: around the barycentre of the central body plus all
    *inner* orbiters."""
    name: str
    mass: float
    a: float
    e: float = 0.0
    arg_periapsis: float = 0.0
    mean_anomaly: float = 0.0
    inclination: float = 0.0
    node: float = 0.0
    satellites: list = field(default_factory=list)


@dataclass
class BoundPair:
    """An orbit that must hold: the generator resolves it with the timestep and --verify checks
    that it still exists with a similar semi-major axis and inclination. Like the orbits in
    build_system() these are Jacobi orbits: the barycentre of `outer` (default: the secondary)
    around the barycentre of `inner` (default: the primary), e.g. Nix around Pluto + Charon."""
    primary: str
    secondary: str
    a: float
    e: float
    mu: float
    inner: tuple = ()
    outer: tuple = ()

    @property
    def dt_limit(self):
        return orbit_dt_limit(self.mu, self.a, self.e)


def build_system(name, mass, satellites, circular_mu=None):
    """Central body plus (recursively) orbiting subsystems, returned in the barycentric frame,
    together with the bound pairs (central, orbiter) of every level. With `circular_mu`, (mu, r)
    -> r v^2 of circular orbits of radius r around the central body (equatorial_mu() of an oblate
    one), its satellites' orbits are placed with that mu at their semi-major axis, which keeps them
    near the shapes their elements give."""
    system = Bodies.single(name, mass)
    pairs = []
    for sat in sorted(satellites, key=lambda s: s.a):
        sub, sub_pairs = build_system(sat.name, sat.mass, sat.satellites)
        mu = G * (system.total_mass + sub.total_mass)
        r, v = orbit_state(circular_mu(mu, sat.a) if circular_mu else mu, sat.a, sat.e,
                sat.arg_periapsis, sat.mean_anomaly, sat.inclination, sat.node)
        pairs += [BoundPair(name, sat.name, sat.a, sat.e, mu, tuple(system.ids.tolist()),
                tuple(sub.ids.tolist()))] + sub_pairs
        system = Bodies.concat(system, sub.moved(r, v)).in_com_frame()
    return system, pairs


# ------------------------------------------------------------------------------------------------
# Self-gravitating, axisymmetric systems
# ------------------------------------------------------------------------------------------------
def ring_masses(parts, r_max, dr):
    """Mid-radii and masses of `parts` (surface densities or spheres) between radii dr apart up
    to r_max: the thin rings or shells that stand in for them."""
    edges = np.linspace(0, r_max, int(math.ceil(r_max / dr)) + 1)
    return 0.5 * (edges[1:] + edges[:-1]), sum((p.mass * np.diff(p.cum_fraction(edges)) for p in
            parts), np.zeros(len(edges) - 1))


def ring_field(R, ring_r, ring_m, eps):
    """In-plane potential [J/kg] and radial acceleration [m/s^2, + outward] at radii R of thin
    rings (radii ring_r, masses ring_m) under Plummer softening eps, i.e. exactly what the
    simulator computes for a smooth ring: Phi = -(2 G m / pi) K(m) / s, s^2 = (R + a)^2 + eps^2,
    m = 4 R a / s^2. Validated against direct quadrature (1e-8) and Freeman's exponential disk."""
    R = np.asarray(R, float)
    phi = np.zeros(len(R))
    g = np.zeros(len(R))
    a = np.asarray(ring_r, float)[None, :]
    mr = np.asarray(ring_m, float)[None, :]
    rows = max(1, 4_000_000 // max(1, a.shape[1]))
    for i0 in range(0, len(R), rows):
        r = R[i0:i0 + rows, None]
        s2 = (r + a) ** 2 + eps ** 2
        p = ((r - a) ** 2 + eps ** 2) / s2  # 1 - m, computed without cancellation
        m = 1.0 - p
        s = np.sqrt(s2)
        K = ellipkm1(p)
        E = ellipe(m)
        small = m < 1e-6
        dKdm = np.where(small, math.pi / 8 * (1 + 9 / 8 * m),
                (E - p * K) / (2 * np.where(small, 1.0, m) * p))
        dmdR = 4 * a / s2 * (1 - 2 * r * (r + a) / s2)
        phi[i0:i0 + rows] = (-(2 * G / math.pi) * mr * K / s).sum(1)
        g[i0:i0 + rows] = ((2 * G / math.pi) * mr * (dKdm * dmdR / s - K * (r + a) / s ** 3)).sum(1)
    return phi, g


def shell_field(r, shell_r, shell_m, eps):
    """Potential [J/kg] and radial acceleration [m/s^2, + outward] at radii r of thin spherical
    shells (radii shell_r, masses shell_m) under Plummer softening eps, the spherical analogue of
    ring_field(): averaged over a shell of radius s, -G m / sqrt(d^2 + eps^2) is
    Phi = -2 G m / (A + B), A, B = sqrt((r +- s)^2 + eps^2), which has no cancellation at any r.
    Validated against Monte Carlo averages over the sphere."""
    r = np.asarray(r, float)
    phi = np.zeros(len(r))
    g = np.zeros(len(r))
    s = np.asarray(shell_r, float)[None, :]
    m = np.asarray(shell_m, float)[None, :]
    rows = max(1, 4_000_000 // max(1, s.shape[1]))
    for i0 in range(0, len(r), rows):
        x = r[i0:i0 + rows, None]
        A, B = np.sqrt((x + s) ** 2 + eps ** 2), np.sqrt((x - s) ** 2 + eps ** 2)
        phi[i0:i0 + rows] = (-2 * G * m / (A + B)).sum(1)
        g[i0:i0 + rows] = (-2 * G * m * ((x + s) / A + (x - s) / B) / (A + B) ** 2).sum(1)
    return phi, g


class Profile:
    """Axisymmetric surface density truncated at r_max, defined by its cumulative mass."""
    r_max: float
    mass: float

    def cum_fraction(self, R):  # M(<R) / M(<r_max), R <= r_max
        raise NotImplementedError

    def surface_density(self, R):
        raise NotImplementedError

    def scale(self):  # characteristic radius (sampling grids)
        raise NotImplementedError

    def sample_radii(self, rng, n):
        lo = min(self.scale(), self.r_max) * 1e-4
        grid = np.concatenate([[0.0], np.geomspace(lo, self.r_max, 20000)])
        cum = self.cum_fraction(grid)
        return np.interp(rng.random(n), cum / cum[-1], grid)


class ExponentialDisk(Profile):
    def __init__(self, mass, scale_length, r_max):
        self.mass, self.rd, self.r_max = mass, scale_length, r_max
        self._norm = self._cum(r_max)

    def _cum(self, R):
        x = np.asarray(R) / self.rd
        return 1 - np.exp(-x) * (1 + x)

    def cum_fraction(self, R):
        return np.clip(self._cum(R) / self._norm, 0, 1)

    def surface_density(self, R):
        R = np.asarray(R, float)
        sig = self.mass / (2 * math.pi * self.rd ** 2 * self._norm) * np.exp(-R / self.rd)
        return np.where(R <= self.r_max, sig, 0.0)

    def scale(self):
        return self.rd


class PowerLawDisk(Profile):
    """Sigma ~ R^-gamma between r_in and r_max (gamma < 2)."""

    def __init__(self, mass, gamma, r_in, r_max):
        self.mass, self.gamma, self.r_in, self.r_max = mass, gamma, r_in, r_max
        k = 2 - gamma
        self._norm = r_max ** k - r_in ** k

    def cum_fraction(self, R):
        R = np.clip(np.asarray(R, float), self.r_in, self.r_max)
        return (R ** (2 - self.gamma) - self.r_in ** (2 - self.gamma)) / self._norm

    def surface_density(self, R):
        R = np.asarray(R, float)
        sig = self.mass * (2 - self.gamma) / (2 * math.pi * self._norm) * np.maximum(
                R, self.r_in * 1e-3) ** -self.gamma
        return np.where((R >= self.r_in) & (R <= self.r_max), sig, 0.0)

    def scale(self):
        return self.r_in


class Sphere:
    """Spherical density profile of scale radius a (shape(), defined by subclasses) holding `mass`
    inside r_max: the density falls to 0 between r_taper and r_max with a cosine taper (unless it
    does by itself, without r_taper), so that the truncated sphere's distribution function stays
    smooth and positive."""

    def __init__(self, mass, a, r_max, r_taper=None):
        self.mass, self.a, self.r_max, self.r_taper = mass, a, r_max, r_taper
        grid = np.concatenate([[0.0], np.geomspace(min(a, r_max) * 1e-4, r_max, 20000)])
        shells = self._r2_rho(grid)
        cum = np.concatenate([[0.0], np.cumsum(np.diff(grid) * (shells[1:] + shells[:-1]))])
        self._norm = mass / (2 * math.pi * cum[-1])  # 4 pi r^2 rho dr, the trapezoids' halves
        self._tab_r, self._tab_cum = grid, cum / cum[-1]

    def shape(self, r):
        """r^2 rho without the normalization or the taper, finite at the centre."""
        raise NotImplementedError

    def _r2_rho(self, r):
        r = np.asarray(r, float)
        if self.r_taper is None:
            return self.shape(r)
        x = np.clip((r - self.r_taper) / (self.r_max - self.r_taper), 0, 1)
        return self.shape(r) * 0.5 * (1 + np.cos(math.pi * x))

    def density(self, r):
        r = np.asarray(r, float)
        return self._norm * self._r2_rho(r) / r ** 2

    def cum_fraction(self, r):
        return np.interp(r, self._tab_r, self._tab_cum)

    def scale(self):
        return self.a

    def sample_radii(self, rng, n):
        return np.interp(rng.random(n), self._tab_cum, self._tab_r)


class Hernquist(Sphere):
    """Hernquist (1990): rho ~ 1 / (r (r + a)^3), a cusp, like galaxies' bulges and dark halos."""

    def shape(self, r):
        return r / (r + self.a) ** 3


class Plummer(Sphere):
    """Plummer (1911): rho ~ (1 + r^2 / a^2)^(-5/2), a core, like star clusters and dwarf
    galaxies."""

    def shape(self, r):
        return r ** 2 * (1 + (r / self.a) ** 2) ** -2.5


def lane_emden(n):
    """xi and theta of the Lane-Emden equation theta'' + 2 theta' / xi = -theta^n (theta(0) = 1,
    theta'(0) = 0) from the centre to theta's first zero, the polytrope's surface."""
    surface = lambda xi, y: y[0]
    surface.terminal = True
    xi0 = 1e-6  # off the singular centre, by the series theta = 1 - xi^2 / 6
    sol = solve_ivp(lambda xi, y: [y[1], -max(y[0], 0.0) ** n - 2 * y[1] / xi], (xi0, 100.0),
            [1 - xi0 ** 2 / 6, -xi0 / 3], events=surface, dense_output=True, rtol=1e-10,
            atol=1e-12)
    xi = np.linspace(0.0, sol.t_events[0][0], 4001)
    return xi, np.concatenate([[1.0], np.maximum(sol.sol(xi[1:])[0], 0.0)])


class Polytrope(Sphere):
    """A polytrope's density, rho ~ theta^n of the Lane-Emden equation, out to its surface at
    r_max: a star. As a collisionless sphere (Eddington's f(E) ~ E^(n - 3/2)), the n = 1.5 one
    has a constant distribution function below its edge."""

    def __init__(self, mass, radius, n=1.5):
        xi, self._theta = lane_emden(n)
        self._x, self.n = xi / xi[-1], n
        super().__init__(mass, radius / xi[-1], radius)

    def shape(self, r):
        return r ** 2 * np.interp(r / self.r_max, self._x, self._theta) ** self.n


class RadialField:
    """Mid-plane potential and radial acceleration of axisymmetric disks, spherical components
    (`spheroids`) and a central point mass, tabulated on a fine grid (with the simulator's Plummer
    softening). The disks are razor-thin, or with the vertical dispersion sigma_z(R) thick, in
    vertical equilibrium in the spheroids' pull and their own (`vertical`, a VerticalProfile):
    their rings are then averaged over 16 quantiles of the heights, a ring at height z pulling the
    mid-plane like one softened by sqrt(eps^2 + z^2), and their mass in each sphere (their
    monopole) comes from the same heights. A thick disk's mid-plane field differs from a
    razor-thin one's by ~(h / R)^2, and is much weaker at R < h: a razor-thin galaxy disk's
    monopole would make the mean pull 3% too strong around the bulge's half-mass radius."""

    def __init__(self, profiles, eps, point_mass=0.0, spheroids=(), sigma_z=None):
        if eps <= 0:
            raise ValueError("a self-gravitating system needs a softening length")
        r_disk = max((p.r_max for p in profiles), default=0.0)
        r_max = max(p.r_max for p in (*profiles, *spheroids))
        r_out = 4 * r_max
        smallest = min(min(p.scale(), p.r_max) for p in (*profiles, *spheroids))
        # Rings and shells must be spaced well below eps or their lattice shows up in the forces.
        dr = min(eps / 3, smallest / 20)
        self.R = np.concatenate([np.linspace(0, r_max * 1.02, 6000)[:-1],
                np.geomspace(r_max * 1.02, r_out, 400)])
        self.total_mass = sum(p.mass for p in (*profiles, *spheroids)) + point_mass
        self.point_mass, self.eps, self.spheroids = point_mass, eps, tuple(spheroids)
        self._r_out = r_out
        if spheroids:  # first, since they pull a thick disk towards its mid-plane
            mid_s, masses_s = ring_masses(spheroids, r_max, dr)
            self._sph_phi, self._sph_g = shell_field(self.R, mid_s, masses_s, eps)
        self.vertical = None if sigma_z is None else VerticalProfile(profiles, self, sigma_z,
                1e-3 * r_disk, r_disk)
        mid, masses = ring_masses(profiles, r_disk, dr)
        if self.vertical:
            heights = self.vertical.heights(mid[:, None], (np.arange(16) + 0.5) / 16)
            fields = [ring_field(self.R, mid, masses, np.hypot(eps, z)) for z in heights.T]
            self.phi, self.g = (np.mean(parts, 0) for parts in zip(*fields))
        else:
            self.phi, self.g = ring_field(self.R, mid, masses, eps)
        if spheroids:
            # The disks' monopole, in which spherical components are in equilibrium
            if self.vertical:
                disks = np.histogram(np.hypot(mid[:, None], heights), np.linspace(0, r_max,
                        len(mid_s) + 1), weights=np.repeat(masses[:, None] / 16, 16, 1))[0]
            else:
                disks = ring_masses(profiles, r_max, dr)[1]
            self._mean_phi = self._sph_phi + shell_field(self.R, mid_s, disks, eps)[0]
            self.phi += self._sph_phi
            self.g += self._sph_g
        if point_mass:
            soft = self.R ** 2 + eps ** 2
            self.phi -= G * point_mass / np.sqrt(soft)
            self.g -= G * point_mass * self.R / soft ** 1.5

    def psi(self, R):
        """Relative potential -Phi (> 0 for bound orbits), point-mass tail beyond the grid."""
        R = np.asarray(R, float)
        tail = G * self.total_mass / np.maximum(R, 1e-300)
        return np.where(R < self._r_out, np.interp(R, self.R, -self.phi), tail)

    def g_in(self, R):
        """Inward radial acceleration."""
        R = np.asarray(R, float)
        tail = G * self.total_mass / np.maximum(R, 1e-300) ** 2
        return np.where(R < self._r_out, np.interp(R, self.R, -self.g), tail)

    def v_circ(self, R):
        return np.sqrt(np.maximum(R * self.g_in(R), 0.0))

    def mean_psi(self, r):
        """Relative potential averaged over the sphere of radius r: the potential in which
        spherical components are in equilibrium, exactly so without disks."""
        r = np.asarray(r, float)
        tail = G * self.total_mass / np.maximum(r, 1e-300)
        inside = G * self.point_mass / np.sqrt(r ** 2 + self.eps ** 2) - np.interp(r, self.R,
                self._mean_phi)
        return np.where(r < self._r_out, inside, tail)

    def vertical_potential(self, R, z):
        """Phi(R, z) - Phi(R, 0) of the point mass and the spherical components, which pull a
        disk's particles towards its mid-plane besides the disk itself."""
        soft = R ** 2 + self.eps ** 2
        phi = G * self.point_mass * (1 / np.sqrt(soft) - 1 / np.sqrt(soft + z ** 2))
        if self.spheroids:
            phi = phi + (np.interp(np.hypot(R, z), self.R, self._sph_phi)
                    - np.interp(R, self.R, self._sph_phi))
        return phi

    def vertical_frequency(self, R):
        """nu = sqrt(d^2 Phi / dz^2) in the mid-plane of the point mass and the spherical
        components (for them it is the angular frequency of a circular orbit)."""
        nu2 = G * self.point_mass / (R ** 2 + self.eps ** 2) ** 1.5
        if self.spheroids:
            nu2 = nu2 + np.interp(R, self.R, -self._sph_g) / R
        return np.sqrt(nu2)

    def lift(self, R, z):
        """R (g(R, 0) - g(R, z)) of the point mass and the spherical components: how much less
        v^2 they make a circular orbit at height z need than one in the mid-plane, since they
        pull it less hard towards the axis."""
        soft = R ** 2 + self.eps ** 2
        lift = G * self.point_mass * R ** 2 * (soft ** -1.5 - (soft + z ** 2) ** -1.5)
        if self.spheroids:
            r = np.hypot(R, z)
            g_in = lambda x: np.interp(x, self.R, -self._sph_g)
            lift = lift + R * (g_in(R) - g_in(r) * R / np.maximum(r, 1e-300))
        return lift

    def omega_kappa(self, R):
        """Angular and epicyclic frequencies (kappa^2 = R dOmega^2/dR + 4 Omega^2)."""
        Rg = self.R[1:]
        om2 = np.maximum(-self.g[1:] / Rg, 0.0)
        k2 = Rg * np.gradient(om2, Rg) + 4 * om2
        R = np.asarray(R, float)
        om2_r = np.interp(R, Rg, om2)
        k2_r = np.interp(R, Rg, np.maximum(k2, 1e-3 * om2))
        return np.sqrt(om2_r), np.sqrt(k2_r)

    def min_orbital_period(self, r_from=0.0):
        """Shortest circular orbit period at radii >= r_from (inner cores set the timestep)."""
        R = self.R[(self.R > max(r_from, 1e-300))]
        return float(np.min(2 * math.pi * R / np.maximum(self.v_circ(R), 1e-300)))

    def max_acceleration(self):
        return float(np.max(-self.g))


def isotropic_directions(rng, n):
    """Unit vectors uniform over the sphere."""
    cos_t, ang = rng.uniform(-1, 1, n), rng.uniform(0, 2 * math.pi, n)
    sin_t = np.sqrt(1 - cos_t ** 2)
    return np.stack([sin_t * np.cos(ang), sin_t * np.sin(ang), cos_t], -1)


def sample_spheroid(rng, n, comp, fld):
    """Positions & velocities of an isotropic, non-rotating spherical component `comp` (e.g.
    Hernquist) in equilibrium in `fld`'s potential averaged over spheres (fld.mean_psi()): exact
    for spherical systems, the usual approximation with a disk. The distribution function comes
    from Eddington's formula f(E) = 1 / (sqrt(8) pi^2) d/dE int_0^E (drho/dPsi) dPsi / sqrt(E -
    Psi), with rho(Psi) linear between the points of a fine grid; energies are relative to the
    component's edge, which keeps every particle inside r_max. At radius r, E is drawn from f on
    [0, Psi(r)] and kept with probability sqrt(1 - E / Psi(r)): rejection sampling of f(E)
    sqrt(Psi - E), the distribution of E at r, which also suits the cold, softened centre of a
    cusp. Validated against Hernquist's analytic f(E) (5e-4)."""
    r_grid = np.geomspace(comp.scale() * 1e-4, comp.r_max, 4000)
    edge = fld.mean_psi(comp.r_max)
    psi = (fld.mean_psi(r_grid) - edge)[::-1]  # ascending
    d_rho = np.diff(comp.density(r_grid)[::-1])
    # F(E) = int_0^E (drho/dPsi) dPsi / sqrt(E - Psi), whole intervals below each grid point
    F = np.array([(2 * d_rho[:j] / (np.sqrt(psi[j] - psi[:j]) + np.sqrt(psi[j] - psi[1:j + 1])))
            .sum() for j in range(len(psi))])
    f = np.maximum(np.gradient(F, psi), 0.0)  # times sqrt(8) pi^2, which sampling ignores
    cum_f = np.concatenate([[0.0], np.cumsum(np.diff(psi) * (f[1:] + f[:-1]) / 2)])
    r = comp.sample_radii(rng, n)
    psi_r = np.minimum(fld.mean_psi(r) - edge, psi[-1])
    energy = np.zeros(n)
    todo = np.arange(n)
    while len(todo):
        e = np.interp(rng.random(len(todo)) * np.interp(psi_r[todo], psi, cum_f), cum_f, psi)
        keep = rng.random(len(todo)) ** 2 < 1 - e / psi_r[todo]
        energy[todo[keep]] = e[keep]
        todo = todo[~keep]
    speed = np.sqrt(2 * (psi_r - energy))
    return r[:, None] * isotropic_directions(rng, n), speed[:, None] * isotropic_directions(rng, n)


class VerticalProfile:
    """Vertical equilibrium of disks (surface densities `profiles`) from R_min to R_max,
    isothermal in z with the dispersion sigma_z(R): rho ~ exp(-(Phi_ext + Phi_disk) / sigma_z^2)
    in the pull of `fld`'s point mass and spherical components (fld.vertical_potential()) plus
    the disks' own, all softened as in the simulator, solved on 256 radii by a damped fixed-point
    iteration. The disks' own pull is a slab's with the local surface density (softening, a fifth
    of a galaxy disk's thickness, weakens it by 2-6% below 1.5 thicknesses), less the divergence
    of their mid-plane field (Phi_disk'' = 4 pi G rho - (1/R) d(v_c^2)/dR), which weakens it
    where their rotation curve rises: by 10-18% at 1-5 kpc in a galaxy disk. Against exact forces
    the pull is then within 1-4% (the slab alone's was up to 18% too strong). Where a
    central mass dominates a disk is Gaussian, h = sigma_z / nu; where its own gravity does, it
    is the isothermal sheet sech^2(z / z0), z0 = sigma_z^2 / (pi G Sigma)."""

    def __init__(self, profiles, fld, sigma_z, R_min, R_max):
        Rg = np.geomspace(R_min, R_max, 256)
        sig_s = np.maximum(sum(p.surface_density(Rg) for p in profiles), 1e-300)[:, None]
        sig_z = sigma_z(Rg)[:, None]
        # Heights up to 8 times the thinner of the Gaussian and the sheet
        h = sig_z / np.maximum(fld.vertical_frequency(Rg[:, None]), math.pi * G * sig_s / sig_z)
        z = np.linspace(0, 8, 801) * h
        cum = lambda f: np.concatenate([np.zeros((len(f), 1)), np.cumsum(f[:, 1:] + f[:, :-1],
                1) * z[:, 1:2] / 2], 1)  # integrals from 0 to z (trapezoids)
        phi_ext = fld.vertical_potential(Rg[:, None], z)
        # The divergence of the disks' own mid-plane field, (1/R) d(v_c^2)/dR, their rings pulling
        # as they do at the disks' heights, softened by their thickness too (a razor-thin disk's
        # diverges at a sharp edge: it had made the protoplanetary disk's outer edge twice as thick)
        dr = min(fld.eps / 3, min(min(p.scale(), p.r_max) for p in profiles) / 20)
        mid, masses = ring_masses(profiles, max(p.r_max for p in profiles), dr)
        v2 = -Rg * ring_field(Rg, mid, masses, np.hypot(fld.eps, np.interp(mid, Rg, h[:, 0])))[1]
        phi_div = -0.5 * (np.gradient(v2, Rg) / Rg)[:, None] * z ** 2
        # The slabs' potential 2 pi G int rho(z') sqrt((z - z')^2 + eps^2) dz' less its value in
        # the mid-plane: a convolution over the mirrored column, by FFT (at least 6 n - 5 long)
        n = z.shape[1]
        size = 2 ** math.ceil(math.log2(6 * n))
        offsets = np.arange(-2 * (n - 1), 2 * n - 1) * z[:, 1:2]
        kernel = np.fft.rfft(np.sqrt(offsets ** 2 + fld.eps ** 2), size, 1)

        def slab(rho):
            column = np.concatenate([rho[:, :0:-1], rho], 1)
            conv = np.fft.irfft(np.fft.rfft(column, size, 1) * kernel, size, 1)
            return 2 * math.pi * G * z[:, 1:2] * (conv[:, 3 * (n - 1):4 * n - 3]
                    - conv[:, 3 * (n - 1):3 * n - 2])

        phi, rho = phi_ext + phi_div, None
        for _ in range(40):  # the profiles settle within 20
            w = np.exp(-phi / sig_z ** 2)
            new = 0.5 * sig_s * w / cum(w)[:, -1:]
            rho = new if rho is None else 0.5 * (rho + new)
            # Never pulling away from the mid-plane, which the divergence term, a form for near
            # it, would far above the centre of a galaxy disk
            phi = np.maximum.accumulate(phi_ext + phi_div + slab(rho), 1)
        self._cdf, self._z = cum(rho) / cum(rho)[:, -1:], z
        self._log_R, self.sigma_z = np.log(Rg), sigma_z
        self._Rg, self._h, self._phi_disk = Rg, h[:, 0], phi - phi_ext
        self._pull = 2 * math.pi * G * sig_s[:, 0]  # the slabs' pull outside them

    def heights(self, R, u):
        """|z| at the quantiles u of the heights at radii R (broadcast together): each grid
        radius' distribution inverted exactly (a table of quantiles would spread its last
        interval's share evenly up to the grid's top), interpolated in log R."""
        R, u = np.broadcast_arrays(np.asarray(R, float), np.asarray(u, float))
        rows = np.interp(np.log(R), self._log_R, np.arange(len(self._log_R)))
        i = np.minimum(rows.astype(int), len(self._log_R) - 2)
        out = np.zeros(R.shape)
        for k in np.unique(i):
            at = i == k
            below, above = (np.interp(u[at], self._cdf[j], self._z[j]) for j in (k, k + 1))
            out[at] = below + (rows[at] - k) * (above - below)
        return out

    def lift(self, R, z):
        """-R dPhi_disk/dR at height z, from the slabs' potentials Phi_disk(R, z) - Phi_disk(R, 0)
        on neighbouring radii: how much less v^2 the disks' own pull makes a circular orbit at
        height z need than one in the mid-plane, as their surface density falls off with R (in
        a galaxy disk 1-3% of v^2 at its RMS height, 2-7% at twice that; with it, the radial
        forces on a generated galaxy's disk match exact sums to 0.3% on average)."""
        i = np.clip(np.searchsorted(self._log_R, np.log(R)) - 1, 0, len(self._log_R) - 2)
        z = np.abs(z)

        def phi(k):  # above the grid's 8 heights, the whole slab pulls down
            col = np.minimum(z / self._h[k] * 100, 800)
            return map_coordinates(self._phi_disk, [k, col], order=1) + self._pull[k] * np.maximum(
                    z - 8 * self._h[k], 0)

        return -R * (phi(i + 1) - phi(i)) / (self._Rg[i + 1] - self._Rg[i])

    def sample(self, rng, R):
        """Heights and vertical velocities of particles at radii R."""
        height = self.heights(R, rng.random(len(R)))
        return height * rng.choice([-1.0, 1.0], len(R)), rng.normal(0, 1, len(R)) * self.sigma_z(R)


def sample_cold_disk(rng, n, profile, fld, Q, sigma_cap=0.5, sigma_z=None):
    """Positions & velocities of a rotating disk with Toomre parameter Q (stellar: sigma_R =
    3.36 G Sigma Q / kappa, at most sigma_cap times the circular speed), epicyclic sigma_phi,
    and asymmetric-drift corrected rotation (radial Jeans equation), in vertical equilibrium: the
    thick disk's of `fld` (fld.vertical), or with the vertical dispersion `sigma_z(R)` one solved
    here (VerticalProfile, in `fld`'s point mass and spherical components and its own pull,
    though fld's mid-plane field is a razor-thin disk's). Each particle rotates as the point
    mass, the spherical components and the disk pull it at its height."""
    R = profile.sample_radii(rng, n)
    Rg = np.geomspace(max(profile.r_max * 1e-4, 1e-300), profile.r_max, 4000)
    vc = fld.v_circ(Rg)
    om, kap = fld.omega_kappa(Rg)
    sig_s = profile.surface_density(Rg)
    sig_r = np.minimum(3.36 * G * sig_s * Q / np.maximum(kap, 1e-300), sigma_cap * vc)
    sig_p = sig_r * np.clip(kap / (2 * np.maximum(om, 1e-300)), 0.5, 1.0)
    dln = np.gradient(np.log(np.maximum(sig_s * sig_r ** 2, 1e-300)), np.log(Rg))
    vphi2 = vc ** 2 + sig_r ** 2 * (1 - (sig_p / np.maximum(sig_r, 1e-300)) ** 2 + dln)
    vphi = np.sqrt(np.maximum(vphi2, 0.0))
    at = lambda arr: np.interp(R, Rg, arr)
    v_r = rng.normal(0, 1, n) * at(sig_r)
    noise_p = rng.normal(0, 1, n) * at(sig_p)
    th = rng.uniform(0, 2 * math.pi, n)
    vertical = fld.vertical
    if sigma_z is not None:
        vertical = VerticalProfile([profile], fld, sigma_z, max(R.min(), 1e-3 * R.max()), R.max())
    z, v_z = vertical.sample(rng, R)
    lift = fld.lift(R, z) + vertical.lift(R, z)
    v_p = np.sqrt(np.maximum(at(vphi) ** 2 - lift, 0.0)) + noise_p
    # never launch a particle above 95% of the local escape speed
    v_esc = np.sqrt(2 * fld.psi(R))
    speed = np.hypot(np.hypot(v_r, v_p), v_z)
    shrink = np.minimum(1.0, 0.95 * v_esc / np.maximum(speed, 1e-300))
    v_r, v_p, v_z = v_r * shrink, v_p * shrink, v_z * shrink
    c, s = np.cos(th), np.sin(th)
    pos = np.stack([R * c, R * s, z], -1)
    vel = np.stack([v_r * c - v_p * s, v_r * s + v_p * c, v_z], -1)
    return pos, vel


def circular_disk(rng, n, profile, v_of_r, inclination=0.0):
    """Test-particle disk on circular orbits with speed v_of_r(R): in the x-y plane, or inclined to
    it by a Rayleigh distribution of width `inclination` [rad] with random nodes, which makes the
    disk's RMS thickness `inclination` times its radius."""
    R = profile.sample_radii(rng, n)
    th = rng.uniform(0, 2 * math.pi, n)
    v = v_of_r(R)
    if inclination:
        inc, node = rng.rayleigh(inclination, n), rng.uniform(0, 2 * math.pi, n)
        return conic_state(R * v ** 2, R, 0.0, th, 0.0, inc, node)
    pos = planar(np.stack([R * np.cos(th), R * np.sin(th)], -1))
    vel = planar(np.stack([-v * np.sin(th), v * np.cos(th)], -1))
    return pos, vel


def particle_counts(n_total, masses, weights=None):
    """Split n_total particles over components so particle masses are equal (or scaled by
    `weights`, e.g. 2 = particles twice as heavy as the rest)."""
    weights = weights or [1.0] * len(masses)
    share = np.array([m / w for m, w in zip(masses, weights)])
    counts = np.floor(n_total * share / share.sum()).astype(int)
    counts[np.argmax(share)] += n_total - counts.sum()
    return [int(c) for c in counts]


@dataclass
class GalaxyModel:
    disk: Profile | None = None
    bulge: Sphere | None = None
    halo: Sphere | None = None
    Q: float = 1.5
    halo_particle_weight: float = 1.0  # halo particles this many times heavier than the rest
    thickness: float = 0.0  # z0 of the isothermal sheet whose sigma_z the disk has


def galaxy_components(model):
    """(component, id tag, particle weight) of a galaxy's bulge, disk and halo."""
    return [(c, tag, w) for c, tag, w in ((model.bulge, "b", 1.0), (model.disk, "d", 1.0),
            (model.halo, "h", model.halo_particle_weight)) if c is not None]


def make_galaxy(rng, model, n, eps, prefix=""):
    """Equilibrium 3D galaxy in its COM frame, any of its components optional: a disk isothermal
    in z with the dispersion of an isothermal sheet sech^2(z / z0), z0 = `model.thickness`
    (sigma_z^2 = pi G Sigma z0), in vertical equilibrium in its own and the spheroids' pull (so
    thinner where they dominate), and a spherical bulge and halo (isotropic, Eddington's f(E))."""
    comps = galaxy_components(model)
    disk = model.disk
    sigma_z = lambda R: np.sqrt(math.pi * G * disk.surface_density(R) * model.thickness)
    fld = RadialField([disk] if disk else [], eps, spheroids=[c for c in (model.bulge,
            model.halo) if c], sigma_z=sigma_z if disk else None)
    counts = particle_counts(n, [c.mass for c, _, _ in comps], [w for _, _, w in comps])
    parts = []
    for (comp, tag, _), count in zip(comps, counts):
        if comp is disk:
            pos, vel = sample_cold_disk(rng, count, comp, fld, model.Q)
        else:
            pos, vel = sample_spheroid(rng, count, comp, fld)
        parts.append(Bodies.group(prefix + tag, comp.mass / count, pos, vel))
    return Bodies.concat(*parts).in_com_frame(), fld


def pair_rows(pos, mass, eps, targets, virial=False):
    """For every target i: sum_j m_i m_j / sqrt(r_ij^2 + eps^2), or with `virial` the virial
    term sum_j m_i m_j r_ij^2 / (r_ij^2 + eps^2)^1.5 (self excluded)."""
    out = np.zeros(len(targets))
    rows = max(1, 10_000_000 // len(pos))
    for i0 in range(0, len(targets), rows):
        t = targets[i0:i0 + rows]
        r2 = ((pos[t, None, :] - pos[None, :, :]) ** 2).sum(-1)
        s2 = r2 + eps ** 2
        s2[np.arange(len(t)), t] = np.inf
        term = r2 / s2 ** 1.5 if virial else 1 / np.sqrt(s2)
        out[i0:i0 + rows] = mass[t] * (mass[None, :] * term).sum(1)
    return out


def pair_sum(b, eps, virial=False, max_targets=4000, rng=None):
    """-G/2 sum_i pair_rows(i): the potential energy W, or with `virial` sum_i r_i . F_i. Exact
    for small systems; for big ones the rows of the heaviest bodies are summed exactly and the
    rest estimated from a random sample of rows."""
    n = len(b)
    if n <= max_targets:
        return -0.5 * G * pair_rows(b.pos, b.mass, eps, np.arange(n), virial).sum()
    order = np.argsort(b.mass)[::-1]
    heavy, rest = order[:64], order[64:]
    sample = (rng or np.random.default_rng(1)).choice(rest, min(max_targets, len(rest)),
            replace=False)
    total = pair_rows(b.pos, b.mass, eps, heavy, virial).sum()
    total += pair_rows(b.pos, b.mass, eps, sample, virial).sum() * len(rest) / len(sample)
    return -0.5 * G * total


def virial_ratio(b, eps):
    """2T / |sum r.F|, which is 1 in equilibrium. (With softening this is not 2T/|W|: the
    softened force is weaker than the gradient of 1/r, so equilibria have 2T < |W|.)"""
    vcom = b.com()[1]
    T = 0.5 * float((b.mass * ((b.vel - vcom) ** 2).sum(1)).sum())
    return 2 * T / abs(pair_sum(b, eps, virial=True))


# ------------------------------------------------------------------------------------------------
# Scenario definition & registry
# ------------------------------------------------------------------------------------------------
@dataclass
class View:
    """What the initial view shows: a sphere of `radius` [m] around `target` [m] across VIEW_FILL
    of the window's height, from `elevation` [deg] above the x-y plane at the azimuth `azimuth`
    [deg] (from +x towards +y). By default it looks down the z axis, +x right and +y up."""
    radius: float
    target: tuple = (0.0, 0.0, 0.0)
    elevation: float = 90.0
    azimuth: float = -90.0


@dataclass
class Scenario:
    bodies: Bodies
    description: str
    view: View  # what the initial view must show
    show_period: float  # [s] the motion the default speed is tuned for...
    show_seconds: float  # ...should take this many wall seconds
    softening: float = 0.0  # Plummer epsilon [m]
    dt_max: float = math.inf  # accuracy limit [s] besides the bound pairs...
    dt_max_reason: str = "scenario dynamics"  # ...and what sets it
    pairs: list = field(default_factory=list)  # BoundPairs (tight orbits that must hold)
    trails: float = 0.0  # trail fade time [s]
    algorithm: str | None = None  # None: by body count
    theta: float = 0.3  # Barnes-Hut opening angle (cell side / distance), see the module docstring
    tips: list = field(default_factory=list)
    check_time: float = 0.0  # simulated time --verify runs (default: 3 show periods)
    self_gravitating: bool = False  # report the virial ratio
    softening_tolerance: float = 0.05  # max softening / periapsis of the bound pairs
    inclination_tolerance: float = 1.0 * DEG  # max change of the bound pairs' inclinations...
    # ...except these secondaries', whose planes precess about tilted axes without their primaries'
    # oblateness
    precessing: tuple = ()
    check: object = None  # extra --verify check: (initial, final) -> [(passed, message), ...]
    early_check: object = None  # ...and one at early_time [s], e.g. an equilibrium before a bar
    early_time: float = 0.0
    # --verify checks of what realism options do: (options, check), run at the end, or at
    # early_time, when all those options act: (initial, state, time) -> [(passed, message), ...]
    realism_checks: list = field(default_factory=list)
    realism_early_checks: list = field(default_factory=list)
    virial_prefix: str = ""  # ids of the subsystem whose virial ratio is reported
    color_mode: str = "Groups"  # the starting colour mode, one of COLOR_MODES
    # The starting exposure [EV] against the automatic one: below 0 where what fills the view (a
    # belt) would otherwise be as bright as the white point allows
    exposure_ev: float = 0.0
    styles: dict = field(default_factory=dict)  # body id or id group -> style()
    # The radius [m] at which a body with a radius in the Bodies section has the light of one
    # without, (R / R_ref)^2 of it otherwise
    reference_radius: float = R_SUN
    # The Bodies section, the bodies' physical data by id (body_entry()), and the realism options
    # (REALISM_OPTIONS) that its config turns on: none, but where accuracy is the point
    body_data: dict = field(default_factory=dict)
    realism: tuple = ()
    # The realism options that change it measurably (RealismOption), which the hub offers with
    # their costs and effects: every option that can act in it, as the expected speed of its
    # config takes their costs (realism_speed()); and the extra forces' intervals that the hub
    # offers, (interval, effect) by increasing interval, from 1
    realism_options: list = field(default_factory=list)
    realism_intervals: list = field(default_factory=list)
    epoch: str | None = None  # the start (TDB, "YYYY-MM-DDTHH:MM:SS"), for a real date
    end_time: float = math.inf  # [s] the simulated time after which the simulator stops


@dataclass
class RealismOption:
    """A realism option (REALISM_OPTIONS) as the hub offers it in a scenario: a label, its speed
    alone against the default simulation's on the reference machine (bench, its extra forces every
    step; an option that refines another, REALISM_NEEDS, as much more of a step's time as it takes
    with that one), and its effect in the scenario's terms, measured, in a line of the hub
    (EFFECT_MAX characters, as the intervals' effects). `caveat` says why setting it unlike the
    config may not do what the effect says (the bodies were built for the config's options); the
    hub shows it then."""
    option: str
    label: str
    speed: float
    effect: str
    caveat: str = ""
    # Its speed when the extra forces are evaluated every few steps, if it differs: the 1PN terms
    # are evaluated twice then, from the velocities brought forward by a first evaluation
    interval_speed: float | None = None


EFFECT_MAX = 66  # a realism option's or interval's effect, on a line of the hub at 1600x900


def realism_speed(options, acting, interval=1):
    """The speed with the `acting` realism options of `options` (RealismOptions) and the extra
    forces every `interval` steps, against the default simulation's: the options' extra forces add
    their time to a step's (1 / speed - 1 of it each, measured alone), every `interval` steps, and
    the integrator multiplies a step's time by 1 / speed, the extra forces' too every step (they
    kick with each of its leapfrog steps); every few steps, an option takes its `interval_speed`'s
    time. Measured (the Solar System on All Pairs, relativity 0.87 and oblateness 0.46 alone):
    both 0.43, against the ratios' product's 0.40; every 4 steps 0.745 (model 0.738), every 16
    steps 0.919 (0.918) in the app (bench at 44 bodies with oblateness every few steps varies with
    the process's heap layout); relativity between all pairs with both 0.190 (0.189) and with the
    fourth-order integrator too 0.064 (0.063), all pairs with relativity every 4 and 16 steps
    0.436 and 0.756 (0.436, 0.756). The hub's Hub::realism_speed() is the same."""
    steps = math.prod(1 / o.speed for o in options
            if o.option in acting and o.option in INTEGRATOR_OPTIONS)
    extra = sum(1 / (o.speed if interval == 1 or o.interval_speed is None else o.interval_speed)
            - 1 for o in options if o.option in acting and o.option not in INTEGRATOR_OPTIONS)
    return 1 / (steps + extra * (steps if interval == 1 else 1 / interval))


def style(color, brightness=1.0, radius=None, albedo=None):
    """How the simulator draws a group of bodies (Graphics.render.groups): an sRGB "#rrggbb"
    colour and a brightness (0 draws the group as hidden), and for its bodies that the Bodies
    section gives no radius, the `radius` [m] of each (of a sphere of the cross-section it stands
    for: a ring particle's share of its ring's area) and its `albedo`, as body_entry()'s."""
    assert re.fullmatch(r"#[0-9a-fA-F]{6}", color), f"colour {color!r} is not #rrggbb"
    assert GROUP_BRIGHTNESS_RANGE[0] <= brightness <= GROUP_BRIGHTNESS_RANGE[1], brightness
    assert radius is None or radius > 0, radius
    assert albedo is None or 0 <= albedo <= ALBEDO_MAX, albedo
    return {"color": color, "brightness": brightness,
            **({"radius_m": radius} if radius is not None else {}),
            **({"albedo": albedo} if albedo is not None else {})}


SCENARIOS = {}


def scenario(name, group, summary):
    def register(fn):
        SCENARIOS[name] = (group, summary, fn)
        return fn

    return register


def scenario_rng(name, seed):
    return np.random.default_rng([seed, zlib.crc32(name.encode())])


def scaled(n, scale, minimum=1):
    return max(minimum, int(round(n * scale)))


# ------------------------------------------------------------------------------------------------
# Physical data: the Bodies section
# ------------------------------------------------------------------------------------------------
# The ecliptic of J2000 is turned from the ICRF's equator by the obliquity of the IAU 1976 system,
# as JPL Horizons' ecliptic frame is
OBLIQUITY_J2000 = 84381.448 / 3600 * DEG


def icrf_to_ecliptic(ra, dec):
    """The unit vector of an ICRF direction (right ascension and declination [deg]) in the ecliptic
    and equinox of J2000."""
    ra, dec = ra * DEG, dec * DEG
    return ecliptic([math.cos(dec) * math.cos(ra), math.cos(dec) * math.sin(ra), math.sin(dec)])


def ecliptic(v):
    """An ICRF vector in the ecliptic and equinox of J2000."""
    x, y, z = v
    eps = OBLIQUITY_J2000
    return [x, math.cos(eps) * y + math.sin(eps) * z, -math.sin(eps) * y + math.cos(eps) * z]


def days_from_j2000(epoch):
    """The days of TDB from J2000 (2000-01-01T12:00:00 TDB) to `epoch` ("YYYY-MM-DDTHH:MM:SS"),
    each of 86,400 s, as the simulator counts them."""
    j2000 = datetime.fromisoformat(J2000_EPOCH)
    return (datetime.fromisoformat(epoch) - j2000).total_seconds() / DAY


# Zonal harmonics [J2, J3, ...] (unnormalized) and their reference radius [km], which is the
# simulator's radius_m of the body: DE440's Sun (its header: J2SUN at ASUN) and Earth (J2E-J4E at
# RE); Mars from JPL's MRO120F (Konopliv et al. 2020: J_n = -sqrt(2n + 1) C_n0 of its normalized
# C_20-C_40); Jupiter from Juno (Iess et al. 2018) and Saturn from Cassini's Grand Finale (Iess et
# al. 2019), to J6; Uranus (Jacobson 2014) and Neptune (Jacobson 2009)
ZONAL_HARMONICS = {
    "Sun": (696000.0, [2.19613915165298e-7]),
    "Earth": (6378.1366, [1.08262539e-3, -2.53241e-6, -1.619898e-6]),
    "Mars": (3396.0, [1.956608634e-3, 3.1476119e-5, -1.5387645e-5]),
    "Jupiter": (71492.0, [14696.5722e-6, -0.0424e-6, -586.6092e-6, -0.0690e-6, 34.1980e-6]),
    "Saturn": (60330.0, [16290.573e-6, 0.059e-6, -935.314e-6, -0.224e-6, 86.340e-6]),
    "Uranus": (25559.0, [3510.7e-6, 0.0, -34.2e-6]),
    "Neptune": (25225.0, [3408.4e-6, 0.0, -33.4e-6]),
}
# The radii [km] of the Solar System's bodies without zonal harmonics (whose radius is their
# harmonics' reference radius), which the simulator draws them by (their light, and their size on
# screen): mean radii, the IAU WGCCRE's (Archinal et al. 2018) for the planets and moons, Saturn's
# small inner moons from Thomas et al. (2013), New Horizons' for Pluto and Charon (Nimmo et al.
# 2017) and the volume-equivalent radii of Nix and Hydra (Weaver et al. 2016), Dawn's for Ceres and
# Vesta, shape models' for Pallas (Marsset et al. 2020), Hygiea (Vernazza et al. 2020), Eris
# (Sicardy et al. 2011), Haumea (Ortiz et al. 2017) and Makemake (Ortiz et al. 2012), and Halley's
# nucleus, 11 km across (Keller et al. 1986)
RADII = {"Mercury": 2439.4, "Venus": 6051.8, "Pluto": 1188.3, "Moon": 1737.4, "Phobos": 11.08,
        "Deimos": 6.2, "Io": 1821.49, "Europa": 1560.8, "Ganymede": 2631.2, "Callisto": 2410.3,
        "Pan": 14.1, "Daphnis": 3.8, "Atlas": 15.1, "Prometheus": 43.1, "Pandora": 40.7,
        "Epimetheus": 58.2, "Janus": 89.2, "Mimas": 198.2, "Enceladus": 252.1, "Tethys": 531.0,
        "Dione": 561.4, "Rhea": 763.5, "Titan": 2575.0, "Hyperion": 135.0, "Iapetus": 734.3,
        "Miranda": 235.8, "Ariel": 578.9, "Umbriel": 584.7, "Titania": 788.9, "Oberon": 761.4,
        "Proteus": 210.0, "Triton": 1352.6, "Nereid": 170.0, "Charon": 606.0, "Nix": 19.3,
        "Hydra": 20.9, "Ceres": 469.7, "Vesta": 262.7, "Pallas": 256.0, "Hygiea": 217.0,
        "Eris": 1163.0, "Haumea": 798.0, "Makemake": 715.0, "Halley": 5.5}
# Geometric albedos (visual), how bright a body lit at full phase is against a white disc of its
# size, which the renderer's Sunlit light takes (0.3 for a body without one): the planets', the
# Moon's and Pluto's from NASA's planetary fact sheets, the moons' from JPL's satellite physical
# parameters (Saturn's icy moons: Verbiscer et al. 2007; Nix and Hydra: Weaver et al. 2016, New
# Horizons), the asteroids' from JPL's Small-Body Database, Eris' (Sicardy et al. 2011), Haumea's
# (Ortiz et al. 2017) and Makemake's (Ortiz et al. 2012) from their occultations, Halley's nucleus
# from Giotto (Keller et al. 1986)
ALBEDOS = {"Mercury": 0.142, "Venus": 0.689, "Earth": 0.434, "Moon": 0.12, "Mars": 0.170,
        "Jupiter": 0.538, "Saturn": 0.499, "Uranus": 0.488, "Neptune": 0.442, "Pluto": 0.52,
        "Phobos": 0.071, "Deimos": 0.068, "Io": 0.63, "Europa": 0.67, "Ganymede": 0.43,
        "Callisto": 0.20, "Mimas": 0.962, "Enceladus": 1.375, "Tethys": 1.229, "Dione": 0.998,
        "Rhea": 0.949, "Titan": 0.22, "Hyperion": 0.3, "Iapetus": 0.6, "Miranda": 0.32,
        "Ariel": 0.53, "Umbriel": 0.26, "Titania": 0.35, "Oberon": 0.31, "Proteus": 0.096,
        "Triton": 0.719, "Nereid": 0.155, "Charon": 0.372, "Nix": 0.56, "Hydra": 0.83,
        "Ceres": 0.090, "Vesta": 0.423, "Pallas": 0.101, "Hygiea": 0.072, "Eris": 0.96,
        "Haumea": 0.51, "Makemake": 0.82, "Halley": 0.04}
# Mars' tesseral harmonics, the orders m >= 1 of degrees 2 to 6: JPL's MRO120F
# (Konopliv et al. 2020), normalized [C_nm, S_nm] as its table has them, at ZONAL_HARMONICS' radius
# and in the frame of IAU_ROTATION's Mars (Kuchynka et al. 2014), whose pole and prime meridian are
# within 2e-6 rad of MRO120F's own frame. They hold Phobos within 40 km of JPL Horizons a year on,
# not 5,750, and Deimos within 3, not 840 (degree 2 alone: 1,170 and 8 km; 3: 20-130 and 5; 4:
# 44-51 and 4; 8: 34 and 4, from 1976 and 1977): Phobos' orbit, 2.8 radii out, takes the field's
# potential at its start as part of its energy, so the starting phase sets its mean motion. A body
# that keeps one face to its primary (the Moon, Phobos) would need its librations, which a
# uniformly turning frame lacks: a frame 1 degree off Phobos' long axis pulls it along its orbit as
# a tide does, by tens of degrees a year, and the Moon's within 0.01 degree would move it by 12 cm
# a year, three times the tides' 3.8.
MARS_TESSERAL_NORMALIZED = [
        [(3.754637323667e-10, 2.200086090819e-11), (-8.463283575906e-05, 4.893975901192e-05)],
        [(3.805070105539e-06, 2.517710405987e-05), (-1.594738626409e-05, 8.36245154546e-06),
                (3.505644651229e-05, 2.55711275467e-05)],
        [(4.216416368125e-06, 3.763251825902e-06), (-9.531112908306e-07, -8.980789337637e-06),
                (6.456844720034e-06, -1.938065614944e-07),
                (3.081489655654e-07, -1.287306073431e-05)],
        [(4.838408434312e-07, 2.123133197613e-06), (-4.298186752695e-06, -1.165672924743e-06),
                (3.312671008341e-06, 2.714245732475e-07), (-4.64078411481e-06, -3.381516353804e-06),
                (-4.449228353206e-06, 3.780527639702e-06)],
        [(1.802359231883e-06, -1.518503560202e-06), (8.617185162693e-07, 1.469102730489e-06),
                (9.556773136792e-07, 3.329281503068e-07), (1.008776686157e-06, 2.638641760667e-06),
                (1.657904800825e-06, 1.622658125516e-06), (2.762240137296e-06, 8.213249509154e-07)]]


def unnormalized(n, m, coefficient):
    """A normalized spherical harmonic coefficient of degree n and order m >= 1, unnormalized:
    times sqrt(2 (2n + 1) (n - m)! / (n + m)!)."""
    return coefficient * math.sqrt(2 * (2 * n + 1) * math.factorial(n - m) / math.factorial(n + m))


TESSERAL_HARMONICS = {"Mars": [[[unnormalized(n, m, c), unnormalized(n, m, s)]
        for m, (c, s) in enumerate(orders, 1)]
        for n, orders in enumerate(MARS_TESSERAL_NORMALIZED, 2)]}
# The IAU's rotation models (Archinal et al. 2018, its 2015 report, as NAIF's pck00011.tpc has
# them) of the bodies with axes: the north pole's right ascension and declination [deg] at T Julian
# centuries of TDB from J2000, a0 + a1 T and d0 + d1 T, and the prime meridian's angle along the
# equator from its ascending node on the ICRF's, W = w0 + w1 d [deg] at d days, with periodic
# terms (which, amplitude [deg], angle0 [deg], rate [deg per century]), "ra" adding a sine of the
# angle, "dec" a cosine and "pm" a sine. A body that turns backwards round its north pole (Uranus)
# spins about its opposite, by the right-hand rule. Odd harmonics' signs are the gravity models',
# whose north is the spin axis but for Uranus, which has none.
IAU_ROTATION = {
    "Sun": ((286.13, 0.0), (63.87, 0.0), (84.176, 14.1844), ()),
    "Earth": ((0.0, -0.641), (90.0, -0.557), (190.147, 360.9856235), ()),
    "Mars": ((317.269202, -0.10927547), (54.432516, -0.05827105), (176.049863, 350.891982443297),
            (("ra", 0.000068, 198.991226, 19139.4819985), ("ra", 0.000238, 226.292679,
                    38280.8511281), ("ra", 0.000052, 249.663391, 57420.7251593),
            ("ra", 0.000009, 266.183510, 76560.6367950), ("ra", 0.419057, 79.398797, 0.5042615),
            ("dec", 0.000051, 122.433576, 19139.9407476), ("dec", 0.000141, 43.058401,
                    38280.8753272), ("dec", 0.000031, 57.663379, 57420.7517205),
            ("dec", 0.000005, 79.476401, 76560.6495004), ("dec", 1.591274, 166.325722, 0.5042615),
            ("pm", 0.000145, 129.071773, 19140.0328244), ("pm", 0.000157, 36.352167,
                    38281.0473591), ("pm", 0.000040, 56.668646, 57420.9295360),
            ("pm", 0.000001, 67.364003, 76560.2552215), ("pm", 0.000001, 104.792680,
                    95700.4387578), ("pm", 0.584542, 95.391654, 0.5042615))),
    "Jupiter": ((268.056595, -0.006499), (64.495303, 0.002413), (284.95, 870.536),
            (("ra", 0.000117, 99.360714, 4850.4046), ("ra", 0.000938, 175.895369, 1191.9605),
            ("ra", 0.001432, 300.323162, 262.5475), ("ra", 0.000030, 114.012305, 6070.2476),
            ("ra", 0.002150, 49.511251, 64.3), ("dec", 0.000050, 99.360714, 4850.4046),
            ("dec", 0.000404, 175.895369, 1191.9605), ("dec", 0.000617, 300.323162, 262.5475),
            ("dec", -0.000013, 114.012305, 6070.2476), ("dec", 0.000926, 49.511251, 64.3))),
    "Saturn": ((40.589, -0.036), (83.537, -0.004), (38.90, 810.7939024), ()),
    "Uranus": ((257.311, 0.0), (-15.175, 0.0), (203.81, -501.1600928), ()),
    "Neptune": ((299.36, 0.0), (43.46, 0.0), (249.978, 541.1397757),
            (("ra", 0.70, 357.85, 52.316), ("dec", -0.51, 357.85, 52.316),
            ("pm", -0.48, 357.85, 52.316))),
    "Pluto": ((132.993, 0.0), (-6.163, 0.0), (302.695, 56.3625225), ()),
}
# The polar moments of inertia C / (M R^2) at ZONAL_HARMONICS' radii of the bodies whose poles
# precess: the Earth's from IERS's dynamical ellipticity H = (C - A) / C = 3.2737949e-3 (IERS
# Conventions 2010) and DE440's J2, which makes its lunisolar precession 50.4" a year; Mars' 0.3644
# (Konopliv et al. 2011), with which the Sun turns its pole at MRO120F's estimated precession rate
# (7.60" a year)
MOMENTS_OF_INERTIA = {"Earth": 1.08262539e-3 / 3.2737949e-3, "Mars": 0.3644}
# Tides, as a Love number k2 and a time lag [s] (the constant time lag model): the Earth's
# semidiurnal tide's in DE430 (Folkner et al. 2014: k22 = 0.30, 0.00694 days), with which the Moon
# moves out by 3.79 cm a year and its mean motion slows by 25.7" a century squared (lunar laser
# ranging: 3.82 and 25.8); Mars' k2 of MRO120F (0.169) and the lag that makes Phobos' mean motion
# grow by 1.270e-3 deg a year squared (Jacobson 2010), 1.6 degrees along its orbit in 50 years, as
# its tide on Mars brings it down by 1.9 cm a year
TIDES = {"Earth": (0.30, 0.00694 * DAY), "Mars": (0.169, 17.34)}


def rotation(name, epoch):
    """A body's spin axis (by the right-hand rule) and prime meridian, unit vectors in the ecliptic
    of J2000, and its spin rate [rad/s], at `epoch` (TDB, "YYYY-MM-DDTHH:MM:SS"), from
    IAU_ROTATION."""
    (a0, a1), (d0, d1), (w0, w1), terms = IAU_ROTATION[name]
    days = days_from_j2000(epoch)
    t = days / 36525
    ra, dec, w = a0 + a1 * t, d0 + d1 * t, w0 + w1 * days
    for which, amplitude, angle0, rate in terms:
        angle = (angle0 + rate * t) * DEG
        if which == "dec":
            dec += amplitude * math.cos(angle)
        elif which == "ra":
            ra += amplitude * math.sin(angle)
        else:
            w += amplitude * math.sin(angle)
    ra, dec, w = ra * DEG, dec * DEG, (w % 360) * DEG
    pole = np.array([math.cos(dec) * math.cos(ra), math.cos(dec) * math.sin(ra), math.sin(dec)])
    node = np.cross([0.0, 0.0, 1.0], pole)
    node /= np.linalg.norm(node)
    meridian = math.cos(w) * node + math.sin(w) * np.cross(pole, node)
    return ecliptic(math.copysign(1.0, w1) * pole), ecliptic(meridian), abs(w1) * DEG / DAY


def equatorial_mu(mu, entry, r):
    """r v^2 of circular orbits of radius r (an array) in the equatorial plane of a body of mu = G
    m with the zonal harmonics of its Bodies `entry`: mu (1 - sum (n + 1) P_n(0) J_n (R/r)^n),
    whose odd terms vanish. Keplerian circles in the plane are that much too slow: J2 makes them
    epicycles 1.5 J2 (R/r)^2 r wide, ~1000 km for Saturn's rings."""
    q = entry["radius_m"] / np.asarray(r, float)
    return mu * (1 - sum((n + 1) * eval_legendre(n, 0.0) * j * q ** n
            for n, j in enumerate(entry["zonal"], 2)))


def body_entry(name, relativistic=False, pole=None, epoch=J2000_EPOCH):
    """A body's entry of the Bodies section: relativistic or not, its zonal and tesseral harmonics
    with their radius if ZONAL_HARMONICS and TESSERAL_HARMONICS have them, else its radius from
    RADII if it has one, its albedo (ALBEDOS), its moment of inertia and its tides
    (MOMENTS_OF_INERTIA, TIDES), and its spin axis (`pole`, else IAU_ROTATION's at `epoch`), which
    the harmonics turn about and the inspector measures satellites' inclinations from, with the
    spin rate that its moment of inertia and its tides need and the prime meridian that its
    tesseral harmonics' frame starts from."""
    entry = {"relativistic": True} if relativistic else {}
    if name in ZONAL_HARMONICS:
        radius, zonal = ZONAL_HARMONICS[name]
        entry.update(radius_m=radius * KM, zonal=zonal)
    elif name in RADII:
        entry["radius_m"] = RADII[name] * KM
    if name in TESSERAL_HARMONICS:
        entry["tesseral"] = TESSERAL_HARMONICS[name]
    if name in ALBEDOS:
        entry["albedo"] = ALBEDOS[name]
    if pole is not None:
        entry["pole"] = list(pole)
    elif name in IAU_ROTATION:
        axis, meridian, spin_rate = rotation(name, epoch)
        entry["pole"] = axis
        if name in TESSERAL_HARMONICS:
            entry["prime_meridian"] = meridian
        if name in TESSERAL_HARMONICS or name in MOMENTS_OF_INERTIA or name in TIDES:
            entry["spin_rate_rad_s"] = spin_rate
        if name in MOMENTS_OF_INERTIA:
            entry["moment_of_inertia"] = MOMENTS_OF_INERTIA[name]
        if name in TIDES:
            entry["love_number"], entry["time_lag_s"] = TIDES[name]
    return entry


def view_box(half_width, half_height):
    """A View from above of a box in the x-y plane: the radius across the window's height that
    also spans its half width across the window's width."""
    return View(max(half_height, half_width * RESOLUTION[1] / RESOLUTION[0]))


def direct_accelerations(pos, mass, eps):
    """Plummer-softened accelerations by direct summation (what All Pairs computes)."""
    acc = np.zeros(pos.shape)
    rows = max(1, 4_000_000 // len(pos))
    for i0 in range(0, len(pos), rows):
        t = np.arange(i0, min(i0 + rows, len(pos)))
        d = pos[None, :, :] - pos[t, None, :]
        r2 = (d ** 2).sum(-1) + eps ** 2
        r2[np.arange(len(t)), t] = np.inf
        acc[i0:i0 + rows] = G * (d * (mass[None, :] / r2 ** 1.5)[..., None]).sum(1)
    return acc


# ------------------------------------------------------------------------------------------------
# Scenarios: three-body orbits and planetary systems (mostly All Pairs, no softening)
# ------------------------------------------------------------------------------------------------
def normalized_three_body(pos, vel, period, r_min, half_size, description, show_seconds, tips,
        periods_checked=5):
    """Three equal suns from a G = m = 1 periodic solution, scaled to 1 solar mass and 1 AU
    (the time unit is then 58 days). --verify checks they are back where they started after
    `periods_checked` periods."""
    t_unit = math.sqrt(AU ** 3 / (G * M_SUN))
    bodies = Bodies.group("star-", M_SUN, planar(pos) * AU,
            planar(vel) * AU / t_unit).in_com_frame()
    T = period * t_unit

    def periodic_check(init, final):
        dev = float(np.abs(final.pos - init.pos).max()) / AU
        return [(dev < 0.05, f"back on the periodic orbit after {periods_checked} periods "
                f"(largest deviation {dev:.1e} AU)")]

    return Scenario(bodies, description, view=view_box(half_size[0] * AU, half_size[1] * AU),
            show_period=T, show_seconds=show_seconds,
            dt_max=PERIAPSIS_STEP_FRACTION * periapsis_time_scale(2 * G * M_SUN, r_min * AU),
            trails=show_seconds, tips=list(tips), check_time=periods_checked * T,
            check=periodic_check, styles={"star-0": style("#ff9a6a"), "star-1": style("#7fb2ff"),
                    "star-2": style("#ffe08a")})


@scenario("three-body-figure-eight", "three-body",
        "Three suns chasing each other on a figure-eight")
def three_body_figure_eight(rng, scale):
    x1 = np.array([0.97000436, -0.24308753])  # Chenciner & Montgomery (2000), linearly stable
    v3 = np.array([-0.93240737, -0.86473146])
    return normalized_three_body([x1, -x1, [0, 0]], [-v3 / 2, -v3 / 2, v3], 6.32591398, 0.69,
            (1.15, 0.45), "The Chenciner-Montgomery figure-eight: three equal suns share one "
            "orbit. It is linearly stable, so it keeps going indefinitely.", 8,
            ["The trails draw the orbit; Ctrl+Right makes them longer."])


# Periodic orbits of Suvakov & Dmitrasinovic (2013): x1 = (-1, 0), x2 = (1, 0), x3 = (0, 0),
# v1 = v2 = (p1, p2), v3 = -2 (p1, p2), G = m = 1. The published 6-digit values were refined by
# shooting (least squares on the return error) until each orbit closes to < 1e-10.
# name: (p1, p2, period, closest approach, half width, half height, wall seconds per period)
SUVAKOV_ORBITS = {
    "butterfly": (0.306893420461733, 0.125506567015994, 6.234674838707566, 0.01104, 1.042,
            0.175, 8),
    "moth": (0.464445172818034, 0.396060014652821, 14.894305175038079, 0.07947, 1.115, 1.137,
            12),
    "yin-yang": (0.513938537460686, 0.304735919346756, 17.328834018610277, 0.01328, 1.275,
            1.064, 14),
    "dragonfly": (0.080584225542783, 0.588836089778272, 21.272337394551737, 0.00734, 1.032,
            0.897, 15),
    "bumblebee": (0.184278499156632, 0.587188172192724, 63.534353340392002, 0.01191, 1.048,
            1.159, 30),
}


def suvakov_scenario(name):
    p1, p2, T, r_min, hx, hy, seconds = SUVAKOV_ORBITS[name]

    def make(rng, scale):
        return normalized_three_body([[-1, 0], [1, 0], [0, 0]], [[p1, p2], [p1, p2], [-2 * p1,
                -2 * p2]], T, r_min, (1.1 * hx, max(0.4, 1.1 * hy)), f"The '{name}' periodic "
                "three-body orbit found by Suvakov & Dmitrasinovic (2013): three equal suns "
                "trace one repeating pattern. Like most such orbits it is unstable, so after "
                "some periods the pattern drifts and the system falls into chaos.", seconds,
                ["The trails draw the orbit; Ctrl+Right makes them longer.",
                "Slower timesteps (Left arrow) keep it on the periodic orbit for longer."])

    return make


for _name in SUVAKOV_ORBITS:
    scenario(f"three-body-{_name}", "three-body",
            f"Three suns on the unstable '{_name}' periodic orbit")(suvakov_scenario(_name))


@scenario("maxwell-ring-stable", "systems",
        "36 moonlets on one circular orbit, light enough to be stable (Maxwell 1859)")
def maxwell_ring_stable(rng, scale):
    return maxwell_ring(rng, unstable=False)


@scenario("maxwell-ring-unstable", "systems",
        "The same ring with heavier moonlets: Maxwell's instability breaks it into clumps")
def maxwell_ring_unstable(rng, scale):
    return maxwell_ring(rng, unstable=True)


def maxwell_ring(rng, unstable):
    """Maxwell showed (Adams Prize, 1859) that a ring of n equal satellites around a planet is
    stable only while m/M < 2.298/n^3, which is why Saturn's rings must be made of many small
    particles. The ring is set up in exact (softened) equilibrium and nudged by 1e-6 of r."""
    planet = mass_from_gm(PLANET_GM["Saturn"])
    n, r = 36, 1.0e8
    m = 2.298 * planet / n ** 3 * (12.0 if unstable else 0.25)
    eps = 1e-3 * r
    ang = 2 * math.pi * np.arange(n) / n
    pos = planar(np.concatenate([[[0.0, 0.0]], r * np.stack([np.cos(ang), np.sin(ang)], -1)]))
    mass = np.concatenate([[planet], np.full(n, m)])
    a_in = -(direct_accelerations(pos, mass, eps)[1:] * pos[1:]).sum(1) / r
    v = np.sqrt(r * a_in)
    tangent = np.stack([-np.sin(ang), np.cos(ang)], -1)
    vel = planar(np.concatenate([[[0.0, 0.0]], v[:, None] * tangent]))
    pos[1:] *= 1 + 1e-6 * rng.standard_normal(n)[:, None]
    bodies = Bodies.concat(Bodies.single("Saturn", planet),
            Bodies.group("moonlet-", m, pos[1:], vel[1:])).in_com_frame()
    P = 2 * math.pi * r / v.mean()
    ratio = m / (2.298 * planet / n ** 3)
    pairs = [] if unstable else [BoundPair("Saturn", f"moonlet-{k}", r, 0.0, G * (planet + m))
            for k in range(0, n, 9)]
    what = ("They break up after a few orbits, bunching into clumps that scatter each other."
            if unstable else "They stay a ring indefinitely.")

    def ring_check(init, final):
        rel = final.pos[1:] - final.pos[final.index("Saturn")]
        spread = float(np.std(np.linalg.norm(rel, axis=1)) / r)
        if unstable:
            return [(spread > 0.02, f"the ring broke up (radial spread {spread:.1%} of r)")]
        return [(spread < 1e-3, f"the ring stayed circular (radial spread {spread:.1e} of r)")]
    return Scenario(bodies, f"{n} moonlets of {ratio:g}x Maxwell's critical mass "
            f"(2.298 M/n^3) share a circular orbit around Saturn. {what}", View(1.4 * r),
            show_period=P, show_seconds=6,
            dt_max=PERIAPSIS_STEP_FRACTION * periapsis_time_scale(2 * G * m, eps),
            softening=eps, pairs=pairs, trails=1.5, check_time=(30 if unstable else 10) * P,
            check=ring_check, styles={"moonlet": style("#e8dcc0"), "Saturn": style("#ead39a")},
            # A moonlet is a body of 400 km, which shows Saturn's disc at 0.7 of its colour beside
            # them (as bodies of the Sun's radius, the default, they left it black)
            reference_radius=400 * KM,
            body_data={"Saturn": {"radius_m": ZONAL_HARMONICS["Saturn"][0] * KM}},
            tips=["The instability needs a few orbits to grow." if unstable else
                    "Compare with maxwell-ring-unstable."])


@scenario("trappist-1", "systems",
        "Seven Earth-sized planets in a resonant chain around a red dwarf")
def trappist_1(rng, scale):
    star = 0.0898 * M_SUN
    # name, period [d], mass [M_earth], e, inclination to the sky [deg], radius [R_earth]   (Agol
    # et al. 2021; e from Grimm et al. 2018)
    planets = [("b", 1.510826, 1.374, 0.006, 89.728, 1.116),
            ("c", 2.421937, 1.308, 0.007, 89.778, 1.097),
            ("d", 4.049219, 0.388, 0.008, 89.896, 0.788),
            ("e", 6.101013, 0.692, 0.005, 89.793, 0.920),
            ("f", 9.207540, 1.039, 0.010, 89.740, 1.045),
            ("g", 12.352446, 1.321, 0.002, 89.742, 1.129),
            ("h", 18.772866, 0.326, 0.006, 89.805, 0.755)]
    # The x-y plane is the planets' mean plane and the x axis their line of nodes on the sky, which
    # transits don't measure: the nodes are aligned and the planets transit the same side of the
    # star, as Agol et al. argue, so the orbits are within 0.17 degrees of each other.
    mean_inclination = sum(planet[4] for planet in planets) / len(planets)
    # Mean longitudes satisfying the measured three-body Laplace angles (Luger et al. 2017)
    lam = trappist_longitudes(rng)
    sats = []
    for (p, period, m_e, e, inclination, _), l in zip(planets, lam):
        m = m_e * M_EARTH
        a = (G * (star + m) * (period * DAY) ** 2 / (4 * math.pi ** 2)) ** (1 / 3)
        varpi = rng.uniform(0, 2 * math.pi)
        sats.append(Orbiter(f"TRAPPIST-1{p}", m, a, e, varpi, l - varpi,
                (inclination - mean_inclination) * DEG))
    bodies, pairs = build_system("TRAPPIST-1", star, sats)
    a_h = sats[-1].a
    return Scenario(bodies, "TRAPPIST-1: seven roughly Earth-mass planets packed inside 0.07 AU, "
            "locked in a chain of near-resonances (8:5, 5:3, 3:2, 3:2, 4:3, 3:2), their orbits "
            "within 0.17 degrees of each other, as their transits show.",
            View(1.15 * a_h), show_period=planets[-1][1] * DAY, show_seconds=12,
            pairs=pairs, trails=12, check_time=2000 * planets[-1][1] * DAY,
            tips=["The whole system would fit well inside Mercury's orbit."],
            styles={"TRAPPIST-1": style("#ff9a6a")},  # the red dwarf
            reference_radius=SOLAR_SYSTEM_REFERENCE_RADIUS,
            # The star's radius 0.1192 of the Sun's (Agol et al. 2021)
            body_data={"TRAPPIST-1": {"radius_m": 0.1192 * R_SUN}} | {f"TRAPPIST-1{p}": {
                    "radius_m": radius * R_EARTH} for p, *_, radius in planets})


def trappist_longitudes(rng):
    """Mean longitudes that satisfy the three-body Laplace angles phi_i = p L_i - (p + q) L_i+1
    + q L_i+2 measured by Luger et al. (2017): 176, 41, 174, 319, 177 degrees."""
    lam = [rng.uniform(0, 2 * math.pi), rng.uniform(0, 2 * math.pi)]
    for (p, q), phi in zip([(2, 3), (1, 2), (2, 3), (1, 2), (1, 2)], [176, 41, 174, 319, 177]):
        # phi = p*L0 - (p+q)*L1 + q*L2  ->  L2 = (phi - p*L0 + (p+q)*L1) / q
        lam.append((phi * DEG - p * lam[-2] + (p + q) * lam[-1]) / q)
    return lam


# GM [km^3/s^2] of the bodies alone (JPL DE440 / satellite ephemerides)
PLANET_GM = {"Mercury": 22031.868551, "Venus": 324858.592, "Earth": 398600.435507,
        "Mars": 42828.375816, "Jupiter": 126686531.9, "Saturn": 37931206.234,
        "Uranus": 5793951.256, "Neptune": 6835099.97, "Pluto": 869.326}
# Major moons: name, GM [km^3/s^2]
MOONS = {
    "Earth": [("Moon", 4902.800118)],
    "Mars": [("Phobos", 7.087e-4), ("Deimos", 9.615e-5)],
    "Jupiter": [("Io", 5959.916), ("Europa", 3202.739), ("Ganymede", 9887.834),
            ("Callisto", 7179.289)],
    "Saturn": [("Mimas", 2.5026), ("Enceladus", 7.2027), ("Tethys", 41.2067), ("Dione", 73.1146),
            ("Rhea", 153.9426), ("Titan", 8978.1382), ("Hyperion", 0.3727), ("Iapetus", 120.5038)],
    "Uranus": [("Miranda", 4.3), ("Ariel", 83.5), ("Umbriel", 85.1), ("Titania", 226.9),
            ("Oberon", 205.3)],
    "Neptune": [("Proteus", 2.9), ("Triton", 1428.5), ("Nereid", 2.06)],
    "Pluto": [("Charon", 106.1), ("Nix", 0.003), ("Hydra", 0.003)],
}
# Smaller bodies around the Sun: name, GM [km^3/s^2]
MINOR_BODIES = [("Ceres", 62.6284), ("Vesta", 17.288), ("Pallas", 13.665), ("Hygiea", 5.78),
        ("Eris", 1108.0), ("Haumea", 267.0), ("Makemake", 207.0), ("Halley", 1.5e-5)]
# Barycentric states at J2000 (2000-01-01 12:00 TDB) from JPL Horizons, as it gives them: x, y, z
# [km] and vx, vy, vz [km/s], geometric, in the ecliptic and equinox of J2000. The Sun, Mercury,
# Venus, the Earth and the Moon come from DE441, the other planets and their moons from the
# satellite ephemerides (mar099, jup365, sat441l, ura184, nep098, plu060), the smaller bodies from
# JPL's small-body solutions.
HORIZONS_J2000 = {
    "Sun": (-1.067706805380953e+06, -4.182752718194473e+05, 3.086181725476820e+04,
            9.312571926520472e-03, -1.282475570794162e-02, -1.633507186350417e-04),
    "Mercury": (-2.052943316123468e+07, -6.733155053534345e+07, -3.648992526494771e+06,
            3.700430442920571e+01, -1.117724068132644e+01, -4.307791469376854e+00),
    "Venus": (-1.085242008575715e+08, -5.303290247691983e+06, 6.166496116973171e+06,
            1.391218601189967e+00, -3.515311993215464e+01, -5.602056890007159e-01),
    "Earth": (-2.756674048281145e+07, 1.442790215207299e+08, 3.025066782881320e+04,
            -2.978494749851088e+01, -5.482119695478543e+00, 1.843295986780902e-05),
    "Moon": (-2.785834886699916e+07, 1.440040417790567e+08, 6.652186445580423e+04,
            -2.914141610952193e+01, -6.213103678165645e+00, -1.148803177931867e-02),
    "Mars": (2.069804338364610e+08, -2.425327899844669e+06, -5.125427142013255e+06,
            1.171984975692608e+00, 2.628323978975472e+01, 5.221336722766505e-01),
    "Phobos": (2.069784448585325e+08, -2.434615423505503e+06, -5.124868980585227e+06,
            3.015167323354003e+00, 2.583872363434280e+01, -3.950596977855660e-01),
    "Deimos": (2.069908002767496e+08, -2.445323238916890e+06, -5.131957686006251e+06,
            2.212841442567695e+00, 2.698601012611341e+01, 2.246876228549333e-02),
    "Vesta": (-2.035604580925851e+08, -2.507159566781117e+08, 3.217971520809936e+07,
            1.667424583221878e+01, -1.283034252124403e+01, -1.637610525239374e+00),
    "Ceres": (-3.570100653078774e+08, 1.185847423181716e+08, 6.929550944938743e+07,
            -6.196623976346605e+00, -1.834193785984699e+01, 5.778897808380012e-01),
    "Pallas": (-1.269002268927843e+08, 2.469776216933174e+08, -1.606207199720683e+08,
            -2.031372264343589e+01, -7.149845766119767e+00, 6.609604435606539e+00),
    "Hygiea": (-3.562223996255096e+08, -2.193653460776610e+08, -2.662278064219667e+07,
            1.058803870658594e+01, -1.550819114673494e+01, 4.444283400610365e-01),
    "Jupiter": (5.974999178516835e+08, 4.391864046763535e+08, -1.519599985573271e+07,
            -7.900547720245487e+00, 1.114339277065934e+01, 1.307023308637314e-01),
    "Io": (5.978996320880131e+08, 4.393156713273001e+08, -1.518533659965944e+07,
            -1.329762943603226e+01, 2.767781485428385e+01, 6.361369510124106e-01),
    "Europa": (5.969386733779361e+08, 4.388303916177421e+08, -1.521395395337191e+07,
            -4.382528730111295e-01, -5.451079209270276e-01, -8.658590387681658e-02),
    "Ganymede": (5.966785727568232e+08, 4.385010158520235e+08, -1.523055759308106e+07,
            -9.129106216001031e-01, 2.805854102115390e+00, -9.964373840808893e-02),
    "Callisto": (5.978249975823166e+08, 4.410386647100552e+08, -1.513124508933461e+07,
            -1.597351999396830e+01, 1.262412188567395e+01, 7.226664683881800e-02),
    "Saturn": (9.573176521103407e+08, 9.824380076875086e+08, -5.518211788150036e+07,
            -7.421900386838120e+00, 6.723930997200832e+00, 1.775749426205731e-01),
    "Mimas": (9.574586400575420e+08, 9.823303647529302e+08, -5.513771924556029e+07,
            1.932475383719731e+00, 1.636549760012019e+01, -5.347198248001980e+00),
    "Enceladus": (9.574793622076818e+08, 9.822786828743815e+08, -5.511433130811954e+07,
            1.797308777381544e+00, 1.405222536401095e+01, -4.556888049911015e+00),
    "Tethys": (9.575346858718075e+08, 9.822515666010807e+08, -5.511152688364375e+07,
            1.788843969187832e-01, 1.389994346958447e+01, -4.246018352589184e+00),
    "Dione": (9.575462007439398e+08, 9.821641921401753e+08, -5.506097613717985e+07,
            5.099135006162827e-01, 1.183724554115513e+01, -3.272163261345546e+00),
    "Rhea": (9.567928897326206e+08, 9.824365232041805e+08, -5.512747680152470e+07,
            -6.990121492420046e+00, -7.822806889054050e-01, 4.090756412975376e+00),
    "Titan": (9.563708491718918e+08, 9.832048757192092e+08, -5.548507786917704e+07,
            -1.098324390619495e+01, 3.244904659561764e+00, 2.322752827158846e+00),
    "Hyperion": (9.574887013973211e+08, 9.837123185806723e+08, -5.584150369995648e+07,
            -1.243946986033790e+01, 8.051447472824137e+00, 3.213359361734192e-02),
    "Iapetus": (9.544638788715684e+08, 9.804180793689809e+08, -5.413136096837211e+07,
            -5.501123064904944e+00, 4.194523605963446e+00, 3.905260557993433e-01),
    "Halley": (-2.601975309002679e+09, 2.539630317147503e+09, -1.133619799760787e+09,
            -2.081535953084302e+00, 3.781248054610444e+00, -1.197014496231413e+00),
    "Uranus": (2.157907112723417e+09, -2.055043811740037e+09, -3.559463949961483e+07,
            4.646584677611653e+00, 4.614773473441427e+00, -4.308521888870875e-02),
    "Miranda": (2.157802783191183e+09, -2.055039214042665e+09, -3.567169200946307e+07,
            7.701598597639188e-01, 5.835485356307716e+00, 5.263428426550046e+00),
    "Ariel": (2.158082790658941e+09, -2.055090515557974e+09, -3.565391294787478e+07,
            2.818792393479228e+00, 4.296489550796622e+00, -5.221930778631120e+00),
    "Umbriel": (2.158007123047136e+09, -2.055098837026488e+09, -3.583489456751120e+07,
            4.293174044332977e-01, 5.279151266564238e+00, -1.929211558067879e+00),
    "Titania": (2.157844005721660e+09, -2.055090252834458e+09, -3.602354596450913e+07,
            1.121231511584747e+00, 5.447718453981893e+00, 3.765691211005295e-01),
    "Oberon": (2.157346542763512e+09, -2.054939774843424e+09, -3.571910366672921e+07,
            4.071335626358008e+00, 5.171015311004836e+00, 3.004565614431359e+00),
    "Neptune": (2.513978816984908e+09, -3.739132842893970e+09, 1.906307876980734e+07,
            4.474587918382480e+00, 3.063155143018190e+00, -1.664119952893173e-01),
    "Proteus": (2.514024868778490e+09, -3.739226854058496e+09, 1.900936406831145e+07,
            1.092253868954319e+01, 6.934375331453332e+00, -1.405677690943591e+00),
    "Triton": (2.513773120510440e+09, -3.739008781370148e+09, 1.932407954379749e+07,
            7.465025800860910e+00, 6.152588553367488e+00, 7.216234115668558e-01),
    "Nereid": (2.514872581547115e+09, -3.729815065406111e+09, 1.974266553893638e+07,
            4.028790953581838e+00, 2.934953120867395e+00, -2.006468525545914e-01),
    "Pluto": (-1.478398629112175e+09, -4.182993142808315e+09, 8.752463426122555e+08,
            5.269162848777873e+00, -2.669241590379465e+00, -1.250746334721010e+00),
    "Charon": (-1.478405466833227e+09, -4.183007623407843e+09, 8.752350440563201e+08,
            5.124836700905305e+00, -2.726180395165470e+00, -1.090460026696852e+00),
    "Nix": (-1.478401820749566e+09, -4.182970965451414e+09, 8.752874529383302e+08,
            5.357974519521176e+00, -2.588846571159435e+00, -1.276793714083390e+00),
    "Hydra": (-1.478367218759039e+09, -4.182994103040323e+09, 8.751893357272640e+08,
            5.186864200005295e+00, -2.772539468945078e+00, -1.272168785672603e+00),
    "Haumea": (-6.881037003544247e+09, -7.664315221377339e+08, 3.348873030982962e+09,
            8.351326925090388e-01, -3.583995304849442e+00, 6.370313659709166e-01),
    "Makemake": (-6.520315272802880e+09, 1.716717655705926e+09, 3.727742863449289e+09,
            -1.217917684042170e+00, -3.661265819867451e+00, 2.918646715216384e-01),
    "Eris": (1.322238802964190e+10, 4.601996926502666e+09, -3.903634360560541e+09,
            -3.431727170095862e-01, 1.676367939781095e+00, 1.504372209920839e+00),
}
# The planet systems' barycentres (DE441) at J2000, likewise
BARYCENTRES_J2000 = {
    "Earth": (-2.757028369509406e+07, 1.442756803561715e+08, 3.069138406456262e+04,
            -2.977712821605761e+01, -5.491001578052183e+00, -1.213773110433358e-04),
    "Mars": (2.069804338364514e+08, -2.425327900043258e+06, -5.125427142018680e+06,
            1.171985008531777e+00, 2.628323978397636e+01, 5.221336559764609e-01),
    "Jupiter": (5.974998767925479e+08, 4.391864532202049e+08, -1.519599883576381e+07,
            -7.900525116640771e+00, 1.114330834163639e+01, 1.306993263541205e-01),
    "Saturn": (9.573174174143425e+08, 9.824381819394076e+08, -5.518218567454088e+07,
            -7.422709426014511e+00, 6.723088956951871e+00, 1.780864069576586e-01),
    "Uranus": (2.157907312953845e+09, -2.055043522509252e+09, -3.559462760241723e+07,
            4.646336807878125e+00, 4.614832825625936e+00, -4.305510952280978e-02),
    "Neptune": (2.513978721723721e+09, -3.739132788548089e+09, 1.906313375764561e+07,
            4.475214621751308e+00, 3.063802317434378e+00, -1.662267093013879e-01),
    "Pluto": (-1.478399372814445e+09, -4.182994717884240e+09, 8.752451135691508e+08,
            5.253463931238531e+00, -2.675435128625950e+00, -1.233311499541177e+00),
}
# Likewise at 1976-10-23 00:00 TDB, as JPL Horizons gave them on 2026-10-23: solar-system-1976's
# start
HORIZONS_1976 = {
    "Sun": (-8.065853652503953e+03, -5.785993068429391e+05, -1.770832760498160e+01,
            1.202909392649405e-02, -5.889628323342263e-03, -3.055813488735716e-04),
    "Mercury": (-5.548035521355737e+07, 7.320466479470065e+06, 5.739907853344088e+06,
            -1.696914882200471e+01, -4.612968039072781e+01, -2.207105020881581e+00),
    "Venus": (3.962781578984244e+07, -1.019363856111140e+08, -3.667236738702774e+06,
            3.239234124630163e+01, 1.262916713091049e+01, -1.698064100361519e+00),
    "Earth": (1.288299144750659e+08, 7.391888746243021e+07, 4.378152937129140e+03,
            -1.539155193302211e+01, 2.568311454702419e+01, -2.582471128107500e-04),
    "Moon": (1.285113630307126e+08, 7.375678088183407e+07, 3.887089857719839e+02,
            -1.488405959908008e+01, 2.471088670986125e+01, 1.008432761082840e-01),
    "Mars": (-1.610836740418372e+08, -1.692808078976814e+08, 4.346481354236230e+05,
            1.845399614876482e+01, -1.467000461281932e+01, -7.616209555992057e-01),
    "Phobos": (-1.610759945485879e+08, -1.692841086761070e+08, 4.307238353085816e+05,
            1.921066649927357e+01, -1.264764882168756e+01, -9.778168587661371e-01),
    "Deimos": (-1.610785960623702e+08, -1.692579402569515e+08, 4.334725849429816e+05,
            1.725395229294386e+01, -1.437583022240610e+01, -2.141188584446860e-01),
    "Vesta": (-6.812439486068684e+06, 3.825244632792255e+08, -1.089700035744341e+07,
            -1.763952462349183e+01, -7.389971565081470e-01, 2.166507393596995e+00),
    "Ceres": (-3.115690663281488e+08, 2.118748324397324e+08, 6.391749122124888e+07,
            -1.047660650683898e+01, -1.616618524834892e+01, 1.452933776757642e+00),
    "Pallas": (-5.205985123678280e+07, 2.645003168240879e+08, -1.788920962146027e+08,
            -2.162877952909139e+01, -3.625844851666930e+00, 4.214219304356515e+00),
    "Hygiea": (-3.669124770112299e+08, 2.980319264723952e+08, -1.905248986765838e+07,
            -8.874302003107198e+00, -1.408156315579511e+01, -8.065329607908014e-01),
    "Jupiter": (4.391938245803013e+08, 6.058016590736496e+08, -1.233237915279528e+07,
            -1.073341696299704e+01, 8.276658364774082e+00, 2.063381569621323e-01),
    "Io": (4.394945525754904e+08, 6.060990649891733e+08, -1.231715093401548e+07,
            -2.291531736903774e+01, 2.052533298111884e+01, 4.672324920087974e-01),
    "Europa": (4.388660583761647e+08, 6.063889674349593e+08, -1.231425319974449e+07,
            -2.276130973556311e+01, 1.710707234973744e+00, -9.024142008582992e-02),
    "Ganymede": (4.387390452789270e+08, 6.048350016859505e+08, -1.236997914224547e+07,
            -8.789030031130665e-01, 3.631649521911063e+00, 1.614495173731216e-01),
    "Callisto": (4.382681967855306e+08, 6.041616416881750e+08, -1.239955369113022e+07,
            -3.564809837049261e+00, 4.302279776719273e+00, 1.608086856358892e-01),
    "Saturn": (-8.768394048460366e+08, 1.043865493753934e+09, 1.658581734899449e+07,
            -7.916670238684164e+00, -6.238684912536350e+00, 4.239660778819843e-01),
    "Mimas": (-8.767378764798760e+08, 1.043721708921014e+09, 1.665205329543066e+07,
            3.766958034552397e+00, 3.366676897922161e-02, -4.434233320467021e+00),
    "Enceladus": (-8.766033868297129e+08, 1.043866817596410e+09, 1.656226242966503e+07,
            -8.520365823325079e+00, 5.003049043711912e+00, -5.406392470757077e+00),
    "Tethys": (-8.765805375108715e+08, 1.043733715445691e+09, 1.663556640848219e+07,
            -2.543464056066570e+00, 2.439542281954696e+00, -4.540252384226005e+00),
    "Dione": (-8.764846571372741e+08, 1.043742745932390e+09, 1.661552717752647e+07,
            -4.661460408879641e+00, 2.052379406213277e+00, -4.232631381548671e+00),
    "Rhea": (-8.773541369679134e+08, 1.043980405547815e+09, 1.657593603883278e+07,
            -9.621058296755193e+00, -1.355068835233978e+01, 4.360884009732388e+00),
    "Titan": (-8.762899174771261e+08, 1.044817730055558e+09, 1.604021808045936e+07,
            -1.278126279149439e+01, -3.705840196856501e+00, -4.104460509642949e-01),
    "Hyperion": (-8.755233404201499e+08, 1.044148159238542e+09, 1.629639750884175e+07,
            -9.741552203593846e+00, -1.616641686990856e+00, -1.754902320849024e+00),
    "Iapetus": (-8.752698066170130e+08, 1.040742506960184e+09, 1.703041856561244e+07,
            -5.073072298216823e+00, -4.841332697372367e+00, -4.915367900019594e-01),
    "Halley": (-1.166057473687086e+09, 2.746793206516607e+09, -7.749802097372472e+08,
            3.590696137108143e+00, -4.551694368138468e+00, 1.740238290397984e+00),
    "Uranus": (-2.194626288338439e+09, -1.697442351697946e+09, 2.217361601985645e+07,
            4.116093192839837e+00, -5.705091626817894e+00, -7.470058073080077e-02),
    "Miranda": (-2.194632080335083e+09, -1.697432223039433e+09, 2.230288048369753e+07,
            1.058859192510425e+01, -7.320412893196537e+00, 3.343730513903695e-01),
    "Ariel": (-2.194627032471806e+09, -1.697468405811328e+09, 2.198485899238265e+07,
            -1.278184416700667e+00, -4.540323264529044e+00, -2.104776135738557e-01),
    "Umbriel": (-2.194603428205227e+09, -1.697483589007221e+09, 2.191291886764503e+07,
            -4.446826695809243e-01, -4.774584337347828e+00, -6.151504319256047e-01),
    "Titania": (-2.194780872529156e+09, -1.697466016935308e+09, 2.176644554512441e+07,
            7.931362697731537e-01, -4.806785324628982e+00, 1.127160749596286e+00),
    "Oberon": (-2.194844700508832e+09, -1.697471007450964e+09, 2.163270162896204e+07,
            1.271329026458837e+00, -4.932469492780074e+00, 1.030602430177720e+00),
    "Neptune": (-1.267234130947587e+09, -4.349856469147696e+09, 1.187629574570343e+08,
            5.184502352159518e+00, -1.489815027974876e+00, -8.918331931260970e-02),
    "Proteus": (-1.267342148388735e+09, -4.349850930031654e+09, 1.188091805730124e+08,
            3.898510339996490e+00, -8.696174856082740e+00, -2.222345180228892e+00),
    "Triton": (-1.267341947065768e+09, -4.350127446301387e+09, 1.185609157613423e+08,
            1.333053094217180e+00, -1.526725328878048e+00, 2.016330567289079e+00),
    "Nereid": (-1.263379209546545e+09, -4.348435496489175e+09, 1.190728204941866e+08,
            5.837439594936871e+00, -2.107703173946077e-01, 3.451001903835874e-02),
    "Pluto": (-4.276662766713519e+09, -9.133114617286869e+08, 1.334741085902822e+09,
            1.924128456052778e+00, -5.636963573203823e+00, 5.616166157816371e-02),
    "Charon": (-4.276655464581173e+09, -9.133146850095863e+08, 1.334723189432521e+09,
            1.782787002572422e+00, -5.807465569969564e+00, 2.916070122334702e-02),
    "Nix": (-4.276628756568175e+09, -9.132761682965413e+08, 1.334738344925519e+09,
            1.947559291848517e+00, -5.695441187417313e+00, -7.840287327002038e-02),
    "Hydra": (-4.276700352623090e+09, -9.133619418749362e+08, 1.334725975539237e+09,
            1.855445266942567e+00, -5.643296393860289e+00, 1.642898057418805e-01),
    "Haumea": (-6.946793350496835e+09, 1.847827027510941e+09, 2.636908592681499e+09,
            -6.611202497948723e-01, -3.466380593531371e+00, 1.284574688859233e+00),
    "Makemake": (-5.132478673910915e+09, 4.185793548098749e+09, 3.222176992348977e+09,
            -2.552194017241917e+00, -2.977253014916822e+00, 1.088512815634578e+00),
    "Eris": (1.332064897149896e+10, 3.326956770854816e+09, -4.955547322103605e+09,
            7.426730357415265e-02, 1.801108194655422e+00, 1.365077720035425e+00),
}
BARYCENTRES_1976 = {
    "Earth": (1.288260438888569e+08, 7.391691777274156e+07, 4.329678861699998e+03,
            -1.538538560458831e+01, 2.567130141063676e+01, 9.701954776346611e-04),
    "Mars": (-1.610836740416988e+08, -1.692808078976846e+08, 4.346481353560388e+05,
            1.845399615859248e+01, -1.467000457869147e+01, -7.616209579477511e-01),
    "Jupiter": (4.391937425084826e+08, 6.058015195551757e+08, -1.233238471841618e+07,
            -1.073311883263485e+01, 8.276480888589379e+00, 2.063368494795306e-01),
    "Saturn": (-8.768392707028757e+08, 1.043865709286213e+09, 1.658568970100754e+07,
            -7.917806514195648e+00, -6.238082802094503e+00, 4.237658740806629e-01),
    "Uranus": (-2.194626571622835e+09, -1.697442552134827e+09, 2.217358920780933e+07,
            4.115721061102713e+00, -5.704998194885694e+00, -7.462293901464978e-02),
    "Neptune": (-1.267234090906233e+09, -4.349856558949535e+09, 1.187629145850985e+08,
            5.183696844245121e+00, -1.489825638577940e+00, -8.874421967810908e-02),
    "Pluto": (-4.276661972456154e+09, -9.133118123822761e+08, 1.334739139204691e+09,
            1.908754134828221e+00, -5.655509797115704e+00, 5.322467248496787e-02),
}
# What solar-system-1976 is checked against, likewise: the planets with moons and their moons a year
# later, at 1977-10-23 00:00 TDB, and the Sun, the planets and their moons 50 years later, at
# 2026-10-23 00:00 TDB, with their systems' barycentres
HORIZONS_1977 = {
    "Earth": (1.295767835690069e+08, 7.328310841944419e+07, -7.097783040218055e+03,
            -1.527326228227981e+01, 2.573155431660820e+01, 1.743554415501336e-03),
    "Moon": (1.299451047324245e+08, 7.317243374650288e+07, 1.187464747782424e+04,
            -1.493772080515321e+01, 2.669308926259216e+01, -7.543757288169495e-02),
    "Mars": (4.650953836398899e+07, 2.252910693577558e+08, 3.584745386311725e+06,
            -2.280308972957743e+01, 6.898387551831912e+00, 7.059639023998598e-01),
    "Phobos": (4.650151663819090e+07, 2.252929524672938e+08, 3.588947046478122e+06,
            -2.324760294666980e+01, 4.781940460956661e+00, 8.386139052082104e-01),
    "Deimos": (4.649869458632974e+07, 2.253110587746398e+08, 3.590466059132203e+06,
            -2.386744597632417e+01, 6.193604687104392e+00, 1.150361134222855e+00),
    "Jupiter": (5.167602842328856e+07, 7.626062773565056e+08, -4.298269559491813e+06,
            -1.318931162048546e+01, 1.487718776275361e+00, 2.893129658039788e-01),
    "Io": (5.128399792398623e+07, 7.627643886981785e+08, -4.298505958288491e+06,
            -1.959834598704110e+01, -1.456526770878444e+01, -3.790388478118851e-01),
    "Europa": (5.219562056682585e+07, 7.630261011041090e+08, -4.280095067875206e+06,
            -2.195517090631281e+01, 1.214010873956688e+01, 6.200494561668028e-01),
    "Ganymede": (5.132223285798426e+07, 7.615981441815045e+08, -4.336180122263610e+06,
            -2.911629167345959e+00, -2.122789471696847e+00, 2.834326640011345e-01),
    "Callisto": (4.984116138570704e+07, 7.621383694185328e+08, -4.337230288328230e+06,
            -1.113368785019335e+01, -6.401506906712512e+00, 4.795711482185627e-02),
    "Saturn": (-1.101833964267997e+09, 8.219765663833147e+08, 2.940836053314614e+07,
            -6.296274659614686e+00, -7.768142527937355e+00, 3.866235491833652e-01),
    "Mimas": (-1.101729044167391e+09, 8.221016941936920e+08, 2.932726051310611e+07,
            -1.818429729498584e+01, 1.549785897783835e-01, -2.457114443206532e+00),
    "Enceladus": (-1.102016503246194e+09, 8.221175654724505e+08, 2.935210668127441e+07,
            -1.436120126865644e+01, -1.607677435897028e+01, 5.520817941871435e+00),
    "Tethys": (-1.101866402424199e+09, 8.222347412614708e+08, 2.926993378171170e+07,
            -1.753920928679474e+01, -8.429103500988425e+00, 1.787497985491639e+00),
    "Dione": (-1.101971939817503e+09, 8.222931658190235e+08, 2.925612413403511e+07,
            -1.559883666098364e+01, -1.063884370547412e+01, 2.791269171570158e+00),
    "Rhea": (-1.101882661446192e+09, 8.224450698594288e+08, 2.917109271788698e+07,
            -1.470939716056960e+01, -8.136135292334089e+00, 1.374964372037460e+00),
    "Titan": (-1.100734053171771e+09, 8.223585325504050e+08, 2.910364564889681e+07,
            -8.412053038264856e+00, -3.026353774457931e+00, -1.857670229543897e+00),
    "Hyperion": (-1.101437507230215e+09, 8.230981664403673e+08, 2.878796397826362e+07,
            -1.151863196633114e+01, -5.870658295173004e+00, -1.801116728075591e-02),
    "Iapetus": (-1.105151684655641e+09, 8.234622079935393e+08, 2.971568287136924e+07,
            -7.511656782412476e+00, -1.056171290804002e+01, 1.312840276611298e+00),
    "Uranus": (-2.058199874726131e+09, -1.871938002867612e+09, 1.975435354373550e+07,
            4.531650232806025e+00, -5.356315350840275e+00, -7.875097033665379e-02),
    "Miranda": (-2.058075181303324e+09, -1.871964792518302e+09, 1.977788008441818e+07,
            5.633707949577028e+00, -5.995086516189351e+00, -6.644982642907765e+00),
    "Ariel": (-2.058030871713215e+09, -1.871985508676577e+09, 1.967936253111076e+07,
            2.242508766056325e+00, -5.549434537178668e+00, -5.086793406497909e+00),
    "Umbriel": (-2.058298369987933e+09, -1.871950370299848e+09, 1.950876265468097e+07,
            2.954412279854211e-01, -4.195596687442263e+00, 1.555813420301563e+00),
    "Titania": (-2.058159883889745e+09, -1.872007362713940e+09, 1.932553267321467e+07,
            9.863537870642776e-01, -4.643313900727644e+00, -5.335733731466930e-01),
    "Oberon": (-2.058705267009097e+09, -1.871868110155221e+09, 1.947155832981610e+07,
            3.100926956184398e+00, -4.663189533021388e+00, 2.643351043566795e+00),
    "Neptune": (-1.102900366008290e+09, -4.393741093219514e+09, 1.158806467512422e+08,
            5.237499107464711e+00, -1.293406192533584e+00, -9.469806720580315e-02),
    "Proteus": (-1.102939586513286e+09, -4.393849433397434e+09, 1.158567578921041e+08,
            1.188248301634156e+01, -2.967093176732092e+00, -3.431043210836575e+00),
    "Triton": (-1.103179465067574e+09, -4.393954418501734e+09, 1.158311467922618e+08,
            3.083635323869558e+00, 7.794960360988508e-01, 3.120147050068327e+00),
    "Nereid": (-1.098806241402138e+09, -4.391800346293096e+09, 1.162397268655431e+08,
            5.751384476887891e+00, -7.178114305184546e-02, 1.759885508892377e-02),
    "Pluto": (-4.213511946408396e+09, -1.090987221440087e+09, 1.335491912268813e+09,
            2.112646690080350e+00, -5.603106049932249e+00, -2.144703732763320e-02),
    "Charon": (-4.213517308685844e+09, -1.091001044629179e+09, 1.335479095979174e+09,
            1.960453657684659e+00, -5.678293238104020e+00, 1.232903976753743e-01),
    "Nix": (-4.213537810427210e+09, -1.090990370053376e+09, 1.335531903548822e+09,
            2.170606237061054e+00, -5.499377267741949e+00, 4.378356009844375e-02),
    "Hydra": (-4.213466393001585e+09, -1.090943804134157e+09, 1.335482448083272e+09,
            2.120558919714663e+00, -5.655456035568069e+00, -1.177486312314655e-01),
}
HORIZONS_2026 = {
    "Sun": (-1.664868732789277e+05, -7.604547067271401e+05, 1.373556191047118e+04,
            1.036275603363211e-02, 4.645386632331339e-03, -2.242367632732810e-04),
    "Mercury": (5.288565270260733e+07, -2.128682788967125e+07, -6.529511370004187e+06,
            8.096937997157218e+00, 4.763230617773189e+01, 3.150437289274887e+00),
    "Venus": (9.494810627697098e+07, 5.095621928268470e+07, -4.763583442850173e+06,
            -1.682878363033203e+01, 3.062015679848901e+01, 1.392083457326770e+00),
    "Earth": (1.297415763684879e+08, 7.192862246202585e+07, 8.353065005172044e+03,
            -1.502017121294883e+01, 2.587642213298568e+01, -2.744275774833937e-03),
    "Moon": (1.301178635914660e+08, 7.185256601888266e+07, 2.054275195615739e+04,
            -1.488328787636796e+01, 2.688867277046517e+01, 7.968996196288813e-02),
    "Mars": (-2.536735656392888e+07, 2.348496565742417e+08, 5.569185636039644e+06,
            -2.316393135448289e+01, -5.147500680496084e-01, 5.571231859943679e-01),
    "Phobos": (-2.536895937927385e+07, 2.348403773690325e+08, 5.569389209383249e+06,
            -2.127150678967181e+01, -8.310121568436060e-01, -3.628041747081139e-01),
    "Deimos": (-2.535586614634262e+07, 2.348302121212135e+08, 5.562819861268699e+06,
            -2.212036058736498e+01, 2.370942790035242e-01, 1.443518994010244e-01),
    "Jupiter": (-5.410882746776042e+08, 5.817219903979350e+08, 9.696499206084013e+06,
            -9.724279847074873e+00, -8.284620635130191e+00, 2.519777989462324e-01),
    "Io": (-5.413000109104379e+08, 5.813563894620142e+08, 9.680236800301939e+06,
            5.272348313800348e+00, -1.689793126256646e+01, 1.551941996030903e-01),
    "Europa": (-5.407090829161186e+08, 5.811650786642761e+08, 9.687374027994245e+06,
            1.649709227297189e+00, -6.855976830687499e-01, 7.097507862352104e-01),
    "Ganymede": (-5.406388599272994e+08, 5.826921296593279e+08, 9.740155342037380e+06,
            -1.958789976636114e+01, -3.686953144836025e+00, 2.834472665187324e-01),
    "Callisto": (-5.394381611766093e+08, 5.808379137030900e+08, 9.691013198105544e+06,
            -5.861514571637972e+00, -9.987215266764291e-01, 5.321639353919329e-01),
    "Saturn": (1.380406050346388e+09, 2.815001246850199e+08, -5.985721015882959e+07,
            -2.459572396999269e+00, 9.444777257118432e+00, -6.687997663637413e-02),
    "Mimas": (1.380244508058379e+09, 2.815903121182063e+08, -5.989469051718284e+07,
            -9.795599308423455e+00, -8.788429447180897e-01, 6.061103266868195e+00),
    "Enceladus": (1.380492913299355e+09, 2.813006700953068e+08, -5.976113841302505e+07,
            9.240728064224692e+00, 1.313337956810285e+01, -3.131426624784499e+00),
    "Tethys": (1.380180292839137e+09, 2.813406105711758e+08, -5.975527332166528e+07,
            4.794887853795933e+00, 1.513961954093109e+00, 3.590088729586320e+00),
    "Dione": (1.380073628477474e+09, 2.816690177833554e+08, -5.991352707803551e+07,
            -7.138380962828332e+00, 1.771403008426683e+00, 4.401494407704493e+00),
    "Rhea": (1.380919413835786e+09, 2.813840320999622e+08, -5.984383741035065e+07,
            -7.082547703145232e-01, 1.672050720390623e+01, -4.084708237199514e+00),
    "Titan": (1.379221036948687e+09, 2.819080113493786e+08, -5.994965066854933e+07,
            -4.217608041901977e+00, 4.964942596538425e+00, 2.417909132300736e+00),
    "Hyperion": (1.379680953339258e+09, 2.827385579593058e+08, -6.041221094609939e+07,
            -6.525917331902086e+00, 7.206922398302188e+00, 1.433813440786015e+00),
    "Iapetus": (1.383725787044139e+09, 2.820524971443468e+08, -6.065095036384776e+07,
            -3.143616152985631e+00, 1.267715416958340e+01, -6.723636977403116e-01),
    "Uranus": (1.324226427839322e+09, 2.587885919131604e+09, -7.544512171505451e+06,
            -6.112790574798262e+00, 2.784807836295427e+00, 8.978586168957414e-02),
    "Miranda": (1.324145204222789e+09, 2.587924118714993e+09, -7.450922719458103e+06,
            -1.260722657359176e+00, 1.979941029056094e+00, 4.623903119002391e+00),
    "Ariel": (1.324412297416356e+09, 2.587848360705640e+09, -7.522284821672797e+06,
            -5.639709026356111e+00, 1.929205454011051e+00, -5.331956761184804e+00),
    "Umbriel": (1.324438757324400e+09, 2.587861610844821e+09, -7.386623206305623e+06,
            -3.469898096748687e+00, 1.697356152862263e+00, -3.606544643454407e+00),
    "Titania": (1.324646695168545e+09, 2.587805784593193e+09, -7.459015815717936e+06,
            -5.520474046110394e+00, 2.160907114718245e+00, -3.451464180667825e+00),
    "Oberon": (1.324213263595516e+09, 2.587970761613099e+09, -6.967726657212973e+06,
            -3.031012758507099e+00, 2.136112728486086e+00, 2.500952277456541e-01),
    "Neptune": (4.462895067187512e+09, 2.160799733342758e+08, -1.073018234891018e+08,
            -2.993576911321610e-01, 5.460826305254201e+00, -1.052202901210360e-01),
    "Proteus": (4.462929571953740e+09, 2.161894101035054e+08, -1.072761329377504e+08,
            -7.038528354969941e+00, 6.809113195371591e+00, 3.201746834445725e+00),
    "Triton": (4.462896878468987e+09, 2.163442585211029e+08, -1.070652379597491e+08,
            3.429596445855973e+00, 6.992421185127129e+00, -1.844516971935499e+00),
    "Nereid": (4.461160047630048e+09, 2.230463815708477e+08, -1.069350434230483e+08,
            -7.091785359102348e-01, 4.762134042852563e+00, -1.759981495344660e-01),
    "Pluto": (2.995255393137640e+09, -4.390951573745129e+09, -3.965457001820188e+08,
            4.662269484018688e+00, 1.854908798878548e+00, -1.557237685834741e+00),
    "Charon": (2.995249983235026e+09, -4.390965419946443e+09, -3.965584715403283e+08,
            4.510302416338622e+00, 1.780271088517922e+00, -1.411979374914345e+00),
    "Nix": (2.995241315133721e+09, -4.390939785721853e+09, -3.965022082373488e+08,
            4.742903509093743e+00, 1.950817239048955e+00, -1.543987414115174e+00),
    "Hydra": (2.995210418412342e+09, -4.391000381248983e+09, -3.965452647033424e+08,
            4.612761084670313e+00, 1.880764497004092e+00, -1.428016040020611e+00),
}
BARYCENTRES_2026 = {
    "Earth": (1.297461484781478e+08, 7.192769833179459e+07, 8.501176825221628e+03,
            -1.501850800041532e+01, 2.588872156978611e+01, -1.742651612095969e-03),
    "Mars": (-2.536735656392961e+07, 2.348496565740445e+08, 5.569185636028737e+06,
            -2.316393132082274e+01, -5.147500715953440e-01, 5.571231698440223e-01),
    "Jupiter": (-5.410881464910542e+08, 5.817219847389365e+08, 9.696501306347162e+06,
            -9.723837805299130e+00, -8.284062127278453e+00, 2.520031479455769e-01),
    "Saturn": (1.380405781737319e+09, 2.815002224756779e+08, -5.985723449611261e+07,
            -2.459982941005956e+00, 9.443733537140314e+00, -6.629778613368931e-02),
    "Uranus": (1.324227544484461e+09, 2.587886455341746e+09, -7.544526581365228e+06,
            -6.112601839619092e+00, 2.784732689150255e+00, 8.952616737064578e-02),
    "Neptune": (4.462894766728765e+09, 2.160802072329245e+08, -1.073017710511251e+08,
            -2.985814434199770e-01, 5.461147095601985e+00, -1.055825056301827e-01),
    "Pluto": (2.995254804566049e+09, -4.390953079929083e+09, -3.965470892967994e+08,
            4.645739505028760e+00, 1.846790396237639e+00, -1.541437122385016e+00),
}


def jacobi_pairs(b, primary, orbiters):
    """The BoundPairs of `orbiters` (tuples of ids: an orbiter, then its satellites) around
    `primary`, in the order given: Jacobi orbits as in build_system(), each around the barycentre
    of the primary and the orbiters before it, with the semi-major axis and eccentricity they have
    in state `b`."""
    pairs, inner = [], (primary,)
    for outer in orbiters:
        mu = G * sum(b.mass[b.index(i)] for i in inner + outer)
        a, e, _ = pair_elements(b, BoundPair(primary, outer[0], 0.0, 0.0, mu, inner, outer))
        pairs.append(BoundPair(primary, outer[0], a, e, mu, inner, outer))
        inner += outer
    return pairs


def solar_system_at(states, barycentres, moons=True):
    """The Sun, the planets with their moons (or without `moons` each planet system as one body at
    its barycentre) and the smaller bodies from JPL Horizons' `states` (as HORIZONS_J2000), in the
    barycentric frame, with the bound pairs of every orbit: each moon around its planet and the
    moons inside it, each planet system or smaller body around the Sun and the ones inside it,
    outwards by semi-major axis. Each planet system is moved as a whole onto its DE441 barycentre
    (`barycentres`): the satellite ephemerides' planets stray from it by up to 364 km (Uranus at
    J2000), more than the moons' masses allow."""
    def bodies(names, gms):
        s = np.array([states[name] for name in names]) * KM  # [m, m/s]
        return Bodies(np.array(names), np.array([mass_from_gm(gm) for gm in gms]), s[:, :3],
                s[:, 3:])

    def outwards(center, parts):  # by the semi-major axes of their orbits around `center`
        def a(part):
            (p, v), (q, u) = part.com(), center.com()
            mu = G * (center.total_mass + part.total_mass)
            return 1 / (2 / np.linalg.norm(p - q) - (v - u) @ (v - u) / mu)
        return sorted(parts, key=a)

    sun = Bodies.single("Sun", M_SUN, *np.split(np.array(states["Sun"]) * KM, 2))
    systems = []
    for planet, gm in PLANET_GM.items():
        main = bodies([planet], [gm])
        system = Bodies.concat(main, *outwards(main, [bodies([moon], [moon_gm])
                for moon, moon_gm in MOONS.get(planet, [])]))
        if planet in barycentres:
            p, v = system.com()
            q, u = np.split(np.array(barycentres[planet]) * KM, 2)
            system = system.moved(q - p, u - v)
        systems.append(system if moons else Bodies.single(planet, system.total_mass,
                *system.com()))
    systems = outwards(sun, systems + [bodies([name], [gm]) for name, gm in MINOR_BODIES])
    b = Bodies.concat(sun, *systems).in_com_frame()
    pairs = []
    for sun_pair, system in zip(jacobi_pairs(b, "Sun", [tuple(s.ids.tolist()) for s in systems]),
            systems):
        ids = system.ids.tolist()
        pairs += [sun_pair] + jacobi_pairs(b, ids[0], [(moon,) for moon in ids[1:]])
    return b, pairs


# The Solar System's realism options. Their speeds (bench, All Pairs, 1.31M steps/s without):
# relativity's pass over the 43 lighter bodies costs a seventh, the harmonics' of seven bodies
# (degrees 2 to 6) as much as the 946 Newtonian pairs, relativity between all pairs (the EIH
# equations, every pair both ways) three Newtonian steps more, and the fourth-order integrator
# three steps a step. Their effects, solar-system-1976's against JPL Horizons (12 s steps):
# Newtonian point masses miss Mercury by 12,900 km after 50 years, Io by 586,000 after one;
# relativity alone Mercury by 8.3 km, both 0.7 km and Io 190 km, and the Moon by 205 km after 50
# years, which between all pairs (the planets' and the Moon's own relativistic fields, and the
# Sun's on their motion around each other) comes to 38. Every 4 or 16 steps, the planets end
# within 0.2 km of where every step puts them, the moons within 1%. The fourth-order integrator
# leaves the moons' timestep errors at the arithmetic noise's (under 3 km after a year, at 12 to
# 36 s), where the leapfrog's at 12 s are Phobos' 174 km, Mimas' 125 and Io's 41: Mimas is then
# 174 km from JPL, not 300, and Io 147, not 188. In the J2000 scenario at its 92 s step limit, the
# leapfrog leaves Phobos 9,100 km off after a year, 1,056 at 31 s, as fast as the fourth order at
# 92 s, which leaves 12 km. Precessing poles cost a tenth more than oblateness alone (the torques
# of the Earth's and Mars' harmonics and tides), Mars' tesseral harmonics (degrees 2 to 6) as much
# as the seven bodies' zonal ones, the tides of the Earth and Mars a third of a step; all of them
# together with relativity and oblateness 0.250 (the model's 0.263). With them, the Earth's pole
# precesses by 1,002.5" in 50 years (the IAU's model 1,002.6"), ending 15" from its mean pole
# (nutation, which it leaves out), Mars' within 0.1"; Phobos ends a year on 223 km from JPL (50 km
# with the fourth-order integrator, whose step errors are smaller than the leapfrog's 174 km) and
# Deimos 4 (840 without); in 50 years the tides move Phobos 1.8 degrees further round its orbit
# (Jacobson's secular acceleration makes 1.6) and the Moon by 6 km. With all seven options,
# Mercury ends 0.05 km from JPL, Venus 0.4, the Moon 41, Deimos 64 (the leapfrog's 218).
SOLAR_SYSTEM_PHYSICS_OPTIONS = [
        RealismOption("relativity", "General relativity",
                0.87, "From 1976: Mercury within 10 km of JPL after 50 years, not 12,900",
                interval_speed=0.80),
        RealismOption("all_pairs_relativity", "All pairs (EIH)",
                0.25, "From 1976: the Moon 38 km from JPL after 50 years, not 204",
                interval_speed=0.17),
        RealismOption("oblateness", "Oblateness",
                0.46, "From 1976: Io 190 km from JPL a year on, not 586,000 km"),
        RealismOption("precessing_poles", "Precessing poles",
                0.90, "From 1976: the Earth's pole 15\" from the IAU's in 2026, not 1,003\""),
        RealismOption("tesseral", "Tesseral harmonics",
                0.45, "From 1976: Phobos 223 km from JPL a year on, not 5,750; Deimos 4"),
        RealismOption("tides", "Tides",
                0.76, "From 1976: Phobos 1.8° further round its orbit in 2026")]
SOLAR_SYSTEM_OPTIONS = SOLAR_SYSTEM_PHYSICS_OPTIONS + [
        RealismOption("fourth_order", "Fourth-order steps",
                0.34, "3x the step, as fast: Phobos 12 km off a year at 92 s, not 1,056")]
SOLAR_SYSTEM_1976_OPTIONS = SOLAR_SYSTEM_PHYSICS_OPTIONS + [
        RealismOption("fourth_order", "Fourth-order steps",
                0.34, "From 1976: Phobos 50 km from JPL a year on, not 223; Mimas 174")]
SOLAR_SYSTEM_INTERVALS = [(1, ""),
        (4, "From 1976: Mercury 0.7 km from JPL after 50 years, as every step"),
        (16, "From 1976: Mercury 0.8 km from JPL after 50 years, 0.7 every step")]


def solar_system_data(epoch):
    """The Solar System's Bodies section at `epoch`: every body's radius, the Sun relativistic, the
    zonal harmonics of the Sun and the planets that have them in ZONAL_HARMONICS, Mars' tesseral
    ones, the Earth's and Mars' moments of inertia and tides, and the spin axes of those and Pluto
    (IAU_ROTATION), which the inspector measures their satellites' inclinations from."""
    names = ["Sun", *PLANET_GM, *(moon for moons in MOONS.values() for moon, _ in moons),
            *(name for name, _ in MINOR_BODIES)]
    return {name: body_entry(name, relativistic=name == "Sun", epoch=epoch) for name in names}


# The radius at which a body keeps its light: the Solar System's are all drawn by their radii, the
# smallest ones barely (Phobos 1/80 of a body at the reference radius, the Sun 48 million times
# as bright), which the tone curve's logarithm shows from the Sun down to Mimas
SOLAR_SYSTEM_REFERENCE_RADIUS = 100 * KM

# The planets' and the Sun's colours (their moons are white)
PLANET_STYLES = {name: style(color) for name, color in (("Sun", "#ffd27f"), ("Mercury", "#b8b8b8"),
        ("Venus", "#f0dca8"), ("Earth", "#7fb2ff"), ("Mars", "#ff8a5c"), ("Jupiter", "#e0b88a"),
        ("Saturn", "#ead39a"), ("Uranus", "#a8e8ee"), ("Neptune", "#7f9dff"),
        ("Pluto", "#d8c3a5"))}


@scenario("solar-system", "systems",
        "Sun, planets with 26 major moons, dwarf planets and Halley's comet at J2000")
def solar_system(rng, scale):
    bodies, pairs = solar_system_at(HORIZONS_J2000, BARYCENTRES_J2000)
    a_jup = next(p.a for p in pairs if p.secondary == "Jupiter")
    return Scenario(bodies, "The Solar System at J2000 from JPL Horizons' positions and "
            "velocities: Sun, eight planets with their major moons (Moon, Phobos, Deimos, the "
            "Galilean moons in their Laplace resonance, Saturn's eight major moons, Uranus' five, "
            "Proteus, retrograde Triton and Nereid), Pluto-Charon with Nix and Hydra, Ceres, "
            "Vesta, Pallas, Hygiea, Eris, Haumea, Makemake and Halley's comet, at their real "
            "inclinations to the ecliptic (the x-y plane): Pluto's orbit is tilted by 17 degrees, "
            "Halley's by 162 (it goes round the other way), and Uranus' moons circle its equator, "
            "tipped over by 98. No softening, and a timestep that resolves Phobos' 7.7 hour "
            "orbit. With the realism options, the Sun's general relativity, the zonal "
            "harmonics of the Sun and the planets, Mars' tesseral ones, the tides of the Earth "
            "and Mars and their precessing poles act too, as in solar-system-1976, which is "
            "checked against JPL.", View(0.8 * a_jup, elevation=30),
            show_period=orbital_period(G * M_SUN, a_jup), show_seconds=30, pairs=pairs,
            trails=3, check_time=2 * orbital_period(G * M_SUN, a_jup),
            tips=["Right-drag around a planet to select it with its moons and press C to centre "
                    "it, which follows it, then zoom in with the mouse wheel; K shows the "
                    "moons' loops around it.",
                    "Slow time down (Left arrow) to watch the moons; the speed-up limit "
                    "(timestep_max_s) is set by Phobos. Following the Earth from close by, "
                    "right-click the Moon and press T: the view stays on it as it goes round.",
                    "Press N for every orbit and zoom out for Pluto's and Halley's steep ones; "
                    "left-drag turns the view, U looks down on the ecliptic."],
            styles=PLANET_STYLES, body_data=solar_system_data(J2000_EPOCH),
            reference_radius=SOLAR_SYSTEM_REFERENCE_RADIUS,
            realism_options=SOLAR_SYSTEM_OPTIONS, realism_intervals=SOLAR_SYSTEM_INTERVALS,
            epoch=J2000_EPOCH,
            # Without their planets' oblateness to hold them to the equators, Miranda's orbit
            # precesses about the plane of Uranus' other moons, 4.4 degrees from its own, and
            # Proteus' about Triton's, 22 degrees from its own: they tilt by degrees in decades
            precessing=("Miranda", "Proteus"))


def horizons_states(states, barycentres=None):
    """JPL Horizons' `states` (as HORIZONS_J2000) [m, m/s] by name, each planet system moved as a
    whole onto its DE441 barycentre (`barycentres`) as solar_system_at() places them: comparisons
    within a planet system need none."""
    out = {name: np.array(state) * KM for name, state in states.items()}
    for planet, barycentre in (barycentres or {}).items():
        members = [(planet, PLANET_GM[planet])] + MOONS.get(planet, [])
        com = sum(gm * out[name] for name, gm in members) / sum(gm for _, gm in members)
        for name, _ in members:
            out[name] = out[name] + np.array(barycentre) * KM - com
    return out


def pole_check(epoch, allowed):
    """--verify check (a realism check) of the poles that precessed: each body of `allowed`, body
    -> the angle allowed ["], has its pole (in the Bodies section that the simulator wrote) within
    that angle of IAU_ROTATION's at `epoch` (TDB, "YYYY-MM-DDTHH:MM:SS"), the IAU's mean poles,
    without nutations."""
    def check(init, state, time, body_data):
        angles = {body: math.acos(min(1.0, unit_pole(body_data[body]) @ np.array(
                rotation(body, epoch)[0]))) / DEG * 3600 for body in allowed}
        failed = [body for body, arcseconds in allowed.items() if not angles[body] < arcseconds]
        return [(not failed, f"the poles from the IAU's of {epoch[:10]} (arcseconds, allowed): "
                + ", ".join(f"{body} {angles[body]:.3g}{' FAILED' if body in failed else ''} "
                        f"({arcseconds:g})" for body, arcseconds in allowed.items()))]

    return check


def horizons_check(label, states, when, allowed, barycentres=None):
    """--verify check (a realism check: (initial, state, time) -> results) against JPL Horizons'
    `states` `when` [s] after the start (the state at that time only): each body of `allowed`,
    body -> (the body it is measured from, the distance allowed [km]), within that distance of
    where JPL has it relative to that body."""
    jpl = horizons_states(states, barycentres)

    def check(init, state, time, body_data):
        if abs(time - when) > 1e-6 * when:
            return [(False, f"{label}: needs the state after {fmt_time(when)}, not "
                    f"{fmt_time(time)}")]
        errors = {body: np.linalg.norm(state.pos[state.index(body)] - state.pos[state.index(
                center)] - (jpl[body][:3] - jpl[center][:3])) / KM
                for body, (center, _) in allowed.items()}
        failed = [body for body, (_, km) in allowed.items() if not errors[body] < km]
        return [(not failed, f"{label} from JPL Horizons' (km, allowed): " + ", ".join(
                f"{body} {errors[body]:.3g}{'' if errors[body] < km else ' FAILED'} ({km:g})"
                for body, (_, km) in allowed.items()))]

    return check


# solar-system-1976's start, its 50 years, 1976-10-23 to 2026-10-23, and first year
EPOCH_1976 = "1976-10-23T00:00:00"
FIFTY_YEARS = 18_262 * DAY
FIRST_YEAR = 365 * DAY


@scenario("solar-system-1976", "systems",
        "The Solar System of 1976 run to 2026 with relativity, oblate planets and tides")
def solar_system_1976(rng, scale):
    bodies, pairs = solar_system_at(HORIZONS_1976, BARYCENTRES_1976)
    a_jup = next(p.a for p in pairs if p.secondary == "Jupiter")
    # The distances allowed from JPL [km]: twice to five times what the simulator makes at 12 s
    # (Mercury 0.7, Venus 1.8, Earth 1.5, Mars 15, Jupiter 6, Saturn 2, Uranus 70, Neptune 216,
    # Pluto 188, the Moon around the Earth 204; Newtonian point masses: Mercury 12,900, Venus 4,400,
    # Earth 2,900, Saturn 220, the Moon 1,090), with room for the arithmetic noise that steers the
    # outer planets (two implementations of the same physics have differed by 16-109 km there, and
    # the extra forces' kicks, summed with the Newtonian ones rather than rounded on their own,
    # moved Jupiter from 13 km to 6, Saturn from 30 to 2 and Uranus from 7 to 70). After a year the
    # moons' are 1.5-3 times theirs: those of the research's reference integrator with the Sun's 1PN
    # term and the planets' J2 and J4, but Mimas', Enceladus' and Tethys', which J6 brings down
    # (from 490, 140 and 150 km), and Triton's, which the 1976 pole of Neptune's IAU model (0.11
    # degrees from J2000's) brought from 16 km to 10. Phobos (5,750 km, 35 degrees round its orbit)
    # and Deimos (840 km) need Mars' tesseral harmonics: with them 223 and 4 km (Phobos' leapfrog
    # step error is 174 km), checked apart. Titania's (1,940 km) is the research's too. The poles
    # that precess end within 15" (the Earth's: nutation) and 0.1" of the IAU's.
    planets = {"Mercury": 3, "Venus": 4, "Earth": 4, "Mars": 30, "Jupiter": 30, "Saturn": 60,
            "Uranus": 150, "Neptune": 300, "Pluto": 400}
    moons = {"Moon": 10, "Phobos": 10_000, "Deimos": 1500, "Io": 300, "Europa": 50,
            "Ganymede": 20, "Callisto": 20, "Mimas": 500, "Enceladus": 200, "Tethys": 250,
            "Dione": 60, "Rhea": 40, "Titan": 20, "Hyperion": 20, "Iapetus": 15, "Miranda": 80,
            "Ariel": 30, "Umbriel": 60, "Titania": 3000, "Oberon": 600, "Proteus": 250,
            "Triton": 30, "Nereid": 50, "Charon": 40, "Nix": 25, "Hydra": 50}
    primary = {moon: planet for planet, ms in MOONS.items() for moon, _ in ms}
    return Scenario(bodies, "The Solar System of 1976-10-23 from JPL Horizons' positions and "
            "velocities, the same 44 bodies as the J2000 one, run for 50 years to 2026-10-23 "
            "with the realism options on: the Sun's general relativity, the zonal harmonics "
            "of the Sun, the Earth, Mars and the giant planets, Mars' tesseral harmonics, the "
            "tides of the Earth and Mars and their precessing poles, and 12-second steps. Where "
            "does it land? The planets end within kilometres of where JPL's ephemeris puts them "
            "today (Newtonian point masses miss Mercury by 12,900 km), the Moon within 210 km, "
            "Pluto within 200 (the moons' phases, which arithmetic noise steers, move it "
            "round its barycentre), and the Earth's pole, which precesses by 0.28 degrees, "
            "within 15 arcseconds of where it points today.", View(0.8 * a_jup, elevation=30),
            show_period=FIFTY_YEARS, show_seconds=60, dt_max=12.0,
            dt_max_reason="the JPL accuracy (50 years in whole steps)", pairs=pairs, trails=3,
            check_time=FIFTY_YEARS, end_time=FIFTY_YEARS, early_time=FIRST_YEAR,
            tips=["It runs for about 7 minutes to 2026-10-23 00:00 TDB (the stats panel shows the "
                    "date), then stops, closing the window, and writes its final state to "
                    "output.csv. Speeding it up (Right arrow) costs accuracy, and it then stops "
                    "later.",
                    "The scenario generator's --verify compares the end with JPL Horizons' "
                    "states of 2026-10-23, and the moons after a year with those of 1977; "
                    "output.bodies.json has the poles that precessed.",
                    "Right-drag around a planet to select it with its moons and press C to centre "
                    "it, which follows it, then zoom in; K shows the moons' loops around it."],
            styles=PLANET_STYLES, body_data=solar_system_data(EPOCH_1976),
            reference_radius=SOLAR_SYSTEM_REFERENCE_RADIUS,
            realism=SOLAR_SYSTEM_1976_REALISM,
            realism_options=SOLAR_SYSTEM_1976_OPTIONS, realism_intervals=SOLAR_SYSTEM_INTERVALS,
            epoch=EPOCH_1976,
            precessing=("Miranda", "Proteus"),
            realism_checks=[(SOLAR_SYSTEM_PHYSICS, horizons_check("the planets' heliocentric "
                    "positions in 2026", HORIZONS_2026, FIFTY_YEARS,
                    {name: ("Sun", km) for name, km in planets.items()}, BARYCENTRES_2026)),
                    (SOLAR_SYSTEM_PHYSICS, horizons_check("the Moon's position around the Earth "
                            "in 2026", HORIZONS_2026, FIFTY_YEARS, {"Moon": ("Earth", 400)})),
                    (("oblateness", "precessing_poles"), pole_check("2026-10-23T00:00:00",
                            {"Earth": 40, "Mars": 2}))],
            realism_early_checks=[(SOLAR_SYSTEM_PHYSICS, horizons_check("the moons' positions "
                    "around their planets in 1977", HORIZONS_1977, FIRST_YEAR,
                    {name: (primary[name], km) for name, km in moons.items()})),
                    (("oblateness", "tesseral"), horizons_check("Mars' moons' positions around "
                            "it in 1977, in its tesseral field", HORIZONS_1977, FIRST_YEAR,
                            {"Phobos": ("Mars", 500), "Deimos": ("Mars", 15)}))])


@scenario("sgr-a-star", "systems",
        "The S-stars whipping around the Milky Way's central black hole")
def sgr_a_star(rng, scale):
    m_bh = 4.297e6 * M_SUN  # GRAVITY Collaboration (2022)
    arcsec = 8277 * AU  # 1" at R0 = 8.277 kpc
    m_star = 10 * M_SUN
    epoch = 2010.0
    # a ["], e, inclination, ascending node, argument of periapsis [deg] and periapsis time [yr] as
    # astrometry gives them: the node's position angle on the sky from north through east, at
    # which the star moves away from us, inclinations above 90 degrees clockwise on the sky
    # (Gillessen et al. 2017; S2, S29, S38 and S55 from GRAVITY 2022, fitted with the mass and the
    # distance above)
    stars = [("S2", 0.12495, 0.88441, 134.70, 228.19, 66.25, 2018.3789),
            ("S1", 0.595, 0.556, 119.14, 342.04, 122.3, 2001.80),
            ("S4", 0.3570, 0.3905, 80.33, 258.84, 290.8, 1957.4),
            ("S6", 0.6574, 0.8400, 87.24, 85.07, 116.23, 2108.61),
            ("S8", 0.4047, 0.8031, 74.37, 315.43, 346.70, 1983.64),
            ("S9", 0.2724, 0.644, 82.41, 156.60, 150.6, 1976.71),
            ("S12", 0.2987, 0.8883, 33.56, 230.1, 317.9, 1995.59),
            ("S13", 0.2641, 0.4250, 24.70, 74.5, 245.2, 2004.86),
            ("S14", 0.2863, 0.9761, 100.59, 226.38, 334.59, 2000.12),
            ("S17", 0.3559, 0.397, 96.83, 191.62, 326.0, 1991.19),
            ("S18", 0.2379, 0.471, 110.67, 49.11, 349.46, 1993.86),
            ("S19", 0.520, 0.750, 71.96, 344.60, 155.2, 2005.39),
            ("S21", 0.2190, 0.764, 58.8, 259.64, 166.4, 2027.40),
            ("S22", 1.31, 0.449, 105.76, 291.7, 95, 1996.9),
            ("S23", 0.253, 0.56, 48.0, 249, 39.0, 2024.7),
            ("S24", 0.944, 0.8970, 103.67, 7.93, 290, 2024.50),
            ("S29", 0.3975, 0.9693, 144.37, 7.00, 205.79, 2021.4104),
            ("S31", 0.449, 0.5497, 109.03, 137.16, 308.0, 2018.07),
            ("S33", 0.657, 0.608, 60.5, 100.1, 303.7, 1928),
            ("S38", 0.14254, 0.8145, 166.65, 109.45, 27.17, 2022.7044),
            ("S39", 0.370, 0.9236, 89.36, 159.03, 23.3, 2000.06),
            ("S42", 0.95, 0.567, 67.16, 196.14, 35.8, 2008.24),
            ("S54", 1.20, 0.893, 62.2, 288.35, 140.8, 2004.46),
            ("S55", 0.10440, 0.7267, 158.52, 314.94, 322.78, 2021.6940),
            ("S60", 0.3877, 0.7179, 126.87, 170.54, 29.37, 2023.89),
            ("S66", 1.502, 0.128, 128.5, 92.3, 134, 1771),
            ("S67", 1.126, 0.293, 136.0, 96.5, 213.5, 1705),
            ("S71", 0.973, 0.899, 74.0, 35.16, 337.8, 1695),
            ("S83", 1.49, 0.365, 127.2, 87.7, 203.6, 2046.8),
            ("S85", 4.6, 0.78, 84.78, 107.36, 156.3, 1930.2),
            ("S87", 2.74, 0.224, 119.54, 106.32, 336.1, 611),
            ("S89", 1.081, 0.639, 87.61, 238.99, 126.4, 1783),
            ("S91", 1.917, 0.303, 114.49, 105.35, 356.4, 1108),
            ("S96", 1.499, 0.174, 126.36, 115.66, 233.6, 1646),
            ("S97", 2.32, 0.35, 113.0, 113.2, 28, 2132),
            ("S145", 1.12, 0.50, 83.7, 263.92, 185, 1808),
            ("S175", 0.414, 0.9867, 88.53, 326.83, 68.52, 2009.51)]
    sats = []
    for name, a, e, inclination, node, argp, t_p in stars:
        period = orbital_period(G * (m_bh + m_star), a * arcsec)
        # In the right-handed frame of x towards east, y north and z away from Earth
        sats.append(Orbiter(name, m_star, a * arcsec, e, argp * DEG,
                2 * math.pi * (epoch - t_p) * YEAR / period, (180 - inclination) * DEG,
                (90 - node) * DEG))
    bodies, pairs = build_system("Sgr A*", m_bh, sats)
    s2 = stars[0][1] * arcsec
    return Scenario(bodies, "37 S-stars around Sagittarius A* (4.3 million solar masses) from "
            "2010.0 on, on their measured orbits (Gillessen et al. 2017; S2, S29, S38 and S55 "
            "from the GRAVITY Collaboration 2022). The view is the sky seen from Earth, north up "
            "and east left, with the line of sight along z. S2 passes 120 AU from the black hole "
            "at 7,750 km/s in May 2018 and S29 101 AU at 8,600 km/s in 2021; S175 and S14 dive "
            "within ~50 AU. With relativity (a realism option), the black hole's field of "
            "general relativity turns S2's orbit by 12 arcminutes an orbit, as the GRAVITY "
            "Collaboration measured in 2020; without it the orbits are Newtonian.",
            View(2.6 * s2, elevation=-90, azimuth=90), show_period=orbital_period(G * m_bh, s2),
            show_seconds=12, pairs=pairs, trails=10, check_time=4 * orbital_period(G * m_bh, s2),
            tips=["Press V twice for the Doppler colours, the stars' radial velocities as seen "
                    "from Earth: S2 swings from 4,000 km/s away from us to 2,000 towards us as "
                    "it rounds the black hole.",
                    "Zoom out to see the outer S-stars (periods up to ~3600 years)."],
            styles={"S": style("#a8c4ff")},  # young blue stars
            body_data={"Sgr A*": body_entry("Sgr A*", relativistic=True)},
            # bench, All Pairs, 1.64M steps/s without; S2 turns by 12.11' an orbit at every
            # interval (the --verify check)
            realism_options=[RealismOption("relativity", "General relativity", 0.86,
                    "S2 turns 12.1' an orbit, as GRAVITY measured; Newtonian \u22120.1'",
                    interval_speed=0.80),
                    RealismOption("fourth_order", "Fourth-order steps", 0.34,
                            "With relativity: S2 turns 12.16' an orbit (GR 12.20'), not 12.11'")],
            realism_intervals=[(1, ""), (4, "S2 turns 12.1' an orbit, as every step"),
                    (16, "S2 turns 12.1' an orbit, as every step")],
            # After 4 of S2's orbits, as at the start: its relativistic precession, 1% less by the
            # other stars' pulls
            realism_checks=[(("relativity",), precession_check("S2", "Sgr A*"))],
            epoch="2010-01-01T00:00:00")


@scenario("kepler-16", "systems",
        "Tatooine: a planet and a debris ring around a pair of suns (Kepler-16, 1.5k bodies)")
def kepler_16(rng, scale):
    m_a, m_b = 0.6897 * M_SUN, 0.20255 * M_SUN  # Doyle et al. (2011)
    p_bin, e_bin = 41.079220 * DAY, 0.15944
    mu_bin = G * (m_a + m_b)
    a_bin = (mu_bin * p_bin ** 2 / (4 * math.pi ** 2)) ** (1 / 3)
    # The binary's orbit is in the x-y plane, the x axis its line of nodes on the sky
    stars, pairs = build_system("Kepler-16A", m_a, [Orbiter("Kepler-16B", m_b, a_bin, e_bin,
            263.464 * DEG, rng.uniform(0, 2 * math.pi))])
    m_p = 0.333 * M_JUPITER
    p_planet = 228.776 * DAY
    a_p = (G * (m_a + m_b + m_p) * p_planet ** 2 / (4 * math.pi ** 2)) ** (1 / 3)
    # The planet's orbit is turned about the x axis by its inclination to the sky (90.0322 degrees)
    # less the binary's (90.3401); their nodes on the sky are 0.003 +- 0.013 degrees apart
    r, v = orbit_state(G * (m_a + m_b + m_p), a_p, 0.0069, 318.0 * DEG, rng.uniform(0, 2 * math.pi),
            (90.0322 - 90.3401) * DEG)
    planet = Bodies.single("Kepler-16b", m_p, r, v)
    # Test-particle ring from inside the stability limit (~2.9 a_bin) outwards, as thick as debris
    # disks are (inclinations of 1-3 degrees). Circular speeds include the binary's time-averaged
    # quadrupole.
    n = scaled(1500, scale, 10)
    ring = PowerLawDisk(1.0, 1.0, 1.5 * a_bin, 7.0 * a_bin)
    q_coef = m_a * m_b / (m_a + m_b) ** 2 * (1 + 1.5 * e_bin ** 2)
    pos, vel = circular_disk(rng, n, ring, lambda R: np.sqrt(mu_bin / R * (1 + 0.75 * q_coef * (
            a_bin / R) ** 2)), inclination=1.5 * DEG)
    debris = Bodies.group("debris-", 0.0, pos, vel)
    bodies = Bodies.concat(stars, planet, debris).in_com_frame()
    pairs.append(BoundPair("Kepler-16AB", "Kepler-16b", a_p, 0.0069, G * (m_a + m_b + m_p),
            ("Kepler-16A", "Kepler-16B")))
    # Beyond the planet's chaotic zone (out to ~3.6 a_bin) the debris stays on its orbits
    outer = lambda b: np.flatnonzero(np.char.startswith(b.ids, "debris-")
            & (np.linalg.norm(b.pos, axis=1) > 4 * a_bin))
    return Scenario(bodies, "Kepler-16, the first known circumbinary planet: an orange and a red "
            "dwarf on a 41-day eccentric orbit, Saturn-mass Kepler-16b at 0.70 AU in an orbit "
            f"0.3 degrees from theirs, and a ring of {n} massless debris particles from 1.5 to 7 "
            "binary separations, inclined by 1-3 degrees. Debris inside the stability limit (~2.9 "
            "a_bin = 0.65 AU, right where the planet sits) is stirred into chaos and cleared "
            "within a few dozen binary orbits.",
            View(1.75 * AU), show_period=p_bin, show_seconds=2.5, softening=0.005 * AU,
            pairs=pairs, trails=1.0, theta=0.6, check_time=40 * p_bin,
            check=bound_fraction_check("outer debris", outer, ("Kepler-16A", "Kepler-16B")),
            tips=["The two stars and the planet are the bodies that never leave the centre."],
            styles={"debris": style("#c8b89a"), "Kepler-16A": style("#ffd9a0"),
                    "Kepler-16B": style("#ff9f6a")},
            # Their radii from the transits (Doyle et al. 2011), a debris particle as bright as
            # star A: with their 1,500 blocks the auto exposure's white point is the brightest's,
            # which a brighter star would set, dimming the debris
            reference_radius=0.6489 * R_SUN,
            body_data={"Kepler-16A": {"radius_m": 0.6489 * R_SUN},
                    "Kepler-16B": {"radius_m": 0.22623 * R_SUN},
                    "Kepler-16b": {"radius_m": 0.7538 * R_JUPITER}})


# ------------------------------------------------------------------------------------------------
# Scenarios: rings and disks (test particles around massive bodies, Barnes-Hut GPU)
# ------------------------------------------------------------------------------------------------
def relative_to(b, idx, center):
    """Positions and velocities of the bodies `idx` relative to `center` (a body's id, or a tuple of
    ids for their barycentre), and the centre's mass."""
    c = [b.index(name) for name in (center if isinstance(center, tuple) else (center,))]
    m = b.mass[c].sum()
    return b.pos[idx] - b.mass[c] @ b.pos[c] / m, b.vel[idx] - b.mass[c] @ b.vel[c] / m, m


def combined(*checks):
    """--verify checks one after the other."""
    return lambda init, final: [result for check in checks for result in check(init, final)]


def bound_fraction_check(label, idx_of, center, a_tolerance=0.1, required=0.98):
    """--verify check: the share of particles still orbiting `center` (a body's id, or a tuple of
    ids for their barycentre) with a similar semi-major axis."""
    names = center if isinstance(center, tuple) else (center,)

    def check(init, final):
        idx = idx_of(init)

        def axes(b):
            dr, dv, m = relative_to(b, idx, center)
            mu = G * (m + b.mass[idx])
            energy = 0.5 * (dv ** 2).sum(1) - mu / np.linalg.norm(dr, axis=1)
            return np.where(energy < 0, -mu / (2 * np.minimum(energy, -1e-300)), np.inf)

        kept = np.mean(np.abs(axes(final) / axes(init) - 1) < a_tolerance)
        return [(kept >= required, f"{kept:.2%} of the {label} still orbit {'+'.join(names)} "
                f"within {a_tolerance:.0%} of their semi-major axis (required {required:.1%})")]

    return check


def thickness_check(label, idx_of, center, tolerance=0.1, floor=0.0, bins=8):
    """--verify check: a disk's thickness, the RMS angle between its particles' orbits around
    `center` (as in bound_fraction_check()) and the mean orbit plane of the particles of the
    annulus they started in (`bins` of equal counts), which leaves out warps, changes by less than
    `tolerance` of itself or `floor` [rad] (for flat rings)."""
    def thickness(b, idx, group):
        normal = np.cross(*relative_to(b, idx, center)[:2])
        mean = np.array([normal[group == g].sum(0) for g in range(bins)])[group]
        angle = np.arctan2(np.linalg.norm(np.cross(normal, mean), axis=1), (normal * mean).sum(1))
        return math.sqrt(np.mean(angle ** 2))

    def check(init, final):
        idx = idx_of(init)
        r = np.linalg.norm(relative_to(init, idx, center)[0], axis=1)
        group = np.argsort(np.argsort(r)) * bins // len(idx)
        i0, i1 = thickness(init, idx, group), thickness(final, idx, group)
        allowed = max(tolerance * i0, floor)
        return [(abs(i1 - i0) < allowed, f"the {label} are {i0 / DEG:.3g} -> {i1 / DEG:.3g} deg "
                f"thick (RMS inclination to the mean plane of their annulus; allowed change "
                f"{allowed / DEG:.2g} deg)")]

    return check


def possessive(name):
    return name + ("'" if name.endswith("s") else "'s")


def relative_orbit(b, body, center):
    """The eccentricity vector, the angular momentum per unit mass and mu = G (m1 + m2) of body
    `body` around body `center` in state `b`."""
    i, k = b.index(body), b.index(center)
    r, v = b.pos[i] - b.pos[k], b.vel[i] - b.vel[k]
    mu = G * (b.mass[i] + b.mass[k])
    return ((v @ v - mu / np.linalg.norm(r)) * r - (r @ v) * v) / mu, np.cross(r, v), mu


def precession_check(body, center, allowed=0.03):
    """--verify check of relativity (a realism check: (initial, final, duration) -> results): the
    turn of the periapsis of `body` around the relativistic body `center` (its eccentricity
    vector's, about its orbit's pole) per orbit, within `allowed` of general relativity's 6 pi G
    (m1 + m2) / (c^2 a (1 - e^2)) from its initial elements. Compared at the same phase, after
    whole orbits, it leaves out the term's oscillations along the orbit."""
    def check(init, final, duration, body_data):
        e0, h0, mu = relative_orbit(init, body, center)
        e1, _, _ = relative_orbit(final, body, center)
        e = np.linalg.norm(e0)
        a = (h0 @ h0) / (mu * (1 - e * e))
        turn = math.atan2(np.cross(e0, e1) @ h0 / np.linalg.norm(h0), e0 @ e1)
        orbits = duration / orbital_period(mu, a)
        theory = 6 * math.pi * G * init.mass[init.index(center)] / (C ** 2 * a * (1 - e * e))
        ratio = turn / orbits / theory
        return [(abs(ratio - 1) < allowed, f"{possessive(body)} periapsis turned by "
                f"{turn / orbits / DEG * 60:.2f}' an orbit around {center} ({orbits:.2f} orbits), "
                f"{ratio:.4f} of general relativity's {theory / DEG * 60:.2f}' (allowed "
                f"{allowed:.0%})")]

    return check


def nodal_regression_check(body, center, entry, allowed=0.01):
    """--verify check of oblateness (a realism check: (initial, final, duration) -> results): the
    regression of the ascending node of `body`, a satellite of the oblate body `center` with the
    zonal harmonics of its Bodies `entry`, on its equator, within `allowed` of the rate n - nu of
    the field's circular frequency n and vertical one nu at the radius of the circular orbit with
    its angular momentum along the pole: in the equatorial plane n^2 = mu/r^3 (1 - sum (n + 1)
    P_n(0) J_n (R/r)^n) and nu^2 = mu/r^3 (1 - sum (n + 1)^2 P_n(0) J_n (R/r)^n), -3/2 n J2 (R/r)^2
    to first order. The node's short-period terms, about (nu - n) / n rad at each end, need a few
    weeks of regression to stay within it."""
    pole = unit_pole(entry)
    x = np.cross(pole, [1.0, 0.0, 0.0] if abs(pole[0]) < 0.9 else [0.0, 1.0, 0.0])
    x /= np.linalg.norm(x)
    y = np.cross(pole, x)

    def frequencies(mu, r):
        q = entry["radius_m"] / r
        terms = [(n, eval_legendre(n, 0.0) * j * q ** n) for n, j in enumerate(entry["zonal"], 2)]
        return math.sqrt(mu / r ** 3 * (1 - sum((n + 1) * t for n, t in terms))), math.sqrt(
                mu / r ** 3 * (1 - sum((n + 1) ** 2 * t for n, t in terms)))

    def check(init, final, duration, body_data):
        def node(b):
            h = relative_orbit(b, body, center)[1]
            return math.atan2(h @ x, -(h @ y))
        _, h, mu = relative_orbit(init, body, center)
        # h_z^2 = r^4 n^2: the radius of the circular orbit with the body's angular momentum
        r = brentq(lambda r: r ** 4 * frequencies(mu, r)[0] ** 2 - (h @ pole) ** 2,
                entry["radius_m"], 100 * np.linalg.norm(h) ** 2 / mu)
        n, nu = frequencies(mu, r)
        theory = (n - nu) * duration
        regressed = math.remainder(node(final) - node(init), 2 * math.pi)
        ratio = regressed / theory
        return [(abs(ratio - 1) < allowed, f"{possessive(body)} node regressed by "
                f"{-regressed / DEG:.2f} deg on {possessive(center)} equator in "
                f"{fmt_time(duration)}, {ratio:.4f} of the zonal "
                f"harmonics' {-theory / DEG:.2f} deg (allowed {allowed:.0%})")]

    return check


def ids_with_prefix(prefix):
    return lambda b: np.flatnonzero(np.char.startswith(b.ids, prefix))


def densest(pos, radius):
    """The densest part of a group of bodies (positions `pos`): the mean position within spheres
    shrinking around their median, down to a quarter of `radius` (Power et al. 2003)."""
    c = np.median(pos, 0)
    r = np.linalg.norm(pos - c, axis=1).max()
    while r > radius / 4:
        r *= 0.7
        near = np.linalg.norm(pos - c, axis=1) < r
        if near.sum() < 100:
            break
        c = pos[near].mean(0)
    return c


# Saturn's ring segments: inner, outer [km], relative particle surface density (~ optical depth)
SATURN_RING_SEGMENTS = [(66900, 74510, 0.02),  # D ring
        (74658, 91975, 0.12),  # C ring
        (91975, 117507, 1.00),  # B ring
        (117507, 122340, 0.07),  # Cassini Division
        (122340, 133410, 0.50),  # A ring, inside the Encke gap (Pan)
        (133740, 136485, 0.42),  # A ring between the Encke and Keeler (Daphnis) gaps
        (136530, 136775, 0.42)]  # A ring outer edge
SATURN_RING_INNER = SATURN_RING_SEGMENTS[0][0] * KM


def saturn_ring_radii(rng, n):
    """The radii [m] of `n` particles of Saturn's rings: the D, C, B and A rings with the Cassini
    Division and the Encke and Keeler gaps, by their surface densities, and the narrow F ring (a
    sixtieth of them)."""
    n_f = n // 60  # the narrow F ring
    area = np.array([w * (r2 ** 2 - r1 ** 2) for r1, r2, w in SATURN_RING_SEGMENTS])
    counts = np.floor((n - n_f) * area / area.sum()).astype(int)
    counts[2] += n - n_f - counts.sum()
    radii = []
    for (r1, r2, _), count in zip(SATURN_RING_SEGMENTS, counts):
        # ringlets and density waves: random radial modulation of the particle density
        waves = [(rng.uniform(300, 3000), rng.uniform(0, 2 * math.pi)) for _ in range(4)]
        got = []
        while sum(len(g) for g in got) < count:
            r = np.sqrt(rng.uniform(r1 ** 2, r2 ** 2, 2 * count + 100))
            mod = 1 + sum(0.18 * np.sin(2 * math.pi * r / lam + ph) for lam, ph in waves)
            got.append(r[rng.random(len(r)) * 1.8 < mod])
        radii.append(np.concatenate(got)[:count])
    radii.append(140220 + 25 * rng.standard_normal(n_f))  # F ring core
    return np.concatenate(radii) * KM


@scenario("saturn-rings", "disks",
        "Saturn's rings with their gaps, shepherd moons and major moons (250k bodies)")
def saturn_rings(rng, scale, realism=()):
    saturn = mass_from_gm(PLANET_GM["Saturn"])
    # Saturn's zonal harmonics about its pole, +z. With the realism option oblateness the rings and
    # moons are placed on the circles of its oblate field, else on Newton's: the other field's
    # would be epicycles up to ~1000 km wide, which fill the gaps.
    data = body_entry("Saturn", pole=(0.0, 0.0, 1.0))
    circular_mu = (lambda mu, r: equatorial_mu(mu, data, r)) if "oblateness" in realism else (
            lambda mu, r: mu)
    # The x-y plane is Saturn's equator. Small moons: name, a [km], e, inclination to the equator
    # [deg], mass [kg]
    small = [("Pan", 133584, 0.0, 0.0001, 4.95e15), ("Daphnis", 136505, 0.0, 0.0036, 7.7e13),
            ("Atlas", 137670, 0.0012, 0.003, 6.6e15),
            ("Prometheus", 139380, 0.0022, 0.008, 1.595e17),
            ("Pandora", 141720, 0.0042, 0.050, 1.371e17),
            ("Epimetheus", 151422, 0.0098, 0.335, 5.266e17),
            ("Janus", 151472, 0.0068, 0.165, 1.8975e18)]
    # The major moons: name, a [km], e, inclination to the equator [deg]
    major = [("Mimas", 185539, 0.0196, 1.574), ("Enceladus", 237948, 0.0047, 0.009),
            ("Tethys", 294619, 0.0001, 1.091), ("Dione", 377396, 0.0022, 0.019),
            ("Rhea", 527108, 0.0013, 0.345), ("Titan", 1221870, 0.0288, 0.349),
            ("Hyperion", 1481010, 0.1230, 0.43), ("Iapetus", 3560820, 0.0286, 15.47)]
    gm = dict(MOONS["Saturn"])
    moons = [Orbiter(n, m, a * KM, e, rng.uniform(0, 2 * math.pi), rng.uniform(0, 2 * math.pi),
            i * DEG, rng.uniform(0, 2 * math.pi)) for n, a, e, i, m in small]
    moons += [Orbiter(n, mass_from_gm(gm[n]), a * KM, e, rng.uniform(0, 2 * math.pi),
            rng.uniform(0, 2 * math.pi), i * DEG, rng.uniform(0, 2 * math.pi))
            for n, a, e, i in major]
    system, pairs = build_system("Saturn", saturn, moons, circular_mu)
    s = system.index("Saturn")

    n = scaled(250_000, scale, 1000)
    r = saturn_ring_radii(rng, n)
    th = rng.uniform(0, 2 * math.pi, len(r))
    v = np.sqrt(circular_mu(G * saturn, r) / r)
    ring = Bodies.group("ring-", 0.0, planar(np.stack([r * np.cos(th), r * np.sin(th)], -1)),
            planar(np.stack([-v * np.sin(th), v * np.cos(th)], -1)))
    bodies = Bodies.concat(system, ring.moved(system.pos[s], system.vel[s])).in_com_frame()
    mimas = major[0][1] * KM
    return Scenario(bodies, f"Saturn with {n:,} ring particles (D, C, B and A rings, the "
            "Cassini Division, the Encke and Keeler gaps with Pan and Daphnis inside them, and "
            "the narrow F ring between its shepherds Prometheus and Pandora), co-orbital Janus "
            "and Epimetheus, and Saturn's eight major moons out to Iapetus. The rings lie flat in "
            "Saturn's equator (the x-y plane), and the moons' orbits are tilted to it by their "
            "real inclinations: Mimas' by 1.6 degrees, Iapetus' by 15. With oblateness (a realism "
            "option), Saturn's zonal harmonics (J2 to J6, measured by Cassini) turn the moons' "
            "nodes back round its pole, Mimas' in a year and Iapetus' in millennia, and leave "
            "the rings flat; without it the moons keep their nodes. Ring particles are "
            "massless; moons have their real masses.", View(1.6e8, elevation=25),
            show_period=orbital_period(G * saturn, mimas), show_seconds=12,
            dt_max=orbital_period(G * saturn, SATURN_RING_INNER) / STEPS_PER_ORBIT, pairs=pairs,
            # 20 days: over Mimas' 21 orbits its node regresses by 20 degrees, enough to tell J4
            # and J6 (1.5%) from its short-period terms (0.15 degrees)
            trails=0.4, theta=0.6, check_time=20 * DAY,
            # The moons and the forces' rounding lift ring particles by tens of metres over the
            # check time
            check=combined(bound_fraction_check("ring particles", ids_with_prefix("ring-"),
                    "Saturn", a_tolerance=0.01, required=0.999),
                    thickness_check("ring particles", ids_with_prefix("ring-"), "Saturn",
                            floor=0.001 * DEG)),
            realism_checks=[(("oblateness",), nodal_regression_check("Mimas", "Saturn", data))],
            tips=["Zoom into the outer A ring for Pan and Daphnis in their gaps, and the F ring "
                    "with Prometheus and Pandora.",
                    "Janus and Epimetheus share an orbit and swap places every ~4 years.",
                    "Turn the rings edge-on (left-drag) and they all but vanish: the real ones "
                    "are about ten metres thick. U looks straight down on them."],
            styles={"ring": style("#e8dcc0"), "Saturn": style("#ead39a"),
                    "Titan": style("#e8a85c")},
            # A ring particle is a body of 150 km, which makes Saturn's disc a little dimmer than
            # its B ring, as the real ones are (at 1,000 km it was black beside them); Mimas 1.7
            reference_radius=150 * KM,
            body_data={"Saturn": data} | {m.name: body_entry(m.name) for m in moons},
            realism=realism,
            # bench, GPU, 19.3k steps/s without, 7.0k with (13.4k and 17.4k every 4 and 16
            # steps: the pass over the ring particles for Saturn takes 91 us, the step without it
            # 52); Mimas' node 1.004 of the theory at every interval (the --verify check). Rings
            # and moons placed for the other field are 60 to 90 times thicker after 20 days
            # (0.0003-0.00044 degrees against 5e-6).
            realism_options=[RealismOption("oblateness", "Oblateness", 0.36, "Mimas' node "
                    "regresses 20\u00b0 in 20 days, not 0.02\u00b0, as theory says",
                    caveat=(
                            "Its rings and moons were placed on the circles of Saturn's oblate "
                            "field, which are epicycles ~1,000 km wide without it: they fill the "
                            "gaps. For rings built without it, generate it again without "
                            "--realism." if "oblateness" in realism else
                            "Its rings and moons were placed on Newton's circles, which are "
                            "epicycles ~1,000 km wide in Saturn's oblate field: they fill the "
                            "gaps. For rings built for it, generate it with --realism "
                            "oblateness."))],
            realism_intervals=[(1, ""),
                    (4, "Mimas' node regresses 20\u00b0 in 20 days, as every step"),
                    (16, "Mimas' node regresses 20\u00b0 in 20 days, as every step")])


@scenario("binary-black-hole", "disks",
        "Two supermassive black holes clearing a cavity in a 100k-particle disk")
def binary_black_hole(rng, scale):
    m1, m2 = 7.5e7 * M_SUN, 2.5e7 * M_SUN
    a, e = 0.02 * PC, 0.3
    mu = G * (m1 + m2)
    holes, pairs = build_system("BH-1", m1, [Orbiter("BH-2", m2, a, e, 0.0, math.pi)])
    n = scaled(100_000, scale, 1000)
    disk = PowerLawDisk(1.0, 1.0, 1.6 * a, 7.0 * a)
    q_coef = m1 * m2 / (m1 + m2) ** 2 * (1 + 1.5 * e * e)
    # In the binary's plane, 5% as thick as wide
    pos, vel = circular_disk(rng, n, disk, lambda R: np.sqrt(mu / R * (1 + 0.75 * q_coef * (
            a / R) ** 2)), inclination=0.05)
    bodies = Bodies.concat(holes, Bodies.group("gas-", 0.0, pos, vel)).in_com_frame()
    eps = 0.08 * a
    P = orbital_period(mu, a)
    binary = ("BH-1", "BH-2")

    def cavity_check(init, final):
        def inside(b):  # the share of the gas within 2 binary separations of the binary
            d = relative_to(b, ids_with_prefix("gas-")(b), binary)[0]
            return np.mean(np.linalg.norm(d, axis=1) < 2 * a)
        f0, f1 = inside(init), inside(final)
        return [(f1 < 0.5 * f0, f"the binary cleared a cavity: {f0:.1%} -> {f1:.1%} of the gas "
                "within 2 separations of it (required: half or less)")]
    # Beyond the binary's reach (~3.4 separations, Holman & Wiegert 1999) the disk keeps its shape
    outer = lambda b: np.flatnonzero(np.char.startswith(b.ids, "gas-")
            & (np.linalg.norm(b.pos, axis=1) > 4 * a))
    return Scenario(bodies, "A 3:1 pair of supermassive black holes (1e8 solar masses in "
            "total, e = 0.3, 26-year orbit) inside a disk of 100,000 massless gas clouds in their "
            "orbital plane, 5% as thick as wide. The binary cannot hold material closer than ~2-3 "
            "separations: the inner disk is flung into spiral streams and a lopsided cavity "
            "opens, as in simulations of circumbinary accretion, and the clouds the black holes "
            "scatter are thrown out of the disk's plane too.", View(7.4 * a, elevation=35),
            show_period=P, show_seconds=3, softening=eps,
            dt_max=0.2 * math.sqrt(eps ** 3 / (G * m1)), pairs=pairs, trails=0.5, theta=0.6,
            check_time=15 * P, softening_tolerance=0.15,  # binary precesses a bit
            check=combined(cavity_check, thickness_check("gas clouds beyond 4 separations",
                    outer, binary)),
            tips=["Press V twice for the Doppler colours: the side of the disk moving away turns "
                    "red, the side coming closer blue.",
                    "Turn the disk edge-on (left-drag) to see the scattered clouds puff it up "
                    "around the cavity."],
            styles={"gas": style("#ffb070")})


def small_bodies(rng, system, pairs, n):
    """`n` massless small bodies of the Solar System `system` (solar_system_at(), with its bound
    `pairs`), in its frame: the main belt with its Kirkwood gaps (55%), the Hildas (4%), Jupiter's
    Trojans (9%) and the Kuiper belt (32%), on orbits inclined to the invariable plane."""
    sun = system.index("Sun")
    jup = system.index("Jupiter")
    nep = system.index("Neptune")
    # The small bodies' orbits are inclined to the invariable plane (normal to the system's angular
    # momentum, 1.6 degrees from the ecliptic), about which the planets turn them, and their
    # longitudes are measured in it
    L = angular_momentum(system)[0]
    to_ecliptic = euler_rotation(math.atan2(L[0], -L[1]), math.atan2(math.hypot(L[0], L[1]), L[2]),
            0.0)
    lam_of = lambda i: math.atan2(*((system.pos[i] - system.pos[sun]) @ to_ecliptic)[1::-1])
    tilts = lambda sigma: (rng.rayleigh(sigma * DEG), rng.uniform(0, 2 * math.pi, len(sigma)))
    counts = particle_counts(n, [0.55, 0.04, 0.09, 0.32])
    mu_sun = G * M_SUN
    parts = []

    # Main belt with the Kirkwood gaps at the 3:1, 5:2, 7:3 and 2:1 resonances with Jupiter
    a = rng.uniform(2.1, 3.28, 3 * counts[0])
    for gap, half in ((2.502, 0.025), (2.825, 0.015), (2.958, 0.01)):
        a = a[np.abs(a - gap) > half]
    a = a[:counts[0]] * AU
    e = np.minimum(rng.rayleigh(0.09, counts[0]), 0.3)
    inc, node = tilts(np.full(counts[0], 7.5))
    r, v = orbit_state(mu_sun, a, e, rng.uniform(0, 2 * math.pi, counts[0]),
            rng.uniform(0, 2 * math.pi, counts[0]), inc, node)
    parts.append(Bodies.group("mainbelt-", 0.0, r, v))

    # Hildas: 3:2 resonance with Jupiter, conjunctions at perihelion (3 L_J - 2 L - varpi ~ 0)
    k = counts[1]
    a = rng.uniform(3.85, 4.05, k) * AU
    e = rng.uniform(0.08, 0.28, k)
    varpi = rng.uniform(0, 2 * math.pi, k)
    phi = rng.uniform(-40, 40, k) * DEG
    lam = (3 * lam_of(jup) - varpi - phi) / 2 + math.pi * rng.integers(0, 2, k)
    inc, node = tilts(np.full(k, 7.0))
    r, v = orbit_state(mu_sun, a, e, varpi - node, lam - varpi, inc, node)
    parts.append(Bodies.group("hilda-", 0.0, r, v))

    # Jupiter Trojans: tadpole orbits around L4 (60 deg ahead of Jupiter) and L5 (60 behind)
    k = counts[2]
    a_j = next(p.a for p in pairs if p.secondary == "Jupiter")
    a = a_j * (1 + 0.003 * rng.standard_normal(k))
    e = rng.uniform(0, 0.08, k)
    varpi = rng.uniform(0, 2 * math.pi, k)
    lam = lam_of(jup) + np.where(rng.random(k) < 0.6, 60, -60) * DEG + rng.uniform(-18, 18,
            k) * DEG
    inc, node = tilts(np.full(k, 13.0))
    r, v = orbit_state(G * (M_SUN + system.mass[jup]), a, e, varpi - node, lam - varpi, inc, node)
    parts.append(Bodies.group("trojan-", 0.0, r, v))

    # Kuiper belt: cold and hot classical objects, plutinos (3:2 with Neptune, aphelion at
    # conjunction) and the scattered disk
    k = counts[3]
    kind = rng.choice(4, k, p=[0.35, 0.25, 0.25, 0.15])
    classical, plutino = kind < 2, kind == 2
    a = np.where(classical, rng.uniform(42, 48, k), np.where(plutino, rng.uniform(39.2, 39.6, k),
            rng.uniform(50, 150, k)))
    q = rng.uniform(30, 38, k)
    e = np.where(classical, rng.uniform(0, 0.1, k), np.where(plutino, rng.uniform(0.1, 0.3, k),
            1 - q / a))
    varpi = rng.uniform(0, 2 * math.pi, k)
    lam = rng.uniform(0, 2 * math.pi, k)
    phi = rng.uniform(140, 220, k) * DEG
    lam = np.where(plutino, (phi + 2 * lam_of(nep) + varpi) / 3 + 2 * math.pi / 3 * rng.integers(
            0, 3, k), lam)
    inc, node = tilts(np.array([2.0, 15.0, 10.0, 15.0])[kind])
    r, v = orbit_state(G * system.total_mass, a * AU, e, varpi - node, lam - varpi, inc, node)
    kuiper = Bodies.group("kuiper-", 0.0, r, v).turned(to_ecliptic)

    inner = Bodies.concat(*parts).turned(to_ecliptic).moved(system.pos[sun], system.vel[sun])
    return Bodies.concat(inner, kuiper)


# The small bodies' colours: the main belt, the Hildas, the Trojans and the Kuiper belt
SMALL_BODY_COLORS = {"mainbelt": "#c9b79c", "hilda": "#ffb36b", "trojan": "#7fe0b0",
        "kuiper": "#8fb8ff"}


@scenario("solar-system-belts", "disks",
        "Planets plus the asteroid belt, Hildas, Trojans and Kuiper belt (50k bodies)")
def solar_system_belts(rng, scale):
    system, pairs = solar_system_at(HORIZONS_J2000, BARYCENTRES_J2000, moons=False)
    n = scaled(50_000, scale, 1000)
    bodies = Bodies.concat(system, small_bodies(rng, system, pairs, n)).in_com_frame()
    T_j = orbital_period(G * M_SUN, next(p.a for p in pairs if p.secondary == "Jupiter"))
    return Scenario(bodies, f"The Solar System at J2000 with {n:,} small bodies: the main "
            "asteroid belt with its Kirkwood gaps, the Hilda group in 3:2 resonance with "
            "Jupiter, Jupiter's Trojan swarms at L4 and L5, and the Kuiper belt (cold and hot "
            "classical objects, Plutinos in 3:2 resonance with Neptune, scattered disk), as thick "
            "as the real ones: their orbits are inclined to the invariable plane by typically 2 "
            "degrees (the cold classical objects) to 15 (the hot ones). Planets carry their "
            "moons' mass; small bodies are massless.", View(5.8 * AU, elevation=30),
            show_period=T_j, show_seconds=40, pairs=pairs, trails=0.3, theta=0.6,
            check_time=T_j, check=combined(bound_fraction_check("main-belt asteroids",
                    ids_with_prefix("mainbelt-"), "Sun", required=0.98),
                    thickness_check("main-belt asteroids", ids_with_prefix("mainbelt-"), "Sun")),
            tips=["The Trojan swarms ride 60 degrees ahead of and behind Jupiter.",
                    "Zoom out (mouse wheel) for the Kuiper belt at 30-50 AU.",
                    "Turn the view edge-on (left-drag) to compare the belts' thickness: the "
                    "Trojans are the puffiest, the cold classical Kuiper belt the flattest."],
            styles=PLANET_STYLES | {group: style(color)
                    for group, color in SMALL_BODY_COLORS.items()})


# The share of the light falling on Saturn's B ring that it blocks (a normal optical depth of 1.6),
# which SATURN_RING_SEGMENTS' densities are relative to
SATURN_B_RING_COVERAGE = 0.8

# The other giant planets' rings: inner and outer radius [km], normal optical depth, and the RMS
# inclination of their particles' orbits to the planet's equator [deg] (a thick ring's).
# Jupiter's (Ockert-Bell et al. 1999, Burns et al. 1999: dust off its small inner moons): the
# halo, a torus 12,500 km thick, the main ring, and the gossamer rings of Amalthea and Thebe, as
# thick as those moons' orbits are inclined.
# Uranus' ten narrow rings (French et al. 1991, mean widths): 6, 5, 4, alpha, beta, eta, gamma,
# delta, lambda and epsilon, by far the widest.
# Neptune's (Porco et al. 1995): Galle, Le Verrier, Lassell and Adams.
PLANET_RINGS = {
    "Jupiter": [(92_000, 122_500, 1e-6, 3.0), (122_500, 129_000, 5.9e-6, 0.0),
            (129_000, 182_000, 1e-7, 0.37), (129_000, 226_000, 3e-8, 1.09)],
    "Uranus": [(41_836, 41_838, 0.3, 0.0), (42_232.5, 42_235.5, 0.5, 0.0),
            (42_568.5, 42_571.5, 0.3, 0.0), (44_714.5, 44_721.5, 0.4, 0.0),
            (45_656.5, 45_665.5, 0.3, 0.0), (47_174, 47_176, 0.3, 0.0),
            (47_625, 47_629, 1.5, 0.0), (48_297.5, 48_302.5, 0.5, 0.0),
            (50_022, 50_024, 0.1, 0.0), (51_120, 51_178, 1.5, 0.0)],
    "Neptune": [(40_900, 42_900, 1e-4, 0.0), (53_145, 53_255, 6.2e-3, 0.0),
            (53_255, 57_200, 1e-4, 0.0), (62_915, 62_950, 0.011, 0.0)],
}
# The arcs of Neptune's Adams ring (Fraternite, Egalite, Liberte, Courage): the ring's index in
# PLANET_RINGS, the share of its particles in them (they are about ten times as dense as the rest
# of it), and where each is along the ring and how long [deg]
ADAMS_ARCS = (3, 1 / 3, [(0.0, 9.6), (12.5, 4.1), (26.0, 4.1), (34.0, 1.0)])
# Jupiter's and Neptune's rings are dust, a millionth and a thousandth as bright as their planets:
# beside them, nothing of them would show. solar-system-full draws them as if they were this many
# times as dense (their optical depths), and their particles with an albedo of 0.2 (the dust's is
# about 0.05, but it scatters forward much of the light it takes, which a Lambert sphere doesn't),
# which makes Jupiter's main ring and halo and Neptune's Adams and Le Verrier rings faintly
# visible: a few hundredths as bright as their planets' discs.
RING_DENSER = {"Jupiter": 3000, "Neptune": 10}


def covered_area(rings, denser=1):
    """The area [m^2] that `rings` (as PLANET_RINGS') cover: each one's own times the share of the
    light it blocks, 1 - exp(-optical depth), their optical depths `denser` times what they
    are."""
    return np.array([math.pi * ((r2 * KM) ** 2 - (r1 * KM) ** 2) * -math.expm1(-denser * tau)
            for r1, r2, tau, _ in rings])


def equatorial_frame(pole):
    """The rotation matrix from a body's equatorial frame (z along its unit `pole`) to the
    reference frame."""
    pole = np.asarray(pole, float)
    x = np.cross([0.0, 0.0, 1.0], pole)
    x = x / np.linalg.norm(x) if np.linalg.norm(x) > 1e-12 else np.array([1.0, 0.0, 0.0])
    return np.stack([x, np.cross(pole, x), pole], -1)


def ring_states(rng, n, mu, pole, rings, arcs=None, denser=1):
    """The positions and velocities of `n` massless particles of the `rings` (as PLANET_RINGS') of
    a body of mu = G m with the spin axis `pole`, from it: on circular orbits that go round with
    its spin, in its equator but for the rings with an inclination, shared among the rings by the
    area each covers (covered_area(), `denser` as there), so that every particle stands for the
    same cross-section. `arcs`: as ADAMS_ARCS."""
    covered = covered_area(rings, denser)
    counts = np.floor(n * covered / covered.sum()).astype(int)
    counts[np.argmax(covered)] += n - counts.sum()
    parts = []
    for k, ((r1, r2, _, inclination), count) in enumerate(zip(rings, counts)):
        r = np.sqrt(rng.uniform((r1 * KM) ** 2, (r2 * KM) ** 2, count))
        longitude = rng.uniform(0, 2 * math.pi, count)
        if arcs and arcs[0] == k:
            _, share, spans = arcs
            lengths = np.array([length for _, length in spans])
            span = rng.choice(len(spans), count, p=lengths / lengths.sum())
            start, length = np.array(spans)[span].T
            longitude = np.where(rng.random(count) < share,
                    (start + length * rng.random(count)) * DEG, longitude)
        inc = rng.rayleigh(inclination * DEG, count) if inclination else np.zeros(count)
        node = rng.uniform(0, 2 * math.pi, count)
        parts.append(orbit_state(mu, r, 0.0, 0.0, longitude - node, inc, node))
    pos, vel = (np.concatenate(x) for x in zip(*parts))
    turn = equatorial_frame(pole)
    return pos @ turn.T, vel @ turn.T


# What solar-system-full's small bodies are as bright as together: this many bodies of the
# reference radius (solar-system-belts' count), however many particles they are
SMALL_BODY_LIGHT = 50_000


@scenario("solar-system-full", "disks",
        "The Solar System with its moons, the four giants' rings and the belts (1M bodies)")
def solar_system_full(rng, scale):
    system, pairs = solar_system_at(HORIZONS_J2000, BARYCENTRES_J2000)
    n = scaled(1_000_000, scale, 4000) - len(system)
    n_rings = n // 2  # half of the particles for the rings, half for the belts
    n_saturn, n_uranus, n_dust = particle_counts(n_rings, [0.89, 0.06, 0.05])
    mu = {planet: G * system.mass[system.index(planet)] for planet in ("Saturn", *PLANET_RINGS)}
    pole = {planet: rotation(planet, J2000_EPOCH)[0] for planet in mu}

    def around(planet, pos, vel):  # from the planet's frame to the system's
        k = system.index(planet)
        return pos + system.pos[k], vel + system.vel[k]

    # Saturn's, as saturn-rings'
    r = saturn_ring_radii(rng, n_saturn)
    longitude = rng.uniform(0, 2 * math.pi, n_saturn)
    v = np.sqrt(mu["Saturn"] / r)
    turn = equatorial_frame(pole["Saturn"])
    saturn_ring = Bodies.group("saturn-ring-", 0.0, *around("Saturn",
            planar(np.stack([r * np.cos(longitude), r * np.sin(longitude)], -1)) @ turn.T,
            planar(np.stack([-v * np.sin(longitude), v * np.cos(longitude)], -1)) @ turn.T))
    saturn_covered = sum(SATURN_B_RING_COVERAGE * w * math.pi * ((r2 * KM) ** 2 - (r1 * KM) ** 2)
            for r1, r2, w in SATURN_RING_SEGMENTS)
    uranus_ring = Bodies.group("uranus-ring-", 0.0, *around("Uranus", *ring_states(rng, n_uranus,
            mu["Uranus"], pole["Uranus"], PLANET_RINGS["Uranus"])))
    # Jupiter's and Neptune's dust, one group (a legend row: at 1600x900 a seventh doesn't fit
    # under the stats' Date row), denser than it is so that it shows (RING_DENSER): their
    # particles shared by the areas they cover so, so that each stands for the same cross-section
    dust = {planet: covered_area(PLANET_RINGS[planet], RING_DENSER[planet]).sum()
            for planet in ("Neptune", "Jupiter")}
    n_neptune = round(n_dust * dust["Neptune"] / sum(dust.values()))
    dust_states = [around(planet, *ring_states(rng, count, mu[planet], pole[planet],
            PLANET_RINGS[planet], ADAMS_ARCS if planet == "Neptune" else None,
            RING_DENSER[planet]))
            for planet, count in (("Neptune", n_neptune), ("Jupiter", n_dust - n_neptune))]
    dust_ring = Bodies.group("dust-ring-", 0.0, *(np.concatenate(x) for x in zip(*dust_states)))
    # A ring particle as a sphere of the cross-section it stands for
    ring_radius = lambda covered, count: math.sqrt(covered / count / math.pi)

    belts = small_bodies(rng, system, pairs, n - n_rings)
    # The Hildas with the main belt, numbered on from it, so that the legend has a row for every
    # group
    hildas = np.char.startswith(belts.ids, "hilda-")
    numbers = np.char.startswith(belts.ids, "mainbelt-").sum() + np.arange(hildas.sum())
    belts.ids = belts.ids.astype(object)
    belts.ids[hildas] = np.char.add("mainbelt-", numbers.astype(str))
    belts.ids = belts.ids.astype(str)
    small_radius = SOLAR_SYSTEM_REFERENCE_RADIUS * math.sqrt(SMALL_BODY_LIGHT / len(belts))
    bodies = Bodies.concat(system, saturn_ring, uranus_ring, dust_ring, belts).in_com_frame()

    inner = {"Saturn": SATURN_RING_INNER} | {planet: min(r1 for r1, _, _, _ in rings) * KM
            for planet, rings in PLANET_RINGS.items()}
    dt_planet = min(inner, key=lambda planet: orbital_period(mu[planet], inner[planet]))
    io_period = orbital_period(mu["Jupiter"], next(p.a for p in pairs if p.secondary == "Io"))
    key = lambda group: legend_key(bodies, group)
    return Scenario(bodies, "The Solar System at J2000 as in solar-system (the Sun, the planets, "
            "their 26 major moons, the dwarf planets and Halley's comet, from JPL Horizons), with "
            f"{n:,} massless particles: the rings of the four giant planets, each in its planet's "
            "equator (Saturn's D to A rings with the Cassini Division and the F ring, Uranus' ten "
            "narrow rings round a planet tipped on its side, Neptune's with the arcs of the Adams "
            "ring, and Jupiter's halo, main and gossamer rings), and the small bodies of "
            "solar-system-belts (the main belt with its Kirkwood gaps and the Hildas, Jupiter's "
            "Trojans and the Kuiper belt). A ring particle stands for its share of the area its "
            "ring covers, so Saturn's rings are about as bright as its disc, as the real ones, "
            "and Uranus' thin dark threads. Jupiter's and Neptune's are dust, a millionth and a "
            "thousandth as bright as their planets: they are drawn "
            f"{RING_DENSER['Jupiter']:,} and {RING_DENSER['Neptune']} times as dense as they are, "
            "so that they show faintly beside them. "
            "In the Sun's light the planets' shadows fall across their rings and moons, and "
            "Saturn's rings' on Saturn. "
            f"The small bodies are together as bright as {SMALL_BODY_LIGHT:,} bodies 200 km "
            "across. The timestep resolves the inner edge of Jupiter's halo and of Saturn's D "
            "ring, orbits of 4.3 and 4.9 hours: a few hours pass in a second, so this is a "
            "scenario to fly through (Tab), not to watch the planets go round.",
            View(6 * AU, elevation=30), show_period=io_period, show_seconds=6,
            dt_max=orbital_period(mu[dt_planet], inner[dt_planet]) / STEPS_PER_ORBIT,
            dt_max_reason=f"{possessive(dt_planet)} innermost ring", pairs=pairs, trails=0.3,
            theta=0.6, check_time=20 * DAY,
            check=combined(*(bound_fraction_check(f"ring particles of {planet}",
                    ids_with_prefix(f"{planet.lower()}-ring-"), planet, a_tolerance=0.01,
                    required=0.999) for planet in ("Saturn", "Uranus")),
                    thickness_check("ring particles of Saturn", ids_with_prefix("saturn-ring-"),
                            "Saturn", floor=0.001 * DEG),
                    bound_fraction_check("main-belt asteroids and Hildas",
                            ids_with_prefix("mainbelt-"), "Sun", required=0.98)),
            tips=["Right-click Saturn and press Z to frame it, which follows it: its rings, "
                    "and the moons out to Titan (K draws the trails around it, which smooths "
                    "the rings). Uranus' rings stand almost upright, round its equator.",
                    "Tab flies: the wheel sets the speed, which slows down enough to fly through "
                    "the rings. The grid (G) is the ecliptic.",
                    "Uranus' rings are dark threads, and Jupiter's and Neptune's faint ones, "
                    "though far denser than the real dust: ] brightens the view, Ctrl+Up lifts "
                    "faint light.",
                    f"{key('mainbelt')} and {key('kuiper')} hide the main belt and the Kuiper "
                    "belt (the legend's keys); zoom out for the Kuiper belt at 30-50 AU."],
            styles=PLANET_STYLES | {
                    # Ice, as Saturn's inner moons (ALBEDOS: Mimas 0.96, Tethys 1.23, Rhea 0.95):
                    # the B ring, whose particles shadow and hide each other, then comes out
                    # about as bright as Saturn's disc
                    "saturn-ring": style("#e8dcc0", albedo=1.0,
                            radius=ring_radius(saturn_covered, n_saturn - n_saturn // 60)),
                    "uranus-ring": style("#aab4b8", albedo=0.05, radius=ring_radius(
                            covered_area(PLANET_RINGS["Uranus"]).sum(), n_uranus)),
                    "dust-ring": style("#c0aea0", albedo=0.2,
                            radius=ring_radius(sum(dust.values()), n_dust)),
                    "mainbelt": style(SMALL_BODY_COLORS["mainbelt"], albedo=0.1,
                            radius=small_radius),
                    "trojan": style(SMALL_BODY_COLORS["trojan"], albedo=0.07,
                            radius=small_radius),
                    "kuiper": style(SMALL_BODY_COLORS["kuiper"], albedo=0.1,
                            radius=small_radius)},
            body_data=solar_system_data(J2000_EPOCH),
            reference_radius=SOLAR_SYSTEM_REFERENCE_RADIUS, epoch=J2000_EPOCH,
            # Two stops under the automatic exposure, which the main belt sets in the starting
            # view and Saturn's rings in a view of them: at it they are as bright as white
            # allows, the belt a cream band that drowns the planets inside it
            exposure_ev=-2.0,
            # As solar-system's: without their planets' oblateness
            precessing=("Miranda", "Proteus"))


@scenario("stellar-flyby", "disks", "A passing star tears through two debris disks (90k bodies)")
def stellar_flyby(rng, scale):
    m_a, m_b = M_SUN, 0.6 * M_SUN
    eps = 0.5 * AU
    planets = [Orbiter("A-planet-1", 95 * M_EARTH, 11 * AU, 0.02, rng.uniform(0, 2 * math.pi),
            rng.uniform(0, 2 * math.pi)), Orbiter("A-planet-2", 17 * M_EARTH, 18 * AU, 0.01,
            rng.uniform(0, 2 * math.pi), rng.uniform(0, 2 * math.pi))]
    star_a, pairs = build_system("Star-A", m_a, planets)
    n = scaled(90_000, scale, 1000)
    n_a = 2 * n // 3
    # Debris disks 5% as thick as wide
    pos, vel = circular_disk(rng, n_a, PowerLawDisk(1.0, 1.0, 25 * AU, 100 * AU),
            lambda R: np.sqrt(G * star_a.total_mass / R), inclination=0.05)
    disk_a = Bodies.concat(star_a, Bodies.group("disk-A-", 0.0, pos, vel))
    pos, vel = circular_disk(rng, n - n_a, PowerLawDisk(1.0, 1.0, 10 * AU, 50 * AU),
            lambda R: np.sqrt(G * m_b / R), inclination=0.05)
    # Parabolic, prograde encounter on an orbit tilted by 45 degrees to star A's disk (the x-y
    # plane), in which star B's disk lies
    tilt = 45 * DEG
    disk_b = Bodies.concat(Bodies.single("Star-B", m_b), Bodies.group("disk-B-", 0.0, pos,
            vel)).turned(euler_rotation(0.0, tilt, 0.0))
    bodies = place_parabolic(disk_a, disk_b, 120 * AU, 650 * YEAR, inclination=tilt).in_com_frame()

    def inside(prefix, star, radius):  # a disk's particles within `radius` of its star
        def idx_of(b):
            idx = ids_with_prefix(prefix)(b)
            return idx[np.linalg.norm(relative_to(b, idx, star)[0], axis=1) < radius]
        return idx_of
    return Scenario(bodies, "A Sun-like star with two giant planets and a 25-100 AU debris "
            f"disk meets a 0.6 solar-mass star with its own disk ({n:,} massless particles in "
            "total), on a parabolic, prograde orbit tilted by 45 degrees to the first disk, in "
            "the plane of its own (closest approach 120 AU after ~650 years). The encounter "
            "pulls out tidal tails and a bridge, and the stars steal each other's debris, as in "
            "models of stellar flybys in birth clusters: the passing star's disk is torn apart in "
            "its plane, while the first disk warps, its outer parts tilting by up to 10 degrees, "
            "and loses its debris out of its plane.", View(330 * AU, elevation=30),
            show_period=1600 * YEAR, show_seconds=60, softening=eps, pairs=pairs, trails=0.4,
            theta=0.6, check_time=1600 * YEAR,
            # The passing star tilts the planets' orbits by 0.6 and 1.2 degrees
            inclination_tolerance=3 * DEG,
            check=combined(thickness_check("disk-A particles within 40 AU of their star",
                    inside("disk-A-", "Star-A", 40 * AU), "Star-A"),
                    thickness_check("disk-B particles within 25 AU of their star",
                    inside("disk-B-", "Star-B", 25 * AU), "Star-B")),
            tips=["The stars pass each other ~650 years in. Turn the view (left-drag) to watch "
                    "the first disk warp out of its plane."],
            styles={"disk-A": style("#8ab4ff"), "disk-B": style("#ffb36b"),
                    "Star-A": style("#fff0d0"), "Star-B": style("#ffd0a0")},
            # The Sun-like star's radius, a main-sequence star of 0.6 solar masses', and Saturn's
            # and Neptune's for the planets of their masses
            # A debris particle a body a tenth of the Sun's size: the stars 100 and 36 times as
            # bright
            reference_radius=0.1 * R_SUN,
            body_data={"Star-A": {"radius_m": R_SUN}, "Star-B": {"radius_m": 0.6 * R_SUN},
                    "A-planet-1": {"radius_m": 58232.0 * KM},
                    "A-planet-2": {"radius_m": 24622.0 * KM}})


@scenario("protoplanetary-disk", "disks",
        "A massive young disk around a star grows spiral arms (self-gravitating, 200k bodies)")
def protoplanetary_disk(rng, scale):
    star = M_SUN
    disk = PowerLawDisk(0.25 * M_SUN, 1.0, 5 * AU, 100 * AU)
    # About the particles' mean spacing at 20-30 AU, and below the disk's thickness beyond 10 AU
    eps = 0.5 * AU
    fld = RadialField([disk], eps, point_mass=star)
    n = scaled(200_000, scale, 1000)
    # The vertical dispersion makes the disk 5% as thick as wide where the star's pull dominates;
    # its own gravity holds it thinner further out (2% at 90 AU). Thickness dilutes the disk's
    # self-gravity on the arms' scale, as much as raising a razor-thin disk's Q by ~1.2 (Romeo &
    # Falstad 2013): at Q = 1.1 the spirals grow as fast as in a razor-thin disk at 1.3.
    nu = lambda R: np.sqrt(G * star / (R ** 2 + eps ** 2) ** 1.5)
    pos, vel = sample_cold_disk(rng, n - 1, disk, fld, Q=1.1,
            sigma_z=lambda R: 0.05 * R * nu(R))
    bodies = Bodies.concat(Bodies.single("Star", star),
            Bodies.group("disk-", disk.mass / (n - 1), pos, vel)).in_com_frame()

    def spiral_check(init, final):
        def waves(b):  # the m = 2-8 density waves at 20-60 AU, over the particles' noise
            d = relative_to(b, ids_with_prefix("disk-")(b), "Star")[0]
            R, phi = np.hypot(d[:, 0], d[:, 1]), np.arctan2(d[:, 1], d[:, 0])
            power = []
            for r in (20, 30, 40, 50):
                ring = (R >= r * AU) & (R < (r + 10) * AU)
                amp = np.abs(np.exp(1j * np.arange(2, 9)[:, None] * phi[ring]).sum(1)) ** 2
                power.append(math.sqrt(amp.sum() / (7 * ring.sum())))
            return np.mean(power)
        w0, w1 = waves(init), waves(final)
        return [(w1 > 2, f"spiral arms grew: m = 2-8 density waves at 20-60 AU {w0:.1f} -> "
                f"{w1:.1f} times the particles' noise (required 2)")]
    return Scenario(bodies, "A young star with a disk of a quarter of its mass (5-100 AU, "
            f"{n - 1:,} self-gravitating particles, Toomre Q = 1.1), 5% as thick as wide near the "
            "star and thinner further out, where its own gravity pulls it flatter. Gravitational "
            "instability grows multi-armed spirals within a few outer orbits, which then heat the "
            "disk, as in models of massive protoplanetary disks such as Elias 2-27.",
            View(105 * AU, elevation=40), show_period=orbital_period(G * 1.12 * M_SUN, 40 * AU),
            show_seconds=30, softening=eps,
            dt_max=orbital_period(G * star, 5 * AU) / STEPS_PER_ORBIT, trails=0.0,
            # The force errors of a razor-thin disk at 0.6: a median of 0.28% on the GPU
            theta=0.62, self_gravitating=True,
            check_time=orbital_period(G * 1.12 * M_SUN, 40 * AU),
            check=combined(thickness_check("disk particles", ids_with_prefix("disk-"), "Star"),
                    spiral_check),
            tips=["Turn the disk edge-on (left-drag) to see how thin it is, and U to look down on "
                    "the spirals."],
            styles={"disk": style("#ffb878"), "Star": style("#ffe0a0")},
            # A solar-mass star a million years old is about twice the Sun's size (pre-main-
            # sequence models, Baraffe et al. 2015)
            body_data={"Star": {"radius_m": 2 * R_SUN}},
            reference_radius=0.25 * R_SUN)  # the star 64 particles' light


# ------------------------------------------------------------------------------------------------
# Scenarios: galaxies and other self-gravitating systems (Barnes-Hut GPU)
# ------------------------------------------------------------------------------------------------
def galaxy_dt_max(fld, eps):
    """100 steps per orbit where orbits are fastest, and dt < 0.3 sqrt(eps / a_max)."""
    return min(fld.min_orbital_period() / 100, 0.3 * math.sqrt(eps / fld.max_acceleration()))


def disk_coordinates(b, prefix=""):
    """R, phi, z and v_phi of a galaxy's disk particles (ids `prefix` + "d...") around the centre
    of mass of the galaxy (ids `prefix`...), in the plane normal to the disk's angular momentum."""
    gal = np.char.startswith(b.ids, prefix)
    disk = np.char.startswith(b.ids, prefix + "d")
    m = b.mass[gal]
    x, u = b.pos[disk] - m @ b.pos[gal] / m.sum(), b.vel[disk] - m @ b.vel[gal] / m.sum()
    n = b.mass[disk] @ np.cross(x, u)
    n /= np.linalg.norm(n)
    e1 = np.cross(n, [1.0, 0.0, 0.0] if abs(n[0]) < 0.9 else [0.0, 1.0, 0.0])
    e1 /= np.linalg.norm(e1)
    e2 = np.cross(n, e1)
    X, Y = x @ e1, x @ e2
    R = np.hypot(X, Y)
    return R, np.arctan2(Y, X), x @ n, (X * (u @ e2) - Y * (u @ e1)) / np.maximum(R, 1e-300)


def annuli(R, edges):
    """Boolean masks of the particles in each annulus between `edges` [m]."""
    return [(R >= lo) & (R < hi) for lo, hi in zip(edges[:-1], edges[1:])]


def virial_check(prefix, eps, tolerance=0.03):
    """--verify check: the virial ratio 2T / |sum r.F| of the bodies whose ids start with
    `prefix` stays within `tolerance` of 1, the equilibrium's, at the start and the end."""
    def check(init, final):
        q0, q1 = (virial_ratio(subsystem(b, prefix) if prefix else b, eps) for b in (init, final))
        return [(abs(q0 - 1) < tolerance and abs(q1 - 1) < tolerance, f"virial ratio 2T/|sum "
                f"r.F|{f' of {prefix}*' if prefix else ''} {q0:.3f} -> {q1:.3f} (allowed "
                f"1 +- {tolerance:g})")]

    return check


def lagrangian_check(label, prefix, tolerance, fractions=(0.1, 0.5, 0.9)):
    """--verify check: the radii holding `fractions` of the mass of the bodies whose ids start
    with `prefix` (a spheroid in equilibrium) change by less than `tolerance` of themselves."""
    def check(init, final):
        r0, r1 = (lagrangian_radii(subsystem(b, prefix), fractions) for b in (init, final))
        worst = max(abs(b / a - 1) for a, b in zip(r0, r1))
        return [(worst < tolerance, f"the {label}'s " + "/".join(f"{f:.0%}" for f in fractions)
                + " mass radii " + ", ".join(f"{fmt_dist(a)} -> {fmt_dist(b)}" for a, b in
                zip(r0, r1)) + f" (allowed change {tolerance:.0%})")]

    return check


def scale_height_check(label, prefix, edges, tolerance):
    """--verify check: a galaxy disk's RMS height above its mid-plane (disk_coordinates()), of the
    particles of each annulus between `edges` that they started in, grows by less than `tolerance`
    of itself. (By the annuli they are in, a hot disk's particles that move outwards, keeping
    their vertical energy, would make the outer disk look heated.)"""
    def check(init, final):
        R, _, z0, _ = disk_coordinates(init, prefix)
        z1 = disk_coordinates(final, prefix)[2]
        h0, h1 = (np.array([np.std(z[a]) for a in annuli(R, edges)]) for z in (z0, z1))
        return [((h1 / h0 - 1).max() < tolerance, f"the {label}'s RMS height (by starting radius, "
                f"{edges[0] / KPC:g}-{edges[-1] / KPC:g} kpc) " + ", ".join(f"{fmt_dist(a)} -> "
                f"{fmt_dist(b)}" for a, b in zip(h0, h1)) + f" (allowed growth {tolerance:.0%})")]

    return check


def rotation_check(label, prefix, edges, tolerance):
    """--verify check: a galaxy disk's mean rotation speed in each annulus between `edges` (its
    rotation curve, less the asymmetric drift) changes by less than `tolerance` of itself."""
    def rotation(b):
        R, _, _, v_phi = disk_coordinates(b, prefix)
        return np.array([v_phi[a].mean() for a in annuli(R, edges)])

    def check(init, final):
        v0, v1 = rotation(init), rotation(final)
        worst = np.abs(v1 / v0 - 1).max()
        return [(worst < tolerance, f"the {label}'s mean rotation at {edges[0] / KPC:g}-"
                f"{edges[-1] / KPC:g} kpc " + ", ".join(f"{a / KM:.0f} -> {b / KM:.0f}" for a, b
                in zip(v0, v1)) + f" km/s (allowed change {tolerance:.0%})")]

    return check


def spiral_arms_check(label, prefix, edges, required, ms=(2, 3, 4)):
    """--verify check: a galaxy disk grew spiral arms: its m = `ms` density waves, the Fourier
    amplitudes |sum exp(i m phi)| of its particles' azimuths in the annuli between `edges`, over
    the particles' noise sqrt(N) (RMS over m, mean over the annuli), reach `required`."""
    def waves(b):
        R, phi, _, _ = disk_coordinates(b, prefix)
        return np.mean([math.sqrt((np.abs(np.exp(1j * np.array(ms)[:, None] * phi[a]).sum(1)) ** 2)
                .sum() / (len(ms) * a.sum())) for a in annuli(R, edges)])

    def check(init, final):
        w0, w1 = waves(init), waves(final)
        return [(w1 > required, f"the {label} grew spiral arms: m = {ms[0]}-{ms[-1]} density "
                f"waves at {edges[0] / KPC:g}-{edges[-1] / KPC:g} kpc {w0:.1f} -> {w1:.1f} times "
                f"the particles' noise (required {required:.2g})")]

    return check


def tails_check(prefixes, radius, required, latitude):
    """--verify check: galaxies (ids starting with `prefixes`) threw out tidal tails that leave
    their orbital plane, the x-y plane: a share within `required` (a range: tails, not torn
    galaxies) of each one's disk particles is farther than `radius` from every galaxy's centre
    (the densest part of its bulge), with an RMS sine of their latitude above that plane, seen
    from the galaxies' centre of mass, of at least `latitude` (0 in a planar encounter)."""
    def check(init, final):
        centres = [densest(final.pos[np.char.startswith(final.ids, p + "b")], radius)
                for p in prefixes]
        com, out = final.com()[0], []
        for p in prefixes:
            pos = final.pos[np.char.startswith(final.ids, p + "d")]
            far = np.all([np.linalg.norm(pos - c, axis=1) > radius for c in centres], 0)
            x = pos[far] - com
            lat = math.sqrt(np.mean(x[:, 2] ** 2 / (x ** 2).sum(1))) if far.any() else 0.0
            out.append((required[0] <= far.mean() <= required[1] and lat >= latitude,
                    f"{far.mean():.1%} of the {p}* disk in tidal tails, farther than "
                    f"{fmt_dist(radius)} from both galaxies' centres (allowed {required[0]:.0%}-"
                    f"{required[1]:.0%}), the RMS sine of their latitude above the orbital plane "
                    f"{lat:.2f} (required {latitude:g})"))
        return out

    return check


def grand_design_check(label, prefix, edges, required):
    """--verify check: a galaxy disk grew two grand-design arms: its m = 2 density wave (the
    Fourier amplitude over the particles' noise, as in spiral_arms_check(), mean over the annuli
    between `edges`) reaches `required` and is the strongest of m = 1-4."""
    def waves(b):
        R, phi, _, _ = disk_coordinates(b, prefix)
        return np.mean([np.abs(np.exp(1j * np.arange(1, 5)[:, None] * phi[a]).sum(1))
                / math.sqrt(a.sum()) for a in annuli(R, edges)], 0)

    def check(init, final):
        w0, w1 = waves(init), waves(final)
        return [(w1[1] > required and w1[1] == w1.max(), f"the {label} grew two grand-design "
                f"arms: m = 2 density wave at {edges[0] / KPC:g}-{edges[-1] / KPC:g} kpc "
                f"{w0[1]:.1f} -> {w1[1]:.1f} times the particles' noise (required {required:.2g}"
                f"), the strongest (m = 1, 3, 4: " + ", ".join(f"{w:.1f}" for w in w1[[0, 2, 3]])
                + ")")]

    return check


def bar_check(label, prefix, r_bar, required):
    """--verify check: a galaxy disk formed a bar: the m = 2 Fourier amplitude of its particles
    within r_bar, |sum exp(2 i phi)| / N, reaches `required` (an axisymmetric disk's is ~N^-1/2)."""
    def amplitude(b):
        R, phi, _, _ = disk_coordinates(b, prefix)
        return abs(np.exp(2j * phi[R < r_bar]).mean())

    def check(init, final):
        a0, a1 = amplitude(init), amplitude(final)
        return [(a1 > required, f"the {label} formed a bar: m = 2 amplitude within "
                f"{r_bar / KPC:g} kpc {a0:.3f} -> {a1:.3f} (required {required:g})")]

    return check


def spiral_model(mass=1.0, size=1.0, Q=1.0, halo_weight=3.0):
    """Sub-maximal disk (about half of the mass inside 2.2 disk scale lengths, 0.15 of a scale
    length thick, which dilutes its self-gravity as much as raising Q by ~1.2) with a compact
    bulge and a dark halo, Hernquist spheres. The halo (with an NFW-like 1/r cusp inside its
    scale radius of 20 kpc, truncated at 40) keeps the rotation curve flat at ~200 km/s beyond 3
    kpc, as the razor-thin model's cored one did (to 3%). Halo particles are `halo_weight` times
    heavier, so that most of the particles (and of the light: the halo shows up as a haze) go to
    the disk; the disk's own noise heats it more than such halo particles do."""
    return GalaxyModel(disk=ExponentialDisk(4e10 * mass * M_SUN, 3 * size * KPC, 15 * size * KPC),
            bulge=Hernquist(1e10 * mass * M_SUN, 0.6 * size * KPC, 6 * size * KPC,
                    3 * size * KPC),
            halo=Hernquist(1.4e11 * mass * M_SUN, 20 * size * KPC, 40 * size * KPC,
                    25 * size * KPC), Q=Q, halo_particle_weight=halo_weight,
            thickness=0.45 * size * KPC)


def galaxy_styles(prefix=""):
    """Blue-white disks, golden bulges and a faint violet dark halo."""
    return {f"{prefix}d": style("#c4d6ff"), f"{prefix}b": style("#ffd08a"),
            f"{prefix}h": style("#7d6aa8", 0.25)}


def galaxy_noise(scale):
    """How much more two-body relaxation heats a galaxy of `scale` times its body count than a
    full one (1/N), by which --verify widens its tolerance for the disk's thickening (at 0.1 a 3D
    disk thickens by 25-50% in two rotations instead of 3-5%), and by its square root those for
    the spheroids' radii and the rotation (2-3.5 times more at 0.1, mostly the measures' noise)."""
    return 1 / min(scale, 1.0)


def galaxy_scenario(bodies, fld, eps, description, view, show_seconds, tips, check_rot=2.0,
        show_radius=8 * KPC, theta=0.3, trails=0.0, virial_prefix="", styles=None, check=None,
        early_check=None, early_rot=0.0):
    """A galaxy's Scenario, timed by its rotation at show_radius: --verify runs check_rot of
    them (early_check after early_rot)."""
    T = 2 * math.pi * show_radius / float(fld.v_circ(show_radius))
    return Scenario(bodies, description, view, show_period=T, show_seconds=show_seconds,
            softening=eps, dt_max=galaxy_dt_max(fld, eps), trails=trails, theta=theta, tips=tips,
            self_gravitating=True, check_time=check_rot * T, virial_prefix=virial_prefix,
            styles=galaxy_styles() if styles is None else styles, check=check,
            early_check=early_check, early_time=early_rot * T)


@scenario("galaxy-spiral", "galactic", "A disk galaxy that grows its own spiral arms (300k bodies)")
def galaxy_spiral(rng, scale):
    # About the disk particles' mean spacing at its scale length (0.1 kpc) and a sixth of its
    # thickness, which keeps its own vertical pull, and the arms (wavelengths of a few kpc) resolved
    eps = 0.08 * KPC
    bodies, fld = make_galaxy(rng, spiral_model(), scaled(300_000, scale, 2000), eps)
    noise = galaxy_noise(scale)
    rings = np.array([3, 5, 7, 9, 12]) * KPC
    return galaxy_scenario(bodies, fld, eps, "A Milky-Way-sized disk galaxy: an exponential "
            "disk (4e10 solar masses, Toomre Q = 1.0, 450 pc thick), a spherical bulge and dark "
            "halo, all live particles. Swing amplification of the particle noise grows "
            "multi-armed spirals within a rotation, which wind up and fade over the next few as "
            "they heat the disk.",
            View(17 * KPC, elevation=40), 20, ["Each rotation at 8 kpc takes ~240 million "
            "years.", "Press V twice for the Doppler colours: the side of the disk moving away "
            "turns red, the side coming closer blue.", f"The faint violet haze is the dark-matter "
            f"halo: press {legend_key(bodies, 'h')} to hide it (F6 shows the legend)."],
            # The razor-thin version's median force error at 0.3 (0.43% against 0.50%)
            theta=0.7, check=combined(virial_check("", eps),
                    lagrangian_check("halo", "h", 0.04 * math.sqrt(noise)),
                    lagrangian_check("bulge", "b", 0.06 * math.sqrt(noise), (0.5, 0.9)),
                    scale_height_check("disk", "", np.array([1, 3, 5, 7, 9, 12, 15]) * KPC,
                            0.1 * noise),
                    rotation_check("disk", "", rings, 0.06 * math.sqrt(noise)),
                    spiral_arms_check("disk", "", rings, 6 / math.sqrt(noise))))


@scenario("galaxy-barred", "galactic",
        "A heavy disk that forms a central bar and two arms (300k bodies)")
def galaxy_barred(rng, scale):
    eps = 0.08 * KPC
    model = GalaxyModel(disk=ExponentialDisk(6e10 * M_SUN, 3 * KPC, 15 * KPC),
            bulge=Hernquist(0.4e10 * M_SUN, 0.3 * KPC, 4 * KPC, 2 * KPC),
            halo=Hernquist(5e10 * M_SUN, 30 * KPC, 40 * KPC, 25 * KPC), Q=1.2,
            halo_particle_weight=3.0, thickness=0.45 * KPC)
    bodies, fld = make_galaxy(rng, model, scaled(300_000, scale, 2000), eps)
    noise = galaxy_noise(scale)
    # The maximal disk, as hot as Q = 1.2 makes it (sigma_R ~0.45 v_c inside 5 kpc), swings out
    # by a third of a scale length: in the first rotation, before the bar grows, its heights, the
    # bulge's edge (in a field the disk dominates) and the outer rotation adjust by up to 15%, 8%
    # and 5%
    return galaxy_scenario(bodies, fld, eps, "A disk-dominated galaxy (maximal disk 450 pc "
            "thick, Q = 1.2, small bulge, light halo). Such disks are bar-unstable (Ostriker & "
            "Peebles 1973): a central bar with trailing spiral arms forms within ~2-3 rotations. "
            "Over the next billion years the bar thickens out of the disk's plane, most at its "
            "ends, the way bars grow the boxy bulges of edge-on galaxies.",
            View(17 * KPC, elevation=40), 20, ["The bar forms in the inner ~4 kpc after about "
            "500 million years.", f"The faint violet haze is the dark-matter halo: press "
            f"{legend_key(bodies, 'h')} to hide it (F6 shows the legend)."], check_rot=3.0,
            # The razor-thin version's median force error at 0.3 (0.46% against 0.50%): a
            # disk-dominated galaxy's errors grow faster with theta than a halo-dominated one's
            theta=0.5, check=bar_check("disk", "", 3 * KPC, 0.1), early_rot=1.0,
            early_check=combined(virial_check("", eps),
                    lagrangian_check("halo", "h", 0.04 * math.sqrt(noise)),
                    lagrangian_check("bulge", "b", 0.12 * math.sqrt(noise), (0.5, 0.9)),
                    scale_height_check("disk", "", np.array([1, 3, 5, 7, 9, 12, 15]) * KPC,
                            0.25 * noise),
                    rotation_check("disk", "", np.array([3, 5, 7, 9, 12]) * KPC,
                            0.08 * math.sqrt(noise))))


@scenario("galaxy-whirlpool", "galactic",
        "A companion galaxy flies by and raises grand-design spiral arms (M51-like, 400k bodies)")
def galaxy_whirlpool(rng, scale):
    eps = 0.08 * KPC
    n = scaled(400_000, scale, 2000)
    main, fld = make_galaxy(rng, spiral_model(Q=1.2, halo_weight=8.0), n * 7 // 8, eps, "M51a-")
    comp_model = GalaxyModel(bulge=Hernquist(main.total_mass / 3, 1 * KPC, 10 * KPC, 5 * KPC))
    comp, _ = make_galaxy(rng, comp_model, n - n * 7 // 8, eps, "M51b-")
    # Toomre & Toomre's (1972) M51: a companion a third of the galaxy's mass passing at 75
    # degrees to its disk, through the disk's plane at pericentre
    bodies = place_parabolic(main, comp, 22 * KPC, 250 * MYR, inclination=75 * DEG)
    rings = np.array([5, 7, 9, 12, 15]) * KPC
    return galaxy_scenario(bodies.in_com_frame(), fld, eps, "A stable disk galaxy (Q = 1.2) and "
            "a compact companion a third of its mass on a prograde parabolic orbit inclined by "
            "75 degrees to the disk, which it crosses at its 22 kpc perigalacticon after 250 "
            "million years. The tidal kick raises the two-armed grand-design spiral and the "
            "bridge to the companion that make M51, the Whirlpool, famous (Toomre & Toomre 1972).",
            View(45 * KPC, elevation=55), 20, ["Closest approach happens about 250 million years "
            "in; the arms are strongest some 200 million years later.", "Press U to look down on "
            "the disk: the companion appears at the end of an arm, as in photographs of M51.",
            f"The faint violet haze is the galaxy's dark-matter halo: press "
            f"{legend_key(bodies, 'M51a-h')} to hide it (F6 shows the legend)."],
            # The razor-thin version's median force error at 0.3 (0.46% against 0.48%)
            theta=0.7, virial_prefix="M51a-",
            styles=galaxy_styles("M51a-") | {"M51b-b": style("#ffb070")},
            # 450 million years: the arms 200 million years after the pericentre
            check_rot=1.9, check=grand_design_check("disk", "M51a-", rings,
                    20 / math.sqrt(galaxy_noise(scale))))


@scenario("galaxy-collision", "galactic",
        "Two spiral galaxies merge, throwing out long tidal tails (Antennae-like, 1M bodies)")
def galaxy_collision(rng, scale):
    eps = 0.08 * KPC
    n = scaled(1_000_000, scale, 4000)
    # Halo particles 8 times heavier than the rest, as in models of the Antennae (Karl et al.
    # 2010: 17 times), leave 59% of the particles to the disks, for the tails; at 500k particles
    # a galaxy the disks thicken as much as with 3 times heavier ones (their own noise dominates)
    model = spiral_model(Q=1.2, halo_weight=8.0)
    g1, fld = make_galaxy(rng, model, n // 2, eps, "G1-")
    g2, _ = make_galaxy(rng, model, n - n // 2, eps, "G2-")
    # Toomre & Toomre's (1972) Antennae: both disks inclined by 60 degrees to the orbit, the
    # pericentre 30 degrees before the ascending node
    g1 = g1.turned(disk_tilt(60 * DEG, -30 * DEG, 0.0))
    g2 = g2.turned(disk_tilt(60 * DEG, -30 * DEG, math.pi))
    bodies = place_parabolic(g1, g2, 9 * KPC, 300 * MYR)
    return galaxy_scenario(bodies.in_com_frame(), fld, eps, "Two identical Milky-Way-sized disk "
            "galaxies (500k particles each, with bulges and dark halos) on a prograde parabolic "
            "orbit with a 9 kpc closest approach after 300 million years, their disks tilted by 60 "
            "degrees to the orbit as in Toomre & Toomre's (1972) model of the Antennae. Both "
            "disks fling out long tidal tails that leave the orbital plane, fall back together "
            "and merge within a billion years.", View(50 * KPC, elevation=40, azimuth=0), 30,
            ["The galaxies meet ~300 million years in; zoom out to follow the tails, and turn "
            "the view edge-on to the orbit (left-drag) to see them leave its plane.",
            f"The faint violet haze is each galaxy's dark-matter halo: press "
            f"{legend_key(bodies, 'G1-h')} and {legend_key(bodies, 'G2-h')} to hide it (F6 shows "
            "the legend)."], check_rot=2.0,
            # The razor-thin version's median force error at 0.3 (0.49% against 0.50%)
            theta=0.7, virial_prefix="G1-",
            styles=galaxy_styles("G1-") | galaxy_styles("G2-"),
            check=tails_check(("G1-", "G2-"), 30 * KPC, (0.05, 0.25), 0.15))


def radial_period(psi, r_apo, r_peri):
    """The speed at apocentre and the radial period of an orbit between r_apo and r_peri in the
    spherical relative potential psi(r) (> 0, increasing inwards)."""
    v_apo = math.sqrt(2 * (psi(r_peri) - psi(r_apo)) / ((r_apo / r_peri) ** 2 - 1))
    # r = (r_apo + r_peri) / 2 - (r_apo - r_peri) / 2 cos u spares the apsides' singularities
    u = (np.arange(4000) + 0.5) * math.pi / 4000
    r = 0.5 * (r_apo + r_peri) - 0.5 * (r_apo - r_peri) * np.cos(u)
    v_r = np.sqrt(np.maximum(v_apo ** 2 + 2 * (psi(r) - psi(r_apo)) - (r_apo * v_apo / r) ** 2,
            1e-300))
    return v_apo, 2 * float((0.5 * (r_apo - r_peri) * np.sin(u) / v_r).sum()) * math.pi / 4000


def stream_check(label, prefix, center, radius, required, spread):
    """--verify check: a satellite was torn into streams: at least `required` of the bodies whose
    ids start with `prefix` are farther than `radius` from what is left of it (its densest part)
    and spread round the host (the bodies whose ids start with `center`, their densest part): a
    tenth of those stripped are more than `spread` [rad] ahead of or behind it, seen from there."""
    def check(init, final):
        pos = final.pos[np.char.startswith(final.ids, prefix)]
        host = densest(final.pos[np.char.startswith(final.ids, center)], radius)
        rest = densest(pos, radius)
        stripped = np.linalg.norm(pos - rest, axis=1) > radius
        a, b = pos[stripped] - host, rest - host
        angle = np.arctan2(np.linalg.norm(np.cross(a, b), axis=1), a @ b)
        reach = float(np.quantile(angle, 0.9)) if stripped.any() else 0.0
        return [(stripped.mean() >= required and reach >= spread, f"{stripped.mean():.0%} of the "
                f"{label} torn off, farther than {fmt_dist(radius)} from what is left of it "
                f"(required {required:.0%}), a tenth of them more than {reach / DEG:.0f} deg ahead "
                f"of or behind it round the host (required {spread / DEG:.0f})")]

    return check


@scenario("tidal-stream", "galactic",
        "A dwarf galaxy torn into long tidal streams by a massive host (300k bodies)")
def tidal_stream(rng, scale):
    eps = 0.03 * KPC  # about the particles' spacing at the dwarf's centre
    n = scaled(100_000, scale, 1000)
    # Loose enough to lose about a quarter of its stars at each of its first two pericentres and
    # the rest at the third, like the Sagittarius dwarf: a 1 kpc Plummer sphere keeps 70% after
    # two, and its dense core outshines the streams
    dwarf_model = Plummer(2e9 * M_SUN, 1.25 * KPC, 8 * KPC, 5 * KPC)
    pos, vel = sample_spheroid(rng, n, dwarf_model, RadialField([], eps, spheroids=[dwarf_model]))
    dwarf = Bodies.group("dwarf-", dwarf_model.mass / n, pos, vel).in_com_frame()
    # A spheroidal galaxy, its stellar body and dark halo live particles of equal masses: with
    # twice as many as the dwarf the streams come out as they do with four times as many
    host, fld = make_galaxy(rng, GalaxyModel(bulge=Hernquist(1e10 * M_SUN, 1 * KPC, 10 * KPC,
            5 * KPC), halo=Hernquist(1.9e11 * M_SUN, 12 * KPC, 100 * KPC, 60 * KPC)), 2 * n, eps,
            "host-")
    # From the apocentre (50 kpc) to a 10 kpc pericentre in the host's potential, the dwarf
    # pulling as a point mass, in the x-y plane
    apo, peri = 50 * KPC, 10 * KPC
    v_apo, P = radial_period(lambda r: fld.mean_psi(r) + G * dwarf.total_mass / r, apo, peri)
    f = dwarf.total_mass / (host.total_mass + dwarf.total_mass)
    r, v = np.array([apo, 0.0, 0.0]), np.array([0.0, v_apo, 0.0])
    bodies = Bodies.concat(host.moved(-f * r, -f * v), dwarf.moved((1 - f) * r, (1 - f) * v))
    return Scenario(bodies.in_com_frame(), "A dwarf galaxy (2e9 solar masses, 100k stars in "
            "equilibrium) on an eccentric orbit (50 to 10 kpc) around a spheroidal galaxy of 2e11 "
            "solar masses, its stars and dark halo 200k live particles. Each pericentre passage "
            "strips stars into a leading and a trailing stream, which wrap around the host like "
            "the Sagittarius stream, until the dwarf dissolves at the third. The host is "
            "spherical, so the streams stay near the plane of the dwarf's orbit.",
            View(65 * KPC, elevation=60), show_period=P, show_seconds=20,
            softening=eps, dt_max=galaxy_dt_max(fld, eps), trails=0.0,
            # The razor-thin version's median force error at 0.3 (0.45% against 0.47%)
            theta=0.9, self_gravitating=True, check_time=2 * P, virial_prefix="dwarf-",
            check=stream_check("dwarf's stars", "dwarf-", "host-b", 5 * KPC, 0.3, 90 * DEG),
            tips=[f"Each orbit takes ~{P / (1e9 * YEAR):.1f} billion years; streams grow at every "
                    "pericentre.", "Turn the view edge-on to the dwarf's orbit (left-drag) to see "
                    f"the streams stay near its plane; {legend_key(bodies, 'host-h')} hides the "
                    "host's dark halo."],
            styles={"dwarf": style("#bcd3ff"), "host-b": style("#ffd08a"),
                    "host-h": style("#7d6aa8", 0.25)})


def disruption_check(label, prefix, center, radius, bound=(0.4, 0.6), left=0.05):
    """--verify check: a star (the bodies whose ids start with `prefix`, of `radius`) was shredded
    by the body `center`: at most `left` of it is still within half its radius of its densest
    part, and between bound[0] and bound[1] of the debris is bound to `center` (in its pull
    alone)."""
    def check(init, final):
        idx = ids_with_prefix(prefix)(final)
        dr, dv, m = relative_to(final, idx, center)
        bound_share = np.mean(0.5 * (dv ** 2).sum(1) < G * m / np.linalg.norm(dr, axis=1))
        pos = final.pos[idx]
        core = np.mean(np.linalg.norm(pos - densest(pos, radius), axis=1) < radius / 2)
        return [(core <= left and bound[0] <= bound_share <= bound[1], f"the {label} was "
                f"shredded ({core:.1%} still within half its radius of its densest part, allowed "
                f"{left:.0%}), {bound_share:.1%} of its debris bound to {center} (allowed "
                f"{bound[0]:.0%}-{bound[1]:.0%})")]

    return check


@scenario("tidal-disruption", "galactic",
        "A star shredded by a black hole: half its debris escapes, half falls back (50k bodies)")
def tidal_disruption(rng, scale):
    m_bh = 2000 * M_SUN
    # A convective star's structure, held up by its particles' motions
    star = Polytrope(M_SUN, R_SUN, 1.5)
    eps = 0.02 * R_SUN  # about the particles' spacing at the star's centre
    fld = RadialField([], eps, spheroids=[star])
    n = scaled(50_000, scale, 1000)
    pos, vel = sample_spheroid(rng, n - 1, star, fld)
    blob = Bodies.group("star-", star.mass / (n - 1), pos, vel).in_com_frame()
    r_t = R_SUN * (m_bh / star.mass) ** (1 / 3)  # tidal radius
    q = r_t / 1.5  # penetration factor beta = 1.5
    t_dyn = math.sqrt(R_SUN ** 3 / (G * star.mass))
    # In the x-y plane, from 76 solar radii, where the hole's tides are 1% of the star's gravity
    bodies = place_parabolic(Bodies.single("black-hole", m_bh), blob, q, 8 * t_dyn)
    a_min = r_t ** 2 / (2 * R_SUN)  # most bound debris
    t_fallback = orbital_period(G * m_bh, a_min)
    return Scenario(bodies.in_com_frame(), "A Sun-like star (50k particles held together only "
            "by their own gravity, with the density of a convective star) on a parabolic orbit "
            "around a 2000 solar-mass black hole, passing 1.5x inside its tidal radius. It is "
            "stretched into a stream: about half the debris is unbound and escapes, the rest "
            f"returns on eccentric orbits after ~{t_fallback / 3600:.0f} hours and wraps around "
            "the hole.", View(120 * R_SUN, elevation=40), show_period=8 * t_dyn + t_fallback,
            show_seconds=60, softening=eps,
            dt_max=min(fld.min_orbital_period() / 100,
                    PERIAPSIS_STEP_FRACTION * periapsis_time_scale(G * m_bh, q - 2 * R_SUN)),
            trails=0.3,
            # The razor-thin version's median force error at 0.3 (0.42% against 0.43%)
            theta=0.85, self_gravitating=True, check_time=8 * t_dyn + t_fallback,
            virial_prefix="star-",
            check=disruption_check("star", "star-", "black-hole", R_SUN),
            tips=["The star reaches the black hole after a few hours of simulated time.",
                    "Press V for the Speed colours: the escaping half of the debris is the "
                    "fastest."], styles={"star": style("#ffcf9f")})


def universe_check(when, friedmann, allowed, half_mass, cell, required):
    """--verify check: a toy universe's size relative to its start, by its RMS radius or, with
    `half_mass`, its half-mass radius (which particles flung out of its clumps don't move), is
    within `allowed` (a range; Friedmann's scale factor `friedmann` for reference), and it grew a
    web: at least `required` of its particles are in cells `cell` wide (comoving, scaled by its
    size) at least 8 times as dense as its mean."""
    def check(init, final):
        def radius(b):
            r = np.linalg.norm(b.pos - b.com()[0], axis=1)
            return np.median(r) if half_mass else math.sqrt(np.mean(r ** 2))

        size = radius(final) / radius(init)
        _, cells, counts = np.unique(np.floor((final.pos - final.com()[0]) / (size * cell)),
                axis=0, return_inverse=True, return_counts=True)
        r0 = math.sqrt(5 / 3) * math.sqrt(np.mean(((init.pos - init.com()[0]) ** 2).sum(1)))
        dense = np.mean(counts[cells] >= 8 * len(init) * cell ** 3 / (4 / 3 * math.pi * r0 ** 3))
        return [(allowed[0] <= size <= allowed[1] and dense >= required, f"the universe is "
                f"{size:.2f}x its starting size by its {'half-mass' if half_mass else 'RMS'} "
                f"radius{when} (Friedmann's {friedmann:.2f}; allowed {allowed[0]:.2f}-"
                f"{allowed[1]:.2f}), {dense:.0%} of its particles in clumps and filaments 8 times "
                f"as dense as the mean (required {required:.0%})")]

    return check


def growth_rate(a_max):
    """f = d ln D / d ln a at a = 1 of the growing mode of density perturbations in a closed
    universe of matter that turns around at a = a_max: D ~ H int_0^a da' / (a' H)^3 (Heath 1977),
    H^2 ~ a^-3 - a^-2 / a_max."""
    h2 = lambda a: a ** -3 - a ** -2 / a_max
    J = quad(lambda a: (1 / a - 1 / a_max) ** -1.5, 0.0, 1.0)[0]
    return 0.5 * (-3 + 2 / a_max) / h2(1.0) + 1 / (J * h2(1.0) ** 1.5)


@scenario("cosmic-web", "galactic",
        "A toy universe expands, grows a web of filaments and clusters, and recollapses (2M)")
def cosmic_web(rng, scale):
    """A uniform sphere pulls exactly linearly in r, so with a Hubble flow it expands
    homologously like a closed Friedmann universe: a'' = -C / a^2 with C = G M / R0^3. Particles
    start on a jittered lattice (quiet, no Poisson noise on large scales) displaced by a Gaussian
    random field (Zel'dovich's approximation), which seeds the web."""
    # 2M particles, 156 lattice spacings across (1M would be 124): the app still draws them at
    # 100 frames per second (211 uncapped), simulating 104 steps per second
    n_target = scaled(2_000_000, scale, 10_000)
    mass, r0 = 2e15 * M_SUN, 10e3 * KPC
    a_max = 3.0  # expands to 3x its size before turning around
    C = G * mass / r0 ** 3
    h0 = math.sqrt(2 * C * (1 - 1 / a_max))  # (a'^2 / 2 - C / a = -C / a_max at a = 1)

    # Jittered lattice in the unit sphere
    k = (3 * n_target / (4 * math.pi)) ** (1 / 3)  # lattice spacings per radius
    g = np.arange(-math.ceil(k), math.ceil(k) + 1)
    q = np.stack(np.meshgrid(g, g, g), -1).reshape(-1, 3) + rng.uniform(-0.5, 0.5,
            (len(g) ** 3, 3))
    q = q[np.linalg.norm(q, axis=1) < k] / k

    # Gaussian random displacement field: delta has equal power on every scale between ~1/2
    # and ~1/8 of the radius (P ~ k^-3, band-limited so the sphere keeps a round edge)
    ng, box = 256, 2.4
    kx = 2 * math.pi * np.fft.fftfreq(ng, box / ng)[:, None, None]
    ky = kx.reshape(1, ng, 1)
    kz = 2 * math.pi * np.fft.rfftfreq(ng, box / ng)[None, None, :]
    k2 = kx ** 2 + ky ** 2 + kz ** 2
    k2[0, 0, 0] = 1.0
    k_lo, k_hi = 2 * math.pi / 0.5, 2 * math.pi / 0.12
    delta = np.fft.rfftn(rng.standard_normal((ng, ng, ng))) * np.sqrt(k2 ** -1.5 * np.exp(
            -k2 / k_hi ** 2) * (1 - np.exp(-k2 / k_lo ** 2)))
    psi = [np.fft.irfftn(1j * kd * delta / k2, (ng, ng, ng), (0, 1, 2)) for kd in (kx, ky, kz)]
    rms = math.sqrt(sum(np.mean(comp ** 2) for comp in psi))
    coords = ((q + box / 2) / box * ng).T
    # An RMS displacement of 2% of the radius (1.2 lattice spacings): growing 12-fold by the
    # turnaround, it makes filaments while the universe expands and clumps by its turnaround
    disp = 0.02 * np.stack([map_coordinates(comp / rms, coords, order=1, mode="wrap")
            for comp in psi], -1)
    # Less each shell's mean outward displacement: the field's modes as large as the universe
    # would otherwise make it breathe, and their velocities change its expansion (by 1% they
    # change its size at the turnaround by 4%)
    r = np.linalg.norm(q, axis=1)
    shell = np.minimum((r ** 3 * 32).astype(int), 31)  # 32 shells of equal volume
    out = (disp * q).sum(1) / r
    disp -= (np.bincount(shell, out, 32) / np.bincount(shell, minlength=32))[shell, None] * (
            q / r[:, None])

    x0, x = r0 * q, r0 * (q + disp)
    vel = h0 * x + growth_rate(a_max) * h0 * (x - x0)  # Hubble flow + growing mode
    n = len(x)
    bodies = Bodies.group("p", mass / n, x, vel).in_com_frame()
    eps = 0.5 * r0 / k
    # The cycloid a = (a_max / 2) (1 - cos u), t = b (u - sin u), from a = 1 at u0
    b, u0 = (a_max / 2) ** 1.5 / math.sqrt(C), math.acos(1 - 2 / a_max)
    t_max = b * (math.pi - u0 + math.sin(u0))  # until the turnaround

    def a_at(t):  # the scale factor t after the start
        u = math.pi
        for _ in range(60):  # Newton
            u -= (u - math.sin(u) - u0 + math.sin(u0) - t / b) / (1 - math.cos(u))
        return a_max / 2 * (1 - math.cos(u))

    clump = math.sqrt((2 * eps) ** 3 / (G * 2000 * mass / n))  # 2000-particle clump, r = 2 eps
    return Scenario(bodies, f"{n:,} particles in a toy universe: a uniform sphere expanding "
            "with a Hubble flow just below escape speed and seeded with a Gaussian random field. "
            "Gravity pulls the near-uniform matter into a web of filaments and clumps that merge "
            f"into ever larger clusters while the universe expands to 3x its size (after "
            f"~{t_max / (1e9 * YEAR):.0f} billion years), then everything falls back together "
            "into one giant cluster.", View(3.2 * r0, elevation=30), show_period=t_max,
            show_seconds=150, softening=eps, dt_max=clump / 30, trails=0.0,
            # The razor-thin version's median force error at 0.3 (0.48% against 0.57%)
            theta=0.5, self_gravitating=True,
            # The RMS radius follows Friedmann's scale factor to 1% until the turnaround. Falling
            # back, particles flung out of the clumps stretch it, while the centre collapses
            # first: at 1.75 t_max the half-mass radius is 2-9% short of the scale factor
            early_time=t_max, early_check=universe_check(" at its turnaround", a_max,
                    (0.97 * a_max, 1.03 * a_max), False, 2 * r0 / k, 0.2),
            check_time=1.75 * t_max, check=universe_check(", falling back",
                    a_at(1.75 * t_max), (0.85 * a_at(1.75 * t_max), 1.15 * a_at(1.75 * t_max)),
                    True, 2 * r0 / k, 0.2),
            tips=["The universe grows to fill the view by its turnaround, ~2.5 minutes in.",
                    "Zoom in (mouse wheel) and turn the view (left-drag) to see the web's "
                    "filaments in 3D."], color_mode="Density")


# ------------------------------------------------------------------------------------------------
# Planning: algorithm, timestep, softening, view
# ------------------------------------------------------------------------------------------------
@dataclass
class Plan:
    algorithm: str
    theta: float
    ips: float
    dt: float
    dt_max: float
    dt_limiter: str
    camera: dict  # Graphics.camera


def round_down(x, digits=3):
    """Round down to `digits` significant digits (so timesteps stay below their limits)."""
    if not math.isfinite(x) or x <= 0:
        return x
    exp = math.floor(math.log10(x)) - digits + 1
    return float(f"{math.floor(x / 10 ** exp)}e{exp}")


def round_sig(x, digits=4):
    return float(f"{x:.{digits}g}")


def fmt_time(s):
    for unit, size in (("Gyr", 1e9 * YEAR), ("Myr", MYR), ("kyr", 1e3 * YEAR), ("yr", YEAR),
            ("d", DAY), ("h", 3600.0), ("min", 60.0), ("s", 1.0), ("ms", 1e-3)):
        if abs(s) >= size:
            return f"{s / size:.3g} {unit}"
    return f"{s:.3g} s"


def fmt_dist(m):
    for unit, size, lowest in (("Mpc", 1e3 * KPC, 1e3 * KPC), ("kpc", KPC, 0.5 * KPC),
            ("pc", PC, 0.1 * PC),
            ("AU", AU, 0.001 * AU), ("km", KM, KM)):
        if abs(m) >= lowest:
            return f"{m / size:.3g} {unit}"
    return f"{m:.3g} m"


def plan(sc):
    n = len(sc.bodies)
    algorithm = sc.algorithm or choose_algorithm(n)
    flatness = massive_flatness(sc.bodies) if algorithm != ALL_PAIRS else 1.0
    acting = acting_realism(sc)
    for effect in [o.effect for o in sc.realism_options] + [e for _, e in sc.realism_intervals]:
        assert len(effect) <= EFFECT_MAX, f"realism effect longer than {EFFECT_MAX}: {effect!r}"
    unmeasured = acting - {o.option for o in sc.realism_options}
    if unmeasured:
        raise ValueError(f"realism options {', '.join(sorted(unmeasured))} act without a "
                "measured cost (Scenario.realism_options)")
    if "all_pairs_relativity" in sc.realism and algorithm != ALL_PAIRS:
        raise ValueError(f"all_pairs_relativity needs {ALL_PAIRS}, not {algorithm}")
    ips = estimate_ips(algorithm, n, sc.theta, int((sc.bodies.mass > 0).sum()), flatness) * (
            realism_speed(sc.realism_options, acting))
    limits = [(sc.dt_max, sc.dt_max_reason)]
    limits += [(p.dt_limit, f"{p.secondary} around {p.primary}") for p in sc.pairs]
    dt_max, limiter = min(limits, key=lambda lim: lim[0])
    dt = round_down(min(dt_max, sc.show_period / (sc.show_seconds * ips)))
    if not TIMESTEP_RANGE[0] <= dt <= TIMESTEP_RANGE[1]:
        raise ValueError(f"timestep {dt:g} s outside the simulator's range {TIMESTEP_RANGE}")
    for p in sc.pairs:  # softening must not touch any orbit that has to hold
        if sc.softening > sc.softening_tolerance * p.a * (1 - p.e):
            raise ValueError(f"softening {fmt_dist(sc.softening)} too large for {p.secondary}'s "
                    f"periapsis {fmt_dist(p.a * (1 - p.e))} around {p.primary}")
    # The view's radius across VIEW_FILL of the window's height at the target's depth
    distance = round_sig(sc.view.radius / (VIEW_FILL * math.tan(FOV_DEG * DEG / 2)))
    if not CAMERA_DISTANCE_RANGE[0] <= distance <= CAMERA_DISTANCE_RANGE[1]:
        raise ValueError(f"camera distance {distance:g} m outside {CAMERA_DISTANCE_RANGE}")
    camera = {"projection": "Perspective", "target_m": [float(x) for x in sc.view.target],
            "distance_m": distance, "yaw_deg": float(sc.view.azimuth),
            "pitch_deg": float(sc.view.elevation), "fov_deg": FOV_DEG}
    return Plan(algorithm, round_sig(sc.theta, 3), ips, dt, dt_max,
            limiter, camera)


def make_config(name, sc, p, csv_path):
    n = len(sc.bodies)
    assert sc.color_mode in COLOR_MODES, sc.color_mode
    assert sc.reference_radius > 0, sc.reference_radius
    return {
        "IO": {
            # Relative to the config file, which is written next to the CSV
            "universe_infile": csv_path.name,
            "universe_outfile": "output.csv",
            "echo_config": True,
            "echo_bodies": False,
        },
        "Simulation": {
            "timestep": p.dt,
            "iterations": round(sc.end_time / p.dt) if math.isfinite(sc.end_time)
                    else 10_000_000_000,
            "theta": p.theta,
            "algorithm": p.algorithm,
            "softening_length_m": sc.softening,
            # Only the CPU Barnes-Hut is multithreaded, so other configs don't depend on the
            # machine that generated them
            "threads": min(CPU_THREADS, n) if p.algorithm == BH_CPU else 1,
            # What of the Bodies section acts, its forces every step, and the integrator
            "realism": {**{option: option in sc.realism for option in REALISM_OPTIONS},
                    "extra_force_interval": 1},
        },
        "Graphics": {
            "enabled": True,
            "resolution": list(RESOLUTION),
            "fps": 100,
            "vsync": False,
            "camera": p.camera,
            "show_grid": False,
            "show_commands_panel": True,
            "show_config_panel": True,
            "show_stats_panel": True,
            "show_action_log_panel": True,
            "show_inspector_panel": True,
            "show_legend_panel": True,
            "panel_update_hz": 1,
            "selection": {"show": True, "show_center_of_mass": True, "show_orbit": True},
            "named_bodies": {"show_labels": True, "scale_by_mass": True},
            "trails_fade_time_s": sc.trails,
            "trails_frame": "World",  # fixed in space, or "Followed": with the followed bodies
            "render": {"color_mode": sc.color_mode, "exposure_ev": sc.exposure_ev,
                    "bloom": True, "reference_radius_m": sc.reference_radius,
                    "groups": sc.styles},
        },
        # The bodies' physical data by id (radii, relativity, zonal harmonics, poles)
        "Bodies": sc.body_data,
        # Not read by the simulator (unknown keys are ignored): documentation and --verify input
        "Scenario": {
            "name": name,
            "description": sc.description,
            "bodies": n,
            # The hub says where the GPU needs no tree (at most DIRECT_MASSIVE_MAX of them)
            "massive_bodies": int((sc.bodies.mass > 0).sum()),
            "timestep_max_s": round_sig(p.dt_max) if math.isfinite(p.dt_max) else None,
            "timestep_limited_by": p.dt_limiter if math.isfinite(p.dt_max) else None,
            "expected_iterations_per_s": round_sig(p.ips, 3),
            "simulated_seconds_per_second": round_sig(p.dt * p.ips, 3),
            "tips": sc.tips,
            "bound_pairs": [[bp.primary, bp.secondary] for bp in sc.pairs],
            "epoch": sc.epoch,
            # What the hub offers: the realism options with their costs and effects, and the
            # extra forces' intervals
            "realism": {
                "options": [{"name": o.option, "label": o.label, "speed": o.speed,
                        **({"interval_speed": o.interval_speed} if o.interval_speed else {}),
                        "effect": o.effect, **({"caveat": o.caveat} if o.caveat else {})}
                        for o in sc.realism_options],
                "intervals": [{"interval": k, "effect": effect}
                        for k, effect in sc.realism_intervals],
            } if sc.realism_options else None,
        },
    }


def to_json(obj, indent=0, prefix=0):
    """json.dumps(obj, indent=4), except that lists fitting in 100 columns stay on one line.
    `prefix` is the room taken on that line by the key and the trailing comma."""
    inline = json.dumps(obj, ensure_ascii=False)
    if not isinstance(obj, (dict, list)) or not obj or (
            isinstance(obj, list) and indent + prefix + len(inline) <= 100):
        return inline
    pad = " " * (indent + 4)
    if isinstance(obj, dict):
        items = [f"{pad}{json.dumps(k)}: {to_json(v, indent + 4, len(json.dumps(k)) + 3)}"
                for k, v in obj.items()]
        return "{\n" + ",\n".join(items) + "\n" + " " * indent + "}"
    items = [pad + to_json(v, indent + 4, 1) for v in obj]
    return "[\n" + ",\n".join(items) + "\n" + " " * indent + "]"


def validate_bodies(b):
    problems = []
    if not (np.isfinite(b.mass).all() and np.isfinite(b.pos).all() and np.isfinite(b.vel).all()):
        problems.append("non-finite values")
    if (b.mass < 0).any():
        problems.append("negative masses")
    if len(np.unique(b.ids)) != len(b):
        problems.append("duplicate ids")
    if len(np.unique(b.pos, axis=0)) != len(b):
        problems.append("coincident bodies (they wouldn't pull each other)")
    com_p, com_v = b.com()
    p_max, v_max = np.abs(b.pos).max(), np.abs(b.vel).max()
    if np.linalg.norm(com_p) > 1e-6 * p_max or np.linalg.norm(com_v) > 1e-6 * v_max:
        problems.append("not in the centre-of-mass frame (the system would drift off screen)")
    if problems:
        raise ValueError("invalid bodies: " + "; ".join(problems))


CSV_EXACT_MAX_BODIES = 100_000


def write_csv(path, b):
    """Full round-trip precision up to CSV_EXACT_MAX_BODIES, 10 significant digits above
    (positions then stay ~1e-10 of the system size, far below any softening length)."""
    row = "{},{!r},{!r},{!r},{!r},{!r},{!r},{!r}\n"
    if len(b) > CSV_EXACT_MAX_BODIES:
        row = "{},{!r},{:.10g},{:.10g},{:.10g},{:.10g},{:.10g},{:.10g}\n"
    with open(path, "w") as f:
        f.write("id,mass,x,y,z,vel_x,vel_y,vel_z\n")
        for i0 in range(0, len(b), 100_000):
            s = slice(i0, i0 + 100_000)
            cols = (b.ids[s].tolist(), b.mass[s].tolist(), *b.pos[s].T.tolist(),
                    *b.vel[s].T.tolist())
            f.write("".join(row.format(*r) for r in zip(*cols)))


def read_csv(path):
    """The simulator's output: id,mass,x,y,z,vel_x,vel_y,vel_z."""
    data = np.loadtxt(path, delimiter=",", skiprows=1, usecols=range(1, 8), ndmin=2)
    ids = np.loadtxt(path, delimiter=",", skiprows=1, usecols=0, dtype=str, ndmin=1)
    return Bodies(ids, data[:, 0], data[:, 1:4], data[:, 4:7])


# ------------------------------------------------------------------------------------------------
# Verification: run the real simulator and compare its output with the initial conditions
# ------------------------------------------------------------------------------------------------
def total_energy(b, eps):
    return 0.5 * float((b.mass * (b.vel ** 2).sum(1)).sum()) + pair_sum(b, eps, max_targets=len(b))


def subsystem(b, prefix):
    """Bodies whose ids start with `prefix`; without one, all bodies except any single body
    holding more than 1% of the mass (a central star or black hole)."""
    keep = np.char.startswith(b.ids, prefix) if prefix else b.mass < 0.01 * b.total_mass
    idx = np.flatnonzero(keep)
    return Bodies(b.ids[idx], b.mass[idx], b.pos[idx], b.vel[idx])


def lagrangian_radii(b, fractions=(0.1, 0.5, 0.9)):
    com = b.com()[0]
    r = np.linalg.norm(b.pos - com, axis=1)
    order = np.argsort(r)
    cum = np.cumsum(b.mass[order]) / b.total_mass
    return [float(r[order][np.searchsorted(cum, f)]) for f in fractions]


def pair_elements(b, bp, pole=(0.0, 0.0, 1.0)):
    """Semi-major axis, eccentricity and inclination (to the plane normal to the unit vector
    `pole`, by default the x-y plane) of a (Jacobi) BoundPair in state `b`; an unbound pair has an
    infinite semi-major axis and eccentricity."""
    def bary(names):
        idx = np.array([b.index(nm) for nm in names])
        m = b.mass[idx]
        return m.sum(), (m[:, None] * b.pos[idx]).sum(0) / m.sum(), (m[:, None] * b.vel[
                idx]).sum(0) / m.sum()

    m_in, p_in, v_in = bary(bp.inner or (bp.primary,))
    m_out, p_out, v_out = bary(bp.outer or (bp.secondary,))
    mu = G * (m_in + m_out)
    dr, dv = p_out - p_in, v_out - v_in
    h = np.cross(dr, dv)
    inclination = math.atan2(np.linalg.norm(np.cross(h, pole)), h @ pole)
    energy = 0.5 * dv @ dv - mu / np.linalg.norm(dr)
    if energy >= 0:
        return math.inf, math.inf, inclination
    a = -mu / (2 * energy)
    return a, math.sqrt(max(0.0, 1 - h @ h / (mu * a))), inclination


def angular_momentum(b, relativistic=(), all_pairs=False):
    """The total angular momentum about the barycentre, with the 1PN terms of the bodies lighter
    than each of the `relativistic` ones (indices) in its field (relativistic_terms()), or with
    `all_pairs` those between all pairs (all_pairs_relativistic_terms()), and its scale, the sum
    of m |r| |v| about the barycentre, which unlike the total doesn't vanish in a system that moves
    (not even in an expanding one, whose bodies move radially)."""
    p, v = b.com()
    r, u = b.pos - p, b.vel - v
    scale = (b.mass * np.linalg.norm(r, axis=1) * np.linalg.norm(u, axis=1)).sum()
    total = (b.mass[:, None] * np.cross(r, u)).sum(0)
    if all_pairs:
        total = total + all_pairs_relativistic_terms(b)[1]
    return total + sum((relativistic_terms(b, k)[1] for k in relativistic), np.zeros(3)), \
            float(scale)


# The Bodies entries that the extra forces act through, by realism option, as the simulator takes
# them (Simulation.cpp's extra_force_sources()): relativistic, oblate, with tesseral harmonics and
# tidal ones
ENTRY_FORCES = {"relativity": lambda e: e.get("relativistic", False),
        "oblateness": lambda e: any(e.get("zonal", [])),
        "tesseral": lambda e: any(c or s for orders in e.get("tesseral", []) for c, s in orders),
        "tides": lambda e: e.get("love_number", 0.0) > 0}


def acting_realism(sc):
    """The realism options that act in the scenario: on in its config with the option they refine
    (REALISM_NEEDS), and with bodies to act through (relativistic ones, or between all pairs any
    with a mass; oblate ones; ones with tesseral harmonics; tidal ones; for precessing poles, any
    of those that the options on act through with a moment of inertia, whose spin the simulator
    turns), as the simulator builds its extra forces; the integrator always."""
    massive = bool((sc.bodies.mass > 0).any())
    all_pairs = {"relativity", "all_pairs_relativity"} <= set(sc.realism) and massive
    # Between all pairs the relativistic entries are no sources
    forces = [option for option in ENTRY_FORCES if option in sc.realism
            and not (option == "relativity" and "all_pairs_relativity" in sc.realism)]
    has = dict(ENTRY_FORCES, precessing_poles=lambda e: "moment_of_inertia" in e
            and any(ENTRY_FORCES[option](e) for option in forces))

    def acts(option):
        if option in INTEGRATOR_OPTIONS:
            return True
        if option == "all_pairs_relativity":
            return all_pairs
        if option in REALISM_NEEDS and REALISM_NEEDS[option] not in sc.realism:
            return False
        return (option == "relativity" and all_pairs) or any(
                has[option](entry) for entry in sc.body_data.values())
    return {option for option in sc.realism if acts(option)}


def extra_sources(sc, b, acting):
    """The indices in `b` of the relativistic bodies, of the oblate bodies whose extra forces act
    (with a mass, as the simulator's sources) and of the sources whose spins take their torques
    (precessing poles: any with a moment of inertia, tesseral and tidal ones too): no relativistic
    ones between all pairs, which replaces their terms."""
    def sources(option):
        return [b.index(i) for i, e in sc.body_data.items() if option in acting
                and ENTRY_FORCES[option](e) and i in b.ids and b.mass[b.index(i)] > 0]
    relativistic = [] if "all_pairs_relativity" in acting else sources("relativity")
    oblate = sources("oblateness")
    figures = set(relativistic) | set(oblate) | set(sources("tesseral")) | set(sources("tides"))
    spinning = [k for k in sorted(figures) if "precessing_poles" in acting
            and "moment_of_inertia" in sc.body_data[b.ids[k]]]
    return relativistic, oblate, spinning


def spin_momentum(b, k, entry):
    """The angular momentum of body k's spin [kg m^2/s]: its moment of inertia C = c M R^2 times
    its spin rate, along its pole."""
    moment = entry["moment_of_inertia"] * b.mass[k] * entry["radius_m"] ** 2
    return moment * entry["spin_rate_rad_s"] * unit_pole(entry)


def unit_pole(entry):
    pole = np.asarray(entry["pole"], float)
    return pole / np.linalg.norm(pole)


def relativistic_terms(b, k):
    """The first post-Newtonian terms of the energy and of the angular momentum of the bodies
    lighter than body k in its field, as the simulator's test-particle term moves them: with r and
    v relative to the body, mu = G m_k, the terms of the Lagrangian v^2/2 + mu/r + (v^4/8 + 3 mu
    v^2/(2 r) - mu^2/(2 r^2))/c^2, whose energy and angular momentum the term conserves to first
    order in 1/c^2 (the reactions on the body, and its own motion, change them by m_i/m_k of
    that): m (3 v^4/8 + 3 mu v^2/(2 r) + mu^2/(2 r^2))/c^2 and m (r x v)(v^2/2 + 3 mu/r)/c^2."""
    lighter = b.mass < b.mass[k]
    r, v = b.pos[lighter] - b.pos[k], b.vel[lighter] - b.vel[k]
    m, mu = b.mass[lighter], G * b.mass[k]
    d, v2 = np.linalg.norm(r, axis=1), (v ** 2).sum(1)
    energy = (m * (0.375 * v2 ** 2 + 1.5 * mu * v2 / d + 0.5 * (mu / d) ** 2)).sum() / C ** 2
    return float(energy), ((m * (0.5 * v2 + 3 * mu / d))[:, None] * np.cross(r, v)).sum(0) / C ** 2


def all_pairs_relativistic_terms(b):
    """The first post-Newtonian terms of the energy and of the angular momentum about the
    barycentre of bodies that all pull each other relativistically, which the EIH equations
    conserve: those of the EIH Lagrangian (Landau & Lifshitz, 106.17), with r_ab, n_ab from b to a,
    k_ab = G m_a m_b / r_ab and phi_a = sum_b G m_b / r_ab, over c^2: the energy's
    sum 3/8 m v^4 + sum_ab k_ab (3/2 v_a^2 - 7/4 v_a.v_b - 1/4 (v_a.n_ab)(v_b.n_ab))
    + sum 1/2 m_a phi_a^2, and the angular momentum's sum r_a x p_a, with the momenta's
    p_a = 1/2 m_a v_a^2 v_a + sum_b k_ab (3 v_a - 7/2 v_b - 1/2 (v_b.n_ab) n_ab)."""
    p, v = b.com()
    r, u = b.pos - p, b.vel - v
    m = b.mass
    d = r[:, None, :] - r[None, :, :]
    dist = np.linalg.norm(d, axis=2)
    np.fill_diagonal(dist, np.inf)
    n = d / dist[..., None]
    k = G * m[:, None] * m[None, :] / dist
    v2 = (u ** 2).sum(1)
    vv = u @ u.T
    va_n = np.einsum("abi,ai->ab", n, u)  # v_a . n_ab
    vb_n = np.einsum("abi,bi->ab", n, u)  # v_b . n_ab
    phi = (G * m[None, :] / dist).sum(1)
    energy = (0.375 * m * v2 ** 2).sum() + (k * (1.5 * v2[:, None] - 1.75 * vv
            - 0.25 * va_n * vb_n)).sum() + (0.5 * m * phi ** 2).sum()
    momenta = 0.5 * (m * v2)[:, None] * u + 3 * k.sum(1)[:, None] * u - 3.5 * k @ u - 0.5 * (
            (k * vb_n)[..., None] * n).sum(1)
    return float(energy) / C ** 2, np.cross(r, momenta).sum(0) / C ** 2


def relativistic_allowance(b, k, duration):
    """How much the 1PN terms leave of the change of the angular momentum in `duration` [s]: the
    simulator's term conserves it to first order in mu/(c^2 r), so each body lighter than body k
    may change it by about m h (mu / (c^2 r_p))^2 at each periapsis around it, r_p from its orbit
    in state `b` [kg m^2/s]."""
    total, mu = 0.0, G * b.mass[k]
    for i in np.flatnonzero(b.mass < b.mass[k]):
        r, v = b.pos[i] - b.pos[k], b.vel[i] - b.vel[k]
        mu_pair, h = mu + G * b.mass[i], np.linalg.norm(np.cross(r, v))
        energy = 0.5 * v @ v - mu_pair / np.linalg.norm(r)
        e = math.sqrt(max(0.0, 1 + 2 * energy * h * h / mu_pair ** 2))
        passages = duration / orbital_period(mu_pair, -mu_pair / (2 * energy)) if energy < 0 \
                else 0.0
        total += b.mass[i] * h * (mu * (1 + e) / (C * h) ** 2 * mu_pair) ** 2 * max(1.0, passages)
    return total


def zonal_terms(b, k, entry):
    """The potential energy of every other body in the zonal harmonics of body k (radius R, pole
    p, mu = G m_k), m mu sum J_n R^n P_n(r.p / r) / r^(n+1) (the simulator's forces are minus its
    gradient), and the torque of their forces on those bodies about body k, which its fixed pole
    doesn't take up."""
    others = np.arange(len(b)) != k
    r, m = b.pos[others] - b.pos[k], b.mass[others]
    radius, pole = entry["radius_m"], unit_pole(entry)
    d = np.linalg.norm(r, axis=1)
    s, q = r @ pole / d, radius / d
    legendre, previous = s, np.ones_like(s)  # P_1, P_0
    derivative, previous_derivative = np.ones_like(s), np.zeros_like(s)
    potential, along_pole = np.zeros_like(s), np.zeros_like(s)  # sum J_n q^n P_n and its d/ds
    for n, j in enumerate(entry["zonal"], 2):
        legendre, previous = ((2 * n - 1) * s * legendre - (n - 1) * previous) / n, legendre
        derivative, previous_derivative = previous_derivative + (2 * n - 1) * previous, derivative
        potential += j * q ** n * legendre
        along_pole += j * q ** n * derivative
    mu = G * b.mass[k]
    energy = float((m * mu / d * potential).sum())
    # The forces' part along the pole, -m mu/r^2 sum J_n q^n P'_n p, is what turns the bodies
    # about body k: the rest is along r
    torque = np.cross(r, (-m * mu / d ** 2 * along_pole)[:, None] * pole).sum(0)
    return energy, torque


def extra_energy(sc, b, acting, body_data):
    """The energy terms of the extra forces that act: the oblate bodies' zonal potential about
    their poles in `body_data` (the Bodies section of the state `b`), and the relativistic bodies'
    1PN terms, or those between all pairs [J]. The tesseral harmonics turn with their bodies, which
    trade energy with the orbits, and tides dissipate it, by far less than the tolerance."""
    relativistic, oblate, _ = extra_sources(sc, b, acting)
    all_pairs = all_pairs_relativistic_terms(b)[0] if "all_pairs_relativity" in acting else 0.0
    return all_pairs + sum(relativistic_terms(b, k)[0] for k in relativistic) + sum(
            zonal_terms(b, k, body_data[b.ids[k]])[0] for k in oblate)


def laplace_pole(sc, b, bp, oblate, body_data):
    """The pole of the plane that the orbit of a BoundPair's secondary precesses about, in state `b`
    with its Bodies section, for --verify's inclination check. If its primary is oblate (in
    `oblate`, ids) and itself orbits a primary, the classical Laplace plane (Tremaine et al. 2009):
    the primary's J2 and its satellites inside the orbit, as rings in its equator, turn the orbit
    about its pole, and its own primary's tide about the normal of its orbit, with rates 2 (r_L /
    a)^5 apart, r_L^5 = J2 R^2 a_p^3 (1 - e_p^2)^(3/2) m_p / m_*. The plane's pole lies between, at
    phi from the primary's, tan 2 phi = sin 2 eps / (cos 2 eps + 2 (r_L / a)^5), eps the angle
    between them: the equator for close satellites, the primary's orbital plane for far ones.
    Otherwise the x-y plane's (+z)."""
    z = np.array([0.0, 0.0, 1.0])
    orbit = next((q for q in sc.pairs if q.secondary == bp.primary), None)
    if bp.primary not in oblate or orbit is None:
        return z
    entry = body_data[bp.primary]
    pole = unit_pole(entry)
    inner = [i for i in (bp.inner or (bp.primary,)) if i != bp.primary]
    m_inner = sum(b.mass[b.index(i)] for i in (bp.inner or (bp.primary,)))
    j2r2 = (entry["zonal"][0] * entry["radius_m"] ** 2 * b.mass[b.index(bp.primary)] + 0.5 * sum(
            b.mass[b.index(i)] * pair_elements(b, BoundPair(bp.primary, i, 0, 0, 0))[0] ** 2
            for i in inner)) / m_inner
    a = pair_elements(b, bp)[0]
    a_p, e_p, _ = pair_elements(b, orbit)
    m_p = sum(b.mass[b.index(i)] for i in (orbit.outer or (orbit.secondary,)))
    m_star = orbit.mu / G - m_p
    ratio = 2 * j2r2 * a_p ** 3 * (1 - e_p ** 2) ** 1.5 * m_p / m_star / a ** 5
    # The normal of the primary's orbit, and its part normal to the pole
    def bary(names):
        idx = np.array([b.index(i) for i in names])
        return b.mass[idx] @ b.pos[idx] / b.mass[idx].sum(), b.mass[idx] @ b.vel[
                idx] / b.mass[idx].sum()
    (p_in, v_in), (p_out, v_out) = bary(orbit.inner or (orbit.primary,)), bary(orbit.outer or (
            orbit.secondary,))
    normal = np.cross(p_out - p_in, v_out - v_in)
    normal /= np.linalg.norm(normal)
    towards = normal - (normal @ pole) * pole
    if not np.linalg.norm(towards) > 1e-12:
        return pole
    eps = math.atan2(np.linalg.norm(towards), normal @ pole)
    phi = 0.5 * math.atan2(math.sin(2 * eps), math.cos(2 * eps) + ratio)
    return math.cos(phi) * pole + math.sin(phi) * towards / np.linalg.norm(towards)


def verify(sc, p, cfg, csv_path, simulator, duration=None):
    """Run the simulator for `duration` simulated seconds at the largest allowed timestep
    (timestep_max_s, the worst case a user can speed up to) and check the result, and with an
    early check the state at its time on the way (the run continues from that output, whose
    velocities are synchronized, as after a pause)."""
    if not simulator.exists():
        raise FileNotFoundError(f"{simulator} not found: build the simulator first")
    duration = duration or sc.check_time or 3 * sc.show_period
    dt = round_down(p.dt_max) if math.isfinite(p.dt_max) else p.dt
    iterations = max(1, math.ceil(duration / dt))
    early = min(iterations, math.ceil(sc.early_time / dt)) if (
            sc.early_check or sc.realism_early_checks) else 0
    print(f"  verify: {iterations:,} iterations of {fmt_time(dt)} = {fmt_time(iterations * dt)} "
            f"simulated, ~{fmt_time(iterations / p.ips)} of wall time on the reference machine")
    with tempfile.TemporaryDirectory(prefix="scenario-verify-") as tmp:
        # From the bodies and their Bodies section, to their state and that section's then (the
        # simulator's .bodies.json: the frames turned, the poles precessed)
        def simulate(infile, body_data, steps, outfile):
            test_cfg = json.loads(json.dumps(cfg))
            test_cfg["IO"].update(universe_infile=str(infile),
                    universe_outfile=str(Path(tmp) / outfile), echo_config=False)
            test_cfg["Simulation"].update(iterations=steps, timestep=dt)
            test_cfg["Graphics"]["enabled"] = False  # headless
            test_cfg["Bodies"] = body_data
            cfg_path = Path(tmp) / "config.json"
            cfg_path.write_text(json.dumps(test_cfg, indent=4))
            run = subprocess.run([str(simulator), str(cfg_path), "--verbosity", "INFO"],
                    cwd=REPO_ROOT, capture_output=True, text=True)
            out_path = Path(tmp) / outfile
            if run.returncode != 0 or not out_path.exists():
                print(run.stdout[-2000:], run.stderr[-2000:])
                raise RuntimeError(f"simulator failed (exit code {run.returncode})")
            bodies_path = out_path.with_suffix(".bodies.json")
            return out_path, (json.loads(bodies_path.read_text()) if bodies_path.exists()
                    else body_data)

        t0 = time.time()
        state, body_data, midway = csv_path.resolve(), cfg["Bodies"], None
        if early:
            state, body_data = simulate(state, body_data, early, "early.csv")
            midway = (early * dt, read_csv(state), body_data)
        if early == iterations:
            final = midway[1]
        else:
            out_path, body_data = simulate(state, body_data, iterations - early, "out.csv")
            final = read_csv(out_path)
        wall = time.time() - t0
    print(f"  verify: simulator finished in {wall:.1f} s ({iterations / wall:,.0f} it/s incl. "
            f"startup)")
    return compare(sc, final, p, iterations * dt, midway, body_data)


def compare(sc, final, p, duration, midway=None, final_data=None):
    """Scenario health checks between the initial conditions and the simulator's output after
    `duration` [s] with its Bodies section then (`final_data`, the config's by default), and the
    early check on the state `midway` (its time, bodies and Bodies section), with what the realism
    options that act add to what is conserved."""
    init = sc.bodies
    final_data = final_data if final_data is not None else sc.body_data
    ok = True
    if not np.isfinite(final.pos).all() or not np.isfinite(final.vel).all():
        print("  FAIL: non-finite positions/velocities")
        return False
    acting = acting_realism(sc)
    relativistic, oblate, spinning = extra_sources(sc, init, acting)
    oblate_ids = [init.ids[k] for k in oblate]
    spinning_ids = [init.ids[k] for k in spinning]
    eps = sc.softening
    if len(init) <= 20_000:
        e0 = total_energy(init, eps) + extra_energy(sc, init, acting, sc.body_data)
        e1 = total_energy(final, eps) + extra_energy(sc, final, acting, final_data)
        drift = abs(e1 / e0 - 1)
        tol = 1e-3 if sums_exactly(p.algorithm, init) else 1e-2
        terms = [term for option, term in (("oblateness", "the zonal harmonics' potential"),
                ("relativity", "the 1PN terms")) if option in acting]
        terms = f" (with {' and '.join(terms)})" if terms else ""
        status = "ok" if drift < tol else "WARN"
        print(f"  {status}: total energy{terms} changed by {drift:.2e} (tolerance {tol:g})")
        ok &= drift < tol
    if sc.self_gravitating:
        r0 = lagrangian_radii(subsystem(init, sc.virial_prefix))
        r1 = lagrangian_radii(subsystem(final, sc.virial_prefix))
        label = f" of {sc.virial_prefix}*" if sc.virial_prefix else ""
        print(f"  info: 10/50/90% mass radii{label} " + ", ".join(
                f"{fmt_dist(a)} -> {fmt_dist(b)}" for a, b in zip(r0, r1)))
    # Exact for All Pairs and the GPU's direct sums (pairwise central forces; from a CSV of 10
    # digits, to those), up to the force errors for the trees, and the 1PN terms to first order,
    # with the spins of the bodies whose poles precess. The other oblate bodies' fixed poles don't
    # take up the torques of their zonal harmonics: a single body's conserve the component along
    # its pole, several bodies' are allowed what their torques could change in the run.
    all_pairs = "all_pairs_relativity" in acting
    l0, scale = angular_momentum(init, relativistic, all_pairs)
    l1, _ = angular_momentum(final, [final.index(init.ids[k]) for k in relativistic], all_pairs)
    l0 = l0 + sum((spin_momentum(init, k, sc.body_data[init.ids[k]]) for k in spinning),
            np.zeros(3))
    l1 = l1 + sum((spin_momentum(final, final.index(i), final_data[i]) for i in spinning_ids),
            np.zeros(3))
    if spinning:
        turned = [math.acos(min(1.0, unit_pole(sc.body_data[i]) @ unit_pole(final_data[i])))
                for i in spinning_ids]
        print(f"  info: the poles of {' and '.join(spinning_ids)} precessed by " + ", ".join(
                f'{t / DEG * 3600:.4g}"' for t in turned))
    all_oblate_ids = oblate_ids
    oblate_ids = [i for i in oblate_ids if i not in spinning_ids]  # whose fixed poles don't turn
    tol = 1e-3
    if sums_exactly(p.algorithm, init):
        tol = 1e-9 if len(init) <= CSV_EXACT_MAX_BODIES else 1e-8
    allowed, why = tol, ""
    if relativistic:
        second_order = sum(relativistic_allowance(init, k, duration) for k in relativistic) / scale
        allowed += second_order
        why += f" + {second_order:.2g} for the 1PN terms' second order"
    terms = [term for term, with_it in (("the 1PN terms", relativistic or all_pairs),
            ("the spins", spinning)) if with_it]
    terms = f" (with {' and '.join(terms)})" if terms else ""
    change = float(np.linalg.norm(l1 - l0)) / scale
    if len(oblate_ids) == 1:
        pole = unit_pole(sc.body_data[oblate_ids[0]])
        along = abs(float((l1 - l0) @ pole)) / scale
        print(f"  {'ok' if along < allowed else 'FAIL'}: angular momentum{terms} along "
                f"{possessive(oblate_ids[0])} pole changed by {along:.2e} of sum m |r| |v| "
                f"(tolerance {tol:g}{why}), the total by {change:.2e}: the pole doesn't take up "
                f"the torques of its zonal harmonics")
        ok &= along < allowed
    else:
        if oblate_ids:
            torque = sum(max(np.linalg.norm(zonal_terms(b, b.index(i), sc.body_data[i])[1])
                    for b in (init, final)) for i in oblate_ids)
            allowed += duration * torque / scale
            why += (f" + {duration * torque / scale:.2g} for the torques of the zonal harmonics, "
                    f"which the oblate bodies' fixed poles don't take up: {torque:.3g} N m at most "
                    f"at the start or the end, for {fmt_time(duration)}")
        print(f"  {'ok' if change < allowed else 'FAIL'}: total angular momentum{terms} changed "
                f"by {change:.2e} of sum m |r| |v| (tolerance {tol:g}{why})")
        ok &= change < allowed
    worst, worst_tilt, failed, tilted, laplace = 0.0, 0.0, [], [], False
    unchecked = [] if "oblateness" in acting else list(sc.precessing)
    for bp in sc.pairs:
        poles = [laplace_pole(sc, b, bp, all_oblate_ids, data)
                for b, data in ((init, sc.body_data), (final, final_data))]
        laplace |= poles[0][2] != 1.0
        a0, _, i0 = pair_elements(init, bp, poles[0])
        a1, _, i1 = pair_elements(final, bp, poles[1])
        change = abs(a1 / a0 - 1)
        tilt = 0.0 if bp.secondary in unchecked else abs(i1 - i0)
        worst, worst_tilt = max(worst, change), max(worst_tilt, tilt)
        if not change < 0.1:
            failed.append(f"{bp.secondary} around {bp.primary} (a {fmt_dist(a0)} -> "
                    f"{fmt_dist(a1)})")
        elif not tilt < sc.inclination_tolerance:
            tilted.append(f"{bp.secondary} around {bp.primary} (i {i0 / DEG:.2f} -> "
                    f"{i1 / DEG:.2f} deg)")
    if failed:
        print(f"  FAIL: {len(failed)}/{len(sc.pairs)} bound pairs broke: " + "; ".join(failed[:8]))
    if tilted:
        print(f"  FAIL: {len(tilted)}/{len(sc.pairs)} bound pairs tilted by "
                f"{sc.inclination_tolerance / DEG:g} deg or more: " + "; ".join(tilted[:8]))
    if sc.pairs and not failed and not tilted:
        planes = ", the satellites of oblate planets to their Laplace planes" if laplace else ""
        unchecked = f", not checked for {' and '.join(unchecked)}" if unchecked else ""
        print(f"  ok: all {len(sc.pairs)} bound pairs hold (largest semi-major axis change "
                f"{worst:.2%}, largest inclination change {worst_tilt / DEG:.2g} deg{planes}"
                f"{unchecked})")
    ok &= not failed and not tilted

    def run_checks(check, realism_checks, state, time, body_data, when=""):
        passed_all = True
        for passed, message in check(init, state) if check else []:
            print(f"  {'ok' if passed else 'FAIL'}: {when}{message}")
            passed_all &= passed
        for options, realism_check in realism_checks:  # unless the options don't act
            if not set(options) <= acting:
                print(f"  skipped: {when}a check of {' and '.join(options)}, which "
                        f"{'do' if len(options) > 1 else 'does'} not act")
                continue
            for passed, message in realism_check(init, state, time, body_data):
                print(f"  {'ok' if passed else 'FAIL'}: {when}{message}")
                passed_all &= passed
        return passed_all
    if midway:
        ok &= run_checks(sc.early_check, sc.realism_early_checks, midway[1], midway[0],
                midway[2], f"after {fmt_time(midway[0])}, ")
    ok &= run_checks(sc.check, sc.realism_checks, final, duration, final_data)
    return ok


# ------------------------------------------------------------------------------------------------
# Command line
# ------------------------------------------------------------------------------------------------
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
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0],
            formatter_class=argparse.RawDescriptionHelpFormatter,
            epilog=__doc__.split("\n\n", 1)[1])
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


if __name__ == "__main__":
    sys.exit(main())
