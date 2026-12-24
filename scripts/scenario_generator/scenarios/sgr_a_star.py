"""The S-stars around the Milky Way's central black hole."""

import math

import numpy as np

from ..checks import possessive
from ..orbits import Orbiter, build_system, orbital_period, relative_orbit
from ..realism import RealismOption
from ..scenario import Scenario, View, scenario, style
from ..solar_system_bodies import body_entry
from ..units import AU, C, DEG, G, M_SUN, YEAR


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
