"""A toy universe that expands, grows a web of filaments and clusters, and falls back together."""

import math

import numpy as np
from scipy.integrate import quad
from scipy.ndimage import map_coordinates

from ..bodies import Bodies
from ..scenario import Scenario, View, scaled, scenario
from ..units import G, KPC, M_SUN, YEAR


def universe_check(when, friedmann, allowed, half_mass, cell, required):
    """--verify check: a toy universe's size relative to its start, by its RMS radius or, with
    `half_mass`, its half-mass radius (which particles flung out of its clumps don't move), is
    within `allowed` (a range; Friedmann's scale factor `friedmann` for reference), and it grew a
    web: at least `required` of its particles are in cells `cell` wide (comoving, scaled by its
    size) at least 8 times as dense as its mean."""
    def check(init, final):
        def radius(b):
            r = np.linalg.norm(b.pos - b.com()[0], axis=1)
            return np.median(r) if half_mass else math.sqrt(np.mean(r ** 2))

        size = radius(final) / radius(init)
        _, cells, counts = np.unique(np.floor((final.pos - final.com()[0]) / (size * cell)),
                axis=0, return_inverse=True, return_counts=True)
        r0 = math.sqrt(5 / 3) * math.sqrt(np.mean(((init.pos - init.com()[0]) ** 2).sum(1)))
        dense = np.mean(counts[cells] >= 8 * len(init) * cell ** 3 / (4 / 3 * math.pi * r0 ** 3))
        return [(allowed[0] <= size <= allowed[1] and dense >= required, f"the universe is "
                f"{size:.2f}x its starting size by its {'half-mass' if half_mass else 'RMS'} "
                f"radius{when} (Friedmann's {friedmann:.2f}; allowed {allowed[0]:.2f}-"
                f"{allowed[1]:.2f}), {dense:.0%} of its particles in clumps and filaments 8 times "
                f"as dense as the mean (required {required:.0%})")]

    return check


def growth_rate(a_max):
    """f = d ln D / d ln a at a = 1 of the growing mode of density perturbations in a closed
    universe of matter that turns around at a = a_max: D ~ H int_0^a da' / (a' H)^3 (Heath 1977),
    H^2 ~ a^-3 - a^-2 / a_max."""
    h2 = lambda a: a ** -3 - a ** -2 / a_max
    J = quad(lambda a: (1 / a - 1 / a_max) ** -1.5, 0.0, 1.0)[0]
    return 0.5 * (-3 + 2 / a_max) / h2(1.0) + 1 / (J * h2(1.0) ** 1.5)


@scenario("cosmic-web", "galactic",
        "A toy universe expands, grows a web of filaments and clusters, and recollapses (2M)")
