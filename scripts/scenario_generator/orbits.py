"""Keplerian orbits: states from elements and back, the systems of bodies built of them, and the
timesteps that they need."""

import math
from dataclasses import dataclass, field

import numpy as np

from .bodies import Bodies
from .units import G

STEPS_PER_ORBIT = 300  # minimum steps per orbit of the tightest bound pair (timestep_max_s)
PERIAPSIS_STEP_FRACTION = 0.03  # max step as a fraction of sqrt(r_p^3 / GM) of eccentric orbits


def euler_rotation(node, inclination, arg_periapsis):
    """The rotations R_z(node) R_x(inclination) R_z(arg_periapsis), broadcast over arrays of angles
    (shape (..., 3, 3)): from an orbit's perifocal frame to the reference frame. Their columns are
    the unit vectors towards the periapsis (P), a right angle ahead of it in the direction of
    motion (Q) and along the angular momentum (the orbit's pole)."""
    cn, sn, ci, si, cw, sw = np.broadcast_arrays(np.cos(node), np.sin(node), np.cos(inclination),
            np.sin(inclination), np.cos(arg_periapsis), np.sin(arg_periapsis))
    return np.stack([np.stack([cn * cw - sn * ci * sw, -cn * sw - sn * ci * cw, sn * si], -1),
            np.stack([sn * cw + cn * ci * sw, -sn * sw + cn * ci * cw, -cn * si], -1),
            np.stack([si * sw, si * cw, ci], -1)], -2)


def true_anomaly(mean_anomaly, e):
    """Solve Kepler's equation (vectorized) and return the true anomaly of an ellipse."""
    M = np.remainder(np.asarray(mean_anomaly, float) + np.pi, 2 * np.pi) - np.pi
    e = np.asarray(e, float)
    E = M + 0.85 * e * np.sign(M)  # Danby's starter: Newton converges for every e < 1
    for _ in range(60):
        dE = (E - e * np.sin(E) - M) / (1 - e * np.cos(E))
        E = E - dE
        if np.all(np.abs(dE) < 1e-15):
            break
    return 2 * np.arctan2(np.sqrt(1 + e) * np.sin(E / 2), np.sqrt(1 - e) * np.cos(E / 2))


def conic_state(mu, periapsis, e, nu, arg_periapsis=0.0, inclination=0.0, node=0.0):
    """Relative position & velocity on any conic (e < 1, = 1 or > 1) at true anomaly `nu`, in the
    orbital plane of `inclination` with its ascending node at `node` (from the x axis), and the
    periapsis `arg_periapsis` past the node in the direction of motion. At inclination 0 the orbit
    is in the x-y plane, counter-clockwise seen from +z, its periapsis `node + arg_periapsis` from
    the x axis."""
    p = np.asarray(periapsis * (1 + e), float)
    nu = np.asarray(nu, float)
    r = p / (1 + e * np.cos(nu))
    rot = euler_rotation(node, inclination, arg_periapsis)
    P, Q = rot[..., 0], rot[..., 1]
    v = np.sqrt(mu / p)
    pos = (r * np.cos(nu))[..., None] * P + (r * np.sin(nu))[..., None] * Q
    vel = (-v * np.sin(nu))[..., None] * P + (v * (e + np.cos(nu)))[..., None] * Q
    return pos, vel


def orbit_state(mu, a, e, arg_periapsis, mean_anomaly, inclination=0.0, node=0.0):
    return conic_state(mu, np.asarray(a) * (1 - np.asarray(e)), e, true_anomaly(mean_anomaly, e),
            arg_periapsis, inclination, node)


def orbital_period(mu, a):
    return 2 * math.pi * math.sqrt(a ** 3 / mu)


def periapsis_time_scale(mu, r_periapsis):
    return math.sqrt(r_periapsis ** 3 / mu)


def orbit_dt_limit(mu, a, e):
    """Largest timestep that keeps an orbit healthy under the simulator's leapfrog."""
    return min(orbital_period(mu, a) / STEPS_PER_ORBIT,
            PERIAPSIS_STEP_FRACTION * periapsis_time_scale(mu, a * (1 - e)))


def parabolic_true_anomaly(mu, periapsis, time_to_periapsis):
    """True anomaly (< 0, approaching) on a parabola `time_to_periapsis` before periapsis:
    Barker's equation D + D^3/3 = -2 t sqrt(mu / p^3), D = tan(nu / 2), solved with Cardano."""
    p = 2 * periapsis
    w = 3 * time_to_periapsis * math.sqrt(mu / p ** 3)
    s = math.sqrt(w * w + 1)
    return 2 * math.atan(float(np.cbrt(s - w) - np.cbrt(s + w)))


def place_parabolic(b1, b2, periapsis, time_to_periapsis, arg_periapsis=0.0, inclination=0.0,
        node=0.0):
    """Two systems (treated as point masses) on a parabolic orbit, oriented as in conic_state()
    (by default in the x-y plane, counter-clockwise seen from +z), that reaches periapsis after
    `time_to_periapsis`."""
    m1, m2 = b1.total_mass, b2.total_mass
    mu = G * (m1 + m2)
    r, v = conic_state(mu, periapsis, 1.0, parabolic_true_anomaly(mu, periapsis,
            time_to_periapsis), arg_periapsis, inclination, node)
    f = m2 / (m1 + m2)
    return Bodies.concat(b1.moved(-f * r, -f * v), b2.moved((1 - f) * r, (1 - f) * v))


