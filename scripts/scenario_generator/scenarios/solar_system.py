"""The Solar System from JPL Horizons' states, at J2000 and in 1976, the latter run for 50 years and
checked against where JPL has it then."""

import math

import numpy as np

from ..conserved import unit_pole
from ..orbits import orbital_period
from ..realism import RealismOption
from ..scenario import Scenario, View, scenario
from ..solar_system_bodies import (PLANET_STYLES, SOLAR_SYSTEM_REFERENCE_RADIUS, rotation,
        solar_system_at, solar_system_data)
from ..solar_system_tables import (BARYCENTRES_1976, BARYCENTRES_2026, BARYCENTRES_J2000,
        HORIZONS_1976, HORIZONS_1977, HORIZONS_2026, HORIZONS_J2000, MOONS, PLANET_GM)
from ..units import DAY, DEG, G, J2000_EPOCH, KM, M_SUN, fmt_time

# The Solar System's physics, which solar-system-1976's checks against JPL need: the Sun's
# relativity and the bodies' zonal harmonics; and what it turns on, with the precessing poles of
# the Earth and Mars, Mars' tesseral harmonics and their tides
SOLAR_SYSTEM_PHYSICS = ("relativity", "oblateness")
SOLAR_SYSTEM_1976_REALISM = SOLAR_SYSTEM_PHYSICS + ("precessing_poles", "tesseral", "tides")

# The Solar System's realism options. Their speeds (bench, All Pairs, 1.31M steps/s without):
# relativity's pass over the 43 lighter bodies costs a seventh, the harmonics' of seven bodies
# (degrees 2 to 6) as much as the 946 Newtonian pairs, relativity between all pairs (the EIH
# equations, every pair both ways) three Newtonian steps more, and the fourth-order integrator
# three steps a step. Their effects, solar-system-1976's against JPL Horizons (12 s steps):
# Newtonian point masses miss Mercury by 12,900 km after 50 years, Io by 586,000 after one;
# relativity alone Mercury by 8.3 km, both 0.7 km and Io 190 km, and the Moon by 205 km after 50
# years, which between all pairs (the planets' and the Moon's own relativistic fields, and the
# Sun's on their motion around each other) comes to 38. Every 4 or 16 steps, the planets end
# within 0.2 km of where every step puts them, the moons within 1%. The fourth-order integrator
# leaves the moons' timestep errors at the arithmetic noise's (under 3 km after a year, at 12 to
# 36 s), where the leapfrog's at 12 s are Phobos' 174 km, Mimas' 125 and Io's 41: Mimas is then
# 174 km from JPL, not 300, and Io 147, not 188. In the J2000 scenario at its 92 s step limit, the
# leapfrog leaves Phobos 9,100 km off after a year, 1,056 at 31 s, as fast as the fourth order at
# 92 s, which leaves 12 km. Precessing poles cost a tenth more than oblateness alone (the torques
# of the Earth's and Mars' harmonics and tides), Mars' tesseral harmonics (degrees 2 to 6) as much
# as the seven bodies' zonal ones, the tides of the Earth and Mars a third of a step; all of them
# together with relativity and oblateness 0.250 (the model's 0.263). With them, the Earth's pole
# precesses by 1,002.5" in 50 years (the IAU's model 1,002.6"), ending 15" from its mean pole
# (nutation, which it leaves out), Mars' within 0.1"; Phobos ends a year on 223 km from JPL (50 km
# with the fourth-order integrator, whose step errors are smaller than the leapfrog's 174 km) and
# Deimos 4 (840 without); in 50 years the tides move Phobos 1.8 degrees further round its orbit
# (Jacobson's secular acceleration makes 1.6) and the Moon by 6 km. With all seven options,
# Mercury ends 0.05 km from JPL, Venus 0.4, the Moon 41, Deimos 64 (the leapfrog's 218).
SOLAR_SYSTEM_PHYSICS_OPTIONS = [
        RealismOption("relativity", "General relativity",
                0.87, "From 1976: Mercury within 10 km of JPL after 50 years, not 12,900",
                interval_speed=0.80),
        RealismOption("all_pairs_relativity", "All pairs (EIH)",
                0.25, "From 1976: the Moon 38 km from JPL after 50 years, not 204",
                interval_speed=0.17),
        RealismOption("oblateness", "Oblateness",
                0.46, "From 1976: Io 190 km from JPL a year on, not 586,000 km"),
        RealismOption("precessing_poles", "Precessing poles",
                0.90, "From 1976: the Earth's pole 15\" from the IAU's in 2026, not 1,003\""),
        RealismOption("tesseral", "Tesseral harmonics",
                0.45, "From 1976: Phobos 223 km from JPL a year on, not 5,750; Deimos 4"),
        RealismOption("tides", "Tides",
                0.76, "From 1976: Phobos 1.8° further round its orbit in 2026")]
