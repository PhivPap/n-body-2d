"""Units and constants (SI), and quantities as text."""

import math

G = 6.67430e-11  # must match Constants::Simulation::G
C = 299_792_458.0  # the speed of light, Constants::Simulation::SPEED_OF_LIGHT
AU = 1.495978707e11
KM = 1e3
DAY = 86400.0
J2000_EPOCH = "2000-01-01T12:00:00"  # TDB
YEAR = 365.25 * DAY
MYR = 1e6 * YEAR
PC = 3.0856775814913673e16
KPC = 1e3 * PC
R_SUN = 6.957e8
DEG = math.pi / 180


def mass_from_gm(gm_km3_s2):
    """Mass [kg] from a GM value [km^3/s^2]. GMs are known far better than G, so dividing by the
    simulator's G makes orbits come out exactly as intended."""
    return gm_km3_s2 * 1e9 / G


M_SUN = mass_from_gm(1.32712440041e11)
M_EARTH = mass_from_gm(398600.435507)
M_JUPITER = mass_from_gm(126686531.9)
R_EARTH = 6371.0 * KM  # mean
R_JUPITER = 71492.0 * KM  # equatorial, at 1 bar


def fmt_time(s):
    for unit, size in (("Gyr", 1e9 * YEAR), ("Myr", MYR), ("kyr", 1e3 * YEAR), ("yr", YEAR),
            ("d", DAY), ("h", 3600.0), ("min", 60.0), ("s", 1.0), ("ms", 1e-3)):
        if abs(s) >= size:
            return f"{s / size:.3g} {unit}"
    return f"{s:.3g} s"


def fmt_dist(m):
    for unit, size, lowest in (("Mpc", 1e3 * KPC, 1e3 * KPC), ("kpc", KPC, 0.5 * KPC),
            ("pc", PC, 0.1 * PC),
            ("AU", AU, 0.001 * AU), ("km", KM, KM)):
        if abs(m) >= lowest:
            return f"{m / size:.3g} {unit}"
    return f"{m:.3g} m"
