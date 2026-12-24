"""The Solar System's bodies from solar_system_tables: where they are (solar_system_at()), what they
are (their entries in the Bodies section) and how they are drawn."""

import math
from datetime import datetime

import numpy as np

from .bodies import Bodies
from .orbits import jacobi_pairs
from .scenario import style
from .solar_system_tables import (ALBEDOS, IAU_ROTATION, MARS_TESSERAL_NORMALIZED, MINOR_BODIES,
        MOMENTS_OF_INERTIA, MOONS, PLANET_GM, RADII, TIDES, ZONAL_HARMONICS)
from .units import DAY, DEG, G, J2000_EPOCH, KM, M_SUN, mass_from_gm

# The ecliptic of J2000 is turned from the ICRF's equator by the obliquity of the IAU 1976 system,
# as JPL Horizons' ecliptic frame is
OBLIQUITY_J2000 = 84381.448 / 3600 * DEG


def ecliptic(v):
    """An ICRF vector in the ecliptic and equinox of J2000."""
    x, y, z = v
    eps = OBLIQUITY_J2000
    return [x, math.cos(eps) * y + math.sin(eps) * z, -math.sin(eps) * y + math.cos(eps) * z]


def days_from_j2000(epoch):
    """The days of TDB from J2000 (2000-01-01T12:00:00 TDB) to `epoch` ("YYYY-MM-DDTHH:MM:SS"),
    each of 86,400 s, as the simulator counts them."""
    j2000 = datetime.fromisoformat(J2000_EPOCH)
    return (datetime.fromisoformat(epoch) - j2000).total_seconds() / DAY


def unnormalized(n, m, coefficient):
    """A normalized spherical harmonic coefficient of degree n and order m >= 1, unnormalized:
    times sqrt(2 (2n + 1) (n - m)! / (n + m)!)."""
    return coefficient * math.sqrt(2 * (2 * n + 1) * math.factorial(n - m) / math.factorial(n + m))


TESSERAL_HARMONICS = {"Mars": [[[unnormalized(n, m, c), unnormalized(n, m, s)]
        for m, (c, s) in enumerate(orders, 1)]
        for n, orders in enumerate(MARS_TESSERAL_NORMALIZED, 2)]}


def rotation(name, epoch):
    """A body's spin axis (by the right-hand rule) and prime meridian, unit vectors in the ecliptic
    of J2000, and its spin rate [rad/s], at `epoch` (TDB, "YYYY-MM-DDTHH:MM:SS"), from
    IAU_ROTATION."""
    (a0, a1), (d0, d1), (w0, w1), terms = IAU_ROTATION[name]
    days = days_from_j2000(epoch)
    t = days / 36525
    ra, dec, w = a0 + a1 * t, d0 + d1 * t, w0 + w1 * days
    for which, amplitude, angle0, rate in terms:
        angle = (angle0 + rate * t) * DEG
        if which == "dec":
            dec += amplitude * math.cos(angle)
        elif which == "ra":
            ra += amplitude * math.sin(angle)
        else:
            w += amplitude * math.sin(angle)
    ra, dec, w = ra * DEG, dec * DEG, (w % 360) * DEG
    pole = np.array([math.cos(dec) * math.cos(ra), math.cos(dec) * math.sin(ra), math.sin(dec)])
    node = np.cross([0.0, 0.0, 1.0], pole)
    node /= np.linalg.norm(node)
    meridian = math.cos(w) * node + math.sin(w) * np.cross(pole, node)
    return ecliptic(math.copysign(1.0, w1) * pole), ecliptic(meridian), abs(w1) * DEG / DAY


def body_entry(name, relativistic=False, pole=None, epoch=J2000_EPOCH):
    """A body's entry of the Bodies section: relativistic or not, its zonal and tesseral harmonics
    with their radius if ZONAL_HARMONICS and TESSERAL_HARMONICS have them, else its radius from
    RADII if it has one, its albedo (ALBEDOS), its moment of inertia and its tides
    (MOMENTS_OF_INERTIA, TIDES), and its spin axis (`pole`, else IAU_ROTATION's at `epoch`), which
    the harmonics turn about and the inspector measures satellites' inclinations from, with the
    spin rate that its moment of inertia and its tides need and the prime meridian that its
    tesseral harmonics' frame starts from."""
    entry = {"relativistic": True} if relativistic else {}
    if name in ZONAL_HARMONICS:
        radius, zonal = ZONAL_HARMONICS[name]
        entry.update(radius_m=radius * KM, zonal=zonal)
    elif name in RADII:
        entry["radius_m"] = RADII[name] * KM
    if name in TESSERAL_HARMONICS:
        entry["tesseral"] = TESSERAL_HARMONICS[name]
    if name in ALBEDOS:
        entry["albedo"] = ALBEDOS[name]
    if pole is not None:
        entry["pole"] = list(pole)
    elif name in IAU_ROTATION:
        axis, meridian, spin_rate = rotation(name, epoch)
        entry["pole"] = axis
        if name in TESSERAL_HARMONICS:
            entry["prime_meridian"] = meridian
        if name in TESSERAL_HARMONICS or name in MOMENTS_OF_INERTIA or name in TIDES:
            entry["spin_rate_rad_s"] = spin_rate
        if name in MOMENTS_OF_INERTIA:
            entry["moment_of_inertia"] = MOMENTS_OF_INERTIA[name]
        if name in TIDES:
            entry["love_number"], entry["time_lag_s"] = TIDES[name]
    return entry


