"""Disk galaxies, alone and meeting others, and the checks of their equilibrium, arms, bars and
tails."""

import math

import numpy as np

from ..bodies import densest, lagrangian_radii, subsystem, virial_ratio
from ..checks import combined
from ..equilibria import ExponentialDisk, GalaxyModel, Hernquist, galaxy_dt_max, make_galaxy
from ..orbits import disk_tilt, place_parabolic
from ..scenario import Scenario, View, scaled, scenario, style
from ..simulator import legend_key
from ..units import DEG, KM, KPC, MYR, M_SUN, fmt_dist


def disk_coordinates(b, prefix=""):
    """R, phi, z and v_phi of a galaxy's disk particles (ids `prefix` + "d...") around the centre
    of mass of the galaxy (ids `prefix`...), in the plane normal to the disk's angular momentum."""
    gal = np.char.startswith(b.ids, prefix)
    disk = np.char.startswith(b.ids, prefix + "d")
    m = b.mass[gal]
    x, u = b.pos[disk] - m @ b.pos[gal] / m.sum(), b.vel[disk] - m @ b.vel[gal] / m.sum()
    n = b.mass[disk] @ np.cross(x, u)
    n /= np.linalg.norm(n)
    e1 = np.cross(n, [1.0, 0.0, 0.0] if abs(n[0]) < 0.9 else [0.0, 1.0, 0.0])
    e1 /= np.linalg.norm(e1)
    e2 = np.cross(n, e1)
    X, Y = x @ e1, x @ e2
    R = np.hypot(X, Y)
    return R, np.arctan2(Y, X), x @ n, (X * (u @ e2) - Y * (u @ e1)) / np.maximum(R, 1e-300)


def annuli(R, edges):
    """Boolean masks of the particles in each annulus between `edges` [m]."""
    return [(R >= lo) & (R < hi) for lo, hi in zip(edges[:-1], edges[1:])]


def virial_check(prefix, eps, tolerance=0.03):
    """--verify check: the virial ratio 2T / |sum r.F| of the bodies whose ids start with
    `prefix` stays within `tolerance` of 1, the equilibrium's, at the start and the end."""
    def check(init, final):
        q0, q1 = (virial_ratio(subsystem(b, prefix) if prefix else b, eps) for b in (init, final))
        return [(abs(q0 - 1) < tolerance and abs(q1 - 1) < tolerance, f"virial ratio 2T/|sum "
                f"r.F|{f' of {prefix}*' if prefix else ''} {q0:.3f} -> {q1:.3f} (allowed "
                f"1 +- {tolerance:g})")]

    return check


def lagrangian_check(label, prefix, tolerance, fractions=(0.1, 0.5, 0.9)):
    """--verify check: the radii holding `fractions` of the mass of the bodies whose ids start
    with `prefix` (a spheroid in equilibrium) change by less than `tolerance` of themselves."""
    def check(init, final):
        r0, r1 = (lagrangian_radii(subsystem(b, prefix), fractions) for b in (init, final))
        worst = max(abs(b / a - 1) for a, b in zip(r0, r1))
        return [(worst < tolerance, f"the {label}'s " + "/".join(f"{f:.0%}" for f in fractions)
                + " mass radii " + ", ".join(f"{fmt_dist(a)} -> {fmt_dist(b)}" for a, b in
                zip(r0, r1)) + f" (allowed change {tolerance:.0%})")]

    return check


def scale_height_check(label, prefix, edges, tolerance):
    """--verify check: a galaxy disk's RMS height above its mid-plane (disk_coordinates()), of the
    particles of each annulus between `edges` that they started in, grows by less than `tolerance`
    of itself. (By the annuli they are in, a hot disk's particles that move outwards, keeping
    their vertical energy, would make the outer disk look heated.)"""
    def check(init, final):
        R, _, z0, _ = disk_coordinates(init, prefix)
        z1 = disk_coordinates(final, prefix)[2]
        h0, h1 = (np.array([np.std(z[a]) for a in annuli(R, edges)]) for z in (z0, z1))
        return [((h1 / h0 - 1).max() < tolerance, f"the {label}'s RMS height (by starting radius, "
                f"{edges[0] / KPC:g}-{edges[-1] / KPC:g} kpc) " + ", ".join(f"{fmt_dist(a)} -> "
                f"{fmt_dist(b)}" for a, b in zip(h0, h1)) + f" (allowed growth {tolerance:.0%})")]

    return check


