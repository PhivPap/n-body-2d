"""The Solar System with everything: moons, belts, and the four giant planets' rings."""

import math

import numpy as np

from ..bodies import Bodies, ids_with_prefix, particle_counts, planar
from ..checks import bound_fraction_check, combined, possessive, thickness_check
from ..orbits import STEPS_PER_ORBIT, orbit_state, orbital_period
from ..scenario import Scenario, View, scaled, scenario, style
from ..simulator import legend_key
from ..solar_system_bodies import (PLANET_STYLES, SOLAR_SYSTEM_REFERENCE_RADIUS, rotation,
        solar_system_at, solar_system_data)
from ..solar_system_tables import BARYCENTRES_J2000, HORIZONS_J2000
from ..units import AU, DAY, DEG, G, J2000_EPOCH, KM
from .saturn_rings import SATURN_RING_INNER, SATURN_RING_SEGMENTS, saturn_ring_radii
from .solar_system_belts import SMALL_BODY_COLORS, small_bodies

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
