# n-body

A real-time 3D gravitational N-body simulator, written in C++20 and CUDA and drawn with SFML 3. It
runs anything from three stars on a figure-eight orbit to two galaxies of half a million bodies
each merging, while you fly around, zoom, follow bodies and change the speed of time.

![Two spiral galaxies merging, with long tidal tails](docs/images/galaxy-collision.jpg)

| | |
| --- | --- |
| ![Saturn and its rings, lit by the Sun](docs/images/saturn.jpg) | ![A companion galaxy raising spiral arms](docs/images/galaxy-whirlpool.jpg) |
| Saturn and its rings, casting shadows on each other | A companion galaxy raises two spiral arms |
| ![A cosmic web of filaments](docs/images/cosmic-web.jpg) | ![A star shredded by a black hole](docs/images/tidal-disruption.jpg) |
| A toy universe of 2 million bodies grows a web | A star torn apart by a black hole |

## Features

- **Three force algorithms:** exact all pairs, a multithreaded CPU Barnes-Hut octree, and a GPU
  Barnes-Hut. An RTX 5070 Ti runs a million-body galaxy collision at about 300 steps per second.
  Where at most 256 bodies have a mass, the GPU sums their pulls directly, without a tree: the
  Solar System among a million ring and belt particles runs at about 3,500.
- **26 scenarios**, from the Solar System as JPL Horizons has it to a toy cosmic web, listed in a
  scenario hub that generates and runs them.
- **Optional extra physics:** general relativity, oblate and lumpy planets, tides, precessing poles
  and a fourth-order integrator.
- **Rendering like a long exposure:** bodies add up as light under an automatic exposure. Bodies
  with a radius become discs at their real size, lit by their stars, with phases, eclipses and
  ring shadows.
- **Camera:** orbit, zoom, free flight, and following one body while tracking another, exact at any
  zoom.
- **Inspector:** hover or select a body for its mass, 3D orbital elements and predicted orbit.

![The Solar System with its orbits, and Saturn in the inspector](docs/images/solar-system.jpg)

## Build