def rotation_check(label, prefix, edges, tolerance):
    """--verify check: a galaxy disk's mean rotation speed in each annulus between `edges` (its
    rotation curve, less the asymmetric drift) changes by less than `tolerance` of itself."""
    def rotation(b):
        R, _, _, v_phi = disk_coordinates(b, prefix)
        return np.array([v_phi[a].mean() for a in annuli(R, edges)])

    def check(init, final):
        v0, v1 = rotation(init), rotation(final)
        worst = np.abs(v1 / v0 - 1).max()
        return [(worst < tolerance, f"the {label}'s mean rotation at {edges[0] / KPC:g}-"
                f"{edges[-1] / KPC:g} kpc " + ", ".join(f"{a / KM:.0f} -> {b / KM:.0f}" for a, b
                in zip(v0, v1)) + f" km/s (allowed change {tolerance:.0%})")]

    return check


def spiral_arms_check(label, prefix, edges, required, ms=(2, 3, 4)):
    """--verify check: a galaxy disk grew spiral arms: its m = `ms` density waves, the Fourier
    amplitudes |sum exp(i m phi)| of its particles' azimuths in the annuli between `edges`, over
    the particles' noise sqrt(N) (RMS over m, mean over the annuli), reach `required`."""
    def waves(b):
        R, phi, _, _ = disk_coordinates(b, prefix)
        return np.mean([math.sqrt((np.abs(np.exp(1j * np.array(ms)[:, None] * phi[a]).sum(1)) ** 2)
                .sum() / (len(ms) * a.sum())) for a in annuli(R, edges)])

    def check(init, final):
        w0, w1 = waves(init), waves(final)
        return [(w1 > required, f"the {label} grew spiral arms: m = {ms[0]}-{ms[-1]} density "
                f"waves at {edges[0] / KPC:g}-{edges[-1] / KPC:g} kpc {w0:.1f} -> {w1:.1f} times "
                f"the particles' noise (required {required:.2g})")]

    return check


def tails_check(prefixes, radius, required, latitude):
    """--verify check: galaxies (ids starting with `prefixes`) threw out tidal tails that leave
    their orbital plane, the x-y plane: a share within `required` (a range: tails, not torn
    galaxies) of each one's disk particles is farther than `radius` from every galaxy's centre
    (the densest part of its bulge), with an RMS sine of their latitude above that plane, seen
    from the galaxies' centre of mass, of at least `latitude` (0 in a planar encounter)."""
    def check(init, final):
        centres = [densest(final.pos[np.char.startswith(final.ids, p + "b")], radius)
                for p in prefixes]
        com, out = final.com()[0], []
        for p in prefixes:
            pos = final.pos[np.char.startswith(final.ids, p + "d")]
            far = np.all([np.linalg.norm(pos - c, axis=1) > radius for c in centres], 0)
            x = pos[far] - com
            lat = math.sqrt(np.mean(x[:, 2] ** 2 / (x ** 2).sum(1))) if far.any() else 0.0
            out.append((required[0] <= far.mean() <= required[1] and lat >= latitude,
                    f"{far.mean():.1%} of the {p}* disk in tidal tails, farther than "
                    f"{fmt_dist(radius)} from both galaxies' centres (allowed {required[0]:.0%}-"
                    f"{required[1]:.0%}), the RMS sine of their latitude above the orbital plane "
                    f"{lat:.2f} (required {latitude:g})"))
        return out

    return check


def grand_design_check(label, prefix, edges, required):
    """--verify check: a galaxy disk grew two grand-design arms: its m = 2 density wave (the
    Fourier amplitude over the particles' noise, as in spiral_arms_check(), mean over the annuli
    between `edges`) reaches `required` and is the strongest of m = 1-4."""
    def waves(b):
        R, phi, _, _ = disk_coordinates(b, prefix)
        return np.mean([np.abs(np.exp(1j * np.arange(1, 5)[:, None] * phi[a]).sum(1))
                / math.sqrt(a.sum()) for a in annuli(R, edges)], 0)

    def check(init, final):
        w0, w1 = waves(init), waves(final)
        return [(w1[1] > required and w1[1] == w1.max(), f"the {label} grew two grand-design "
                f"arms: m = 2 density wave at {edges[0] / KPC:g}-{edges[-1] / KPC:g} kpc "
                f"{w0[1]:.1f} -> {w1[1]:.1f} times the particles' noise (required {required:.2g}"
                f"), the strongest (m = 1, 3, 4: " + ", ".join(f"{w:.1f}" for w in w1[[0, 2, 3]])
                + ")")]

    return check


