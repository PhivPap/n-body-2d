"""Self-gravitating, axisymmetric systems in equilibrium in the simulator's softened gravity: disks,
spheres, and the galaxies made of them; and disks of test particles."""

import math
from dataclasses import dataclass

import numpy as np
from scipy.integrate import solve_ivp
from scipy.ndimage import map_coordinates
from scipy.special import ellipe, ellipkm1

from .bodies import Bodies, particle_counts, planar
from .orbits import conic_state
from .units import G


def ring_masses(parts, r_max, dr):
    """Mid-radii and masses of `parts` (surface densities or spheres) between radii dr apart up
    to r_max: the thin rings or shells that stand in for them."""
    edges = np.linspace(0, r_max, int(math.ceil(r_max / dr)) + 1)
    return 0.5 * (edges[1:] + edges[:-1]), sum((p.mass * np.diff(p.cum_fraction(edges)) for p in
            parts), np.zeros(len(edges) - 1))


def ring_field(R, ring_r, ring_m, eps):
    """In-plane potential [J/kg] and radial acceleration [m/s^2, + outward] at radii R of thin
    rings (radii ring_r, masses ring_m) under Plummer softening eps, i.e. exactly what the
    simulator computes for a smooth ring: Phi = -(2 G m / pi) K(m) / s, s^2 = (R + a)^2 + eps^2,
    m = 4 R a / s^2. Validated against direct quadrature (1e-8) and Freeman's exponential disk."""
    R = np.asarray(R, float)
    phi = np.zeros(len(R))
    g = np.zeros(len(R))
    a = np.asarray(ring_r, float)[None, :]
    mr = np.asarray(ring_m, float)[None, :]
    rows = max(1, 4_000_000 // max(1, a.shape[1]))
    for i0 in range(0, len(R), rows):
        r = R[i0:i0 + rows, None]
        s2 = (r + a) ** 2 + eps ** 2
        p = ((r - a) ** 2 + eps ** 2) / s2  # 1 - m, computed without cancellation
        m = 1.0 - p
        s = np.sqrt(s2)
        K = ellipkm1(p)
        E = ellipe(m)
        small = m < 1e-6
        dKdm = np.where(small, math.pi / 8 * (1 + 9 / 8 * m),
                (E - p * K) / (2 * np.where(small, 1.0, m) * p))
        dmdR = 4 * a / s2 * (1 - 2 * r * (r + a) / s2)
        phi[i0:i0 + rows] = (-(2 * G / math.pi) * mr * K / s).sum(1)
        g[i0:i0 + rows] = ((2 * G / math.pi) * mr * (dKdm * dmdR / s - K * (r + a) / s ** 3)).sum(1)
    return phi, g


def shell_field(r, shell_r, shell_m, eps):
    """Potential [J/kg] and radial acceleration [m/s^2, + outward] at radii r of thin spherical
    shells (radii shell_r, masses shell_m) under Plummer softening eps, the spherical analogue of
    ring_field(): averaged over a shell of radius s, -G m / sqrt(d^2 + eps^2) is
    Phi = -2 G m / (A + B), A, B = sqrt((r +- s)^2 + eps^2), which has no cancellation at any r.
    Validated against Monte Carlo averages over the sphere."""
    r = np.asarray(r, float)
    phi = np.zeros(len(r))
    g = np.zeros(len(r))
    s = np.asarray(shell_r, float)[None, :]
    m = np.asarray(shell_m, float)[None, :]
    rows = max(1, 4_000_000 // max(1, s.shape[1]))
    for i0 in range(0, len(r), rows):
        x = r[i0:i0 + rows, None]
        A, B = np.sqrt((x + s) ** 2 + eps ** 2), np.sqrt((x - s) ** 2 + eps ** 2)
        phi[i0:i0 + rows] = (-2 * G * m / (A + B)).sum(1)
        g[i0:i0 + rows] = (-2 * G * m * ((x + s) / A + (x - s) / B) / (A + B) ** 2).sum(1)
    return phi, g


class Profile:
    """Axisymmetric surface density truncated at r_max, defined by its cumulative mass."""
    r_max: float
    mass: float

    def cum_fraction(self, R):  # M(<R) / M(<r_max), R <= r_max
        raise NotImplementedError

    def surface_density(self, R):
        raise NotImplementedError

    def scale(self):  # characteristic radius (sampling grids)
        raise NotImplementedError

    def sample_radii(self, rng, n):
        lo = min(self.scale(), self.r_max) * 1e-4
        grid = np.concatenate([[0.0], np.geomspace(lo, self.r_max, 20000)])
        cum = self.cum_fraction(grid)
        return np.interp(rng.random(n), cum / cum[-1], grid)


class ExponentialDisk(Profile):
    def __init__(self, mass, scale_length, r_max):
        self.mass, self.rd, self.r_max = mass, scale_length, r_max
        self._norm = self._cum(r_max)

    def _cum(self, R):
        x = np.asarray(R) / self.rd
        return 1 - np.exp(-x) * (1 + x)

    def cum_fraction(self, R):
        return np.clip(self._cum(R) / self._norm, 0, 1)

    def surface_density(self, R):
        R = np.asarray(R, float)
        sig = self.mass / (2 * math.pi * self.rd ** 2 * self._norm) * np.exp(-R / self.rd)
        return np.where(R <= self.r_max, sig, 0.0)

    def scale(self):
        return self.rd


class PowerLawDisk(Profile):
    """Sigma ~ R^-gamma between r_in and r_max (gamma < 2)."""

    def __init__(self, mass, gamma, r_in, r_max):
        self.mass, self.gamma, self.r_in, self.r_max = mass, gamma, r_in, r_max
        k = 2 - gamma
        self._norm = r_max ** k - r_in ** k

    def cum_fraction(self, R):
        R = np.clip(np.asarray(R, float), self.r_in, self.r_max)
        return (R ** (2 - self.gamma) - self.r_in ** (2 - self.gamma)) / self._norm

    def surface_density(self, R):
        R = np.asarray(R, float)
        sig = self.mass * (2 - self.gamma) / (2 * math.pi * self._norm) * np.maximum(
                R, self.r_in * 1e-3) ** -self.gamma
        return np.where((R >= self.r_in) & (R <= self.r_max), sig, 0.0)

    def scale(self):
        return self.r_in


class Sphere:
    """Spherical density profile of scale radius a (shape(), defined by subclasses) holding `mass`
    inside r_max: the density falls to 0 between r_taper and r_max with a cosine taper (unless it
    does by itself, without r_taper), so that the truncated sphere's distribution function stays
    smooth and positive."""

    def __init__(self, mass, a, r_max, r_taper=None):
        self.mass, self.a, self.r_max, self.r_taper = mass, a, r_max, r_taper
        grid = np.concatenate([[0.0], np.geomspace(min(a, r_max) * 1e-4, r_max, 20000)])
        shells = self._r2_rho(grid)
        cum = np.concatenate([[0.0], np.cumsum(np.diff(grid) * (shells[1:] + shells[:-1]))])
        self._norm = mass / (2 * math.pi * cum[-1])  # 4 pi r^2 rho dr, the trapezoids' halves
        self._tab_r, self._tab_cum = grid, cum / cum[-1]

    def shape(self, r):
        """r^2 rho without the normalization or the taper, finite at the centre."""
        raise NotImplementedError

    def _r2_rho(self, r):
        r = np.asarray(r, float)
        if self.r_taper is None:
            return self.shape(r)
        x = np.clip((r - self.r_taper) / (self.r_max - self.r_taper), 0, 1)
        return self.shape(r) * 0.5 * (1 + np.cos(math.pi * x))

    def density(self, r):
        r = np.asarray(r, float)
        return self._norm * self._r2_rho(r) / r ** 2

    def cum_fraction(self, r):
        return np.interp(r, self._tab_r, self._tab_cum)

    def scale(self):
        return self.a

    def sample_radii(self, rng, n):
        return np.interp(rng.random(n), self._tab_cum, self._tab_r)


class Hernquist(Sphere):
    """Hernquist (1990): rho ~ 1 / (r (r + a)^3), a cusp, like galaxies' bulges and dark halos."""

    def shape(self, r):
        return r / (r + self.a) ** 3


class Plummer(Sphere):
    """Plummer (1911): rho ~ (1 + r^2 / a^2)^(-5/2), a core, like star clusters and dwarf
    galaxies."""

    def shape(self, r):
        return r ** 2 * (1 + (r / self.a) ** 2) ** -2.5


def lane_emden(n):
    """xi and theta of the Lane-Emden equation theta'' + 2 theta' / xi = -theta^n (theta(0) = 1,
    theta'(0) = 0) from the centre to theta's first zero, the polytrope's surface."""
    surface = lambda xi, y: y[0]
    surface.terminal = True
    xi0 = 1e-6  # off the singular centre, by the series theta = 1 - xi^2 / 6
    sol = solve_ivp(lambda xi, y: [y[1], -max(y[0], 0.0) ** n - 2 * y[1] / xi], (xi0, 100.0),
            [1 - xi0 ** 2 / 6, -xi0 / 3], events=surface, dense_output=True, rtol=1e-10,
            atol=1e-12)
    xi = np.linspace(0.0, sol.t_events[0][0], 4001)
    return xi, np.concatenate([[1.0], np.maximum(sol.sol(xi[1:])[0], 0.0)])


class Polytrope(Sphere):
    """A polytrope's density, rho ~ theta^n of the Lane-Emden equation, out to its surface at
    r_max: a star. As a collisionless sphere (Eddington's f(E) ~ E^(n - 3/2)), the n = 1.5 one
    has a constant distribution function below its edge."""

    def __init__(self, mass, radius, n=1.5):
        xi, self._theta = lane_emden(n)
        self._x, self.n = xi / xi[-1], n
        super().__init__(mass, radius / xi[-1], radius)

    def shape(self, r):
        return r ** 2 * np.interp(r / self.r_max, self._x, self._theta) ** self.n


class RadialField:
    """Mid-plane potential and radial acceleration of axisymmetric disks, spherical components
    (`spheroids`) and a central point mass, tabulated on a fine grid (with the simulator's Plummer
    softening). The disks are razor-thin, or with the vertical dispersion sigma_z(R) thick, in
    vertical equilibrium in the spheroids' pull and their own (`vertical`, a VerticalProfile):
    their rings are then averaged over 16 quantiles of the heights, a ring at height z pulling the
    mid-plane like one softened by sqrt(eps^2 + z^2), and their mass in each sphere (their
    monopole) comes from the same heights. A thick disk's mid-plane field differs from a
    razor-thin one's by ~(h / R)^2, and is much weaker at R < h: a razor-thin galaxy disk's
    monopole would make the mean pull 3% too strong around the bulge's half-mass radius."""

    def __init__(self, profiles, eps, point_mass=0.0, spheroids=(), sigma_z=None):
        if eps <= 0:
            raise ValueError("a self-gravitating system needs a softening length")
        r_disk = max((p.r_max for p in profiles), default=0.0)
        r_max = max(p.r_max for p in (*profiles, *spheroids))
        r_out = 4 * r_max
        smallest = min(min(p.scale(), p.r_max) for p in (*profiles, *spheroids))
        # Rings and shells must be spaced well below eps or their lattice shows up in the forces.
        dr = min(eps / 3, smallest / 20)
        self.R = np.concatenate([np.linspace(0, r_max * 1.02, 6000)[:-1],
                np.geomspace(r_max * 1.02, r_out, 400)])
        self.total_mass = sum(p.mass for p in (*profiles, *spheroids)) + point_mass
        self.point_mass, self.eps, self.spheroids = point_mass, eps, tuple(spheroids)
        self._r_out = r_out
        if spheroids:  # first, since they pull a thick disk towards its mid-plane
            mid_s, masses_s = ring_masses(spheroids, r_max, dr)
            self._sph_phi, self._sph_g = shell_field(self.R, mid_s, masses_s, eps)
        self.vertical = None if sigma_z is None else VerticalProfile(profiles, self, sigma_z,
                1e-3 * r_disk, r_disk)
        mid, masses = ring_masses(profiles, r_disk, dr)
        if self.vertical:
            heights = self.vertical.heights(mid[:, None], (np.arange(16) + 0.5) / 16)
            fields = [ring_field(self.R, mid, masses, np.hypot(eps, z)) for z in heights.T]
            self.phi, self.g = (np.mean(parts, 0) for parts in zip(*fields))
        else:
            self.phi, self.g = ring_field(self.R, mid, masses, eps)
        if spheroids:
            # The disks' monopole, in which spherical components are in equilibrium
            if self.vertical:
                disks = np.histogram(np.hypot(mid[:, None], heights), np.linspace(0, r_max,
                        len(mid_s) + 1), weights=np.repeat(masses[:, None] / 16, 16, 1))[0]
            else:
                disks = ring_masses(profiles, r_max, dr)[1]
            self._mean_phi = self._sph_phi + shell_field(self.R, mid_s, disks, eps)[0]
            self.phi += self._sph_phi
            self.g += self._sph_g
        if point_mass:
            soft = self.R ** 2 + eps ** 2
            self.phi -= G * point_mass / np.sqrt(soft)
            self.g -= G * point_mass * self.R / soft ** 1.5

    def psi(self, R):
        """Relative potential -Phi (> 0 for bound orbits), point-mass tail beyond the grid."""
        R = np.asarray(R, float)
        tail = G * self.total_mass / np.maximum(R, 1e-300)
        return np.where(R < self._r_out, np.interp(R, self.R, -self.phi), tail)

    def g_in(self, R):
        """Inward radial acceleration."""
        R = np.asarray(R, float)
        tail = G * self.total_mass / np.maximum(R, 1e-300) ** 2
        return np.where(R < self._r_out, np.interp(R, self.R, -self.g), tail)

    def v_circ(self, R):
        return np.sqrt(np.maximum(R * self.g_in(R), 0.0))

    def mean_psi(self, r):
        """Relative potential averaged over the sphere of radius r: the potential in which
        spherical components are in equilibrium, exactly so without disks."""
        r = np.asarray(r, float)
        tail = G * self.total_mass / np.maximum(r, 1e-300)
        inside = G * self.point_mass / np.sqrt(r ** 2 + self.eps ** 2) - np.interp(r, self.R,
                self._mean_phi)
        return np.where(r < self._r_out, inside, tail)

    def vertical_potential(self, R, z):
        """Phi(R, z) - Phi(R, 0) of the point mass and the spherical components, which pull a
        disk's particles towards its mid-plane besides the disk itself."""
        soft = R ** 2 + self.eps ** 2
        phi = G * self.point_mass * (1 / np.sqrt(soft) - 1 / np.sqrt(soft + z ** 2))
        if self.spheroids:
            phi = phi + (np.interp(np.hypot(R, z), self.R, self._sph_phi)
                    - np.interp(R, self.R, self._sph_phi))
        return phi

    def vertical_frequency(self, R):
        """nu = sqrt(d^2 Phi / dz^2) in the mid-plane of the point mass and the spherical
        components (for them it is the angular frequency of a circular orbit)."""
        nu2 = G * self.point_mass / (R ** 2 + self.eps ** 2) ** 1.5
        if self.spheroids:
            nu2 = nu2 + np.interp(R, self.R, -self._sph_g) / R
        return np.sqrt(nu2)

    def lift(self, R, z):
        """R (g(R, 0) - g(R, z)) of the point mass and the spherical components: how much less
        v^2 they make a circular orbit at height z need than one in the mid-plane, since they
        pull it less hard towards the axis."""
        soft = R ** 2 + self.eps ** 2
        lift = G * self.point_mass * R ** 2 * (soft ** -1.5 - (soft + z ** 2) ** -1.5)
        if self.spheroids:
            r = np.hypot(R, z)
            g_in = lambda x: np.interp(x, self.R, -self._sph_g)
            lift = lift + R * (g_in(R) - g_in(r) * R / np.maximum(r, 1e-300))
        return lift

    def omega_kappa(self, R):
        """Angular and epicyclic frequencies (kappa^2 = R dOmega^2/dR + 4 Omega^2)."""
        Rg = self.R[1:]
        om2 = np.maximum(-self.g[1:] / Rg, 0.0)
        k2 = Rg * np.gradient(om2, Rg) + 4 * om2
        R = np.asarray(R, float)
        om2_r = np.interp(R, Rg, om2)
        k2_r = np.interp(R, Rg, np.maximum(k2, 1e-3 * om2))
        return np.sqrt(om2_r), np.sqrt(k2_r)

    def min_orbital_period(self, r_from=0.0):
        """Shortest circular orbit period at radii >= r_from (inner cores set the timestep)."""
        R = self.R[(self.R > max(r_from, 1e-300))]
        return float(np.min(2 * math.pi * R / np.maximum(self.v_circ(R), 1e-300)))

    def max_acceleration(self):
        return float(np.max(-self.g))


def isotropic_directions(rng, n):
    """Unit vectors uniform over the sphere."""
    cos_t, ang = rng.uniform(-1, 1, n), rng.uniform(0, 2 * math.pi, n)
    sin_t = np.sqrt(1 - cos_t ** 2)
    return np.stack([sin_t * np.cos(ang), sin_t * np.sin(ang), cos_t], -1)


def sample_spheroid(rng, n, comp, fld):
    """Positions & velocities of an isotropic, non-rotating spherical component `comp` (e.g.
    Hernquist) in equilibrium in `fld`'s potential averaged over spheres (fld.mean_psi()): exact
    for spherical systems, the usual approximation with a disk. The distribution function comes
    from Eddington's formula f(E) = 1 / (sqrt(8) pi^2) d/dE int_0^E (drho/dPsi) dPsi / sqrt(E -
    Psi), with rho(Psi) linear between the points of a fine grid; energies are relative to the
    component's edge, which keeps every particle inside r_max. At radius r, E is drawn from f on
    [0, Psi(r)] and kept with probability sqrt(1 - E / Psi(r)): rejection sampling of f(E)
    sqrt(Psi - E), the distribution of E at r, which also suits the cold, softened centre of a
    cusp. Validated against Hernquist's analytic f(E) (5e-4)."""
    r_grid = np.geomspace(comp.scale() * 1e-4, comp.r_max, 4000)
    edge = fld.mean_psi(comp.r_max)
    psi = (fld.mean_psi(r_grid) - edge)[::-1]  # ascending
    d_rho = np.diff(comp.density(r_grid)[::-1])
    # F(E) = int_0^E (drho/dPsi) dPsi / sqrt(E - Psi), whole intervals below each grid point
    F = np.array([(2 * d_rho[:j] / (np.sqrt(psi[j] - psi[:j]) + np.sqrt(psi[j] - psi[1:j + 1])))
            .sum() for j in range(len(psi))])
    f = np.maximum(np.gradient(F, psi), 0.0)  # times sqrt(8) pi^2, which sampling ignores
    cum_f = np.concatenate([[0.0], np.cumsum(np.diff(psi) * (f[1:] + f[:-1]) / 2)])
    r = comp.sample_radii(rng, n)
    psi_r = np.minimum(fld.mean_psi(r) - edge, psi[-1])
    energy = np.zeros(n)
    todo = np.arange(n)
    while len(todo):
        e = np.interp(rng.random(len(todo)) * np.interp(psi_r[todo], psi, cum_f), cum_f, psi)
        keep = rng.random(len(todo)) ** 2 < 1 - e / psi_r[todo]
        energy[todo[keep]] = e[keep]
        todo = todo[~keep]
    speed = np.sqrt(2 * (psi_r - energy))
    return r[:, None] * isotropic_directions(rng, n), speed[:, None] * isotropic_directions(rng, n)


class VerticalProfile:
    """Vertical equilibrium of disks (surface densities `profiles`) from R_min to R_max,
    isothermal in z with the dispersion sigma_z(R): rho ~ exp(-(Phi_ext + Phi_disk) / sigma_z^2)
    in the pull of `fld`'s point mass and spherical components (fld.vertical_potential()) plus
    the disks' own, all softened as in the simulator, solved on 256 radii by a damped fixed-point
    iteration. The disks' own pull is a slab's with the local surface density (softening, a fifth
    of a galaxy disk's thickness, weakens it by 2-6% below 1.5 thicknesses), less the divergence
    of their mid-plane field (Phi_disk'' = 4 pi G rho - (1/R) d(v_c^2)/dR), which weakens it
    where their rotation curve rises: by 10-18% at 1-5 kpc in a galaxy disk. Against exact forces
    the pull is then within 1-4% (the slab alone's was up to 18% too strong). Where a
    central mass dominates a disk is Gaussian, h = sigma_z / nu; where its own gravity does, it
    is the isothermal sheet sech^2(z / z0), z0 = sigma_z^2 / (pi G Sigma)."""

    def __init__(self, profiles, fld, sigma_z, R_min, R_max):
        Rg = np.geomspace(R_min, R_max, 256)
        sig_s = np.maximum(sum(p.surface_density(Rg) for p in profiles), 1e-300)[:, None]
        sig_z = sigma_z(Rg)[:, None]
        # Heights up to 8 times the thinner of the Gaussian and the sheet
        h = sig_z / np.maximum(fld.vertical_frequency(Rg[:, None]), math.pi * G * sig_s / sig_z)
        z = np.linspace(0, 8, 801) * h
        cum = lambda f: np.concatenate([np.zeros((len(f), 1)), np.cumsum(f[:, 1:] + f[:, :-1],
                1) * z[:, 1:2] / 2], 1)  # integrals from 0 to z (trapezoids)
        phi_ext = fld.vertical_potential(Rg[:, None], z)
        # The divergence of the disks' own mid-plane field, (1/R) d(v_c^2)/dR, their rings pulling
        # as they do at the disks' heights, softened by their thickness too (a razor-thin disk's
        # diverges at a sharp edge: it had made the protoplanetary disk's outer edge twice as thick)
        dr = min(fld.eps / 3, min(min(p.scale(), p.r_max) for p in profiles) / 20)
        mid, masses = ring_masses(profiles, max(p.r_max for p in profiles), dr)
        v2 = -Rg * ring_field(Rg, mid, masses, np.hypot(fld.eps, np.interp(mid, Rg, h[:, 0])))[1]
        phi_div = -0.5 * (np.gradient(v2, Rg) / Rg)[:, None] * z ** 2
        # The slabs' potential 2 pi G int rho(z') sqrt((z - z')^2 + eps^2) dz' less its value in
        # the mid-plane: a convolution over the mirrored column, by FFT (at least 6 n - 5 long)
        n = z.shape[1]
        size = 2 ** math.ceil(math.log2(6 * n))
        offsets = np.arange(-2 * (n - 1), 2 * n - 1) * z[:, 1:2]
        kernel = np.fft.rfft(np.sqrt(offsets ** 2 + fld.eps ** 2), size, 1)

        def slab(rho):
            column = np.concatenate([rho[:, :0:-1], rho], 1)
            conv = np.fft.irfft(np.fft.rfft(column, size, 1) * kernel, size, 1)
            return 2 * math.pi * G * z[:, 1:2] * (conv[:, 3 * (n - 1):4 * n - 3]
                    - conv[:, 3 * (n - 1):3 * n - 2])

        phi, rho = phi_ext + phi_div, None
        for _ in range(40):  # the profiles settle within 20
            w = np.exp(-phi / sig_z ** 2)
            new = 0.5 * sig_s * w / cum(w)[:, -1:]
            rho = new if rho is None else 0.5 * (rho + new)
            # Never pulling away from the mid-plane, which the divergence term, a form for near
            # it, would far above the centre of a galaxy disk
            phi = np.maximum.accumulate(phi_ext + phi_div + slab(rho), 1)
        self._cdf, self._z = cum(rho) / cum(rho)[:, -1:], z
        self._log_R, self.sigma_z = np.log(Rg), sigma_z
        self._Rg, self._h, self._phi_disk = Rg, h[:, 0], phi - phi_ext
        self._pull = 2 * math.pi * G * sig_s[:, 0]  # the slabs' pull outside them

    def heights(self, R, u):
        """|z| at the quantiles u of the heights at radii R (broadcast together): each grid
        radius' distribution inverted exactly (a table of quantiles would spread its last
        interval's share evenly up to the grid's top), interpolated in log R."""
        R, u = np.broadcast_arrays(np.asarray(R, float), np.asarray(u, float))
        rows = np.interp(np.log(R), self._log_R, np.arange(len(self._log_R)))
        i = np.minimum(rows.astype(int), len(self._log_R) - 2)
        out = np.zeros(R.shape)
        for k in np.unique(i):
            at = i == k
            below, above = (np.interp(u[at], self._cdf[j], self._z[j]) for j in (k, k + 1))
            out[at] = below + (rows[at] - k) * (above - below)
        return out

    def lift(self, R, z):
        """-R dPhi_disk/dR at height z, from the slabs' potentials Phi_disk(R, z) - Phi_disk(R, 0)
        on neighbouring radii: how much less v^2 the disks' own pull makes a circular orbit at
        height z need than one in the mid-plane, as their surface density falls off with R (in
        a galaxy disk 1-3% of v^2 at its RMS height, 2-7% at twice that; with it, the radial
        forces on a generated galaxy's disk match exact sums to 0.3% on average)."""
        i = np.clip(np.searchsorted(self._log_R, np.log(R)) - 1, 0, len(self._log_R) - 2)
        z = np.abs(z)

        def phi(k):  # above the grid's 8 heights, the whole slab pulls down
            col = np.minimum(z / self._h[k] * 100, 800)
            return map_coordinates(self._phi_disk, [k, col], order=1) + self._pull[k] * np.maximum(
                    z - 8 * self._h[k], 0)

        return -R * (phi(i + 1) - phi(i)) / (self._Rg[i + 1] - self._Rg[i])

    def sample(self, rng, R):
        """Heights and vertical velocities of particles at radii R."""
        height = self.heights(R, rng.random(len(R)))
        return height * rng.choice([-1.0, 1.0], len(R)), rng.normal(0, 1, len(R)) * self.sigma_z(R)


def sample_cold_disk(rng, n, profile, fld, Q, sigma_cap=0.5, sigma_z=None):
    """Positions & velocities of a rotating disk with Toomre parameter Q (stellar: sigma_R =
    3.36 G Sigma Q / kappa, at most sigma_cap times the circular speed), epicyclic sigma_phi,
    and asymmetric-drift corrected rotation (radial Jeans equation), in vertical equilibrium: the
    thick disk's of `fld` (fld.vertical), or with the vertical dispersion `sigma_z(R)` one solved
    here (VerticalProfile, in `fld`'s point mass and spherical components and its own pull,
    though fld's mid-plane field is a razor-thin disk's). Each particle rotates as the point
    mass, the spherical components and the disk pull it at its height."""
    R = profile.sample_radii(rng, n)
    Rg = np.geomspace(max(profile.r_max * 1e-4, 1e-300), profile.r_max, 4000)
    vc = fld.v_circ(Rg)
    om, kap = fld.omega_kappa(Rg)
    sig_s = profile.surface_density(Rg)
    sig_r = np.minimum(3.36 * G * sig_s * Q / np.maximum(kap, 1e-300), sigma_cap * vc)
    sig_p = sig_r * np.clip(kap / (2 * np.maximum(om, 1e-300)), 0.5, 1.0)
    dln = np.gradient(np.log(np.maximum(sig_s * sig_r ** 2, 1e-300)), np.log(Rg))
    vphi2 = vc ** 2 + sig_r ** 2 * (1 - (sig_p / np.maximum(sig_r, 1e-300)) ** 2 + dln)
    vphi = np.sqrt(np.maximum(vphi2, 0.0))
    at = lambda arr: np.interp(R, Rg, arr)
    v_r = rng.normal(0, 1, n) * at(sig_r)
    noise_p = rng.normal(0, 1, n) * at(sig_p)
    th = rng.uniform(0, 2 * math.pi, n)
    vertical = fld.vertical
    if sigma_z is not None:
        vertical = VerticalProfile([profile], fld, sigma_z, max(R.min(), 1e-3 * R.max()), R.max())
    z, v_z = vertical.sample(rng, R)
    lift = fld.lift(R, z) + vertical.lift(R, z)
    v_p = np.sqrt(np.maximum(at(vphi) ** 2 - lift, 0.0)) + noise_p
    # never launch a particle above 95% of the local escape speed
    v_esc = np.sqrt(2 * fld.psi(R))
    speed = np.hypot(np.hypot(v_r, v_p), v_z)
    shrink = np.minimum(1.0, 0.95 * v_esc / np.maximum(speed, 1e-300))
    v_r, v_p, v_z = v_r * shrink, v_p * shrink, v_z * shrink
    c, s = np.cos(th), np.sin(th)
    pos = np.stack([R * c, R * s, z], -1)
    vel = np.stack([v_r * c - v_p * s, v_r * s + v_p * c, v_z], -1)
    return pos, vel


def circular_disk(rng, n, profile, v_of_r, inclination=0.0):
    """Test-particle disk on circular orbits with speed v_of_r(R): in the x-y plane, or inclined to
    it by a Rayleigh distribution of width `inclination` [rad] with random nodes, which makes the
    disk's RMS thickness `inclination` times its radius."""
    R = profile.sample_radii(rng, n)
    th = rng.uniform(0, 2 * math.pi, n)
    v = v_of_r(R)
    if inclination:
        inc, node = rng.rayleigh(inclination, n), rng.uniform(0, 2 * math.pi, n)
        return conic_state(R * v ** 2, R, 0.0, th, 0.0, inc, node)
    pos = planar(np.stack([R * np.cos(th), R * np.sin(th)], -1))
    vel = planar(np.stack([-v * np.sin(th), v * np.cos(th)], -1))
    return pos, vel


@dataclass
class GalaxyModel:
    disk: Profile | None = None
    bulge: Sphere | None = None
    halo: Sphere | None = None
    Q: float = 1.5
    halo_particle_weight: float = 1.0  # halo particles this many times heavier than the rest
    thickness: float = 0.0  # z0 of the isothermal sheet whose sigma_z the disk has


def galaxy_components(model):
    """(component, id tag, particle weight) of a galaxy's bulge, disk and halo."""
    return [(c, tag, w) for c, tag, w in ((model.bulge, "b", 1.0), (model.disk, "d", 1.0),
            (model.halo, "h", model.halo_particle_weight)) if c is not None]


def make_galaxy(rng, model, n, eps, prefix=""):
    """Equilibrium 3D galaxy in its COM frame, any of its components optional: a disk isothermal
    in z with the dispersion of an isothermal sheet sech^2(z / z0), z0 = `model.thickness`
    (sigma_z^2 = pi G Sigma z0), in vertical equilibrium in its own and the spheroids' pull (so
    thinner where they dominate), and a spherical bulge and halo (isotropic, Eddington's f(E))."""
    comps = galaxy_components(model)
    disk = model.disk
    sigma_z = lambda R: np.sqrt(math.pi * G * disk.surface_density(R) * model.thickness)
    fld = RadialField([disk] if disk else [], eps, spheroids=[c for c in (model.bulge,
            model.halo) if c], sigma_z=sigma_z if disk else None)
    counts = particle_counts(n, [c.mass for c, _, _ in comps], [w for _, _, w in comps])
    parts = []
    for (comp, tag, _), count in zip(comps, counts):
        if comp is disk:
            pos, vel = sample_cold_disk(rng, count, comp, fld, model.Q)
        else:
            pos, vel = sample_spheroid(rng, count, comp, fld)
        parts.append(Bodies.group(prefix + tag, comp.mass / count, pos, vel))
    return Bodies.concat(*parts).in_com_frame(), fld


def galaxy_dt_max(fld, eps):
    """100 steps per orbit where orbits are fastest, and dt < 0.3 sqrt(eps / a_max)."""
    return min(fld.min_orbital_period() / 100, 0.3 * math.sqrt(eps / fld.max_acceleration()))
