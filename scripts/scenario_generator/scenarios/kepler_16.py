"""Kepler-16: a planet and a ring of debris around a binary star."""

import math

import numpy as np

from ..bodies import Bodies
from ..checks import bound_fraction_check
from ..equilibria import PowerLawDisk, circular_disk
from ..orbits import BoundPair, Orbiter, build_system, orbit_state
from ..scenario import Scenario, View, scaled, scenario, style
from ..units import AU, DAY, DEG, G, M_JUPITER, M_SUN, R_JUPITER, R_SUN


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