def bar_check(label, prefix, r_bar, required):
    """--verify check: a galaxy disk formed a bar: the m = 2 Fourier amplitude of its particles
    within r_bar, |sum exp(2 i phi)| / N, reaches `required` (an axisymmetric disk's is ~N^-1/2)."""
    def amplitude(b):
        R, phi, _, _ = disk_coordinates(b, prefix)
        return abs(np.exp(2j * phi[R < r_bar]).mean())

    def check(init, final):
        a0, a1 = amplitude(init), amplitude(final)
        return [(a1 > required, f"the {label} formed a bar: m = 2 amplitude within "
                f"{r_bar / KPC:g} kpc {a0:.3f} -> {a1:.3f} (required {required:g})")]

    return check


def spiral_model(mass=1.0, size=1.0, Q=1.0, halo_weight=3.0):
    """Sub-maximal disk (about half of the mass inside 2.2 disk scale lengths, 0.15 of a scale
    length thick, which dilutes its self-gravity as much as raising Q by ~1.2) with a compact
    bulge and a dark halo, Hernquist spheres. The halo (with an NFW-like 1/r cusp inside its
    scale radius of 20 kpc, truncated at 40) keeps the rotation curve flat at ~200 km/s beyond 3
    kpc, as the razor-thin model's cored one did (to 3%). Halo particles are `halo_weight` times
    heavier, so that most of the particles (and of the light: the halo shows up as a haze) go to
    the disk; the disk's own noise heats it more than such halo particles do."""
    return GalaxyModel(disk=ExponentialDisk(4e10 * mass * M_SUN, 3 * size * KPC, 15 * size * KPC),
            bulge=Hernquist(1e10 * mass * M_SUN, 0.6 * size * KPC, 6 * size * KPC,
                    3 * size * KPC),
            halo=Hernquist(1.4e11 * mass * M_SUN, 20 * size * KPC, 40 * size * KPC,
                    25 * size * KPC), Q=Q, halo_particle_weight=halo_weight,
            thickness=0.45 * size * KPC)


def galaxy_styles(prefix=""):
    """Blue-white disks, golden bulges and a faint violet dark halo."""
    return {f"{prefix}d": style("#c4d6ff"), f"{prefix}b": style("#ffd08a"),
            f"{prefix}h": style("#7d6aa8", 0.25)}


def galaxy_noise(scale):
    """How much more two-body relaxation heats a galaxy of `scale` times its body count than a
    full one (1/N), by which --verify widens its tolerance for the disk's thickening (at 0.1 a 3D
    disk thickens by 25-50% in two rotations instead of 3-5%), and by its square root those for
    the spheroids' radii and the rotation (2-3.5 times more at 0.1, mostly the measures' noise)."""
    return 1 / min(scale, 1.0)


def galaxy_scenario(bodies, fld, eps, description, view, show_seconds, tips, check_rot=2.0,
        show_radius=8 * KPC, theta=0.3, trails=0.0, virial_prefix="", styles=None, check=None,
        early_check=None, early_rot=0.0):
    """A galaxy's Scenario, timed by its rotation at show_radius: --verify runs check_rot of
    them (early_check after early_rot)."""
    T = 2 * math.pi * show_radius / float(fld.v_circ(show_radius))
    return Scenario(bodies, description, view, show_period=T, show_seconds=show_seconds,
            softening=eps, dt_max=galaxy_dt_max(fld, eps), trails=trails, theta=theta, tips=tips,
            self_gravitating=True, check_time=check_rot * T, virial_prefix=virial_prefix,
            styles=galaxy_styles() if styles is None else styles, check=check,
            early_check=early_check, early_time=early_rot * T)


