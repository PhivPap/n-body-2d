"""--verify: runs the simulator on a scenario and compares its output with the bodies it began
with."""

import json
import math
import subprocess
import tempfile
import time
from pathlib import Path

import numpy as np

from .bodies import lagrangian_radii, subsystem
from .checks import possessive
from .config import CSV_EXACT_MAX_BODIES, read_csv, round_down
from .conserved import (angular_momentum, extra_energy, relativistic_allowance, spin_momentum,
        total_energy, unit_pole, zonal_terms)
from .orbits import BoundPair, pair_elements
from .realism import acting_realism, extra_sources
from .simulator import sums_exactly
from .units import DEG, G, fmt_dist, fmt_time

REPO_ROOT = Path(__file__).resolve().parents[2]
SIMULATOR = REPO_ROOT / "build" / "n-body"


def laplace_pole(sc, b, bp, oblate, body_data):
    """The pole of the plane that the orbit of a BoundPair's secondary precesses about, in state `b`
    with its Bodies section, for --verify's inclination check. If its primary is oblate (in
    `oblate`, ids) and itself orbits a primary, the classical Laplace plane (Tremaine et al. 2009):
    the primary's J2 and its satellites inside the orbit, as rings in its equator, turn the orbit
    about its pole, and its own primary's tide about the normal of its orbit, with rates 2 (r_L /
    a)^5 apart, r_L^5 = J2 R^2 a_p^3 (1 - e_p^2)^(3/2) m_p / m_*. The plane's pole lies between, at
    phi from the primary's, tan 2 phi = sin 2 eps / (cos 2 eps + 2 (r_L / a)^5), eps the angle
    between them: the equator for close satellites, the primary's orbital plane for far ones.
    Otherwise the x-y plane's (+z)."""
    z = np.array([0.0, 0.0, 1.0])
    orbit = next((q for q in sc.pairs if q.secondary == bp.primary), None)
    if bp.primary not in oblate or orbit is None:
        return z
    entry = body_data[bp.primary]
    pole = unit_pole(entry)
    inner = [i for i in (bp.inner or (bp.primary,)) if i != bp.primary]
    m_inner = sum(b.mass[b.index(i)] for i in (bp.inner or (bp.primary,)))
    j2r2 = (entry["zonal"][0] * entry["radius_m"] ** 2 * b.mass[b.index(bp.primary)] + 0.5 * sum(
            b.mass[b.index(i)] * pair_elements(b, BoundPair(bp.primary, i, 0, 0, 0))[0] ** 2
            for i in inner)) / m_inner
    a = pair_elements(b, bp)[0]
    a_p, e_p, _ = pair_elements(b, orbit)
    m_p = sum(b.mass[b.index(i)] for i in (orbit.outer or (orbit.secondary,)))
    m_star = orbit.mu / G - m_p
    ratio = 2 * j2r2 * a_p ** 3 * (1 - e_p ** 2) ** 1.5 * m_p / m_star / a ** 5
    # The normal of the primary's orbit, and its part normal to the pole
    def bary(names):
        idx = np.array([b.index(i) for i in names])
        return b.mass[idx] @ b.pos[idx] / b.mass[idx].sum(), b.mass[idx] @ b.vel[
                idx] / b.mass[idx].sum()
    (p_in, v_in), (p_out, v_out) = bary(orbit.inner or (orbit.primary,)), bary(orbit.outer or (
            orbit.secondary,))
    normal = np.cross(p_out - p_in, v_out - v_in)
    normal /= np.linalg.norm(normal)
    towards = normal - (normal @ pole) * pole
    if not np.linalg.norm(towards) > 1e-12:
        return pole
    eps = math.atan2(np.linalg.norm(towards), normal @ pole)
    phi = 0.5 * math.atan2(math.sin(2 * eps), math.cos(2 * eps) + ratio)
    return math.cos(phi) * pole + math.sin(phi) * towards / np.linalg.norm(towards)


