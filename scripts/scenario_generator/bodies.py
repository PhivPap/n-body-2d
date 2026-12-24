"""The bodies of a system, and what is measured on them: their parts, their radii and the sums of
their gravity."""

from dataclasses import dataclass

import numpy as np

from .units import G


@dataclass
class Bodies:
    ids: np.ndarray  # str
    mass: np.ndarray  # (n,)
    pos: np.ndarray  # (n, 3)
    vel: np.ndarray  # (n, 3)

    @staticmethod
    def single(name, mass, pos=(0.0, 0.0, 0.0), vel=(0.0, 0.0, 0.0)):
        return Bodies(np.array([name]), np.array([float(mass)]), np.array([pos], float),
                np.array([vel], float))

    @staticmethod
    def group(prefix, mass, pos, vel):
        n = len(pos)
        ids = np.char.add(prefix, np.arange(n).astype(str))
        return Bodies(ids, np.broadcast_to(np.asarray(mass, float), (n,)).copy(),
                np.asarray(pos, float), np.asarray(vel, float))

    @staticmethod
    def concat(*parts):
        parts = [p for p in parts if len(p)]
        return Bodies(np.concatenate([p.ids for p in parts]),
                np.concatenate([p.mass for p in parts]),
                np.concatenate([p.pos for p in parts]), np.concatenate([p.vel for p in parts]))

    def __len__(self):
        return len(self.mass)

    @property
    def total_mass(self):
        return float(self.mass.sum())

    def com(self):
        m = self.mass[:, None]
        return (m * self.pos).sum(0) / self.total_mass, (m * self.vel).sum(0) / self.total_mass

    def moved(self, dpos=(0.0, 0.0, 0.0), dvel=(0.0, 0.0, 0.0)):
        return Bodies(self.ids, self.mass, self.pos + np.asarray(dpos, float),
                self.vel + np.asarray(dvel, float))

    def in_com_frame(self):
        p, v = self.com()
        return self.moved(-p, -v)

    def turned(self, rot):
        """Turned by the rotation matrix `rot`."""
        return Bodies(self.ids, self.mass, self.pos @ rot.T, self.vel @ rot.T)

    def index(self, name):
        hits = np.flatnonzero(self.ids == name)
        if len(hits) != 1:
            raise KeyError(name)
        return int(hits[0])


def planar(xy):
    """2D vectors (..., 2) as 3D vectors in the x-y plane."""
    xy = np.asarray(xy, float)
    return np.concatenate([xy, np.zeros(xy.shape[:-1] + (1,))], -1)


def ids_with_prefix(prefix):
    return lambda b: np.flatnonzero(np.char.startswith(b.ids, prefix))


def subsystem(b, prefix):
    """Bodies whose ids start with `prefix`; without one, all bodies except any single body
    holding more than 1% of the mass (a central star or black hole)."""
    keep = np.char.startswith(b.ids, prefix) if prefix else b.mass < 0.01 * b.total_mass
    idx = np.flatnonzero(keep)
    return Bodies(b.ids[idx], b.mass[idx], b.pos[idx], b.vel[idx])


def relative_to(b, idx, center):
    """Positions and velocities of the bodies `idx` relative to `center` (a body's id, or a tuple of
    ids for their barycentre), and the centre's mass."""
    c = [b.index(name) for name in (center if isinstance(center, tuple) else (center,))]
    m = b.mass[c].sum()
    return b.pos[idx] - b.mass[c] @ b.pos[c] / m, b.vel[idx] - b.mass[c] @ b.vel[c] / m, m


def lagrangian_radii(b, fractions=(0.1, 0.5, 0.9)):
    com = b.com()[0]
    r = np.linalg.norm(b.pos - com, axis=1)
    order = np.argsort(r)
    cum = np.cumsum(b.mass[order]) / b.total_mass
    return [float(r[order][np.searchsorted(cum, f)]) for f in fractions]


def densest(pos, radius):
    """The densest part of a group of bodies (positions `pos`): the mean position within spheres
    shrinking around their median, down to a quarter of `radius` (Power et al. 2003)."""
    c = np.median(pos, 0)
    r = np.linalg.norm(pos - c, axis=1).max()
    while r > radius / 4:
        r *= 0.7
        near = np.linalg.norm(pos - c, axis=1) < r
        if near.sum() < 100:
            break
        c = pos[near].mean(0)
    return c


def particle_counts(n_total, masses, weights=None):
    """Split n_total particles over components so particle masses are equal (or scaled by
    `weights`, e.g. 2 = particles twice as heavy as the rest)."""
    weights = weights or [1.0] * len(masses)
    share = np.array([m / w for m, w in zip(masses, weights)])
    counts = np.floor(n_total * share / share.sum()).astype(int)
    counts[np.argmax(share)] += n_total - counts.sum()
    return [int(c) for c in counts]


def direct_accelerations(pos, mass, eps):
    """Plummer-softened accelerations by direct summation (what All Pairs computes)."""
    acc = np.zeros(pos.shape)
    rows = max(1, 4_000_000 // len(pos))
    for i0 in range(0, len(pos), rows):
        t = np.arange(i0, min(i0 + rows, len(pos)))
        d = pos[None, :, :] - pos[t, None, :]
        r2 = (d ** 2).sum(-1) + eps ** 2
        r2[np.arange(len(t)), t] = np.inf
        acc[i0:i0 + rows] = G * (d * (mass[None, :] / r2 ** 1.5)[..., None]).sum(1)
    return acc


def pair_rows(pos, mass, eps, targets, virial=False):
    """For every target i: sum_j m_i m_j / sqrt(r_ij^2 + eps^2), or with `virial` the virial
    term sum_j m_i m_j r_ij^2 / (r_ij^2 + eps^2)^1.5 (self excluded)."""
    out = np.zeros(len(targets))
    rows = max(1, 10_000_000 // len(pos))
    for i0 in range(0, len(targets), rows):
        t = targets[i0:i0 + rows]
        r2 = ((pos[t, None, :] - pos[None, :, :]) ** 2).sum(-1)
        s2 = r2 + eps ** 2
        s2[np.arange(len(t)), t] = np.inf
        term = r2 / s2 ** 1.5 if virial else 1 / np.sqrt(s2)
        out[i0:i0 + rows] = mass[t] * (mass[None, :] * term).sum(1)
    return out


def pair_sum(b, eps, virial=False, max_targets=4000, rng=None):
    """-G/2 sum_i pair_rows(i): the potential energy W, or with `virial` sum_i r_i . F_i. Exact
    for small systems; for big ones the rows of the heaviest bodies are summed exactly and the
    rest estimated from a random sample of rows."""
    n = len(b)
    if n <= max_targets:
        return -0.5 * G * pair_rows(b.pos, b.mass, eps, np.arange(n), virial).sum()
    order = np.argsort(b.mass)[::-1]
    heavy, rest = order[:64], order[64:]
    sample = (rng or np.random.default_rng(1)).choice(rest, min(max_targets, len(rest)),
            replace=False)
    total = pair_rows(b.pos, b.mass, eps, heavy, virial).sum()
    total += pair_rows(b.pos, b.mass, eps, sample, virial).sum() * len(rest) / len(sample)
    return -0.5 * G * total


def virial_ratio(b, eps):
    """2T / |sum r.F|, which is 1 in equilibrium. (With softening this is not 2T/|W|: the
    softened force is weaker than the gradient of 1/r, so equilibria have 2T < |W|.)"""
    vcom = b.com()[1]
    T = 0.5 * float((b.mass * ((b.vel - vcom) ** 2).sum(1)).sum())
    return 2 * T / abs(pair_sum(b, eps, virial=True))