def disk_tilt(inclination, arg_pericentre, pericentre):
    """The rotation that turns a disk spinning about +z to Toomre & Toomre's (1972) orientation
    towards a companion whose orbit lies in the x-y plane (counter-clockwise seen from +z, its
    pericentre at the angle `pericentre` from the x axis): seen from the disk, the companion's
    orbit is inclined by `inclination` (0: prograde in the disk's plane, pi: retrograde) and
    reaches pericentre `arg_pericentre` past its ascending node, where it rises through the disk's
    plane on the side the spin points to."""
    return euler_rotation(pericentre - arg_pericentre + math.pi, inclination, 0.0)


@dataclass
class Orbiter:
    """A body (with its own satellites) on a Keplerian orbit; angles in radians, oriented as in
    conic_state(). Orbits are Jacobi orbits: around the barycentre of the central body plus all
    *inner* orbiters."""
    name: str
    mass: float
    a: float
    e: float = 0.0
    arg_periapsis: float = 0.0
    mean_anomaly: float = 0.0
    inclination: float = 0.0
    node: float = 0.0
    satellites: list = field(default_factory=list)


@dataclass
class BoundPair:
    """An orbit that must hold: the generator resolves it with the timestep and --verify checks
    that it still exists with a similar semi-major axis and inclination. Like the orbits in
    build_system() these are Jacobi orbits: the barycentre of `outer` (default: the secondary)
    around the barycentre of `inner` (default: the primary), e.g. Nix around Pluto + Charon."""
    primary: str
    secondary: str
    a: float
    e: float
    mu: float
    inner: tuple = ()
    outer: tuple = ()

    @property
    def dt_limit(self):
        return orbit_dt_limit(self.mu, self.a, self.e)


def build_system(name, mass, satellites, circular_mu=None):
    """Central body plus (recursively) orbiting subsystems, returned in the barycentric frame,
    together with the bound pairs (central, orbiter) of every level. With `circular_mu`, (mu, r)
    -> r v^2 of circular orbits of radius r around the central body (equatorial_mu() of an oblate
    one), its satellites' orbits are placed with that mu at their semi-major axis, which keeps them
    near the shapes their elements give."""
    system = Bodies.single(name, mass)
    pairs = []
    for sat in sorted(satellites, key=lambda s: s.a):
        sub, sub_pairs = build_system(sat.name, sat.mass, sat.satellites)
        mu = G * (system.total_mass + sub.total_mass)
        r, v = orbit_state(circular_mu(mu, sat.a) if circular_mu else mu, sat.a, sat.e,
                sat.arg_periapsis, sat.mean_anomaly, sat.inclination, sat.node)
        pairs += [BoundPair(name, sat.name, sat.a, sat.e, mu, tuple(system.ids.tolist()),
                tuple(sub.ids.tolist()))] + sub_pairs
        system = Bodies.concat(system, sub.moved(r, v)).in_com_frame()
    return system, pairs


def pair_elements(b, bp, pole=(0.0, 0.0, 1.0)):
    """Semi-major axis, eccentricity and inclination (to the plane normal to the unit vector
    `pole`, by default the x-y plane) of a (Jacobi) BoundPair in state `b`; an unbound pair has an
    infinite semi-major axis and eccentricity."""
    def bary(names):
        idx = np.array([b.index(nm) for nm in names])
        m = b.mass[idx]
        return m.sum(), (m[:, None] * b.pos[idx]).sum(0) / m.sum(), (m[:, None] * b.vel[
                idx]).sum(0) / m.sum()

    m_in, p_in, v_in = bary(bp.inner or (bp.primary,))
    m_out, p_out, v_out = bary(bp.outer or (bp.secondary,))
    mu = G * (m_in + m_out)
    dr, dv = p_out - p_in, v_out - v_in
    h = np.cross(dr, dv)
    inclination = math.atan2(np.linalg.norm(np.cross(h, pole)), h @ pole)
    energy = 0.5 * dv @ dv - mu / np.linalg.norm(dr)
    if energy >= 0:
        return math.inf, math.inf, inclination
    a = -mu / (2 * energy)
    return a, math.sqrt(max(0.0, 1 - h @ h / (mu * a))), inclination


def jacobi_pairs(b, primary, orbiters):
    """The BoundPairs of `orbiters` (tuples of ids: an orbiter, then its satellites) around
    `primary`, in the order given: Jacobi orbits as in build_system(), each around the barycentre
    of the primary and the orbiters before it, with the semi-major axis and eccentricity they have
    in state `b`."""
    pairs, inner = [], (primary,)
    for outer in orbiters:
        mu = G * sum(b.mass[b.index(i)] for i in inner + outer)
        a, e, _ = pair_elements(b, BoundPair(primary, outer[0], 0.0, 0.0, mu, inner, outer))
        pairs.append(BoundPair(primary, outer[0], a, e, mu, inner, outer))
        inner += outer
    return pairs


def relative_orbit(b, body, center):
    """The eccentricity vector, the angular momentum per unit mass and mu = G (m1 + m2) of body
    `body` around body `center` in state `b`."""
    i, k = b.index(body), b.index(center)
    r, v = b.pos[i] - b.pos[k], b.vel[i] - b.vel[k]
    mu = G * (b.mass[i] + b.mass[k])
    return ((v @ v - mu / np.linalg.norm(r)) * r - (r @ v) * v) / mu, np.cross(r, v), mu