You need Linux on x86-64, CMake 3.24+, a C++20 compiler, OpenGL 3.2 and
[SFML's development packages](https://www.sfml-dev.org/tutorials/3.0/getting-started/build-from-source/).
The GPU algorithm also needs an NVIDIA GPU and the CUDA Toolkit 12+; without them (or with
`-DNBODY_CUDA=OFF`) it is left out.

```sh
git clone --recursive https://github.com/PhivPap/n-body-2d.git
cd n-body-2d
cmake -S . -B build
cmake --build build -j
ctest --test-dir build --output-on-failure -j8   # optional: the tests
```

## Run

```sh
./build/n-body                                                    # the scenario hub
./build/n-body scenarios/solar-system.json                        # a scenario
./build/n-body scenarios/solar-system.json --realism relativity   # with extra physics
```

On exit, the final state is written to the config's `universe_outfile` (`scenarios/output.csv`),
replacing the last run's. `--help` lists the other options.

For pictures and videos, `n-body-drive` runs a scenario without a window, as a script says:

```sh
echo 'steps 200
frames 120
select Saturn
key Z
frames 60
shot saturn' | ./build/n-body-drive scenarios/solar-system.json - --out pictures
```

`--help` lists its commands: every key and mouse button, exact cameras, and recording to ffmpeg.

## Scenarios

Only `solar-system` is in the repository. Generate the others from the hub, or in a terminal
(Python 3.10+ with numpy and scipy):

```sh
python3 scripts/scenario-generator.py --list
python3 scripts/scenario-generator.py                          # all (~5 min, 670 MB)
python3 scripts/scenario-generator.py saturn-rings 'galaxy-*'  # some
```

| Scenario | Bodies | What you see |
| --- | ---: | --- |
| `three-body-figure-eight` | 3 | Three suns chasing each other on a figure-eight |
| `three-body-butterfly`, `-moth`, `-yin-yang`, `-dragonfly`, `-bumblebee` | 3 | Periodic orbits that fall into chaos |
| `maxwell-ring-stable`, `-unstable` | 37 | A ring of moonlets that holds, and one that breaks up |
| `trappist-1` | 8 | Seven Earth-sized planets around a red dwarf |
| `solar-system` | 44 | The Sun, planets, major moons, dwarf planets and Halley's comet |
| `solar-system-1976` | 44 | The same from 1976 to 2026, with extra physics |
| `sgr-a-star` | 38 | Stars around the Milky Way's central black hole |
| `kepler-16` | 1.5k | A planet and a debris ring around two suns |
| `saturn-rings` | 250k | Saturn's rings with their gaps and moons |
| `binary-black-hole` | 100k | Two black holes clearing a cavity in a disk |
| `solar-system-belts` | 50k | The planets, asteroids, Trojans and Kuiper belt |
| `solar-system-full` | 1M | The Solar System with moons, rings and belts |
| `stellar-flyby` | 90k | A passing star tears through two debris disks |
| `protoplanetary-disk` | 200k | A massive young disk grows spiral arms |
| `galaxy-spiral`, `galaxy-barred` | 300k | Disk galaxies growing spiral arms, or a bar |
| `galaxy-whirlpool` | 400k | A flyby raises two grand-design arms (M51) |
| `galaxy-collision` | 1M | Two galaxies merge and throw out tidal tails |
| `tidal-stream` | 300k | A dwarf galaxy torn into long streams |
| `tidal-disruption` | 50k | A star shredded by a black hole |
| `cosmic-web` | 2M | A toy universe expands, then falls back |

Scenarios with more than 600 bodies use the GPU. On a build without CUDA, set their `algorithm` to
`"Barnes-Hut"` and `threads` to the number of threads your CPU runs.

## Controls

| Input | Action |
| --- | --- |
| Esc / Space | Scenario hub / pause |
| Left / Right | Slower / faster: the timestep, up to the scenario's limit |
| Left-drag / middle-drag / wheel | Turn / pan / zoom |
| Right-click / right-drag / Enter | Select a body / a box of bodies / find a body by name |
| C / Z | Go to the selection and follow it / the same, zoomed to fit it |
| Y / T | Follow / track the selection (again: stop) |
| Tab | Free flight: W A S D, Q / E down / up, R / F roll, Shift faster, wheel sets the speed |
| P / U / Backspace | Perspective or orthographic / top view / reset the view |
| V / I | Colour mode / light from the stars or from the camera |
| [ / ] / X / B | Darker / brighter / lock the exposure / bloom |
| Up / Down | Bigger / smaller bodies (Ctrl: brighter / dimmer faint light) |
| Ctrl + Left / Right, K | Trail length, trails fixed in space or moving with the followed bodies |
| O / N / L / M | Selection's orbit / all named orbits / labels / marker size by mass |
| G / H / J | Grid / selection highlight / centre of mass |
| 1-9 / Ctrl + 1-9 / 0 | Toggle a group of the legend / show it alone / show all |
| F1-F6 | Commands, config, stats, messages, inspector and legend panels |

## Configuration

A config is a JSON file; [solar-system.json](scenarios/solar-system.json) shows every key. Unless
noted, all are required. Paths are relative to the config file.

| Section | Keys |
| --- | --- |
| `IO` | `universe_infile`, `universe_outfile`, `echo_config`, `echo_bodies` |
| `Simulation` | `algorithm` (`"All Pairs"`, `"Barnes-Hut"` or `"Barnes-Hut GPU"`), `timestep` (s), `iterations`, `theta` (smaller is more accurate and slower), `threads` (CPU Barnes-Hut), `softening_length_m` or `softening_factor` (a fraction of the mean distance between bodies), and `realism`, the extra physics |
| `Graphics` | `enabled` (`false` runs without a window), `resolution`, `fps`, `vsync`, `camera`, `trails_fade_time_s`, `trails_frame` (`"World"` or `"Followed"`), `show_grid`, the panels (`show_*_panel`, `panel_update_hz`), `selection`, `named_bodies`, and `render`: colour mode, exposure, bloom and each group's colour |
| `Bodies` | Physical data by body id, all of it optional: `radius_m`, `albedo`, `relativistic`, `zonal`, `tesseral`, `pole`, `prime_meridian`, `spin_rate_rad_s`, `moment_of_inertia`, `love_number`, `time_lag_s` |

The `realism` options act on the bodies that have the data they need in `Bodies`:

| Option | Adds |
| --- | --- |
| `relativity` | General relativity (first post-Newtonian order) of the bodies marked `relativistic` |
| `all_pairs_relativity` | The same between all bodies (needs `relativity`; All Pairs only) |
| `oblateness` | Zonal harmonics, for flattened bodies |
| `precessing_poles`, `tesseral`, `tides` | Turning poles (needs `oblateness`), lumpy bodies, tides (CPU algorithms only) |
| `fourth_order` | A fourth-order integrator, at three times the cost |
| `extra_force_interval` | Evaluates the extra forces every so many steps, which is faster |

A universe is a CSV file with a header, then one body per line:
`id,mass,x,y,z,vel_x,vel_y,vel_z`, in SI units. Bodies without a mass feel gravity but pull nothing,
which makes them cheap. 2D files (`id,mass,x,y,vel_x,vel_y`) load too.

## Accuracy

`solar-system-1976` runs 50 years to 2026 in 12-second steps. Distance from JPL Horizons at the end,
in km:

| | Newtonian | Relativity and oblateness | All options |
| --- | ---: | ---: | ---: |
| Mercury | 12,925 | 0.7 | 0.05 |
| Venus | 4,404 | 1.8 | 0.4 |
| Earth | 2,873 | 1.6 | 1.8 |
| Mars | 1,267 | 15 | 14 |
| Jupiter | 101 | 6.0 | 5.8 |
| Moon (from the Earth) | 1,089 | 207 | 41 |

With the extra physics, the planets from Saturn to Pluto end 2 to 216 km off. Small moons do worse:
Phobos ends about 3,000 km off, mostly as its own elongated shape isn't modelled.

## License

MIT, see [LICENSE](LICENSE). The Ubuntu fonts in `assets/fonts/` are under the
[Ubuntu Font Licence](assets/fonts/LICENCE.txt).