def verify(sc, p, cfg, csv_path, simulator, duration=None):
    """Run the simulator for `duration` simulated seconds at the largest allowed timestep
    (timestep_max_s, the worst case a user can speed up to) and check the result, and with an
    early check the state at its time on the way (the run continues from that output, whose
    velocities are synchronized, as after a pause)."""
    if not simulator.exists():
        raise FileNotFoundError(f"{simulator} not found: build the simulator first")
    duration = duration or sc.check_time or 3 * sc.show_period
    dt = round_down(p.dt_max) if math.isfinite(p.dt_max) else p.dt
    iterations = max(1, math.ceil(duration / dt))
    early = min(iterations, math.ceil(sc.early_time / dt)) if (
            sc.early_check or sc.realism_early_checks) else 0
    print(f"  verify: {iterations:,} iterations of {fmt_time(dt)} = {fmt_time(iterations * dt)} "
            f"simulated, ~{fmt_time(iterations / p.ips)} of wall time on the reference machine")
    with tempfile.TemporaryDirectory(prefix="scenario-verify-") as tmp:
        # From the bodies and their Bodies section, to their state and that section's then (the
        # simulator's .bodies.json: the frames turned, the poles precessed)
        def simulate(infile, body_data, steps, outfile):
            test_cfg = json.loads(json.dumps(cfg))
            test_cfg["IO"].update(universe_infile=str(infile),
                    universe_outfile=str(Path(tmp) / outfile), echo_config=False)
            test_cfg["Simulation"].update(iterations=steps, timestep=dt)
            test_cfg["Graphics"]["enabled"] = False  # headless
            test_cfg["Bodies"] = body_data
            cfg_path = Path(tmp) / "config.json"
            cfg_path.write_text(json.dumps(test_cfg, indent=4))
            run = subprocess.run([str(simulator), str(cfg_path), "--verbosity", "INFO"],
                    cwd=REPO_ROOT, capture_output=True, text=True)
            out_path = Path(tmp) / outfile
            if run.returncode != 0 or not out_path.exists():
                print(run.stdout[-2000:], run.stderr[-2000:])
                raise RuntimeError(f"simulator failed (exit code {run.returncode})")
            bodies_path = out_path.with_suffix(".bodies.json")
            return out_path, (json.loads(bodies_path.read_text()) if bodies_path.exists()
                    else body_data)

        t0 = time.time()
        state, body_data, midway = csv_path.resolve(), cfg["Bodies"], None
        if early:
            state, body_data = simulate(state, body_data, early, "early.csv")
            midway = (early * dt, read_csv(state), body_data)
        if early == iterations:
            final = midway[1]
        else:
            out_path, body_data = simulate(state, body_data, iterations - early, "out.csv")
            final = read_csv(out_path)
        wall = time.time() - t0
    print(f"  verify: simulator finished in {wall:.1f} s ({iterations / wall:,.0f} it/s incl. "
            f"startup)")
    return compare(sc, final, p, iterations * dt, midway, body_data)


