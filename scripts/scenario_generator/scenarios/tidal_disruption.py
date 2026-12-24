"""A star shredded by a black hole."""

import math

import numpy as np

from ..bodies import Bodies, densest, ids_with_prefix, relative_to
from ..equilibria import Polytrope, RadialField, sample_spheroid
from ..orbits import PERIAPSIS_STEP_FRACTION, orbital_period, periapsis_time_scale, place_parabolic
from ..scenario import Scenario, View, scaled, scenario, style
from ..units import G, M_SUN, R_SUN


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