def solar_system_data(epoch):
    """The Solar System's Bodies section at `epoch`: every body's radius, the Sun relativistic, the
    zonal harmonics of the Sun and the planets that have them in ZONAL_HARMONICS, Mars' tesseral
    ones, the Earth's and Mars' moments of inertia and tides, and the spin axes of those and Pluto
    (IAU_ROTATION), which the inspector measures their satellites' inclinations from."""
    names = ["Sun", *PLANET_GM, *(moon for moons in MOONS.values() for moon, _ in moons),
            *(name for name, _ in MINOR_BODIES)]
    return {name: body_entry(name, relativistic=name == "Sun", epoch=epoch) for name in names}


def solar_system_at(states, barycentres, moons=True):
    """The Sun, the planets with their moons (or without `moons` each planet system as one body at
    its barycentre) and the smaller bodies from JPL Horizons' `states` (as HORIZONS_J2000), in the
    barycentric frame, with the bound pairs of every orbit: each moon around its planet and the
    moons inside it, each planet system or smaller body around the Sun and the ones inside it,
    outwards by semi-major axis. Each planet system is moved as a whole onto its DE441 barycentre
    (`barycentres`): the satellite ephemerides' planets stray from it by up to 364 km (Uranus at
    J2000), more than the moons' masses allow."""
    def bodies(names, gms):
        s = np.array([states[name] for name in names]) * KM  # [m, m/s]
        return Bodies(np.array(names), np.array([mass_from_gm(gm) for gm in gms]), s[:, :3],
                s[:, 3:])

    def outwards(center, parts):  # by the semi-major axes of their orbits around `center`
        def a(part):
            (p, v), (q, u) = part.com(), center.com()
            mu = G * (center.total_mass + part.total_mass)
            return 1 / (2 / np.linalg.norm(p - q) - (v - u) @ (v - u) / mu)
        return sorted(parts, key=a)

    sun = Bodies.single("Sun", M_SUN, *np.split(np.array(states["Sun"]) * KM, 2))
    systems = []
    for planet, gm in PLANET_GM.items():
        main = bodies([planet], [gm])
        system = Bodies.concat(main, *outwards(main, [bodies([moon], [moon_gm])
                for moon, moon_gm in MOONS.get(planet, [])]))
        if planet in barycentres:
            p, v = system.com()
            q, u = np.split(np.array(barycentres[planet]) * KM, 2)
            system = system.moved(q - p, u - v)
        systems.append(system if moons else Bodies.single(planet, system.total_mass,
                *system.com()))
    systems = outwards(sun, systems + [bodies([name], [gm]) for name, gm in MINOR_BODIES])
    b = Bodies.concat(sun, *systems).in_com_frame()
    pairs = []
    for sun_pair, system in zip(jacobi_pairs(b, "Sun", [tuple(s.ids.tolist()) for s in systems]),
            systems):
        ids = system.ids.tolist()
        pairs += [sun_pair] + jacobi_pairs(b, ids[0], [(moon,) for moon in ids[1:]])
    return b, pairs


# The radius at which a body keeps its light: the Solar System's are all drawn by their radii, the
# smallest ones barely (Phobos 1/80 of a body at the reference radius, the Sun 48 million times
# as bright), which the tone curve's logarithm shows from the Sun down to Mimas
SOLAR_SYSTEM_REFERENCE_RADIUS = 100 * KM

# The planets' and the Sun's colours (their moons are white)
PLANET_STYLES = {name: style(color) for name, color in (("Sun", "#ffd27f"), ("Mercury", "#b8b8b8"),
        ("Venus", "#f0dca8"), ("Earth", "#7fb2ff"), ("Mars", "#ff8a5c"), ("Jupiter", "#e0b88a"),
        ("Saturn", "#ead39a"), ("Uranus", "#a8e8ee"), ("Neptune", "#7f9dff"),
        ("Pluto", "#d8c3a5"))}
