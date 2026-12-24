"""What a scenario is, and the registry of those that the modules of scenarios/ define."""

import math
import re
import zlib
from dataclasses import dataclass, field

import numpy as np

from .bodies import Bodies
from .simulator import ALBEDO_MAX, GROUP_BRIGHTNESS_RANGE
from .units import DEG, R_SUN

RESOLUTION = (1600, 900)  # of the window
VIEW_FILL = 0.92  # fraction of the window's height the requested view's diameter occupies
FOV_DEG = 45.0  # the camera's vertical field of view


@dataclass
class View:
    """What the initial view shows: a sphere of `radius` [m] around `target` [m] across VIEW_FILL
    of the window's height, from `elevation` [deg] above the x-y plane at the azimuth `azimuth`
    [deg] (from +x towards +y). By default it looks down the z axis, +x right and +y up."""
    radius: float
    target: tuple = (0.0, 0.0, 0.0)
    elevation: float = 90.0
    azimuth: float = -90.0


def view_box(half_width, half_height):
    """A View from above of a box in the x-y plane: the radius across the window's height that
    also spans its half width across the window's width."""
    return View(max(half_height, half_width * RESOLUTION[1] / RESOLUTION[0]))


@dataclass
class Scenario:
    bodies: Bodies
    description: str
    view: View  # what the initial view must show
    show_period: float  # [s] the motion the default speed is tuned for...
    show_seconds: float  # ...should take this many wall seconds
    softening: float = 0.0  # Plummer epsilon [m]
    dt_max: float = math.inf  # accuracy limit [s] besides the bound pairs...
    dt_max_reason: str = "scenario dynamics"  # ...and what sets it
    pairs: list = field(default_factory=list)  # BoundPairs (tight orbits that must hold)
    trails: float = 0.0  # trail fade time [s]
    algorithm: str | None = None  # None: by body count
    theta: float = 0.3  # Barnes-Hut opening angle (cell side / distance), see the guide (--help)
    tips: list = field(default_factory=list)
    check_time: float = 0.0  # simulated time --verify runs (default: 3 show periods)
    self_gravitating: bool = False  # report the virial ratio
    softening_tolerance: float = 0.05  # max softening / periapsis of the bound pairs
    inclination_tolerance: float = 1.0 * DEG  # max change of the bound pairs' inclinations...
    # ...except these secondaries', whose planes precess about tilted axes without their primaries'
    # oblateness
    precessing: tuple = ()
    check: object = None  # extra --verify check: (initial, final) -> [(passed, message), ...]
    early_check: object = None  # ...and one at early_time [s], e.g. an equilibrium before a bar
    early_time: float = 0.0
    # --verify checks of what realism options do: (options, check), run at the end, or at
    # early_time, when all those options act: (initial, state, time [s], the Bodies section then)
    # -> [(passed, message), ...]
    realism_checks: list = field(default_factory=list)
    realism_early_checks: list = field(default_factory=list)
    virial_prefix: str = ""  # ids of the subsystem whose virial ratio is reported
    color_mode: str = "Groups"  # the starting colour mode, one of COLOR_MODES
    # The starting exposure [EV] against the automatic one: below 0 where what fills the view (a
    # belt) would otherwise be as bright as the white point allows
    exposure_ev: float = 0.0
    styles: dict = field(default_factory=dict)  # body id or id group -> style()
    # The radius [m] at which a body with a radius in the Bodies section has the light of one
    # without, (R / R_ref)^2 of it otherwise
    reference_radius: float = R_SUN
    # The Bodies section, the bodies' physical data by id (body_entry()), and the realism options
    # (REALISM_OPTIONS) that its config turns on: none, but where accuracy is the point
    body_data: dict = field(default_factory=dict)
    realism: tuple = ()
    # The realism options that change it measurably (RealismOption), which the hub offers with
    # their costs and effects: every option that can act in it, as the expected speed of its
    # config takes their costs (realism_speed()); and the extra forces' intervals that the hub
    # offers, (interval, effect) by increasing interval, from 1
    realism_options: list = field(default_factory=list)
    realism_intervals: list = field(default_factory=list)
    epoch: str | None = None  # the start (TDB, "YYYY-MM-DDTHH:MM:SS"), for a real date
    end_time: float = math.inf  # [s] the simulated time after which the simulator stops


def style(color, brightness=1.0, radius=None, albedo=None):
    """How the simulator draws a group of bodies (Graphics.render.groups): an sRGB "#rrggbb"
    colour and a brightness (0 draws the group as hidden), and for its bodies that the Bodies
    section gives no radius, the `radius` [m] of each (of a sphere of the cross-section it stands
    for: a ring particle's share of its ring's area) and its `albedo`, as body_entry()'s."""
    assert re.fullmatch(r"#[0-9a-fA-F]{6}", color), f"colour {color!r} is not #rrggbb"
    assert GROUP_BRIGHTNESS_RANGE[0] <= brightness <= GROUP_BRIGHTNESS_RANGE[1], brightness
    assert radius is None or radius > 0, radius
    assert albedo is None or 0 <= albedo <= ALBEDO_MAX, albedo
    return {"color": color, "brightness": brightness,
            **({"radius_m": radius} if radius is not None else {}),
            **({"albedo": albedo} if albedo is not None else {})}


REGISTERED = {}  # name -> (group, summary, function); scenarios.SCENARIOS has them in order


def scenario(name, group, summary):
    """Registers the function under it, (rng, scale) -> Scenario, as the scenario `name`: `scale`
    multiplies its particle counts. One whose bodies depend on the physics also takes `realism`, the
    options of --realism. The simulator's hub lists it under `group`, with its `summary`."""
    def register(fn):
        REGISTERED[name] = (group, summary, fn)
        return fn

    return register


def scenario_rng(name, seed):
    """The random numbers of a scenario: its own, whichever others are generated with it."""
    return np.random.default_rng([seed, zlib.crc32(name.encode())])


def scaled(n, scale, minimum=1):
    return max(minimum, int(round(n * scale)))
