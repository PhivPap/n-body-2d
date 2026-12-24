"""The checks of --verify that several scenarios share: a scenario's own are in its module. A check
(Scenario.check) takes the initial and the final bodies and returns [(passed, message), ...]."""

import math

import numpy as np

from .bodies import relative_to
from .units import DEG, G


def possessive(name):
    return name + ("'" if name.endswith("s") else "'s")


def combined(*checks):
    """--verify checks one after the other."""
    return lambda init, final: [result for check in checks for result in check(init, final)]


def bound_fraction_check(label, idx_of, center, a_tolerance=0.1, required=0.98):
    """--verify check: the share of particles still orbiting `center` (a body's id, or a tuple of
    ids for their barycentre) with a similar semi-major axis."""
    names = center if isinstance(center, tuple) else (center,)

    def check(init, final):
        idx = idx_of(init)

        def axes(b):
            dr, dv, m = relative_to(b, idx, center)
            mu = G * (m + b.mass[idx])
            energy = 0.5 * (dv ** 2).sum(1) - mu / np.linalg.norm(dr, axis=1)
            return np.where(energy < 0, -mu / (2 * np.minimum(energy, -1e-300)), np.inf)

        kept = np.mean(np.abs(axes(final) / axes(init) - 1) < a_tolerance)
        return [(kept >= required, f"{kept:.2%} of the {label} still orbit {'+'.join(names)} "
                f"within {a_tolerance:.0%} of their semi-major axis (required {required:.1%})")]

    return check


def thickness_check(label, idx_of, center, tolerance=0.1, floor=0.0, bins=8):
    """--verify check: a disk's thickness, the RMS angle between its particles' orbits around
    `center` (as in bound_fraction_check()) and the mean orbit plane of the particles of the
    annulus they started in (`bins` of equal counts), which leaves out warps, changes by less than
    `tolerance` of itself or `floor` [rad] (for flat rings)."""
    def thickness(b, idx, group):
        normal = np.cross(*relative_to(b, idx, center)[:2])
        mean = np.array([normal[group == g].sum(0) for g in range(bins)])[group]
        angle = np.arctan2(np.linalg.norm(np.cross(normal, mean), axis=1), (normal * mean).sum(1))
        return math.sqrt(np.mean(angle ** 2))

    def check(init, final):
        idx = idx_of(init)
        r = np.linalg.norm(relative_to(init, idx, center)[0], axis=1)
        group = np.argsort(np.argsort(r)) * bins // len(idx)
        i0, i1 = thickness(init, idx, group), thickness(final, idx, group)
        allowed = max(tolerance * i0, floor)
        return [(abs(i1 - i0) < allowed, f"the {label} are {i0 / DEG:.3g} -> {i1 / DEG:.3g} deg "
                f"thick (RMS inclination to the mean plane of their annulus; allowed change "
                f"{allowed / DEG:.2g} deg)")]

    return check
