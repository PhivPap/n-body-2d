"""A scenario's plan (algorithm, timestep, camera) and its files: the config and the bodies' CSV."""

import json
import math
from dataclasses import dataclass

import numpy as np

from .bodies import Bodies
from .realism import EFFECT_MAX, acting_realism, realism_speed
from .scenario import FOV_DEG, RESOLUTION, VIEW_FILL
from .simulator import (ALL_PAIRS, BH_CPU, CAMERA_DISTANCE_RANGE, COLOR_MODES, CPU_THREADS,
        REALISM_OPTIONS, TIMESTEP_RANGE, choose_algorithm, estimate_ips, massive_flatness)
from .units import DEG, fmt_dist


@dataclass
class Plan:
    algorithm: str
    theta: float
    ips: float
    dt: float
    dt_max: float
    dt_limiter: str
    camera: dict  # Graphics.camera


def round_down(x, digits=3):
    """Round down to `digits` significant digits (so timesteps stay below their limits)."""
    if not math.isfinite(x) or x <= 0:
        return x
    exp = math.floor(math.log10(x)) - digits + 1
    return float(f"{math.floor(x / 10 ** exp)}e{exp}")


def round_sig(x, digits=4):
    return float(f"{x:.{digits}g}")


def plan(sc):
    n = len(sc.bodies)
    algorithm = sc.algorithm or choose_algorithm(n)
    flatness = massive_flatness(sc.bodies) if algorithm != ALL_PAIRS else 1.0
    acting = acting_realism(sc)
    for effect in [o.effect for o in sc.realism_options] + [e for _, e in sc.realism_intervals]:
        assert len(effect) <= EFFECT_MAX, f"realism effect longer than {EFFECT_MAX}: {effect!r}"
    unmeasured = acting - {o.option for o in sc.realism_options}
    if unmeasured:
        raise ValueError(f"realism options {', '.join(sorted(unmeasured))} act without a "
                "measured cost (Scenario.realism_options)")
    if "all_pairs_relativity" in sc.realism and algorithm != ALL_PAIRS:
        raise ValueError(f"all_pairs_relativity needs {ALL_PAIRS}, not {algorithm}")
    ips = estimate_ips(algorithm, n, sc.theta, int((sc.bodies.mass > 0).sum()), flatness) * (
            realism_speed(sc.realism_options, acting))
    limits = [(sc.dt_max, sc.dt_max_reason)]
    limits += [(p.dt_limit, f"{p.secondary} around {p.primary}") for p in sc.pairs]
    dt_max, limiter = min(limits, key=lambda lim: lim[0])
    dt = round_down(min(dt_max, sc.show_period / (sc.show_seconds * ips)))
    if not TIMESTEP_RANGE[0] <= dt <= TIMESTEP_RANGE[1]:
        raise ValueError(f"timestep {dt:g} s outside the simulator's range {TIMESTEP_RANGE}")
    for p in sc.pairs:  # softening must not touch any orbit that has to hold
        if sc.softening > sc.softening_tolerance * p.a * (1 - p.e):
            raise ValueError(f"softening {fmt_dist(sc.softening)} too large for {p.secondary}'s "
                    f"periapsis {fmt_dist(p.a * (1 - p.e))} around {p.primary}")
    # The view's radius across VIEW_FILL of the window's height at the target's depth
    distance = round_sig(sc.view.radius / (VIEW_FILL * math.tan(FOV_DEG * DEG / 2)))
    if not CAMERA_DISTANCE_RANGE[0] <= distance <= CAMERA_DISTANCE_RANGE[1]:
        raise ValueError(f"camera distance {distance:g} m outside {CAMERA_DISTANCE_RANGE}")
    camera = {"projection": "Perspective", "target_m": [float(x) for x in sc.view.target],
            "distance_m": distance, "yaw_deg": float(sc.view.azimuth),
            "pitch_deg": float(sc.view.elevation), "fov_deg": FOV_DEG}
    return Plan(algorithm, round_sig(sc.theta, 3), ips, dt, dt_max,
            limiter, camera)


