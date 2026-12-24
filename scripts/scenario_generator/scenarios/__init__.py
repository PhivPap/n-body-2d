"""The scenarios: a module for each, or for those that are made alike."""

from importlib import import_module

from ..scenario import REGISTERED

# The modules in the order of --list, which is the simulator's hub's; each one's scenarios come in
# the order that it defines them in. This alone sets the order, not which module imports which.
MODULES = (
        # Three-body orbits and planetary systems, mostly on All Pairs, without softening
        "three_body", "maxwell_ring", "trappist_1", "solar_system", "sgr_a_star", "kepler_16",
        # Rings and disks, mostly test particles around massive bodies
        "saturn_rings", "binary_black_hole", "solar_system_belts", "solar_system_full",
        "stellar_flyby", "protoplanetary_disk",
        # Galaxies and other self-gravitating systems
        "galaxies", "tidal_stream", "tidal_disruption", "cosmic_web")

for _module in MODULES:
    import_module(f".{_module}", __name__)

# By name, as REGISTERED has them: (group, summary, function)
SCENARIOS = dict(sorted(REGISTERED.items(),
        key=lambda item: MODULES.index(item[1][2].__module__.rpartition(".")[2])))