@scenario("galaxy-spiral", "galactic", "A disk galaxy that grows its own spiral arms (300k bodies)")
def galaxy_spiral(rng, scale):
    # About the disk particles' mean spacing at its scale length (0.1 kpc) and a sixth of its
    # thickness, which keeps its own vertical pull, and the arms (wavelengths of a few kpc) resolved
    eps = 0.08 * KPC
    bodies, fld = make_galaxy(rng, spiral_model(), scaled(300_000, scale, 2000), eps)
    noise = galaxy_noise(scale)
    rings = np.array([3, 5, 7, 9, 12]) * KPC
    return galaxy_scenario(bodies, fld, eps, "A Milky-Way-sized disk galaxy: an exponential "
            "disk (4e10 solar masses, Toomre Q = 1.0, 450 pc thick), a spherical bulge and dark "
            "halo, all live particles. Swing amplification of the particle noise grows "
            "multi-armed spirals within a rotation, which wind up and fade over the next few as "
            "they heat the disk.",
            View(17 * KPC, elevation=40), 20, ["Each rotation at 8 kpc takes ~240 million "
            "years.", "Press V twice for the Doppler colours: the side of the disk moving away "
            "turns red, the side coming closer blue.", f"The faint violet haze is the dark-matter "
            f"halo: press {legend_key(bodies, 'h')} to hide it (F6 shows the legend)."],
            # The razor-thin version's median force error at 0.3 (0.43% against 0.50%)
            theta=0.7, check=combined(virial_check("", eps),
                    lagrangian_check("halo", "h", 0.04 * math.sqrt(noise)),
                    lagrangian_check("bulge", "b", 0.06 * math.sqrt(noise), (0.5, 0.9)),
                    scale_height_check("disk", "", np.array([1, 3, 5, 7, 9, 12, 15]) * KPC,
                            0.1 * noise),
                    rotation_check("disk", "", rings, 0.06 * math.sqrt(noise)),
                    spiral_arms_check("disk", "", rings, 6 / math.sqrt(noise))))


@scenario("galaxy-barred", "galactic",
        "A heavy disk that forms a central bar and two arms (300k bodies)")
def galaxy_barred(rng, scale):
    eps = 0.08 * KPC
    model = GalaxyModel(disk=ExponentialDisk(6e10 * M_SUN, 3 * KPC, 15 * KPC),
            bulge=Hernquist(0.4e10 * M_SUN, 0.3 * KPC, 4 * KPC, 2 * KPC),
            halo=Hernquist(5e10 * M_SUN, 30 * KPC, 40 * KPC, 25 * KPC), Q=1.2,
            halo_particle_weight=3.0, thickness=0.45 * KPC)
    bodies, fld = make_galaxy(rng, model, scaled(300_000, scale, 2000), eps)
    noise = galaxy_noise(scale)
    # The maximal disk, as hot as Q = 1.2 makes it (sigma_R ~0.45 v_c inside 5 kpc), swings out
    # by a third of a scale length: in the first rotation, before the bar grows, its heights, the
    # bulge's edge (in a field the disk dominates) and the outer rotation adjust by up to 15%, 8%
    # and 5%
    return galaxy_scenario(bodies, fld, eps, "A disk-dominated galaxy (maximal disk 450 pc "
            "thick, Q = 1.2, small bulge, light halo). Such disks are bar-unstable (Ostriker & "
            "Peebles 1973): a central bar with trailing spiral arms forms within ~2-3 rotations. "
            "Over the next billion years the bar thickens out of the disk's plane, most at its "
            "ends, the way bars grow the boxy bulges of edge-on galaxies.",
            View(17 * KPC, elevation=40), 20, ["The bar forms in the inner ~4 kpc after about "
            "500 million years.", f"The faint violet haze is the dark-matter halo: press "
            f"{legend_key(bodies, 'h')} to hide it (F6 shows the legend)."], check_rot=3.0,
            # The razor-thin version's median force error at 0.3 (0.46% against 0.50%): a
            # disk-dominated galaxy's errors grow faster with theta than a halo-dominated one's
            theta=0.5, check=bar_check("disk", "", 3 * KPC, 0.1), early_rot=1.0,
            early_check=combined(virial_check("", eps),
                    lagrangian_check("halo", "h", 0.04 * math.sqrt(noise)),
                    lagrangian_check("bulge", "b", 0.12 * math.sqrt(noise), (0.5, 0.9)),
                    scale_height_check("disk", "", np.array([1, 3, 5, 7, 9, 12, 15]) * KPC,
                            0.25 * noise),
                    rotation_check("disk", "", np.array([3, 5, 7, 9, 12]) * KPC,
                            0.08 * math.sqrt(noise))))


@scenario("galaxy-whirlpool", "galactic",
        "A companion galaxy flies by and raises grand-design spiral arms (M51-like, 400k bodies)")
