"""The realism options of a scenario: what they cost and do, which of them act in it, and the bodies
that their forces act through."""

import math
from dataclasses import dataclass

from .simulator import INTEGRATOR_OPTIONS, REALISM_NEEDS


@dataclass
class RealismOption:
    """A realism option (REALISM_OPTIONS) as the hub offers it in a scenario: a label, its speed
    alone against the default simulation's on the reference machine (bench, its extra forces every
    step; an option that refines another, REALISM_NEEDS, as much more of a step's time as it takes
    with that one), and its effect in the scenario's terms, measured, in a line of the hub
    (EFFECT_MAX characters, as the intervals' effects). `caveat` says why setting it unlike the
    config may not do what the effect says (the bodies were built for the config's options); the
    hub shows it then."""
    option: str
    label: str
    speed: float
    effect: str
    caveat: str = ""
    # Its speed when the extra forces are evaluated every few steps, if it differs: the 1PN terms
    # are evaluated twice then, from the velocities brought forward by a first evaluation
    interval_speed: float | None = None


EFFECT_MAX = 66  # a realism option's or interval's effect, on a line of the hub at 1600x900


def realism_speed(options, acting, interval=1):
    """The speed with the `acting` realism options of `options` (RealismOptions) and the extra
    forces every `interval` steps, against the default simulation's: the options' extra forces add
    their time to a step's (1 / speed - 1 of it each, measured alone), every `interval` steps, and
    the integrator multiplies a step's time by 1 / speed, the extra forces' too every step (they
    kick with each of its leapfrog steps); every few steps, an option takes its `interval_speed`'s
    time. Measured (the Solar System on All Pairs, relativity 0.87 and oblateness 0.46 alone):
    both 0.43, against the ratios' product's 0.40; every 4 steps 0.745 (model 0.738), every 16
    steps 0.919 (0.918) in the app (bench at 44 bodies with oblateness every few steps varies with
    the process's heap layout); relativity between all pairs with both 0.190 (0.189) and with the
    fourth-order integrator too 0.064 (0.063), all pairs with relativity every 4 and 16 steps
    0.436 and 0.756 (0.436, 0.756). The hub's Hub::realism_speed() is the same."""
    steps = math.prod(1 / o.speed for o in options
            if o.option in acting and o.option in INTEGRATOR_OPTIONS)
    extra = sum(1 / (o.speed if interval == 1 or o.interval_speed is None else o.interval_speed)
            - 1 for o in options if o.option in acting and o.option not in INTEGRATOR_OPTIONS)
    return 1 / (steps + extra * (steps if interval == 1 else 1 / interval))


# The Bodies entries that the extra forces act through, by realism option, as the simulator takes
# them (ExtraForceModel.cpp's extra_force_sources()): relativistic, oblate, with tesseral harmonics
# and tidal ones
ENTRY_FORCES = {"relativity": lambda e: e.get("relativistic", False),
        "oblateness": lambda e: any(e.get("zonal", [])),
        "tesseral": lambda e: any(c or s for orders in e.get("tesseral", []) for c, s in orders),
        "tides": lambda e: e.get("love_number", 0.0) > 0}


def acting_realism(sc):
    """The realism options that act in the scenario: on in its config with the option they refine
    (REALISM_NEEDS), and with bodies to act through (relativistic ones, or between all pairs any
    with a mass; oblate ones; ones with tesseral harmonics; tidal ones; for precessing poles, any
    of those that the options on act through with a moment of inertia, whose spin the simulator
    turns), as the simulator builds its extra forces; the integrator always."""
    massive = bool((sc.bodies.mass > 0).any())
    all_pairs = {"relativity", "all_pairs_relativity"} <= set(sc.realism) and massive
    # Between all pairs the relativistic entries are no sources
    forces = [option for option in ENTRY_FORCES if option in sc.realism
            and not (option == "relativity" and "all_pairs_relativity" in sc.realism)]
    has = dict(ENTRY_FORCES, precessing_poles=lambda e: "moment_of_inertia" in e
            and any(ENTRY_FORCES[option](e) for option in forces))

    def acts(option):
        if option in INTEGRATOR_OPTIONS:
            return True
        if option == "all_pairs_relativity":
            return all_pairs
        if option in REALISM_NEEDS and REALISM_NEEDS[option] not in sc.realism:
            return False
        return (option == "relativity" and all_pairs) or any(
                has[option](entry) for entry in sc.body_data.values())
    return {option for option in sc.realism if acts(option)}


def extra_sources(sc, b, acting):
    """The indices in `b` of the relativistic bodies, of the oblate bodies whose extra forces act
    (with a mass, as the simulator's sources) and of the sources whose spins take their torques
    (precessing poles: any with a moment of inertia, tesseral and tidal ones too): no relativistic
    ones between all pairs, which replaces their terms."""
    def sources(option):
        return [b.index(i) for i, e in sc.body_data.items() if option in acting
                and ENTRY_FORCES[option](e) and i in b.ids and b.mass[b.index(i)] > 0]
    relativistic = [] if "all_pairs_relativity" in acting else sources("relativity")
    oblate = sources("oblateness")
    figures = set(relativistic) | set(oblate) | set(sources("tesseral")) | set(sources("tides"))
    spinning = [k for k in sorted(figures) if "precessing_poles" in acting
            and "moment_of_inertia" in sc.body_data[b.ids[k]]]
    return relativistic, oblate, spinning