def compare(sc, final, p, duration, midway=None, final_data=None):
    """Scenario health checks between the initial conditions and the simulator's output after
    `duration` [s] with its Bodies section then (`final_data`, the config's by default), and the
    early check on the state `midway` (its time, bodies and Bodies section), with what the realism
    options that act add to what is conserved."""
    init = sc.bodies
    final_data = final_data if final_data is not None else sc.body_data
    ok = True
    if not np.isfinite(final.pos).all() or not np.isfinite(final.vel).all():
        print("  FAIL: non-finite positions/velocities")
        return False
    acting = acting_realism(sc)
    relativistic, oblate, spinning = extra_sources(sc, init, acting)
    oblate_ids = [init.ids[k] for k in oblate]
    spinning_ids = [init.ids[k] for k in spinning]
    eps = sc.softening
    if len(init) <= 20_000:
        e0 = total_energy(init, eps) + extra_energy(sc, init, acting, sc.body_data)
        e1 = total_energy(final, eps) + extra_energy(sc, final, acting, final_data)
        drift = abs(e1 / e0 - 1)
        tol = 1e-3 if sums_exactly(p.algorithm, init) else 1e-2
        terms = [term for option, term in (("oblateness", "the zonal harmonics' potential"),
                ("relativity", "the 1PN terms")) if option in acting]
        terms = f" (with {' and '.join(terms)})" if terms else ""
        status = "ok" if drift < tol else "WARN"
        print(f"  {status}: total energy{terms} changed by {drift:.2e} (tolerance {tol:g})")
        ok &= drift < tol
    if sc.self_gravitating:
        r0 = lagrangian_radii(subsystem(init, sc.virial_prefix))
        r1 = lagrangian_radii(subsystem(final, sc.virial_prefix))
        label = f" of {sc.virial_prefix}*" if sc.virial_prefix else ""
        print(f"  info: 10/50/90% mass radii{label} " + ", ".join(
                f"{fmt_dist(a)} -> {fmt_dist(b)}" for a, b in zip(r0, r1)))
    # Exact for All Pairs and the GPU's direct sums (pairwise central forces; from a CSV of 10
    # digits, to those), up to the force errors for the trees, and the 1PN terms to first order,
    # with the spins of the bodies whose poles precess. The other oblate bodies' fixed poles don't
    # take up the torques of their zonal harmonics: a single body's conserve the component along
    # its pole, several bodies' are allowed what their torques could change in the run.
    all_pairs = "all_pairs_relativity" in acting
    l0, scale = angular_momentum(init, relativistic, all_pairs)
    l1, _ = angular_momentum(final, [final.index(init.ids[k]) for k in relativistic], all_pairs)
    l0 = l0 + sum((spin_momentum(init, k, sc.body_data[init.ids[k]]) for k in spinning),
            np.zeros(3))
    l1 = l1 + sum((spin_momentum(final, final.index(i), final_data[i]) for i in spinning_ids),
            np.zeros(3))
    if spinning:
        turned = [math.acos(min(1.0, unit_pole(sc.body_data[i]) @ unit_pole(final_data[i])))
                for i in spinning_ids]
        print(f"  info: the poles of {' and '.join(spinning_ids)} precessed by " + ", ".join(
                f'{t / DEG * 3600:.4g}"' for t in turned))
    all_oblate_ids = oblate_ids
    oblate_ids = [i for i in oblate_ids if i not in spinning_ids]  # whose fixed poles don't turn
    tol = 1e-3
    if sums_exactly(p.algorithm, init):
        tol = 1e-9 if len(init) <= CSV_EXACT_MAX_BODIES else 1e-8
    allowed, why = tol, ""
    if relativistic:
        second_order = sum(relativistic_allowance(init, k, duration) for k in relativistic) / scale
        allowed += second_order
        why += f" + {second_order:.2g} for the 1PN terms' second order"
    terms = [term for term, with_it in (("the 1PN terms", relativistic or all_pairs),
            ("the spins", spinning)) if with_it]
    terms = f" (with {' and '.join(terms)})" if terms else ""
    change = float(np.linalg.norm(l1 - l0)) / scale
    if len(oblate_ids) == 1:
        pole = unit_pole(sc.body_data[oblate_ids[0]])
        along = abs(float((l1 - l0) @ pole)) / scale
        print(f"  {'ok' if along < allowed else 'FAIL'}: angular momentum{terms} along "
                f"{possessive(oblate_ids[0])} pole changed by {along:.2e} of sum m |r| |v| "
                f"(tolerance {tol:g}{why}), the total by {change:.2e}: the pole doesn't take up "
                f"the torques of its zonal harmonics")
        ok &= along < allowed
    else:
        if oblate_ids:
            torque = sum(max(np.linalg.norm(zonal_terms(b, b.index(i), sc.body_data[i])[1])
                    for b in (init, final)) for i in oblate_ids)
            allowed += duration * torque / scale
            why += (f" + {duration * torque / scale:.2g} for the torques of the zonal harmonics, "
                    f"which the oblate bodies' fixed poles don't take up: {torque:.3g} N m at most "
                    f"at the start or the end, for {fmt_time(duration)}")
        print(f"  {'ok' if change < allowed else 'FAIL'}: total angular momentum{terms} changed "
                f"by {change:.2e} of sum m |r| |v| (tolerance {tol:g}{why})")
        ok &= change < allowed
    worst, worst_tilt, failed, tilted, laplace = 0.0, 0.0, [], [], False
    unchecked = [] if "oblateness" in acting else list(sc.precessing)
    for bp in sc.pairs:
        poles = [laplace_pole(sc, b, bp, all_oblate_ids, data)
                for b, data in ((init, sc.body_data), (final, final_data))]
        laplace |= poles[0][2] != 1.0
        a0, _, i0 = pair_elements(init, bp, poles[0])
        a1, _, i1 = pair_elements(final, bp, poles[1])
        change = abs(a1 / a0 - 1)
        tilt = 0.0 if bp.secondary in unchecked else abs(i1 - i0)
        worst, worst_tilt = max(worst, change), max(worst_tilt, tilt)
        if not change < 0.1:
            failed.append(f"{bp.secondary} around {bp.primary} (a {fmt_dist(a0)} -> "
                    f"{fmt_dist(a1)})")
        elif not tilt < sc.inclination_tolerance:
            tilted.append(f"{bp.secondary} around {bp.primary} (i {i0 / DEG:.2f} -> "
                    f"{i1 / DEG:.2f} deg)")
    if failed:
        print(f"  FAIL: {len(failed)}/{len(sc.pairs)} bound pairs broke: " + "; ".join(failed[:8]))
    if tilted:
        print(f"  FAIL: {len(tilted)}/{len(sc.pairs)} bound pairs tilted by "
                f"{sc.inclination_tolerance / DEG:g} deg or more: " + "; ".join(tilted[:8]))
    if sc.pairs and not failed and not tilted:
        planes = ", the satellites of oblate planets to their Laplace planes" if laplace else ""
        unchecked = f", not checked for {' and '.join(unchecked)}" if unchecked else ""
        print(f"  ok: all {len(sc.pairs)} bound pairs hold (largest semi-major axis change "
                f"{worst:.2%}, largest inclination change {worst_tilt / DEG:.2g} deg{planes}"
                f"{unchecked})")
    ok &= not failed and not tilted

    def run_checks(check, realism_checks, state, time, body_data, when=""):
        passed_all = True
        for passed, message in check(init, state) if check else []:
            print(f"  {'ok' if passed else 'FAIL'}: {when}{message}")
            passed_all &= passed
        for options, realism_check in realism_checks:  # unless the options don't act
            if not set(options) <= acting:
                print(f"  skipped: {when}a check of {' and '.join(options)}, which "
                        f"{'do' if len(options) > 1 else 'does'} not act")
                continue
            for passed, message in realism_check(init, state, time, body_data):
                print(f"  {'ok' if passed else 'FAIL'}: {when}{message}")
                passed_all &= passed
        return passed_all
    if midway:
        ok &= run_checks(sc.early_check, sc.realism_early_checks, midway[1], midway[0],
                midway[2], f"after {fmt_time(midway[0])}, ")
    ok &= run_checks(sc.check, sc.realism_checks, final, duration, final_data)
    return ok
