"""A massive young disk that grows spiral arms."""

import math

import numpy as np

from ..bodies import Bodies, ids_with_prefix, relative_to
from ..checks import combined, thickness_check
from ..equilibria import PowerLawDisk, RadialField, sample_cold_disk
from ..orbits import STEPS_PER_ORBIT, orbital_period
from ..scenario import Scenario, View, scaled, scenario, style
from ..units import AU, G, M_SUN, R_SUN


@scenario("protoplanetary-disk", "disks",
        "A massive young disk around a star grows spiral arms (self-gravitating, 200k bodies)")
def protoplanetary_disk(rng, scale):
    star = M_SUN
    disk = PowerLawDisk(0.25 * M_SUN, 1.0, 5 * AU, 100 * AU)
    # About the particles' mean spacing at 20-30 AU, and below the disk's thickness beyond 10 AU
    eps = 0.5 * AU
    fld = RadialField([disk], eps, point_mass=star)
    n = scaled(200_000, scale, 1000)
    # The vertical dispersion makes the disk 5% as thick as wide where the star's pull dominates;
    # its own gravity holds it thinner further out (2% at 90 AU). Thickness dilutes the disk's
    # self-gravity on the arms' scale, as much as raising a razor-thin disk's Q by ~1.2 (Romeo &
    # Falstad 2013): at Q = 1.1 the spirals grow as fast as in a razor-thin disk at 1.3.
    nu = lambda R: np.sqrt(G * star / (R ** 2 + eps ** 2) ** 1.5)
    pos, vel = sample_cold_disk(rng, n - 1, disk, fld, Q=1.1,
            sigma_z=lambda R: 0.05 * R * nu(R))
    bodies = Bodies.concat(Bodies.single("Star", star),
            Bodies.group("disk-", disk.mass / (n - 1), pos, vel)).in_com_frame()

    def spiral_check(init, final):
        def waves(b):  # the m = 2-8 density waves at 20-60 AU, over the particles' noise
            d = relative_to(b, ids_with_prefix("disk-")(b), "Star")[0]
            R, phi = np.hypot(d[:, 0], d[:, 1]), np.arctan2(d[:, 1], d[:, 0])
            power = []
            for r in (20, 30, 40, 50):
                ring = (R >= r * AU) & (R < (r + 10) * AU)
                amp = np.abs(np.exp(1j * np.arange(2, 9)[:, None] * phi[ring]).sum(1)) ** 2
                power.append(math.sqrt(amp.sum() / (7 * ring.sum())))
            return np.mean(power)
        w0, w1 = waves(init), waves(final)
        return [(w1 > 2, f"spiral arms grew: m = 2-8 density waves at 20-60 AU {w0:.1f} -> "
                f"{w1:.1f} times the particles' noise (required 2)")]
    return Scenario(bodies, "A young star with a disk of a quarter of its mass (5-100 AU, "
            f"{n - 1:,} self-gravitating particles, Toomre Q = 1.1), 5% as thick as wide near the "
            "star and thinner further out, where its own gravity pulls it flatter. Gravitational "
            "instability grows multi-armed spirals within a few outer orbits, which then heat the "
            "disk, as in models of massive protoplanetary disks such as Elias 2-27.",
            View(105 * AU, elevation=40), show_period=orbital_period(G * 1.12 * M_SUN, 40 * AU),
            show_seconds=30, softening=eps,
            dt_max=orbital_period(G * star, 5 * AU) / STEPS_PER_ORBIT, trails=0.0,
            # The force errors of a razor-thin disk at 0.6: a median of 0.28% on the GPU
            theta=0.62, self_gravitating=True,
            check_time=orbital_period(G * 1.12 * M_SUN, 40 * AU),
            check=combined(thickness_check("disk particles", ids_with_prefix("disk-"), "Star"),
                    spiral_check),
            tips=["Turn the disk edge-on (left-drag) to see how thin it is, and U to look down on "
                    "the spirals."],
            styles={"disk": style("#ffb878"), "Star": style("#ffe0a0")},
            # A solar-mass star a million years old is about twice the Sun's size (pre-main-
            # sequence models, Baraffe et al. 2015)
            body_data={"Star": {"radius_m": 2 * R_SUN}},
            reference_radius=0.25 * R_SUN)  # the star 64 particles' light
