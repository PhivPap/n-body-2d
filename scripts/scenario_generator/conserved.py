"""What a run conserves: the energy and the angular momentum, with the terms of the extra forces
that the realism options turn on."""

import math

import numpy as np

from .bodies import pair_sum
from .orbits import orbital_period
from .realism import extra_sources
from .units import C, G


def total_energy(b, eps):
    return 0.5 * float((b.mass * (b.vel ** 2).sum(1)).sum()) + pair_sum(b, eps, max_targets=len(b))


def angular_momentum(b, relativistic=(), all_pairs=False):
    """The total angular momentum about the barycentre, with the 1PN terms of the bodies lighter
    than each of the `relativistic` ones (indices) in its field (relativistic_terms()), or with
    `all_pairs` those between all pairs (all_pairs_relativistic_terms()), and its scale, the sum
    of m |r| |v| about the barycentre, which unlike the total doesn't vanish in a system that moves
    (not even in an expanding one, whose bodies move radially)."""
    p, v = b.com()
    r, u = b.pos - p, b.vel - v
    scale = (b.mass * np.linalg.norm(r, axis=1) * np.linalg.norm(u, axis=1)).sum()
    total = (b.mass[:, None] * np.cross(r, u)).sum(0)
    if all_pairs:
        total = total + all_pairs_relativistic_terms(b)[1]
    return total + sum((relativistic_terms(b, k)[1] for k in relativistic), np.zeros(3)), \
            float(scale)


def unit_pole(entry):
    pole = np.asarray(entry["pole"], float)
    return pole / np.linalg.norm(pole)


def spin_momentum(b, k, entry):
    """The angular momentum of body k's spin [kg m^2/s]: its moment of inertia C = c M R^2 times
    its spin rate, along its pole."""
    moment = entry["moment_of_inertia"] * b.mass[k] * entry["radius_m"] ** 2
    return moment * entry["spin_rate_rad_s"] * unit_pole(entry)


def relativistic_terms(b, k):
    """The first post-Newtonian terms of the energy and of the angular momentum of the bodies
    lighter than body k in its field, as the simulator's test-particle term moves them: with r and
    v relative to the body, mu = G m_k, the terms of the Lagrangian v^2/2 + mu/r + (v^4/8 + 3 mu
    v^2/(2 r) - mu^2/(2 r^2))/c^2, whose energy and angular momentum the term conserves to first
    order in 1/c^2 (the reactions on the body, and its own motion, change them by m_i/m_k of
    that): m (3 v^4/8 + 3 mu v^2/(2 r) + mu^2/(2 r^2))/c^2 and m (r x v)(v^2/2 + 3 mu/r)/c^2."""
    lighter = b.mass < b.mass[k]
    r, v = b.pos[lighter] - b.pos[k], b.vel[lighter] - b.vel[k]
    m, mu = b.mass[lighter], G * b.mass[k]
    d, v2 = np.linalg.norm(r, axis=1), (v ** 2).sum(1)
    energy = (m * (0.375 * v2 ** 2 + 1.5 * mu * v2 / d + 0.5 * (mu / d) ** 2)).sum() / C ** 2
    return float(energy), ((m * (0.5 * v2 + 3 * mu / d))[:, None] * np.cross(r, v)).sum(0) / C ** 2


def all_pairs_relativistic_terms(b):
    """The first post-Newtonian terms of the energy and of the angular momentum about the
    barycentre of bodies that all pull each other relativistically, which the EIH equations
    conserve: those of the EIH Lagrangian (Landau & Lifshitz, 106.17), with r_ab, n_ab from b to a,
    k_ab = G m_a m_b / r_ab and phi_a = sum_b G m_b / r_ab, over c^2: the energy's
    sum 3/8 m v^4 + sum_ab k_ab (3/2 v_a^2 - 7/4 v_a.v_b - 1/4 (v_a.n_ab)(v_b.n_ab))
    + sum 1/2 m_a phi_a^2, and the angular momentum's sum r_a x p_a, with the momenta's
    p_a = 1/2 m_a v_a^2 v_a + sum_b k_ab (3 v_a - 7/2 v_b - 1/2 (v_b.n_ab) n_ab)."""
    p, v = b.com()
    r, u = b.pos - p, b.vel - v
    m = b.mass
    d = r[:, None, :] - r[None, :, :]
    dist = np.linalg.norm(d, axis=2)
    np.fill_diagonal(dist, np.inf)
    n = d / dist[..., None]
    k = G * m[:, None] * m[None, :] / dist
    v2 = (u ** 2).sum(1)
    vv = u @ u.T
    va_n = np.einsum("abi,ai->ab", n, u)  # v_a . n_ab
    vb_n = np.einsum("abi,bi->ab", n, u)  # v_b . n_ab
    phi = (G * m[None, :] / dist).sum(1)
    energy = (0.375 * m * v2 ** 2).sum() + (k * (1.5 * v2[:, None] - 1.75 * vv
            - 0.25 * va_n * vb_n)).sum() + (0.5 * m * phi ** 2).sum()
    momenta = 0.5 * (m * v2)[:, None] * u + 3 * k.sum(1)[:, None] * u - 3.5 * k @ u - 0.5 * (
            (k * vb_n)[..., None] * n).sum(1)
    return float(energy) / C ** 2, np.cross(r, momenta).sum(0) / C ** 2


