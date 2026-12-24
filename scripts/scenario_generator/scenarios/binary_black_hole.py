"""Two supermassive black holes in a disk of gas clouds."""

import math

import numpy as np

from ..bodies import Bodies, ids_with_prefix, relative_to
from ..checks import combined, thickness_check
from ..equilibria import PowerLawDisk, circular_disk
from ..orbits import Orbiter, build_system, orbital_period
from ..scenario import Scenario, View, scaled, scenario, style
from ..units import G, M_SUN, PC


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