SOLAR_SYSTEM_OPTIONS = SOLAR_SYSTEM_PHYSICS_OPTIONS + [
        RealismOption("fourth_order", "Fourth-order steps",
                0.34, "3x the step, as fast: Phobos 12 km off a year at 92 s, not 1,056")]
SOLAR_SYSTEM_1976_OPTIONS = SOLAR_SYSTEM_PHYSICS_OPTIONS + [
        RealismOption("fourth_order", "Fourth-order steps",
                0.34, "From 1976: Phobos 50 km from JPL a year on, not 223; Mimas 174")]
SOLAR_SYSTEM_INTERVALS = [(1, ""),
        (4, "From 1976: Mercury 0.7 km from JPL after 50 years, as every step"),
        (16, "From 1976: Mercury 0.8 km from JPL after 50 years, 0.7 every step")]


@scenario("solar-system", "systems",
        "Sun, planets with 26 major moons, dwarf planets and Halley's comet at J2000")
def solar_system(rng, scale):
    bodies, pairs = solar_system_at(HORIZONS_J2000, BARYCENTRES_J2000)
    a_jup = next(p.a for p in pairs if p.secondary == "Jupiter")
    return Scenario(bodies, "The Solar System at J2000 from JPL Horizons' positions and "
            "velocities: Sun, eight planets with their major moons (Moon, Phobos, Deimos, the "
            "Galilean moons in their Laplace resonance, Saturn's eight major moons, Uranus' five, "
            "Proteus, retrograde Triton and Nereid), Pluto-Charon with Nix and Hydra, Ceres, "
            "Vesta, Pallas, Hygiea, Eris, Haumea, Makemake and Halley's comet, at their real "
            "inclinations to the ecliptic (the x-y plane): Pluto's orbit is tilted by 17 degrees, "
            "Halley's by 162 (it goes round the other way), and Uranus' moons circle its equator, "
            "tipped over by 98. No softening, and a timestep that resolves Phobos' 7.7 hour "
            "orbit. With the realism options, the Sun's general relativity, the zonal "
            "harmonics of the Sun and the planets, Mars' tesseral ones, the tides of the Earth "
            "and Mars and their precessing poles act too, as in solar-system-1976, which is "
            "checked against JPL.", View(0.8 * a_jup, elevation=30),
            show_period=orbital_period(G * M_SUN, a_jup), show_seconds=30, pairs=pairs,
            trails=3, check_time=2 * orbital_period(G * M_SUN, a_jup),
            tips=["Right-drag around a planet to select it with its moons and press C to centre "
                    "it, which follows it, then zoom in with the mouse wheel; K shows the "
                    "moons' loops around it.",
                    "Slow time down (Left arrow) to watch the moons; the speed-up limit "
                    "(timestep_max_s) is set by Phobos. Following the Earth from close by, "
                    "right-click the Moon and press T: the view stays on it as it goes round.",
                    "Press N for every orbit and zoom out for Pluto's and Halley's steep ones; "
                    "left-drag turns the view, U looks down on the ecliptic."],
            styles=PLANET_STYLES, body_data=solar_system_data(J2000_EPOCH),
            reference_radius=SOLAR_SYSTEM_REFERENCE_RADIUS,
            realism_options=SOLAR_SYSTEM_OPTIONS, realism_intervals=SOLAR_SYSTEM_INTERVALS,
            epoch=J2000_EPOCH,
            # Without their planets' oblateness to hold them to the equators, Miranda's orbit
            # precesses about the plane of Uranus' other moons, 4.4 degrees from its own, and
            # Proteus' about Triton's, 22 degrees from its own: they tilt by degrees in decades
            precessing=("Miranda", "Proteus"))


def horizons_states(states, barycentres=None):
    """JPL Horizons' `states` (as HORIZONS_J2000) [m, m/s] by name, each planet system moved as a
    whole onto its DE441 barycentre (`barycentres`) as solar_system_at() places them: comparisons
    within a planet system need none."""
    out = {name: np.array(state) * KM for name, state in states.items()}
    for planet, barycentre in (barycentres or {}).items():
        members = [(planet, PLANET_GM[planet])] + MOONS.get(planet, [])
        com = sum(gm * out[name] for name, gm in members) / sum(gm for _, gm in members)
        for name, _ in members:
            out[name] = out[name] + np.array(barycentre) * KM - com
    return out