def galaxy_whirlpool(rng, scale):
    eps = 0.08 * KPC
    n = scaled(400_000, scale, 2000)
    main, fld = make_galaxy(rng, spiral_model(Q=1.2, halo_weight=8.0), n * 7 // 8, eps, "M51a-")
    comp_model = GalaxyModel(bulge=Hernquist(main.total_mass / 3, 1 * KPC, 10 * KPC, 5 * KPC))
    comp, _ = make_galaxy(rng, comp_model, n - n * 7 // 8, eps, "M51b-")
    # Toomre & Toomre's (1972) M51: a companion a third of the galaxy's mass passing at 75
    # degrees to its disk, through the disk's plane at pericentre
    bodies = place_parabolic(main, comp, 22 * KPC, 250 * MYR, inclination=75 * DEG)
    rings = np.array([5, 7, 9, 12, 15]) * KPC
    return galaxy_scenario(bodies.in_com_frame(), fld, eps, "A stable disk galaxy (Q = 1.2) and "
            "a compact companion a third of its mass on a prograde parabolic orbit inclined by "
            "75 degrees to the disk, which it crosses at its 22 kpc perigalacticon after 250 "
            "million years. The tidal kick raises the two-armed grand-design spiral and the "
            "bridge to the companion that make M51, the Whirlpool, famous (Toomre & Toomre 1972).",
            View(45 * KPC, elevation=55), 20, ["Closest approach happens about 250 million years "
            "in; the arms are strongest some 200 million years later.", "Press U to look down on "
            "the disk: the companion appears at the end of an arm, as in photographs of M51.",
            f"The faint violet haze is the galaxy's dark-matter halo: press "
            f"{legend_key(bodies, 'M51a-h')} to hide it (F6 shows the legend)."],
            # The razor-thin version's median force error at 0.3 (0.46% against 0.48%)
            theta=0.7, virial_prefix="M51a-",
            styles=galaxy_styles("M51a-") | {"M51b-b": style("#ffb070")},
            # 450 million years: the arms 200 million years after the pericentre
            check_rot=1.9, check=grand_design_check("disk", "M51a-", rings,
                    20 / math.sqrt(galaxy_noise(scale))))


@scenario("galaxy-collision", "galactic",
        "Two spiral galaxies merge, throwing out long tidal tails (Antennae-like, 1M bodies)")
def galaxy_collision(rng, scale):
    eps = 0.08 * KPC
    n = scaled(1_000_000, scale, 4000)
    # Halo particles 8 times heavier than the rest, as in models of the Antennae (Karl et al.
    # 2010: 17 times), leave 59% of the particles to the disks, for the tails; at 500k particles
    # a galaxy the disks thicken as much as with 3 times heavier ones (their own noise dominates)
    model = spiral_model(Q=1.2, halo_weight=8.0)
    g1, fld = make_galaxy(rng, model, n // 2, eps, "G1-")
    g2, _ = make_galaxy(rng, model, n - n // 2, eps, "G2-")
    # Toomre & Toomre's (1972) Antennae: both disks inclined by 60 degrees to the orbit, the
    # pericentre 30 degrees before the ascending node
    g1 = g1.turned(disk_tilt(60 * DEG, -30 * DEG, 0.0))
    g2 = g2.turned(disk_tilt(60 * DEG, -30 * DEG, math.pi))
    bodies = place_parabolic(g1, g2, 9 * KPC, 300 * MYR)
    return galaxy_scenario(bodies.in_com_frame(), fld, eps, "Two identical Milky-Way-sized disk "
            "galaxies (500k particles each, with bulges and dark halos) on a prograde parabolic "
            "orbit with a 9 kpc closest approach after 300 million years, their disks tilted by 60 "
            "degrees to the orbit as in Toomre & Toomre's (1972) model of the Antennae. Both "
            "disks fling out long tidal tails that leave the orbital plane, fall back together "
            "and merge within a billion years.", View(50 * KPC, elevation=40, azimuth=0), 30,
            ["The galaxies meet ~300 million years in; zoom out to follow the tails, and turn "
            "the view edge-on to the orbit (left-drag) to see them leave its plane.",
            f"The faint violet haze is each galaxy's dark-matter halo: press "
            f"{legend_key(bodies, 'G1-h')} and {legend_key(bodies, 'G2-h')} to hide it (F6 shows "
            "the legend)."], check_rot=2.0,
            # The razor-thin version's median force error at 0.3 (0.49% against 0.50%)
            theta=0.7, virial_prefix="G1-",
            styles=galaxy_styles("G1-") | galaxy_styles("G2-"),
            check=tails_check(("G1-", "G2-"), 30 * KPC, (0.05, 0.25), 0.15))
