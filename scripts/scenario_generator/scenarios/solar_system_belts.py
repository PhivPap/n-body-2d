"""The Solar System with its belts of small bodies."""

import math

import numpy as np

from ..bodies import Bodies, ids_with_prefix, particle_counts
from ..checks import bound_fraction_check, combined, thickness_check
from ..conserved import angular_momentum
from ..orbits import euler_rotation, orbit_state, orbital_period
from ..scenario import Scenario, View, scaled, scenario, style
from ..solar_system_bodies import PLANET_STYLES, solar_system_at
from ..solar_system_tables import BARYCENTRES_J2000, HORIZONS_J2000
from ..units import AU, DEG, G, M_SUN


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