def pole_check(epoch, allowed):
    """--verify check (a realism check) of the poles that precessed: each body of `allowed`, body
    -> the angle allowed ["], has its pole (in the Bodies section that the simulator wrote) within
    that angle of IAU_ROTATION's at `epoch` (TDB, "YYYY-MM-DDTHH:MM:SS"), the IAU's mean poles,
    without nutations."""
    def check(init, state, time, body_data):
        angles = {body: math.acos(min(1.0, unit_pole(body_data[body]) @ np.array(
                rotation(body, epoch)[0]))) / DEG * 3600 for body in allowed}
        failed = [body for body, arcseconds in allowed.items() if not angles[body] < arcseconds]
        return [(not failed, f"the poles from the IAU's of {epoch[:10]} (arcseconds, allowed): "
                + ", ".join(f"{body} {angles[body]:.3g}{' FAILED' if body in failed else ''} "
                        f"({arcseconds:g})" for body, arcseconds in allowed.items()))]

    return check


def horizons_check(label, states, when, allowed, barycentres=None):
    """--verify check (a realism check: (initial, state, time) -> results) against JPL Horizons'
    `states` `when` [s] after the start (the state at that time only): each body of `allowed`,
    body -> (the body it is measured from, the distance allowed [km]), within that distance of
    where JPL has it relative to that body."""
    jpl = horizons_states(states, barycentres)

    def check(init, state, time, body_data):
        if abs(time - when) > 1e-6 * when:
            return [(False, f"{label}: needs the state after {fmt_time(when)}, not "
                    f"{fmt_time(time)}")]
        errors = {body: np.linalg.norm(state.pos[state.index(body)] - state.pos[state.index(
                center)] - (jpl[body][:3] - jpl[center][:3])) / KM
                for body, (center, _) in allowed.items()}
        failed = [body for body, (_, km) in allowed.items() if not errors[body] < km]
        return [(not failed, f"{label} from JPL Horizons' (km, allowed): " + ", ".join(
                f"{body} {errors[body]:.3g}{'' if errors[body] < km else ' FAILED'} ({km:g})"
                for body, (_, km) in allowed.items()))]

    return check


# solar-system-1976's start, its 50 years, 1976-10-23 to 2026-10-23, and first year
EPOCH_1976 = "1976-10-23T00:00:00"
FIFTY_YEARS = 18_262 * DAY
FIRST_YEAR = 365 * DAY


@scenario("solar-system-1976", "systems",
        "The Solar System of 1976 run to 2026 with relativity, oblate planets and tides")
