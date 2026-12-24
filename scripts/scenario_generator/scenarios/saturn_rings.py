"""Saturn's rings and moons."""

import math

import numpy as np
from scipy.optimize import brentq
from scipy.special import eval_legendre

from ..bodies import Bodies, ids_with_prefix, planar
from ..checks import bound_fraction_check, combined, possessive, thickness_check
from ..conserved import unit_pole
from ..orbits import STEPS_PER_ORBIT, Orbiter, build_system, orbital_period, relative_orbit
from ..realism import RealismOption
from ..scenario import Scenario, View, scaled, scenario, style
from ..solar_system_bodies import body_entry
from ..solar_system_tables import MOONS, PLANET_GM
from ..units import DAY, DEG, G, KM, fmt_time, mass_from_gm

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


def equatorial_mu(mu, entry, r):
    """r v^2 of circular orbits of radius r (an array) in the equatorial plane of a body of mu = G
    m with the zonal harmonics of its Bodies `entry`: mu (1 - sum (n + 1) P_n(0) J_n (R/r)^n),
    whose odd terms vanish. Keplerian circles in the plane are that much too slow: J2 makes them
    epicycles 1.5 J2 (R/r)^2 r wide, ~1000 km for Saturn's rings."""
    q = entry["radius_m"] / np.asarray(r, float)
    return mu * (1 - sum((n + 1) * eval_legendre(n, 0.0) * j * q ** n
            for n, j in enumerate(entry["zonal"], 2)))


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
