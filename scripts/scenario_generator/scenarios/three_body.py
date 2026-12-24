"""Three equal suns on periodic orbits."""

import math

import numpy as np

from ..bodies import Bodies, planar
from ..orbits import PERIAPSIS_STEP_FRACTION, periapsis_time_scale
from ..scenario import Scenario, scenario, style, view_box
from ..units import AU, G, M_SUN


def normalized_three_body(pos, vel, period, r_min, half_size, description, show_seconds, tips,
        periods_checked=5):
    """Three equal suns from a G = m = 1 periodic solution, scaled to 1 solar mass and 1 AU
    (the time unit is then 58 days). --verify checks they are back where they started after
    `periods_checked` periods."""
    t_unit = math.sqrt(AU ** 3 / (G * M_SUN))
    bodies = Bodies.group("star-", M_SUN, planar(pos) * AU,
            planar(vel) * AU / t_unit).in_com_frame()
    T = period * t_unit

    def periodic_check(init, final):
        dev = float(np.abs(final.pos - init.pos).max()) / AU
        return [(dev < 0.05, f"back on the periodic orbit after {periods_checked} periods "
                f"(largest deviation {dev:.1e} AU)")]

    return Scenario(bodies, description, view=view_box(half_size[0] * AU, half_size[1] * AU),
            show_period=T, show_seconds=show_seconds,
            dt_max=PERIAPSIS_STEP_FRACTION * periapsis_time_scale(2 * G * M_SUN, r_min * AU),
            trails=show_seconds, tips=list(tips), check_time=periods_checked * T,
            check=periodic_check, styles={"star-0": style("#ff9a6a"), "star-1": style("#7fb2ff"),
                    "star-2": style("#ffe08a")})


@scenario("three-body-figure-eight", "three-body",
        "Three suns chasing each other on a figure-eight")
def three_body_figure_eight(rng, scale):
    x1 = np.array([0.97000436, -0.24308753])  # Chenciner & Montgomery (2000), linearly stable
    v3 = np.array([-0.93240737, -0.86473146])
    return normalized_three_body([x1, -x1, [0, 0]], [-v3 / 2, -v3 / 2, v3], 6.32591398, 0.69,
            (1.15, 0.45), "The Chenciner-Montgomery figure-eight: three equal suns share one "
            "orbit. It is linearly stable, so it keeps going indefinitely.", 8,
            ["The trails draw the orbit; Ctrl+Right makes them longer."])


# Periodic orbits of Suvakov & Dmitrasinovic (2013): x1 = (-1, 0), x2 = (1, 0), x3 = (0, 0),
# v1 = v2 = (p1, p2), v3 = -2 (p1, p2), G = m = 1. The published 6-digit values were refined by
# shooting (least squares on the return error) until each orbit closes to < 1e-10.
# name: (p1, p2, period, closest approach, half width, half height, wall seconds per period)
SUVAKOV_ORBITS = {
    "butterfly": (0.306893420461733, 0.125506567015994, 6.234674838707566, 0.01104, 1.042,
            0.175, 8),
    "moth": (0.464445172818034, 0.396060014652821, 14.894305175038079, 0.07947, 1.115, 1.137,
            12),
    "yin-yang": (0.513938537460686, 0.304735919346756, 17.328834018610277, 0.01328, 1.275,
            1.064, 14),
    "dragonfly": (0.080584225542783, 0.588836089778272, 21.272337394551737, 0.00734, 1.032,
            0.897, 15),
    "bumblebee": (0.184278499156632, 0.587188172192724, 63.534353340392002, 0.01191, 1.048,
            1.159, 30),
}


def suvakov_scenario(name):
    p1, p2, T, r_min, hx, hy, seconds = SUVAKOV_ORBITS[name]

    def make(rng, scale):
        return normalized_three_body([[-1, 0], [1, 0], [0, 0]], [[p1, p2], [p1, p2], [-2 * p1,
                -2 * p2]], T, r_min, (1.1 * hx, max(0.4, 1.1 * hy)), f"The '{name}' periodic "
                "three-body orbit found by Suvakov & Dmitrasinovic (2013): three equal suns "
                "trace one repeating pattern. Like most such orbits it is unstable, so after "
                "some periods the pattern drifts and the system falls into chaos.", seconds,
                ["The trails draw the orbit; Ctrl+Right makes them longer.",
                "Slower timesteps (Left arrow) keep it on the periodic orbit for longer."])

    return make


for _name in SUVAKOV_ORBITS:
    scenario(f"three-body-{_name}", "three-body",
            f"Three suns on the unstable '{_name}' periodic orbit")(suvakov_scenario(_name))
