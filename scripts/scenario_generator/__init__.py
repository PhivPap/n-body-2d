"""Scenario generator for n-body.

Every scenario writes two files into scenarios/ (at the repo root):
    <name>.csv    initial conditions (id,mass,x,y,z,vel_x,vel_y,vel_z in SI units)
    <name>.json   config that runs it (algorithm, timestep, softening, theta, camera, trails, ...)
The config refers to the CSV by file name (the simulator resolves it next to the config), and the
simulator writes the final state to output.csv in the same folder when it exits.

Usage (from anywhere; paths are resolved against the repo root). Needs numpy and scipy
(`pip install numpy scipy`), or let uv install them: `uv run scripts/scenario-generator.py`.
    python3 scripts/scenario-generator.py --list
    python3 scripts/scenario-generator.py --list --json      # as JSON, for the simulator's hub
    python3 scripts/scenario-generator.py                    # generate every scenario
    python3 scripts/scenario-generator.py solar-system 'galaxy-*'
    python3 scripts/scenario-generator.py --scale 0.1 ...    # 10x fewer particles (quick tests)
    python3 scripts/scenario-generator.py --verify solar-system
    python3 scripts/scenario-generator.py --realism relativity --verify sgr-a-star
    ./build/n-body scenarios/solar-system.json

How the configs are chosen (this mirrors the simulator, see src/Simulation/):
  * Algorithm by body count: All Pairs (exact) up to ALL_PAIRS_MAX_BODIES, the GPU Barnes-Hut
    above that, which needs no tree while at most DIRECT_MASSIVE_MAX bodies have a mass: every
    body then sums their pulls directly. The CPU Barnes-Hut is never clearly the fastest
    (measured on a Ryzen 9 9950X3D + RTX 5070 Ti, see estimate_ips() and choose_algorithm()).
  * Softening: each scenario asks for an absolute Plummer length epsilon [m], which the config
    gives as `softening_length_m`. Systems with tight orbits (planets, moons, stars around a black
    hole) use epsilon = 0, or an epsilon far below their closest approaches.
  * Timestep: the largest step that keeps the tightest orbit healthy (`timestep_max_s`, at least
    STEPS_PER_ORBIT steps per orbit and fine steps through every periapsis) caps the default
    timestep, which is otherwise picked so the scenario plays at a watchable speed. You can speed a
    scenario up at runtime (Right arrow) up to `timestep_max_s` without breaking its tight orbits.
  * Opening angle (a cell's side over its distance, for both trees): 0.6 where one dominant body
    sets the forces; for self-gravitating systems the one that gives them the median force error
    their razor-thin predecessors had at 0.3 (0.43-0.57%): 0.5-0.7 for galaxies, 0.5 for the
    near-uniform toy universe, 0.85-0.9 for the dwarf galaxy and the star of the tidal scenarios
    (and 0.62 for the thick protoplanetary disk, which gives it a razor-thin disk's force errors
    at 0.6). The trees are monopole-only, and their errors slowly puff up hot components: in a
    razor-thin galaxy, with median force errors of 0.45% at 0.3 and 2.5% at 0.7, the dark halo's
    half-mass radius grew by an extra ~13% * theta^2 over two rotations, while a 3x smaller
    timestep changed nothing. A 3D galaxy's errors are far smaller at the same theta, the more so
    the more its halo dominates: at 0.7 the 300k-body galaxy-spiral's median is 0.43% (its 99th
    percentile 1.5%, the razor-thin version's 0.85% at 0.3), and its halo's half-mass radius
    grows by 0.8% in two rotations (0.6% at 0.5); the disk-dominated galaxy-barred's median is
    1.1% at 0.7 and 0.46% at 0.5 (p99 1.0%, razor-thin 0.76%). In a near-uniform sphere they pull
    its inside in: the toy universe turns around 0.6% smaller at 0.5 than at 0.3, 1.4% at 0.7.
  * The look (Graphics.render): each scenario's colours and brightnesses (`styles`), colour mode
    and reference radius. Bodies with a real size have their radius in the Bodies section (RADII
    and the harmonics' reference radii for the Solar System, published radii for the other
    systems' stars and planets), which makes them (R / reference_radius)^2 as bright, and draws
    them at their real size once their discs on screen are wider than their splats, their light
    spread over their solid angles: every surface is as bright per pixel from any distance, as
    light falls with the square of the distance from the eye; black holes have none, as a radius
    would floor their relativity's distances (the renderer gives them their horizon's, dark). A
    style may give its group's particles a radius and an albedo too: solar-system-full's ring
    particles each stand for their share of the area their ring covers (the ring's area times
    1 - exp(-optical depth)), so that the rings are as bright against their planets as the real
    ones, and in the stars' light the renderer measures them as rings that shadow their planets
    and each other; its starting exposure (`exposure_ev`) is two stops under the automatic one,
    which its main belt would otherwise fill to white.
  * The simulator integrates with a fixed global timestep, so a scenario can only contain orbits
    whose periods are within a few orders of magnitude of each other (a moon around a planet inside
    a galaxy would need ~1e10 steps per galactic orbit). Scenarios are designed around that: the
    timestep is always capped by the tightest orbit, and the generator refuses a scenario whose
    softening would weaken an orbit that has to hold.

Physics notes:
  * Bodies are Newtonian point masses, moved by a kick-drift-kick leapfrog, unless the realism
    options (Simulation.realism: relativity, all_pairs_relativity, oblateness, precessing_poles,
    tesseral, tides, fourth_order, the extra forces' interval) turn on what the configs' Bodies
    section gives them: the Solar System's Sun its general relativity, the Sun and the planets their
    zonal harmonics about their spin axes (ZONAL_HARMONICS; the axes from the IAU's rotation models
    at the scenario's epoch, IAU_ROTATION, which also give Pluto the axis the inspector measures its
    moons' inclinations from), Mars its tesseral harmonics in a frame that turns with it
    (TESSERAL_HARMONICS), the Earth and Mars their moments of inertia, whose spins take the
    harmonics' and tides' torques with precessing poles (MOMENTS_OF_INERTIA), and their tides
    (TIDES), saturn-rings' Saturn its J2 to J6 about +z, and Sgr A* its relativity; relativity
    between all pairs (the EIH equations, on All Pairs) makes every body relativistic instead, and
    the fourth-order integrator (Yoshida's composition of three leapfrog steps) is more accurate for
    3 times the cost. Precessing poles, tesseral harmonics and tides need a CPU algorithm. The
    options are off in every config but solar-system-1976's, which is about accuracy; --realism sets
    them instead. The scenarios that they change measurably list them in their configs' Scenario
    block (realism: each option's label, its speed alone and its effect there, and the extra forces'
    intervals with their effects), which the simulator's hub offers for a run, with the speed they
    make together (realism_speed(): their extra forces add their time to a step's, which the
    integrator multiplies). With them on, --verify adds the extra forces' terms to the energy (the
    zonal potential, the 1PN terms, between all pairs those of the EIH Lagrangian) and to the
    angular momentum (the 1PN terms, the spins whose poles precess, from the simulator's
    .bodies.json), allows for the torques that the bodies' fixed poles don't take up, measures the
    satellites of oblate planets against their Laplace planes, and checks what the forces do: S2's
    relativistic precession, Mimas' nodal regression, and solar-system-1976's planets against JPL
    Horizons after 50 years and its moons after one, Mars' too with its tesseral harmonics, and the
    poles that precess against the IAU's. A scenario whose bodies depend on the physics is built for
    its options: saturn-rings' rings and moons start on the circles of Saturn's oblate field with
    oblateness, else on Newton's.
  * Positions and velocities are 3D, in a right-handed frame whose x-y plane is the scenario's
    reference plane: the ecliptic of J2000 for the Solar System, a binary's or a disk's orbital
    plane, the sky for the S-stars. Orbits are placed from their elements, oriented by their
    inclination, ascending node and argument of periapsis against that plane; the Solar System
    comes from JPL Horizons' positions and velocities at J2000.
  * Disks around a dominant mass (rings, belts, debris) are massless test particles, which the
    trees' walks skip, on orbits inclined by a Rayleigh distribution with random nodes, which
    makes their RMS thickness the distribution's width times the radius. Self-gravitating disks
    are isothermal in z, in vertical equilibrium in their own pull and their central mass's or
    spheroids' (VerticalProfile).
  * Galaxies (make_galaxy()) have spherical Hernquist bulges and halos, isotropic, with
    Eddington's f(E) in the potential averaged over spheres (exact without a disk, the usual
    approximation with one), and exponential disks as thick as an isothermal sheet of 0.15 scale
    lengths would be. A thick disk's mid-plane field and its share of the spheres' potential come
    from rings at its heights; on the generated bodies the radial forces are within 0.3% of exact
    sums, the vertical ones within a few per cent. The encounters tilt their disks to the orbit
    by Toomre & Toomre's (1972) angles (disk_tilt()).
  * Other spheres are sampled the same way: the tidal scenarios' host, dwarf galaxy (Plummer) and
    star (an n = 1.5 polytrope, whose f(E) is constant). The toy universe of cosmic-web is a
    uniform sphere, a closed Friedmann universe seeded with Zel'dovich's displacements and its
    growing mode's velocities (growth_rate()).
  * The rotation curves of disks are computed exactly (elliptic integrals over rings, with the
    simulator's Plummer softening) instead of using spherical M(<r)/r formulas. Cold disks get
    Toomre-Q based velocity dispersions and asymmetric-drift corrected rotation, each particle
    rotating as the central mass, the spheroids and the disk pull it at its height.
"""

# The guide above is what --help shows. The modules, each importing only from those before it:
#   units                units and constants, and quantities as text
#   simulator            what is repeated of the C++ code, its legend's keys, its algorithms' speed
#   bodies               the bodies of a system, and what is measured on them
#   orbits               Keplerian orbits, and the systems built of them
#   equilibria           self-gravitating disks, spheres and galaxies
#   realism              the realism options: their costs, which act, through which bodies
#   conserved            the energy and the angular momentum, with the extra forces' terms
#   scenario             what a scenario is, and the registry of them
#   checks               the checks of --verify that several scenarios share
#   solar_system_tables  masses, physical data and JPL Horizons' states
#   solar_system_bodies  the Solar System's bodies, made of the tables
#   scenarios/           the scenarios
#   config               a scenario's algorithm, timestep and camera, its config and its CSV
#   verify               --verify
#   cli                  the command line
# A new scenario is a function with @scenario in a module of scenarios/, its look and its checks
# next to it; scenarios/__init__.py lists the modules, in the order of --list and the hub.