def make_config(name, sc, p, csv_path):
    n = len(sc.bodies)
    assert sc.color_mode in COLOR_MODES, sc.color_mode
    assert sc.reference_radius > 0, sc.reference_radius
    return {
        "IO": {
            # Relative to the config file, which is written next to the CSV
            "universe_infile": csv_path.name,
            "universe_outfile": "output.csv",
            "echo_config": True,
            "echo_bodies": False,
        },
        "Simulation": {
            "timestep": p.dt,
            "iterations": round(sc.end_time / p.dt) if math.isfinite(sc.end_time)
                    else 10_000_000_000,
            "theta": p.theta,
            "algorithm": p.algorithm,
            "softening_length_m": sc.softening,
            # Only the CPU Barnes-Hut is multithreaded, so other configs don't depend on the
            # machine that generated them
            "threads": min(CPU_THREADS, n) if p.algorithm == BH_CPU else 1,
            # What of the Bodies section acts, its forces every step, and the integrator
            "realism": {**{option: option in sc.realism for option in REALISM_OPTIONS},
                    "extra_force_interval": 1},
        },
        "Graphics": {
            "enabled": True,
            "resolution": list(RESOLUTION),
            "fps": 100,
            "vsync": False,
            "camera": p.camera,
            "show_grid": False,
            "show_commands_panel": True,
            "show_config_panel": True,
            "show_stats_panel": True,
            "show_action_log_panel": True,
            "show_inspector_panel": True,
            "show_legend_panel": True,
            "panel_update_hz": 1,
            "selection": {"show": True, "show_center_of_mass": True, "show_orbit": True},
            "named_bodies": {"show_labels": True, "scale_by_mass": True},
            "trails_fade_time_s": sc.trails,
            "trails_frame": "World",  # fixed in space, or "Followed": with the followed bodies
            "render": {"color_mode": sc.color_mode, "exposure_ev": sc.exposure_ev,
                    "bloom": True, "reference_radius_m": sc.reference_radius,
                    "groups": sc.styles},
        },
        # The bodies' physical data by id (radii, relativity, zonal harmonics, poles)
        "Bodies": sc.body_data,
        # Not read by the simulator (unknown keys are ignored): documentation and --verify input
        "Scenario": {
            "name": name,
            "description": sc.description,
            "bodies": n,
            # The hub says where the GPU needs no tree (at most DIRECT_MASSIVE_MAX of them)
            "massive_bodies": int((sc.bodies.mass > 0).sum()),
            "timestep_max_s": round_sig(p.dt_max) if math.isfinite(p.dt_max) else None,
            "timestep_limited_by": p.dt_limiter if math.isfinite(p.dt_max) else None,
            "expected_iterations_per_s": round_sig(p.ips, 3),
            "simulated_seconds_per_second": round_sig(p.dt * p.ips, 3),
            "tips": sc.tips,
            "bound_pairs": [[bp.primary, bp.secondary] for bp in sc.pairs],
            "epoch": sc.epoch,
            # What the hub offers: the realism options with their costs and effects, and the
            # extra forces' intervals
            "realism": {
                "options": [{"name": o.option, "label": o.label, "speed": o.speed,
                        **({"interval_speed": o.interval_speed} if o.interval_speed else {}),
                        "effect": o.effect, **({"caveat": o.caveat} if o.caveat else {})}
                        for o in sc.realism_options],
                "intervals": [{"interval": k, "effect": effect}
                        for k, effect in sc.realism_intervals],
            } if sc.realism_options else None,
        },
    }


def to_json(obj, indent=0, prefix=0):
    """json.dumps(obj, indent=4), except that lists fitting in 100 columns stay on one line.
    `prefix` is the room taken on that line by the key and the trailing comma."""
    inline = json.dumps(obj, ensure_ascii=False)
    if not isinstance(obj, (dict, list)) or not obj or (
            isinstance(obj, list) and indent + prefix + len(inline) <= 100):
        return inline
    pad = " " * (indent + 4)
    if isinstance(obj, dict):
        items = [f"{pad}{json.dumps(k)}: {to_json(v, indent + 4, len(json.dumps(k)) + 3)}"
                for k, v in obj.items()]
        return "{\n" + ",\n".join(items) + "\n" + " " * indent + "}"
    items = [pad + to_json(v, indent + 4, 1) for v in obj]
    return "[\n" + ",\n".join(items) + "\n" + " " * indent + "]"


def validate_bodies(b):
    problems = []
    if not (np.isfinite(b.mass).all() and np.isfinite(b.pos).all() and np.isfinite(b.vel).all()):
        problems.append("non-finite values")
    if (b.mass < 0).any():
        problems.append("negative masses")
    if len(np.unique(b.ids)) != len(b):
        problems.append("duplicate ids")
    if len(np.unique(b.pos, axis=0)) != len(b):
        problems.append("coincident bodies (they wouldn't pull each other)")
    com_p, com_v = b.com()
    p_max, v_max = np.abs(b.pos).max(), np.abs(b.vel).max()
    if np.linalg.norm(com_p) > 1e-6 * p_max or np.linalg.norm(com_v) > 1e-6 * v_max:
        problems.append("not in the centre-of-mass frame (the system would drift off screen)")
    if problems:
        raise ValueError("invalid bodies: " + "; ".join(problems))


CSV_EXACT_MAX_BODIES = 100_000


def write_csv(path, b):
    """Full round-trip precision up to CSV_EXACT_MAX_BODIES, 10 significant digits above
    (positions then stay ~1e-10 of the system size, far below any softening length)."""
    row = "{},{!r},{!r},{!r},{!r},{!r},{!r},{!r}\n"
    if len(b) > CSV_EXACT_MAX_BODIES:
        row = "{},{!r},{:.10g},{:.10g},{:.10g},{:.10g},{:.10g},{:.10g}\n"
    with open(path, "w") as f:
        f.write("id,mass,x,y,z,vel_x,vel_y,vel_z\n")
        for i0 in range(0, len(b), 100_000):
            s = slice(i0, i0 + 100_000)
            cols = (b.ids[s].tolist(), b.mass[s].tolist(), *b.pos[s].T.tolist(),
                    *b.vel[s].T.tolist())
            f.write("".join(row.format(*r) for r in zip(*cols)))


def read_csv(path):
    """The simulator's output: id,mass,x,y,z,vel_x,vel_y,vel_z."""
    data = np.loadtxt(path, delimiter=",", skiprows=1, usecols=range(1, 8), ndmin=2)
    ids = np.loadtxt(path, delimiter=",", skiprows=1, usecols=0, dtype=str, ndmin=1)
    return Bodies(ids, data[:, 0], data[:, 1:4], data[:, 4:7])