def cosmic_web(rng, scale):
    """A uniform sphere pulls exactly linearly in r, so with a Hubble flow it expands
    homologously like a closed Friedmann universe: a'' = -C / a^2 with C = G M / R0^3. Particles
    start on a jittered lattice (quiet, no Poisson noise on large scales) displaced by a Gaussian
    random field (Zel'dovich's approximation), which seeds the web."""
    # 2M particles, 156 lattice spacings across (1M would be 124): the app still draws them at
    # 100 frames per second (211 uncapped), simulating 104 steps per second
    n_target = scaled(2_000_000, scale, 10_000)
    mass, r0 = 2e15 * M_SUN, 10e3 * KPC
    a_max = 3.0  # expands to 3x its size before turning around
    C = G * mass / r0 ** 3
    h0 = math.sqrt(2 * C * (1 - 1 / a_max))  # (a'^2 / 2 - C / a = -C / a_max at a = 1)

    # Jittered lattice in the unit sphere
    k = (3 * n_target / (4 * math.pi)) ** (1 / 3)  # lattice spacings per radius
    g = np.arange(-math.ceil(k), math.ceil(k) + 1)
    q = np.stack(np.meshgrid(g, g, g), -1).reshape(-1, 3) + rng.uniform(-0.5, 0.5,
            (len(g) ** 3, 3))
    q = q[np.linalg.norm(q, axis=1) < k] / k

    # Gaussian random displacement field: delta has equal power on every scale between ~1/2
    # and ~1/8 of the radius (P ~ k^-3, band-limited so the sphere keeps a round edge)
    ng, box = 256, 2.4
    kx = 2 * math.pi * np.fft.fftfreq(ng, box / ng)[:, None, None]
    ky = kx.reshape(1, ng, 1)
    kz = 2 * math.pi * np.fft.rfftfreq(ng, box / ng)[None, None, :]
    k2 = kx ** 2 + ky ** 2 + kz ** 2
    k2[0, 0, 0] = 1.0
    k_lo, k_hi = 2 * math.pi / 0.5, 2 * math.pi / 0.12
    delta = np.fft.rfftn(rng.standard_normal((ng, ng, ng))) * np.sqrt(k2 ** -1.5 * np.exp(
            -k2 / k_hi ** 2) * (1 - np.exp(-k2 / k_lo ** 2)))
    psi = [np.fft.irfftn(1j * kd * delta / k2, (ng, ng, ng), (0, 1, 2)) for kd in (kx, ky, kz)]
    rms = math.sqrt(sum(np.mean(comp ** 2) for comp in psi))
    coords = ((q + box / 2) / box * ng).T
    # An RMS displacement of 2% of the radius (1.2 lattice spacings): growing 12-fold by the
    # turnaround, it makes filaments while the universe expands and clumps by its turnaround
    disp = 0.02 * np.stack([map_coordinates(comp / rms, coords, order=1, mode="wrap")
            for comp in psi], -1)
    # Less each shell's mean outward displacement: the field's modes as large as the universe
    # would otherwise make it breathe, and their velocities change its expansion (by 1% they
    # change its size at the turnaround by 4%)
    r = np.linalg.norm(q, axis=1)
    shell = np.minimum((r ** 3 * 32).astype(int), 31)  # 32 shells of equal volume
    out = (disp * q).sum(1) / r
    disp -= (np.bincount(shell, out, 32) / np.bincount(shell, minlength=32))[shell, None] * (
            q / r[:, None])

    x0, x = r0 * q, r0 * (q + disp)
    vel = h0 * x + growth_rate(a_max) * h0 * (x - x0)  # Hubble flow + growing mode
    n = len(x)
    bodies = Bodies.group("p", mass / n, x, vel).in_com_frame()
    eps = 0.5 * r0 / k
    # The cycloid a = (a_max / 2) (1 - cos u), t = b (u - sin u), from a = 1 at u0
    b, u0 = (a_max / 2) ** 1.5 / math.sqrt(C), math.acos(1 - 2 / a_max)
    t_max = b * (math.pi - u0 + math.sin(u0))  # until the turnaround

    def a_at(t):  # the scale factor t after the start
        u = math.pi
        for _ in range(60):  # Newton
            u -= (u - math.sin(u) - u0 + math.sin(u0) - t / b) / (1 - math.cos(u))
        return a_max / 2 * (1 - math.cos(u))

    clump = math.sqrt((2 * eps) ** 3 / (G * 2000 * mass / n))  # 2000-particle clump, r = 2 eps
    return Scenario(bodies, f"{n:,} particles in a toy universe: a uniform sphere expanding "
            "with a Hubble flow just below escape speed and seeded with a Gaussian random field. "
            "Gravity pulls the near-uniform matter into a web of filaments and clumps that merge "
            f"into ever larger clusters while the universe expands to 3x its size (after "
            f"~{t_max / (1e9 * YEAR):.0f} billion years), then everything falls back together "
            "into one giant cluster.", View(3.2 * r0, elevation=30), show_period=t_max,
            show_seconds=150, softening=eps, dt_max=clump / 30, trails=0.0,
            # The razor-thin version's median force error at 0.3 (0.48% against 0.57%)
            theta=0.5, self_gravitating=True,
            # The RMS radius follows Friedmann's scale factor to 1% until the turnaround. Falling
            # back, particles flung out of the clumps stretch it, while the centre collapses
            # first: at 1.75 t_max the half-mass radius is 2-9% short of the scale factor
            early_time=t_max, early_check=universe_check(" at its turnaround", a_max,
                    (0.97 * a_max, 1.03 * a_max), False, 2 * r0 / k, 0.2),
            check_time=1.75 * t_max, check=universe_check(", falling back",
                    a_at(1.75 * t_max), (0.85 * a_at(1.75 * t_max), 1.15 * a_at(1.75 * t_max)),
                    True, 2 * r0 / k, 0.2),
            tips=["The universe grows to fill the view by its turnaround, ~2.5 minutes in.",
                    "Zoom in (mouse wheel) and turn the view (left-drag) to see the web's "
                    "filaments in 3D."], color_mode="Density")
