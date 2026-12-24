"""A dwarf galaxy torn into streams by a massive one."""

import math

import numpy as np

from ..bodies import Bodies, densest
from ..equilibria import (GalaxyModel, Hernquist, Plummer, RadialField, galaxy_dt_max, make_galaxy,
        sample_spheroid)
from ..scenario import Scenario, View, scaled, scenario, style
from ..simulator import legend_key
from ..units import DEG, G, KPC, M_SUN, YEAR, fmt_dist


def radial_period(psi, r_apo, r_peri):
    """The speed at apocentre and the radial period of an orbit between r_apo and r_peri in the
    spherical relative potential psi(r) (> 0, increasing inwards)."""
    v_apo = math.sqrt(2 * (psi(r_peri) - psi(r_apo)) / ((r_apo / r_peri) ** 2 - 1))
    # r = (r_apo + r_peri) / 2 - (r_apo - r_peri) / 2 cos u spares the apsides' singularities
    u = (np.arange(4000) + 0.5) * math.pi / 4000
    r = 0.5 * (r_apo + r_peri) - 0.5 * (r_apo - r_peri) * np.cos(u)
    v_r = np.sqrt(np.maximum(v_apo ** 2 + 2 * (psi(r) - psi(r_apo)) - (r_apo * v_apo / r) ** 2,
            1e-300))
    return v_apo, 2 * float((0.5 * (r_apo - r_peri) * np.sin(u) / v_r).sum()) * math.pi / 4000


def stream_check(label, prefix, center, radius, required, spread):
    """--verify check: a satellite was torn into streams: at least `required` of the bodies whose
    ids start with `prefix` are farther than `radius` from what is left of it (its densest part)
    and spread round the host (the bodies whose ids start with `center`, their densest part): a
    tenth of those stripped are more than `spread` [rad] ahead of or behind it, seen from there."""
    def check(init, final):
        pos = final.pos[np.char.startswith(final.ids, prefix)]
        host = densest(final.pos[np.char.startswith(final.ids, center)], radius)
        rest = densest(pos, radius)
        stripped = np.linalg.norm(pos - rest, axis=1) > radius
        a, b = pos[stripped] - host, rest - host
        angle = np.arctan2(np.linalg.norm(np.cross(a, b), axis=1), a @ b)
        reach = float(np.quantile(angle, 0.9)) if stripped.any() else 0.0
        return [(stripped.mean() >= required and reach >= spread, f"{stripped.mean():.0%} of the "
                f"{label} torn off, farther than {fmt_dist(radius)} from what is left of it "
                f"(required {required:.0%}), a tenth of them more than {reach / DEG:.0f} deg ahead "
                f"of or behind it round the host (required {spread / DEG:.0f})")]

    return check


@scenario("tidal-stream", "galactic",
        "A dwarf galaxy torn into long tidal streams by a massive host (300k bodies)")
def tidal_stream(rng, scale):
    eps = 0.03 * KPC  # about the particles' spacing at the dwarf's centre
    n = scaled(100_000, scale, 1000)
    # Loose enough to lose about a quarter of its stars at each of its first two pericentres and
    # the rest at the third, like the Sagittarius dwarf: a 1 kpc Plummer sphere keeps 70% after
    # two, and its dense core outshines the streams
    dwarf_model = Plummer(2e9 * M_SUN, 1.25 * KPC, 8 * KPC, 5 * KPC)
    pos, vel = sample_spheroid(rng, n, dwarf_model, RadialField([], eps, spheroids=[dwarf_model]))
    dwarf = Bodies.group("dwarf-", dwarf_model.mass / n, pos, vel).in_com_frame()
    # A spheroidal galaxy, its stellar body and dark halo live particles of equal masses: with
    # twice as many as the dwarf the streams come out as they do with four times as many
    host, fld = make_galaxy(rng, GalaxyModel(bulge=Hernquist(1e10 * M_SUN, 1 * KPC, 10 * KPC,
            5 * KPC), halo=Hernquist(1.9e11 * M_SUN, 12 * KPC, 100 * KPC, 60 * KPC)), 2 * n, eps,
            "host-")
    # From the apocentre (50 kpc) to a 10 kpc pericentre in the host's potential, the dwarf
    # pulling as a point mass, in the x-y plane
    apo, peri = 50 * KPC, 10 * KPC
    v_apo, P = radial_period(lambda r: fld.mean_psi(r) + G * dwarf.total_mass / r, apo, peri)
    f = dwarf.total_mass / (host.total_mass + dwarf.total_mass)
    r, v = np.array([apo, 0.0, 0.0]), np.array([0.0, v_apo, 0.0])
    bodies = Bodies.concat(host.moved(-f * r, -f * v), dwarf.moved((1 - f) * r, (1 - f) * v))
    return Scenario(bodies.in_com_frame(), "A dwarf galaxy (2e9 solar masses, 100k stars in "
            "equilibrium) on an eccentric orbit (50 to 10 kpc) around a spheroidal galaxy of 2e11 "
            "solar masses, its stars and dark halo 200k live particles. Each pericentre passage "
            "strips stars into a leading and a trailing stream, which wrap around the host like "
            "the Sagittarius stream, until the dwarf dissolves at the third. The host is "
            "spherical, so the streams stay near the plane of the dwarf's orbit.",
            View(65 * KPC, elevation=60), show_period=P, show_seconds=20,
            softening=eps, dt_max=galaxy_dt_max(fld, eps), trails=0.0,
            # The razor-thin version's median force error at 0.3 (0.45% against 0.47%)
            theta=0.9, self_gravitating=True, check_time=2 * P, virial_prefix="dwarf-",
            check=stream_check("dwarf's stars", "dwarf-", "host-b", 5 * KPC, 0.3, 90 * DEG),
            tips=[f"Each orbit takes ~{P / (1e9 * YEAR):.1f} billion years; streams grow at every "
                    "pericentre.", "Turn the view edge-on to the dwarf's orbit (left-drag) to see "
                    f"the streams stay near its plane; {legend_key(bodies, 'host-h')} hides the "
                    "host's dark halo."],
            styles={"dwarf": style("#bcd3ff"), "host-b": style("#ffd08a"),
                    "host-h": style("#7d6aa8", 0.25)})
