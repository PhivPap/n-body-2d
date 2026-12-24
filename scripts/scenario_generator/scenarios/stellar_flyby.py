"""A star passing another, both with debris disks."""

import math

import numpy as np

from ..bodies import Bodies, ids_with_prefix, relative_to
from ..checks import combined, thickness_check
from ..equilibria import PowerLawDisk, circular_disk
from ..orbits import Orbiter, build_system, euler_rotation, place_parabolic
from ..scenario import Scenario, View, scaled, scenario, style
from ..units import AU, DEG, G, KM, M_EARTH, M_SUN, R_SUN, YEAR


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
