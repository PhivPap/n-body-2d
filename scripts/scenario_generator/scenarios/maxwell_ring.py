"""Maxwell's rings: 36 moonlets sharing an orbit, light enough to stay on it and too heavy."""

import math

import numpy as np

from ..bodies import Bodies, direct_accelerations, planar
from ..orbits import PERIAPSIS_STEP_FRACTION, BoundPair, periapsis_time_scale
from ..scenario import Scenario, View, scenario, style
from ..solar_system_tables import PLANET_GM, ZONAL_HARMONICS
from ..units import G, KM, mass_from_gm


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