def solar_system_1976(rng, scale):
    bodies, pairs = solar_system_at(HORIZONS_1976, BARYCENTRES_1976)
    a_jup = next(p.a for p in pairs if p.secondary == "Jupiter")
    # The distances allowed from JPL [km]: twice to five times what the simulator makes at 12 s
    # (Mercury 0.7, Venus 1.8, Earth 1.5, Mars 15, Jupiter 6, Saturn 2, Uranus 70, Neptune 216,
    # Pluto 188, the Moon around the Earth 204; Newtonian point masses: Mercury 12,900, Venus 4,400,
    # Earth 2,900, Saturn 220, the Moon 1,090), with room for the arithmetic noise that steers the
    # outer planets (two implementations of the same physics have differed by 16-109 km there, and
    # the extra forces' kicks, summed with the Newtonian ones rather than rounded on their own,
    # moved Jupiter from 13 km to 6, Saturn from 30 to 2 and Uranus from 7 to 70). After a year the
    # moons' are 1.5-3 times theirs: those of the research's reference integrator with the Sun's 1PN
    # term and the planets' J2 and J4, but Mimas', Enceladus' and Tethys', which J6 brings down
    # (from 490, 140 and 150 km), and Triton's, which the 1976 pole of Neptune's IAU model (0.11
    # degrees from J2000's) brought from 16 km to 10. Phobos (5,750 km, 35 degrees round its orbit)
    # and Deimos (840 km) need Mars' tesseral harmonics: with them 223 and 4 km (Phobos' leapfrog
    # step error is 174 km), checked apart. Titania's (1,940 km) is the research's too. The poles
    # that precess end within 15" (the Earth's: nutation) and 0.1" of the IAU's.
    planets = {"Mercury": 3, "Venus": 4, "Earth": 4, "Mars": 30, "Jupiter": 30, "Saturn": 60,
            "Uranus": 150, "Neptune": 300, "Pluto": 400}
    moons = {"Moon": 10, "Phobos": 10_000, "Deimos": 1500, "Io": 300, "Europa": 50,
            "Ganymede": 20, "Callisto": 20, "Mimas": 500, "Enceladus": 200, "Tethys": 250,
            "Dione": 60, "Rhea": 40, "Titan": 20, "Hyperion": 20, "Iapetus": 15, "Miranda": 80,
            "Ariel": 30, "Umbriel": 60, "Titania": 3000, "Oberon": 600, "Proteus": 250,
            "Triton": 30, "Nereid": 50, "Charon": 40, "Nix": 25, "Hydra": 50}
    primary = {moon: planet for planet, ms in MOONS.items() for moon, _ in ms}
    return Scenario(bodies, "The Solar System of 1976-10-23 from JPL Horizons' positions and "
            "velocities, the same 44 bodies as the J2000 one, run for 50 years to 2026-10-23 "
            "with the realism options on: the Sun's general relativity, the zonal harmonics "
            "of the Sun, the Earth, Mars and the giant planets, Mars' tesseral harmonics, the "
            "tides of the Earth and Mars and their precessing poles, and 12-second steps. Where "
            "does it land? The planets end within kilometres of where JPL's ephemeris puts them "
            "today (Newtonian point masses miss Mercury by 12,900 km), the Moon within 210 km, "
            "Pluto within 200 (the moons' phases, which arithmetic noise steers, move it "
            "round its barycentre), and the Earth's pole, which precesses by 0.28 degrees, "
            "within 15 arcseconds of where it points today.", View(0.8 * a_jup, elevation=30),
            show_period=FIFTY_YEARS, show_seconds=60, dt_max=12.0,
            dt_max_reason="the JPL accuracy (50 years in whole steps)", pairs=pairs, trails=3,
            check_time=FIFTY_YEARS, end_time=FIFTY_YEARS, early_time=FIRST_YEAR,
            tips=["It runs for about 7 minutes to 2026-10-23 00:00 TDB (the stats panel shows the "
                    "date), then stops, closing the window, and writes its final state to "
                    "output.csv. Speeding it up (Right arrow) costs accuracy, and it then stops "
                    "later.",
                    "The scenario generator's --verify compares the end with JPL Horizons' "
                    "states of 2026-10-23, and the moons after a year with those of 1977; "
                    "output.bodies.json has the poles that precessed.",
                    "Right-drag around a planet to select it with its moons and press C to centre "
                    "it, which follows it, then zoom in; K shows the moons' loops around it."],
            styles=PLANET_STYLES, body_data=solar_system_data(EPOCH_1976),
            reference_radius=SOLAR_SYSTEM_REFERENCE_RADIUS,
            realism=SOLAR_SYSTEM_1976_REALISM,
            realism_options=SOLAR_SYSTEM_1976_OPTIONS, realism_intervals=SOLAR_SYSTEM_INTERVALS,
            epoch=EPOCH_1976,
            precessing=("Miranda", "Proteus"),
            realism_checks=[(SOLAR_SYSTEM_PHYSICS, horizons_check("the planets' heliocentric "
                    "positions in 2026", HORIZONS_2026, FIFTY_YEARS,
                    {name: ("Sun", km) for name, km in planets.items()}, BARYCENTRES_2026)),
                    (SOLAR_SYSTEM_PHYSICS, horizons_check("the Moon's position around the Earth "
                            "in 2026", HORIZONS_2026, FIFTY_YEARS, {"Moon": ("Earth", 400)})),
                    (("oblateness", "precessing_poles"), pole_check("2026-10-23T00:00:00",
                            {"Earth": 40, "Mars": 2}))],
            realism_early_checks=[(SOLAR_SYSTEM_PHYSICS, horizons_check("the moons' positions "
                    "around their planets in 1977", HORIZONS_1977, FIRST_YEAR,
                    {name: (primary[name], km) for name, km in moons.items()})),
                    (("oblateness", "tesseral"), horizons_check("Mars' moons' positions around "
                            "it in 1977, in its tesseral field", HORIZONS_1977, FIRST_YEAR,
                            {"Phobos": ("Mars", 500), "Deimos": ("Mars", 15)}))])