def relativistic_allowance(b, k, duration):
    """How much the 1PN terms leave of the change of the angular momentum in `duration` [s]: the
    simulator's term conserves it to first order in mu/(c^2 r), so each body lighter than body k
    may change it by about m h (mu / (c^2 r_p))^2 at each periapsis around it, r_p from its orbit
    in state `b` [kg m^2/s]."""
    total, mu = 0.0, G * b.mass[k]
    for i in np.flatnonzero(b.mass < b.mass[k]):
        r, v = b.pos[i] - b.pos[k], b.vel[i] - b.vel[k]
        mu_pair, h = mu + G * b.mass[i], np.linalg.norm(np.cross(r, v))
        energy = 0.5 * v @ v - mu_pair / np.linalg.norm(r)
        e = math.sqrt(max(0.0, 1 + 2 * energy * h * h / mu_pair ** 2))
        passages = duration / orbital_period(mu_pair, -mu_pair / (2 * energy)) if energy < 0 \
                else 0.0
        total += b.mass[i] * h * (mu * (1 + e) / (C * h) ** 2 * mu_pair) ** 2 * max(1.0, passages)
    return total


def zonal_terms(b, k, entry):
    """The potential energy of every other body in the zonal harmonics of body k (radius R, pole
    p, mu = G m_k), m mu sum J_n R^n P_n(r.p / r) / r^(n+1) (the simulator's forces are minus its
    gradient), and the torque of their forces on those bodies about body k, which its fixed pole
    doesn't take up."""
    others = np.arange(len(b)) != k
    r, m = b.pos[others] - b.pos[k], b.mass[others]
    radius, pole = entry["radius_m"], unit_pole(entry)
    d = np.linalg.norm(r, axis=1)
    s, q = r @ pole / d, radius / d
    legendre, previous = s, np.ones_like(s)  # P_1, P_0
    derivative, previous_derivative = np.ones_like(s), np.zeros_like(s)
    potential, along_pole = np.zeros_like(s), np.zeros_like(s)  # sum J_n q^n P_n and its d/ds
    for n, j in enumerate(entry["zonal"], 2):
        legendre, previous = ((2 * n - 1) * s * legendre - (n - 1) * previous) / n, legendre
        derivative, previous_derivative = previous_derivative + (2 * n - 1) * previous, derivative
        potential += j * q ** n * legendre
        along_pole += j * q ** n * derivative
    mu = G * b.mass[k]
    energy = float((m * mu / d * potential).sum())
    # The forces' part along the pole, -m mu/r^2 sum J_n q^n P'_n p, is what turns the bodies
    # about body k: the rest is along r
    torque = np.cross(r, (-m * mu / d ** 2 * along_pole)[:, None] * pole).sum(0)
    return energy, torque


def extra_energy(sc, b, acting, body_data):
    """The energy terms of the extra forces that act: the oblate bodies' zonal potential about
    their poles in `body_data` (the Bodies section of the state `b`), and the relativistic bodies'
    1PN terms, or those between all pairs [J]. The tesseral harmonics turn with their bodies, which
    trade energy with the orbits, and tides dissipate it, by far less than the tolerance."""
    relativistic, oblate, _ = extra_sources(sc, b, acting)
    all_pairs = all_pairs_relativistic_terms(b)[0] if "all_pairs_relativity" in acting else 0.0
    return all_pairs + sum(relativistic_terms(b, k)[0] for k in relativistic) + sum(
            zonal_terms(b, k, body_data[b.ids[k]])[0] for k in oblate)
