"""TRAPPIST-1's seven planets."""

import math

from ..orbits import Orbiter, build_system
from ..scenario import Scenario, View, scenario, style
from ..solar_system_bodies import SOLAR_SYSTEM_REFERENCE_RADIUS
from ..units import DAY, DEG, G, M_EARTH, M_SUN, R_EARTH, R_SUN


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
