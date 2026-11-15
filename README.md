# n-body

A real-time 3D gravitational N-body simulator, written in C++20 and CUDA and drawn with SFML 3. It
handles anything from three stars on a figure-eight orbit to two galaxies of a million stars
merging. While it runs, you can turn the camera around the scene, pan and zoom, select and follow
bodies, and speed time up or slow it down.

<img width="2516" height="1379" alt="image" src="https://github.com/user-attachments/assets/b7ceffbb-125b-4a91-85f6-2d990c0b97b0" />

- **Three force algorithms:** exact all-pairs summation, a multithreaded CPU Barnes-Hut octree,
  and a GPU Barnes-Hut that runs every step on the graphics card. On an RTX 5070 Ti the GPU
  version simulates a million bodies at several hundred steps per second, and at several
  thousand where few of them have a mass (the Solar System among a million ring and belt
  particles): it then needs no tree, and sums those few bodies' pulls directly.
- **26 ready-made scenarios**, from the Solar System with its moons, where JPL puts them, to
  Saturn's rings, colliding galaxies that throw tidal tails out of their plane and a toy cosmic
  web. A generator script sets each one up in equilibrium, picks its algorithm, timestep and
  softening, and can check it by running the simulator.
- **An orbit camera**, in perspective or orthographic projection: drag to turn it around the
  point it looks at, pan that point, and zoom towards the cursor; glide to the selection or frame
  it, or fly freely with the keyboard. It can follow bodies and track others, whatever is
  selected: ride with the Earth and keep the Moon in view. It stays exact at any zoom: a followed
  planet stays on the window's centre pixel down to a nanometre away. A grid marks the scenario's
  reference plane.
- **Long-exposure rendering:** bodies add up as light in floating-point buffers, tone mapped
  with an automatic exposure, so a galaxy's dense core and its faint tidal tails show together.
  Light falls with the square of the distance from the eye, as a camera sees it (zooming changes
  only what you come nearer to), big bodies are brighter, and bodies with a known radius are
  drawn at their real size, as opaque discs, once near enough. Colour bodies by group, speed,
  line-of-sight velocity or density, hide groups from the legend,
  and watch continuous fading trails, fixed in space or moving with the followed bodies,
  which named bodies keep when the camera moves.
- Box or click selection with a centre-of-mass marker.
- Named bodies (planets, moons, stars, black holes) are labelled and drawn by mass. Hover any body
  for its name, mass and orbit; the inspector panel shows the selection, and a single body's
  orbital elements, with its orbit's inclination and node, and its predicted orbit in 3D.

## Requirements

- Linux on x86-64.
- For the window: OpenGL 3.2 or newer, with float render targets (any recent driver: Mesa's,
  its software renderer llvmpipe included, and NVIDIA's).
- CMake 3.24 or newer and a C++20 compiler (GCC or Clang).
- For the GPU algorithm: an NVIDIA GPU and the CUDA Toolkit 12 or newer. The CUDA code is compiled
  for the card that CMake finds (or for `-DNBODY_CUDA_ARCHITECTURES=...`). Without CUDA (or with
  `-DNBODY_CUDA=OFF`) the build leaves the GPU algorithm out.
- The development packages SFML needs on Linux: X11, Xrandr, Xcursor, Xi, udev and OpenGL (see
  [SFML's build guide](https://www.sfml-dev.org/tutorials/3.0/getting-started/build-from-source/)).
  SFML downloads its other dependencies, such as FreeType, the first time CMake runs.
- To generate more scenarios, from the command line or from the scenario hub: Python 3.10 or
  newer with numpy and scipy.

## Build

```sh
git clone --recursive https://github.com/PhivPap/n-body-2d.git
cd n-body-2d
cmake -S . -B build
cmake --build build -j
```

If you cloned without `--recursive`, run `git submodule update --init --recursive` first. The
build is an optimized release build for your own CPU (`-march=native`) unless you ask for
another build type, e.g. `-DCMAKE_BUILD_TYPE=Debug`.

### Tests

```sh
ctest --test-dir build --output-on-failure   # after building, ~45 s (-j8: 17 s)
```

The tests check config parsing, CSV files, and the physics of every algorithm: an inclined circular
orbit stays circular and in its plane, the Barnes-Hut trees with `theta` 0 match All Pairs and at
0.5 keep their usual force errors, a planar system stays exactly planar, pausing doesn't change the
result, massless particles among planets, moons and asteroids feel all their pulls, and massless,
coincident, collinear or coplanar bodies are handled. The GPU sums the pulls of few bodies with a
mass directly: those bodies then move as All Pairs moves them, to rounding, with their extra forces
and through pauses, the bodies without a mass feel every pull to single precision, and one body more
goes through the tree. While a simulation runs, the bodies that the window reads follow it, each
where a whole number of steps puts it. Relativity and oblateness turn orbits at the rates theory
gives, every step or every 16 steps, their reactions conserve momentum, the realism options switch
on exactly what they model, and evaluated every few steps, these forces kick for exactly the time
that passed, through pauses and timestep changes. Relativity between all pairs makes two equal
masses precess as theory says and keeps the relativistic energy, momentum and angular momentum of
three black holes, and the fourth-order integrator's error falls 16-fold when the timestep halves,
it runs back to where it started with the velocities reversed, and pausing doesn't change its
results either. Tesseral harmonics pull as their potential's gradient and keep a probe's Jacobi
integral in their turning field, tides move a moon out or in at the rate theory gives, and the
Earth's pole precesses under the Sun's and the Moon's pulls on its bulge as theory says, the orbits'
and the spins' angular momenta adding up to the same. They also check the viewer's projections, its
camera (turning, panning, and zooming that keeps the point under the cursor in place, following a
planet without drifting and staying exact a hair's breadth from it, flying, looking around, rolling
and levelling, gliding to the selection, turning onto a tracked body from an eye that stays, and
drags smoothed alike at any frame rate), orbital elements (in 3D, and against the elements the
generator gives the Solar System, with inclinations to its planets' equators), orbits traced through
perspective and orthographic views and their dashes, which stay as many as the screen holds at any
zoom and know their depths, named bodies, labels and the order markers are drawn in (far to near),
the keys' timestep and a scenario's limit to it, the keys themselves (flight's do nothing else, and
every action has its key), the body finder's matching, and the renderer: its colours, tone curve,
grid, depth and size cues (their codes, and a body's light wherever it is), bodies at their real
size (when a body becomes a disc, its silhouette against points on its outline, where lines of sight
meet it, what it hides, and markers behind it), shadows (the share of a star in view behind a sphere
against counted lines of sight, the hosts, a ring measured from its particles), and the trails it
keeps in space when the camera moves, whether following or not, and its GPU passes (discs too: their
size, light, depths, what they hide, their trails and the shadows on them), the grid as drawn, and
the grid and lines behind and in front of discs, read back from the GPU (`renderer-gl`, skipped
without a display). The GPU algorithm's tests need a CUDA build (`-E gpu` skips them). If CMake
finds Python 3 with numpy and scipy, the `scenarios` tests also run the scenario generator's
`--verify` on a few scenarios.

## Run

```sh
./build/n-body                                # the scenario hub
./build/n-body scenarios/solar-system.json    # a scenario
./build/n-body scenarios/solar-system.json --realism relativity   # with general relativity
```

Without a config, the window opens on the **scenario hub**, which lists the scenarios in
`scenarios/`: those generated, and those the generator can make (it asks the generator, which
needs Python 3 with numpy and scipy). Search them by typing, pick one with the mouse or the arrow
keys, and run it with Enter, a double-click or Run; each shows its description, tips and what it
runs on. Press **Esc** during a run to bring the hub back over the running scenario, which keeps
running, and to close it again. Running another scenario writes the current one's
`universe_outfile` first, as on exit, then loads the new one in the same window. `--scenarios DIR`
lists another folder; started with a config, the hub lists that config's folder. When a generated
scenario starts, a card shows its description and tips for 10 seconds; any key or click dismisses
it.

Scenarios that more physics changes measurably (the two Solar Systems, `sgr-a-star` and
`saturn-rings`) show their **realism options** in a box above Run: general relativity, between all
pairs of bodies too (in the Solar Systems), the bodies' oblateness, and in the Solar Systems the
Earth's and Mars' precessing poles, Mars' tesseral harmonics and their tides, and a fourth-order
integrator, each with its cost (×0.87 runs at 0.87 times the speed without it, on the reference PC)
and its effect in that scenario, and how often the extra forces are evaluated (every step, or every
4 or 16 steps: faster, and in these scenarios as accurate), each with the speed it gives the options
chosen and its effect. Relativity between all pairs needs general relativity on, precessing poles
need oblateness. Click them, or press Ctrl and a row's number (the first nine rows), even while
typing a search; the speed line below shows what they make together. Run and Restart use them
instead of the config's options, without changing the file, and the hub keeps them for each scenario
until you quit (`--realism` below sets them for the command line's config).

The repository includes one scenario: the Solar System at J2000, with the planets and 26 of their
moons, dwarf planets, large asteroids and Halley's comet where JPL Horizons puts them, in 3D. To
look at a planet's moons, right-drag a box around the planet and press Z to frame it, which follows
it from then on; zoom in further with the mouse wheel. The trails show the paths through space, and
K the moons' loops around the planet.

- The simulation starts right away. Close the window (or press Ctrl+C in the terminal) to stop.
- With `Graphics.enabled` set to `false` in the config it runs without a window, logging its
  progress, until it reaches `iterations` or you press Ctrl+C (the hub runs every scenario in its
  window).
- On exit, the final state of every body is written to the config's `universe_outfile` (here
  `scenarios/output.csv`, replaced on every run), in the 3D format of
  [universe files](#universe-files). If the `Bodies` section has frames that turn with their bodies
  or poles that precessed, the section as it is then goes next to it, as `output.bodies.json`;
  otherwise one that an earlier run left there is removed.
- Paths in a config are relative to the config file, so you can start the simulator from any
  directory.
- `--realism relativity,oblateness` (or `none`; also `all_pairs_relativity`, `precessing_poles`,
  `tesseral`, `tides` and `fourth_order`) and `--extra-force-interval 16` run the config with these
  realism options (see Configuration) instead of its own, without changing the file. The config
  panel (F2) shows the options a run has.
- The stats panel (F3) says "Paused" while the simulation is, and the config panel (F2) says
  "Barnes-Hut GPU (direct)" for a GPU run that sums its few massive bodies' pulls directly, without
  a tree (see Good to know), as the hub does for such a scenario, with how many of its bodies have a
  mass, and "None" for no softening.
- `--verbosity INFO` (or `WARNING`, `ERROR`) prints less; the default is `DEBUG`.

## Controls

| Input               | Action                                                     |
| ------------------- | ---------------------------------------------------------- |
| Esc                 | Open or close the scenario hub                             |
| Enter               | Find a named body by its name and select it (below)        |
| Space               | Pause or resume                                            |
| Left / Right        | Decrease / increase the timestep by 10%, up to the scenario's largest |
| Ctrl + Left / Right | Shorter / longer trails                                    |
| Up / Down           | Bigger / smaller bodies                                    |
| Ctrl + Up / Down    | More / less stretch: faint bodies brighter / dimmer        |
| Mouse wheel         | Zoom: move the camera towards or away from the cursor      |
| Left-drag           | Turn the camera around the point it looks at               |
| Shift + left-drag, middle-drag | Pan: move that point with the cursor            |
| Right-click         | Select the body under the cursor, or clear the selection   |
| Right-drag          | Select the bodies in a box                                 |
| Tab                 | Free flight on or off (below)                              |
| C                   | Centre the view on the selection, gliding there            |
| Z                   | Frame the selection: glide to it and zoom to fit it        |
| Y                   | Follow the selection: the camera moves with it from now on (again: stop) |
| T                   | Track the selection: the camera looks at it from now on (again: stop) |
| K                   | Trails fixed in space, or moving with the followed bodies  |
| P                   | Perspective or orthographic projection                     |
| U                   | Look straight down the z axis                              |
| Backspace           | Reset the view to the config's                             |
| G                   | Show or hide the grid in the x-y plane                     |
| H                   | Show or hide the selection's highlight                     |
| J                   | Show or hide the selection's centre of mass                |
| O                   | Show or hide the selection's predicted orbit               |
| N                   | Show or hide the predicted orbits of all named bodies      |
| L                   | Show or hide the names of named bodies                     |
| M                   | Draw named bodies by mass, or all the same size            |
| V                   | Next colour mode: White, Groups, Speed, Doppler, Density   |
| [ / ]               | Darker / brighter, by half a stop (EV)                     |
| X                   | Lock the exposure, or let it adapt again                   |
| B                   | Bloom on or off                                            |
| I                   | Sunlit or Camera light (below)                             |
| 1 - 9               | Hide or show a group of the legend                         |
| Ctrl + 1 - 9        | Show only that group of the legend                         |
| 0                   | Show every group                                           |
| F1 / F2 / F3 / F4 / F5 / F6 | Show or hide the commands, config, stats, message, inspector and legend panels |

**Free flight** (`Tab`, again to leave) moves the camera itself, the point it looks at and the eye
together, as in a flight simulator. Its keys are its own: they do nothing else, in flight or out of
it (out of it they only say how to fly), and no other key takes Shift, so that every other key does
the same whether you fly or not, fast or not. While it is on, the commands panel lists them:

| Input (in flight)   | Action                                                     |
| ------------------- | ---------------------------------------------------------- |
| W / S               | Forward / back                                             |
| A / D               | Left / right                                               |
| Q / E               | Down / up, along the window                                |
| R / F               | Roll counter-clockwise / clockwise, about the line of sight; both: level |
| Shift (held)        | Five times as fast                                         |
| Left-drag           | Look around: turn the view around the eye                  |
| Mouse wheel         | Faster / slower, by a quarter a step (the view stays)      |

Each second it flies half the distance between the eye and the point it looks at, and the wheel
changes that distance without moving the eye: the view stays, the point moves nearer or farther
along the line of sight, and the config panel shows the speed instead of the distance. The speed's
limits are the distance's, from under a nanometre to 5e53 metres a second, the same in every
scenario and at any zoom. The nearest thing drawn is a thousandth of that distance from the eye,
2 milliseconds of flight away: slowing down lets you fly right up to a moon, and at a speed that
crosses the whole scene in a moment, what is that near isn't drawn. Leaving flight keeps the
distance, so the view turns and zooms around the point that far ahead. The flight eases in and out
over a fraction of a second. Looking
around turns the view the way turning it does, but around the eye, which stays put. Flying moves
along the camera's own axes, so it goes where the camera looks. Rolling turns the camera about
its line of sight, a radian a second: `R` tilts it to the left, so the picture turns clockwise.
Holding both levels it again, easing the roll back to none in about a second.
The roll stays when you leave flight, and drags then turn and pan along the tilted window; the
top view (`U`) and the reset (`Backspace`) level it again.

**Dragging is smoothed.** A drag that turns, pans or looks around is taken in over a few
hundredths of a second rather than at once, so that the small jumps of a hand on a mouse don't
show in the view, which comes to rest just after the button is released.

**Finding a body.** `Enter` opens a box over the view that lists the named bodies, heaviest
first, each with what it orbits (but those of groups hidden from the legend, which can't be
selected either). Typing narrows them down: the name itself first, then the names
that start with what you typed, those with a word that is it ("16" finds Kepler-16b), those with a
word that starts with it, and those that hold it anywhere. Up and Down move along them, and
`Enter` or a click selects the body, as right-clicking it would: `Z` then goes to it and follows
it, and `T` tracks it. So `Enter`, "earth", `Enter`, `Z`, then `Enter`, "moon", `Enter`, `T` rides
with the Earth and keeps the Moon in view. While the box is open, keys type into it; `Esc`
or a click beside it closes it.

**Going to the selection.** `C` glides the view onto the selection's centre of mass over half a
second, following it if it moves meanwhile, and on from then (below); `Z` also zooms so that the
selection's bounding sphere fills most of the window (a single body with a radius in the `Bodies`
section, like the Solar System's planets, fills it; one without keeps the distance). Any other
camera input stops the glide where it is.

**Following and tracking.** `Y` makes the camera follow what is selected at that moment: it moves
with those bodies' centre of mass from then on, keeping the view exactly where it is relative to
them at any zoom, whatever you select afterwards. `T` makes it track what is selected: the camera
turns about its eye to keep those bodies at the window's centre, gliding onto them over half a
second (looking straight down or up, as in the top view, it slides onto them instead, as following
does: a turn there would spin the picture about the pole). The two are independent, so the camera
can ride with one body and watch another: select the Earth and press `C`, which goes to it and
follows it, and zoom in; then right-click the Moon and press `T`, and the Moon stays in the middle
of the view as it goes round, seen from the Earth. The config panel shows what is followed and what
is tracked, by the heaviest body's name ("Jupiter +4" for Jupiter and four moons). `Y` or `T` again,
with the same bodies still selected or with nothing selected, stops; with other bodies selected it
moves on to those. While tracking, the point the camera turns around is the tracked bodies' centre:
turning swings the eye around them and the wheel moves it towards them or away (in flight the
distance, and with it the speed, stays yours, and looking around takes the view off them, which ends
the tracking). Going to the selection (`C`, `Z`) takes the camera to it for good: the camera follows
the selection from then on, as `Y` makes it (`Y` then stops it), and one that tracked other bodies
stops tracking them. Resetting the view (`Backspace`) ends both. The trails stay fixed in space
while the camera follows, unless `K` makes them move with the followed bodies (see Trails below).

## Colours, exposure and trails

The window works like a long-exposure photograph. Every body adds its light, spread over the
pixels around it, into a floating-point image that never saturates: a pixel holding 400 bodies is
400 times as bright as one holding a single body. A body's light is the same for every body, but
for its distance and size (below), which make near bodies and big bodies brighter. The image is
then compressed onto the screen with a curve that is linear for faint light and logarithmic for
bright light, over 6 stops below the white point at least (a scene of faint light, such as
planets lit by their star, keeps a camera's range), so a galaxy's dense core shows its structure
next to its faint tidal tails. Light covers the grid:
only light fainter than the grid's lines lets them show through. A body drawn at its real size
(below) hides the grid behind it altogether, its night side too.

- **Exposure** is automatic: the white point follows the brightest light on screen (the 99.9th
  percentile of the brightest light in each 8×8 block, trails aside, a body's whole light
  wherever it is on the pixels), smoothly over 0.4 s, down to the light of a single body a pixel,
  or with discs on screen as far down as a disc's surface goes (a planet filling the window from
  near its surface). In a scene lit by its stars it is the 98th percentile: the stars, and the
  brightest fiftieth of what they light, may overexpose, so that a few planets, which reflect a
  million times the light of the small bodies around them, don't leave belts, rings and disks
  black. But a planet shown at its real size is exposed for, as a camera would: from 10 pixels in
  radius its surface keeps its shading, and a belt behind it, a billionth as bright, goes dark
  (between 4 and 10 pixels the exposure moves over to it). Zooming alone doesn't move it, as it
  changes no body's light, however far the camera's distance goes from what is in view (in
  flight, it is whatever the speed is set to). `[` and `]` make the image darker or brighter by
  half a stop (EV), and
  `X` locks the current white point, so the brightness stops adapting, for example while two
  galaxies merge; zooming then changes only what you come nearer to or move away from.
- **Stretch** (`Ctrl`+`Up`/`Down`) lifts faint light, twice as much a step up to x256, while the
  brightest light stays white: single bodies in dense scenes and faint groups become visible,
  like the dark-matter halos of `galaxy-collision` at x16. It starts at x1 and goes down to x1/4.
- **Distance.** Light falls with the square of the distance from the eye, as from a real source:
  a body twice as near is four times as bright, so from inside a galaxy its near stars stand out
  of the disk behind them, and moving the camera changes only the light of what it comes nearer
  to or moves away from. A body nearer than its own radius is as bright as one there.
  Orthographic views have no eye, and no falloff.
- **Size cue.** A body with a radius in the `Bodies` section is (its radius / `render.
  reference_radius_m`)² as bright, so Jupiter outshines Io: the Solar System's 44 bodies have
  their radii and a reference of 100 km, which the curve's logarithm shows from the Sun down to
  Saturn's small moons (Phobos is 1/80 of a body at the reference radius). Bodies without a radius,
  such as a disk's particles, count as the reference size.
- **Real size.** A body with a radius whose disc on screen is wider than its point is drawn at
  its real size: an evenly lit, opaque disc in its colour, the sphere's exact outline (an ellipse
  off the view's centre), which hides what is behind it, lit or not: bodies, discs, trails, the
  lines of orbits and the grid, while what is in front of it shows over it (a moon's orbit passes
  in front of its planet on the near side and behind it on the far side). It carries the body's
  light, spread over its solid angle, so a body turns
  into a disc without a jump in its light, and every surface is as bright a pixel from any
  distance, as a real one is (Phobos as bright as Mars behind it): Saturn's disc is about as
  bright as its rings, and the near side of the rings crosses it while the far side passes behind.
  A disc that sets the white point keeps its colour rather than turning white. With the eye inside
  a body, nothing of it is drawn: no disc, and no marker or label at its centre either. A named
  body without a radius in the `Bodies` section gets one from its
  mass (Chen and Kipping's 2017 mass-radius relation for planets and stars), and one heavier than
  300 suns is a black hole: its horizon's radius, and no light, a black disc against what is
  behind it (Sgr A\*, the binary black hole's pair). The particles of a big population (a
  galaxy's stars, gas, rings, belts) stay points: each stands for many stars or a parcel of gas.
- **Sunlit** (the default; `I` switches to Camera and back). Stars, the named bodies of 0.08 to
  300 suns, light every other body: a planet, moon, asteroid or particle gives its albedo (from the
  `Bodies` section, 0.3 without one) × (the star's radius / its distance from the star)² × its
  phase of the light it would give glowing, summed over up to four stars. Discs are shaded pixel by
  pixel, with a day side, a night side and a terminator (the Earth gibbous, Phobos half lit and
  darker than Mars, Jupiter's limb darker); points and particles take their phase whole (a Lambert
  sphere's), so the far side of a ring or a disk is darker. Reflected light is a millionth to a
  billionth of a star's, so a lit scene is exposed for what its stars light: the stars themselves
  aren't metered, and they overexpose and glow, as the Sun does in a photograph of the planets.
  Camera lets every body glow by its size, as in a scenario without a star (the galaxies, Saturn's
  rings), where Sunlit changes nothing.
- **Shadows**, in Sunlit. A body with a radius hides its star from what is behind it: wholly in
  its umbra, and in its penumbra by the share of the star's disc that it covers, as in an eclipse.
  A planet's shadow falls across its rings and its moons, which go dark behind it, and a moon's
  on its planet (Io's black dot on Jupiter; the Moon's on the Earth, mostly penumbra). A body
  drawn as a point takes the shadow of its own planet alone (the body whose tides pull on it
  hardest); a body drawn as a disc takes those of up to four bodies, pixel by pixel. Rings cast
  shadows too: the particles of a styled group with a `radius_m` (`render.groups`: the
  cross-section each stands for) that go round one planet are measured as a ring, its plane and
  how much of each of 256 annuli they cover. The ring dims its planet's disc where it comes
  between the disc and the star (its shadow) or the eye, and its particles shadow and hide each
  other as a slab's do, so that a dense ring lit or seen at a low angle isn't several times too
  bright, and goes dark when the star is in its plane. Nothing is ray traced: there are no
  atmospheres and no light from one body on another, and a ring's shadow doesn't fall on moons.
- **Colour modes** (`V` cycles them):
  - *White*: every body alike.
  - *Groups*: each group of bodies in its own colour, from the config (see `render.groups`
    below) or an automatic palette.
  - *Speed*: pale for slow bodies, orange-red for fast ones.
  - *Doppler*: the velocity along the line of sight, as the camera would measure it: red for
    bodies moving away from the camera (receding), blue for bodies coming closer (approaching),
    grey across. A rotating disk seen at an angle turns red on one side and blue on the other, and
    stays grey seen face-on.
  - *Density*: the brightness through the inferno colormap, from dark purple to yellow-white.

  Velocities are relative to the followed bodies (`Y`), or to the whole system's centre of
  mass, and the colours span the speeds of the bodies on screen.
- **Selected bodies** are shown in red at full brightness in every mode, so that they stand out
  even among thousands of others; a selected disc keeps its colour inside a red rim.
- **The legend** (`F6`, bottom left) lists the populations, the groups of bodies that aren't
  named, largest first: their colour, size and key. `1`-`9` hide or show one, `Ctrl`+`1`-`9`
  shows only that one, and `0` shows them all. Hidden bodies can't be hovered or selected. In
  `galaxy-collision`, `3` and `4` hide the faint violet haze of the dark-matter halos.
- **Trails** are a phosphor: each pixel keeps the brightest light it saw lately, and every trail
  fades evenly from its body to nothing in `trails_fade_time_s`, however bright it is. A trail is as
  wide as its body and continuous at any speed (a disc's as wide as the disc), and where a body's
  trail runs over another body's, the newer one is on top. Selected bodies' trails keep the
  selection colour until they fade. A disc hides the trails passing behind it. Trails freeze while
  the simulation is paused, but start anew when what they show changes (selecting, the body size,
  the colours, a group shown or hidden, the light), so that the change shows at once. When the
  camera moves (turning, panning, zooming, flying, following, tracking, `P`, `U`, `Backspace`, `C`,
  resizing), the trails of the named bodies and of a selection of up to 1,024 bodies, or of every
  body of a universe of up to 2,048, stay, drawn from where the bodies were in space, while every
  other body's trail starts anew. Trails are fixed in space (`trails_frame` `"World"`): following a
  body, its trail shows its path through space behind it. `K` makes them move with the followed
  bodies instead (`"Followed"`): they then show motion relative to them, such as a moon's loops
  around its planet, and following keeps every body's trail, so the rings of a followed planet stay
  smooth. Following or tracking a body that barely moves on screen keeps them in space too: under a
  pixel in the time they fade in, as Saturn among its own rings, the two are the same picture.
  Switching while following starts every trail anew.
- **Bloom** (`B`) adds a soft glow around light the white point overexposes, as a camera does,
  such as galaxy cores, dense clusters and the stars of a lit scene, from at most 16 times the
  white point a place; a surface at the white point keeps its shading, and a body glows the same
  wherever it is on the pixels, so that moving bright bodies don't flicker.
- **The grid** (`G`) is the x-y plane, the scenario's reference plane, wherever it is in view:
  from above or below, turning, flying far from the origin or zoomed in on a planet high above
  it. Its lines are at the multiples of
  powers of 4 metres, and they show by how far apart they are on screen: as you come nearer, finer
  lines fade in and coarser ones spread out, so the grid never jumps, and nearer parts of the plane
  show finer lines than farther ones. Lines at full brightness are drawn a little wider (1.5 px).
  The grid fades out where the plane is seen edge-on: towards the horizon, and everywhere as the
  eye comes down into it. While it shows, the config panel's Grid row gives the spacing of its
  full lines where the camera looks at the plane (under the eye if it looks away from it).

## Named bodies and the inspector

A body is *named* unless its id numbers it in a population. Ids are grouped by what comes before
a trailing number (and a `-` or `_` before it): `ring-12` is in group `ring`, `S2` in group `S`,
and `Io` or `Kepler-16b` in a group of its own. Then:

- A group of more than 64 bodies is a population, like the 250,000 `ring-N` particles of
  Saturn's rings.
- A group of more than 8 bodies numbered in sequence (every one numbered, by consecutive numbers)
  is a population too, the way the generator numbers particles: Maxwell's 36 moonlets
  `moonlet-0` to `moonlet-35`.
- Other bodies are named: a few numbered in sequence, like three suns `star-0` to `star-2` or
  the black holes `BH-1` and `BH-2`, and catalogue numbers with gaps, like the 37 S-stars `S1`,
  `S2`, `S4` ... `S175`.

The 1024 heaviest named bodies are kept.

- Named bodies are drawn above the trails as markers 2 to 12 px wider than the other bodies, by
  mass, in their colour at full brightness (selected ones in red), nearer ones over farther ones:
  a moon passing in front of its planet covers it, one behind it is hidden. A body drawn at its
  real size keeps its marker until its disc is as wide, and a body behind a disc has neither
  marker nor label. They are labelled with their ids, right of their
  markers (or discs). Heaviest first: a label that would overlap one shown is hidden, and the one
  shown gets a `+`, like `Earth +` for the Earth and the Moon from afar.
- Hovering over any body shows its id, mass and what it orbits (of several bodies under the
  cursor, the heaviest, but none behind a disc there); hovering anywhere on a disc shows its body.
  Right-clicking a body selects it, and right-clicking empty space clears the selection.
- The inspector panel shows a single selected body's position, velocity and orbital elements around
  its attractor, and for several bodies their count, total mass, centre of mass and its velocity.
  Positions and velocities are 3D (x, y, z). The elements include the orbit's orientation against
  the x-y plane, the scenario's reference plane (the ecliptic for the Solar System): its
  inclination, the longitude of its ascending node and the argument of periapsis, measured from that
  node, which orbits in the x-y plane don't have ("-"). If the attractor's primary has a `pole` in
  the `Bodies` section, the inclination to its equator follows ("Inclination 97.72° (equator 0.00°)"
  for Ariel around Uranus), and the direction, prograde or retrograde, is against its spin: Uranus'
  moons and Charon are prograde, Triton retrograde. Without one it is against the attractor's own
  orbit, so Triton is retrograde around Neptune, and for orbits around a body that orbits nothing
  against the x-y plane, so Halley's comet, inclined 162°, is retrograde too. The attractor is the
  body's primary: of the named bodies at least as heavy, the one with the largest m/d³ (the Earth
  for the Moon, although the Sun pulls the Moon harder, and for each of two equal stars the other),
  or what that one orbits if the body is outside its sphere of influence, so Kepler-16b doesn't fall
  to its lighter sun as it passes it. It is merged with the named bodies that orbit that primary
  inside the body's distance: Nix orbits Pluto and Charon together, and Kepler-16b both of its suns.
  The body's satellites, the lighter named bodies inside its sphere of influence, orbit along with
  it: Pluto's elements are those of the barycentre of Pluto, Charon, Nix and Hydra, as the generator
  builds the system, since Charon makes Pluto itself wobble.
- The predicted orbit is the conic of those elements, with its periapsis and apoapsis, drawn in 3D
  as the view shows it: from above, an inclined orbit is foreshortened, and it passes behind the
  bodies drawn at their real size and in front of them, as it does in space. Bodies selected
  together have none, since they may be far apart. `N` shows every named body's orbit in light gray
  (off at startup). Dashes keep their places along an orbit, counted from its periapsis, so a
  followed body moves past them, as it does past the grid. Where an orbit is seen squeezed on
  screen, far beyond the point the camera looks at or foreshortened, every second, fourth or further
  dash is drawn, longer, so that orbits cost no more to draw at any zoom.
- While the simulation runs, velocities lag positions by half a step, so the elements carry a tiny
  error. They are exact while it's paused.

## Scenarios

Generate the other scenarios from the scenario hub (select one that isn't generated, then
Generate or Enter: its output shows as it runs) or with
[scripts/scenario-generator.py](scripts/scenario-generator.py):

```sh
pip install numpy scipy
python3 scripts/scenario-generator.py --list                   # list them
python3 scripts/scenario-generator.py                          # all of them (~5 min, 670 MB)
python3 scripts/scenario-generator.py saturn-rings 'galaxy-*'  # or just some
./build/n-body scenarios/saturn-rings.json
```

With [uv](https://docs.astral.sh/uv/) installed, `uv run scripts/scenario-generator.py` installs
numpy and scipy by itself.

Each scenario is a pair of files in `scenarios/`: `<name>.csv` holds the bodies and `<name>.json`
is the config that runs them. The `Scenario` block in the config describes the scenario, gives
tips, and states `timestep_max_s`: the largest timestep at which its tightest orbits still hold.
You can speed a scenario up with the Right arrow until you reach it: the timestep stops there, and
the config panel shows it in red. A config without the block has no such limit, and one whose own
`timestep` is larger keeps it. The config also gives the
scenario its look (`Graphics.render`): galaxies have blue-white disks, golden bulges and a faint
violet dark-matter halo, and the cosmic web starts in Density mode. The tips name the keys worth
pressing.

| Scenario                  | Bodies | What you see                                                         |
| ------------------------- | -----: | -------------------------------------------------------------------- |
| `three-body-figure-eight` |      3 | Three suns chasing each other on a figure-eight                      |
| `three-body-butterfly`, `-moth`, `-yin-yang`, `-dragonfly`, `-bumblebee` | 3 | Unstable periodic three-body orbits: they repeat for a few periods, then fall into chaos |
| `maxwell-ring-stable`     |     37 | 36 moonlets sharing one circular orbit, light enough to stay stable  |
| `maxwell-ring-unstable`   |     37 | The same ring with heavier moonlets, which breaks up into clumps     |
| `trappist-1`              |      8 | Seven Earth-sized planets in a resonant chain around a red dwarf     |
| `solar-system`            |     44 | The Sun, planets, 26 major moons, dwarf planets and Halley's comet, where JPL puts them |
| `solar-system-1976`       |     44 | The same in 1976, run to 2026 with general relativity, oblate planets, Mars' tesseral field, tides and precessing poles: how close does it land? |
| `sgr-a-star`              |     38 | The S-stars on their measured orbits around the Milky Way's central black hole, seen from Earth |
| `kepler-16`               |   1.5k | A planet and a debris ring around a pair of suns (a real "Tatooine") |
| `saturn-rings`            |   250k | Saturn's rings with their gaps, shepherd moons and major moons       |
| `binary-black-hole`       |   100k | Two supermassive black holes clearing a cavity in a disk             |
| `solar-system-belts`      |    50k | The planets with the asteroid belt, Hildas, Trojans and Kuiper belt  |
| `solar-system-full`       |     1M | The Solar System with its moons, the rings of the four giant planets and the belts: one to fly through |
| `stellar-flyby`           |    90k | A passing star on a tilted orbit tears through two debris disks      |
| `protoplanetary-disk`     |   200k | A massive young disk around a star grows spiral arms                 |
| `galaxy-spiral`           |   300k | A disk galaxy that grows its own spiral arms                         |
| `galaxy-barred`           |   300k | A heavy disk that forms a central bar and two arms                   |
| `galaxy-whirlpool`        |   400k | A companion galaxy flies by and raises two grand-design arms (M51)   |
| `galaxy-collision`        |     1M | Two spiral galaxies merge and throw out long tidal tails (Antennae)  |
| `tidal-stream`            |   300k | A dwarf galaxy torn into long streams by a massive host              |
| `tidal-disruption`        |    50k | A star shredded by a black hole: half its debris escapes             |
| `cosmic-web`              |     2M | A toy universe expands, grows a web of filaments, then falls back    |

Generator options: `--scale 0.1` makes 10 times fewer particles for quick tests, `--seed N` gives
a different random realization, and `--verify` runs the simulator on each scenario at its
`timestep_max_s` and checks that its orbits hold and keep their inclinations, that its disks keep
their thickness, that its energy and angular momentum are conserved, that its galaxies stay in
equilibrium (their virial ratio, their halos' and bulges' mass radii, their disks' thickness and
rotation), and what the scenario shows: the three-body orbits come back, the black holes clear a
cavity, the protoplanetary disk and the spiral galaxy grow spiral arms, the barred galaxy its bar,
the Whirlpool two grand-design arms, the colliding galaxies tidal tails that leave their orbital
plane and the dwarf galaxy streams round its host, the star is shredded with half its debris bound
to the black hole, and the toy universe grows a web while it expands to 3x its size as a closed
Friedmann universe does, then falls back. `--realism relativity,oblateness` turns the realism
options on in the configs it writes (`none` off; by default only `solar-system-1976` has them;
the hub and the simulator's own `--realism` turn them on for a run instead), and `--verify` then
checks what they do too: S2's orbit turns by general relativity's 12 arcminutes an orbit, Mimas'
node regresses as Saturn's zonal harmonics make it, moons keep their inclinations to their Laplace
planes, the orbits and the spins whose poles precess keep their total angular momentum, and
`solar-system-1976` lands within kilometres of JPL Horizons' planets after 50 years (about 7
minutes) and its moons after one, Mars' within a few hundred km with its tesseral harmonics, and
its poles within arcseconds of the IAU's.

Scenarios with more than 600 bodies use the GPU algorithm. On a build without CUDA, set their
`algorithm` to `"Barnes-Hut"` and `threads` to the number of threads your CPU runs.

## Configuration

A config is a JSON file with four sections. Every key below is required, except that the
softening takes one of two keys and the `Bodies` section's entries are optional; keys the simulator
doesn't know are ignored.

**`IO`**

| Key                | Meaning                                    |
| ------------------ | ------------------------------------------ |
| `universe_infile`  | CSV with the bodies to start from          |
| `universe_outfile` | CSV that the final state is written to on exit |
| `echo_config`      | Print the config at startup                |
| `echo_bodies`      | Print every body at startup                |

**`Simulation`**

| Key                | Meaning                                                                       |
| ------------------ | ----------------------------------------------------------------------------- |
| `algorithm`        | `"All Pairs"`, `"Barnes-Hut"` (CPU) or `"Barnes-Hut GPU"`, in any letter case |
| `timestep`         | Simulated seconds per step at startup                                         |
| `iterations`       | Stop and exit after this many steps                                           |
| `theta`            | Barnes-Hut opening angle, a cell's side over its distance: smaller is more accurate and slower. The GPU doesn't take it while at most 256 bodies have a mass: it then sums their pulls directly |
| `softening_length_m` | Plummer softening length in metres (0 for none)                             |
| `softening_factor` | Or: the softening length as a fraction of the mean distance between bodies, from 0 (none) to 0.2 |
| `threads`          | Threads for the CPU Barnes-Hut (1 to 256), at most one per 400 bodies          |
| `realism`          | What the simulation models beyond Newton's point masses and leapfrog, all off for the plain simulation (which then costs nothing extra): `relativity` (the relativistic bodies' fields), `all_pairs_relativity` (with `relativity`: every body's field on every other, the Einstein-Infeld-Hoffmann equations, instead of the relativistic bodies' alone; `"All Pairs"` only), `oblateness` (the oblate bodies' zonal harmonics), `precessing_poles` (with `oblateness`: the spins of the bodies with a moment of inertia take the torques of their harmonics and tides, so their poles precess), `tesseral` (the tesseral harmonics of the bodies that have them, in frames that turn with them), `tides` (the tides that every body raises on the bodies with a Love number; these three on the CPU algorithms only), `fourth_order` (a fourth-order integrator: three leapfrog steps a step, three times the cost, far more accurate per step), and `extra_force_interval`, how many steps apart the extra forces are evaluated (1 to 1000, 1 for every step and, with `fourth_order`, each of its three), each time kicking by as many steps' worth. A larger interval is faster and less accurate: the error grows as (interval × timestep / period)² for the tightest orbit these forces act on, and near half that period it is unstable |

**`Graphics`**

| Key                     | Meaning                                                    |
| ----------------------- | ---------------------------------------------------------- |
| `resolution`            | Window size in pixels, e.g. `[1600, 900]`                  |
| `fps`                   | Frame-rate limit                                           |
| `vsync`                 | Vertical sync                                              |
| `camera`                | The view at startup, which `Backspace` returns to: `projection` (`"Perspective"` or `"Orthographic"`, in any letter case), `target_m` (the point it looks at, `[x, y, z]`), `distance_m` (from that point), `yaw_deg` (the camera's azimuth around it, from +x towards +y, -360 to 360), `pitch_deg` (its elevation above it, -90 to 90: 90 looks straight down, with x to the right and y up if `yaw_deg` is -90) and `fov_deg` (the vertical field of view, 1 to 120). Orthographic shows everything at the scale perspective has at the target. |
| `show_grid`             | Show the grid at startup                                   |
| `show_commands_panel`, `show_config_panel`, `show_stats_panel`, `show_action_log_panel`, `show_inspector_panel`, `show_legend_panel` | Panels shown at startup |
| `panel_update_hz`       | How often the panels refresh                               |
| `selection`             | `show`, `show_center_of_mass` and `show_orbit`: the selection settings at startup (a `follow` that older configs have is ignored: nothing is selected at startup, and the camera follows what is selected when `Y` is pressed or `C` or `Z` goes to it) |
| `named_bodies`          | `show_labels` and `scale_by_mass`: how named bodies are drawn at startup |
| `trails_fade_time_s`    | Seconds a trail takes to fade (0 for no trails)            |
| `trails_frame`          | `"World"`: trails fixed in space; `"Followed"`: moving with the bodies the camera follows (in any letter case; `K` switches) |
| `render`                | How bodies are drawn at startup: `color_mode` (`"White"`, `"Groups"`, `"Speed"`, `"Doppler"` or `"Density"`, in any letter case), `exposure_ev` (-10 to 10), `bloom`, `reference_radius_m` (above 0: the radius at which a body with a radius keeps its light, see Colours above), and `groups`, which styles bodies by exact id or id group (an exact id first): `{"Sun": {"color": "#ffd27f", "brightness": 1.0}}`, `color` in sRGB and `brightness` from 0 to 16 (0 hides them), `{}` for none. A style may also give its bodies a `radius_m` (above 0) and an `albedo` (0 to 2), for those the `Bodies` section gives none: each is then as bright as a body of that radius (and, in Sunlit, of that albedo), as a ring particle that stands for its share of the area its ring covers; such particles round a planet also cast their ring's shadow (Shadows, above). Populations not styled take an automatic palette, other bodies white. |
| `enabled`               | Open a window. `false` runs headless until `iterations` or Ctrl+C |

**`Bodies`**

The bodies' physical data, by exact body id (`{}` for none): a body without an entry is a Newtonian
point mass, and every key of an entry is optional. `Simulation.realism` decides which of it acts.
Ids that match no body are warned about. For example `{"Sun": {"relativistic": true}, "Jupiter":
{"radius_m": 71492000, "zonal": [0.0146965, 0, -0.0005866], "pole": [-0.0435, -0.0099, 0.999]}}`.

| Key            | Meaning                                                                    |
| -------------- | -------------------------------------------------------------------------- |
| `radius_m`     | Equatorial radius in metres, the reference radius of the harmonics and the tides; it also makes the body brighter or dimmer (`render.reference_radius_m`) and draws it at its real size near enough |
| `relativistic` | `true`: the body's field of general relativity, to first post-Newtonian order, acts on every lighter body (with `realism.relativity`) |
| `zonal`        | The body is oblate: its zonal harmonics `[J2, J3, ...]` up to J8, each below 1 in magnitude, act on every other body (with `realism.oblateness`). Needs `radius_m` and `pole` |
| `tesseral`     | Its tesseral harmonics, unnormalized `[C, S]` pairs of the orders 1 to n of each degree n from 2 up to 8 (`[[[C21, S21], [C22, S22]], [[C31, S31], ...], ...]`), each below 1 in magnitude, act on every other body in the body's frame, which turns with it (with `realism.tesseral`). Needs `radius_m`, `pole`, `prime_meridian` and `spin_rate_rad_s`. A body that keeps one face to its primary would need its librations, which a uniformly turning frame lacks |
| `pole`         | The body's spin axis (by the right-hand rule) in the universe's frame, `[x, y, z]` of any length but 0: the harmonics turn about it, and the inspector measures its satellites' inclinations from its equator |
| `prime_meridian` | The body frame's x axis (longitude 0) at the start, `[x, y, z]`, away from the pole: what of it lies along the pole is dropped. Needs `pole` |
| `spin_rate_rad_s` | How fast the body turns about its pole (rad/s, at least 0), which turns its frame and its tides. Needs `pole` |
| `moment_of_inertia` | Its polar moment of inertia over M R² (above 0, at most 1): its spin's angular momentum, which takes the torques of its harmonics and tides with `realism.precessing_poles`. Needs `radius_m` and a `spin_rate_rad_s` above 0 |
| `love_number`  | Its Love number k2 (0 to 1.5): every other body raises a tide on it that pulls that body (with `realism.tides`). Needs `radius_m` |
| `time_lag_s`   | How long its tides lag behind the bodies that raise them (seconds, at least 0; the constant time lag model): they pull those bodies along or back, and with precessing poles slow or speed its spin. Needs `love_number` |
| `albedo`       | Its geometric albedo (0 to 2): how bright the stars light it in Sunlit (graphics only; 0.3 without one) |

## Universe files

A universe is a CSV file with a header line, then one body per line:
`id,mass,x,y,z,vel_x,vel_y,vel_z`, in SI units (kg, m, m/s). Files in the 2D format,
`id,mass,x,y,vel_x,vel_y`, load too, with every body in the plane z = 0: the header's column count
tells them apart, and every line must have as many columns. Columns are read by position, so the
header names don't matter, and `id` is any label. Ids must be unique and values finite. Masses can
be zero: massless bodies feel gravity but don't pull anything. The final state is always written
in the 3D format. Positions are in a z-up frame whose x-y plane is the scenario's reference plane
(the ecliptic for the Solar System, Saturn's equator for its rings, a disk's or a binary's orbital
plane, the Whirlpool's disk, the orbit of the colliding galaxies, of the dwarf galaxy or of the
shredded star, the sky for the S-stars): the generated scenarios start with a view that suits
them, the flat ones straight down from +z, the others from 25 to 60 degrees above their planes
and the S-stars from Earth.

## Good to know

- **Physics.** Bodies are point masses pulling each other by Newton's law, moved by a
  kick-drift-kick leapfrog. The `Bodies` section can make a body relativistic, which adds the first
  post-Newtonian term of general relativity to its pull on every lighter body (Mercury's perihelion
  advances by 43 arcseconds a century from it), or oblate, which adds its zonal harmonics about its
  pole. These act where the realism options `relativity` and `oblateness` are on, which only
  `solar-system-1976` does of the generated configs, and which the hub or `--realism` turns on for a
  run: the Solar System has the Sun's relativity and the harmonics of the Sun and the planets,
  `saturn-rings` Saturn's and `sgr-a-star` the black hole's relativity, for the options to turn on
  (see Accuracy below). The other bodies pull it back, so momentum is conserved. Each such body
  costs a pass over all the bodies whenever these forces are evaluated, on every algorithm: every
  step, the Solar System with the Sun and six oblate planets runs at about half its speed, and on
  the GPU, which computes these forces in double precision too, Saturn's harmonics slow its rings to
  0.36x (the pass over a quarter of a million ring particles takes longer than the rest of the step,
  which sums the moons' pulls directly) and a relativistic body among a million in a tree to 0.94x.
  Evaluated every 16 steps (`extra_force_interval`), these run at 0.92x, 0.90x and 0.99x of their
  speed, and the Solar System's planets land as close to JPL's after 50 years. Two more realism
  options change the algorithms: `all_pairs_relativity` (with `relativity`, on All Pairs) makes
  every body relativistic, by the Einstein-Infeld-Hoffmann equations, about three Newtonian steps'
  work at 44 bodies, and `fourth_order` makes each step three leapfrog steps (Yoshida's fourth-order
  integrator), three times the cost, which pays for itself where the fastest orbits limit the
  timestep: at three times the step it is as fast and far more accurate. Three more model what a
  real body does with its spin, on the CPU algorithms (the Solar System offers them for the Earth
  and Mars): `tesseral` adds the harmonics of a lumpy body's field that turn with it (Mars' to the
  6th degree, about half the speed: Phobos' and Deimos' orbits need them), `tides` the tides that
  other bodies raise on a body, which lag behind them and so pull them along or back (the Moon moves
  out by 3.8 cm a year, Phobos falls by 1.9 cm a year), and `precessing_poles` (with `oblateness`)
  lets the spins take the torques of the harmonics and tides, so that the Earth's pole precesses by
  50 arcseconds a year, while the orbits' and the spins' angular momentum add up to the same.
- **Massless particles are cheap.** A body without a mass feels gravity and pulls nothing, so
  rings, belts and debris disks cost little: the trees skip the cells that hold only such
  particles. With at most 256 bodies with a mass among them, however many particles, the GPU
  needs no tree at all: every particle sums the pulls of those bodies directly (in single
  precision, relative to each separation), and those bodies sum each other's in double precision,
  so they move as All Pairs moves them. That is 6 to 8 times as fast as the tree was: the Solar
  System among a million particles makes 5,400 steps a second instead of 800 (3,500 while
  drawing 100 frames a second, instead of 560), Saturn's rings 19,300 instead of 3,000.
- **One timestep for everything.** Every body moves with the same fixed timestep, so the fastest
  orbit limits how large it can be (a few hundred steps per orbit). That's why each scenario stays
  at one scale: a planet with moons inside a galaxy would need billions of steps per galactic
  orbit.
- **Softening** is the Plummer length `softening_length_m`, or `softening_factor` × the mean
  distance between bodies, computed once at startup. It keeps close encounters in particle systems
  such as galaxies and disks from blowing up, but it also weakens any orbit closer than a few
  softening lengths, so planetary systems use none.
- **Playback speed** is steps per second × timestep, so it depends on your hardware. The generated
  timesteps are tuned for a Ryzen 9 9950X3D and an RTX 5070 Ti. On a slower machine a scenario
  plays slower, and you can use the Right arrow to speed it up, up to its `timestep_max_s`.

## Accuracy

`solar-system-1976` measures it. It starts from JPL Horizons' states of 1976-10-23 (the same 44
bodies as `solar-system`, each planet system on its barycentre, the poles as the IAU's rotation
models have them then) and runs 50 years in 12-second steps with the realism options on, to
2026-10-23. The Sun's general relativity is on, and so are the zonal harmonics: the Sun's J2
(DE440), the Earth's and Mars' J2-J4 (DE440, MRO120F), Jupiter's and Saturn's to J6 (Juno,
Cassini) and Uranus' and Neptune's J2 and J4; Mars' tesseral harmonics to the 6th degree
(MRO120F); the Earth's and Mars' tides (DE430's Earth, and Mars' lag that Phobos' measured fall
gives) and their precessing poles. Then it is compared with where JPL's ephemeris (DE441 and the
satellite ephemerides) puts the bodies. The scenario generator's `--verify` checks these numbers
against limits a few times larger:

| After 50 years (km from JPL) | Newtonian | Relativity and oblateness | The scenario's options | All seven options |
| ---------------------------- | --------: | ------------------------: | ---------------------: | ----------------: |
| Mercury (from the Sun)       |    12,925 |                       0.7 |                    0.8 |              0.05 |
| Venus                        |     4,404 |                       1.8 |                    1.8 |               0.4 |
| Earth                        |     2,873 |                       1.6 |                    1.5 |               1.8 |
| Mars                         |     1,267 |                        15 |                     15 |                14 |
| Jupiter                      |       101 |                       6.0 |                    6.0 |               5.8 |
| Saturn                       |       223 |                       2.1 |                    2.1 |               2.7 |
| Uranus                       |        30 |                        70 |                     70 |                69 |
| Neptune                      |       161 |                       216 |                    216 |               216 |
| Pluto                        |       188 |                       186 |                    188 |               185 |
| Moon (from the Earth)        |     1,089 |                       207 |                    203 |                41 |
| Deimos (from Mars)           |         - |                    36,700 |                    218 |                64 |

After one year the Moon is 4.0 km from JPL's, the Galilean moons 8.6-188 km, Titan 8.1, Mimas
300, Miranda 43, Triton 10 and Charon 22; with Mars' tesseral harmonics Phobos 223 km (5,750
without them) and Deimos 4 (840). Without the planets' oblateness their nodes and periapses don't
turn: Io is then 586,000 km off and Mimas 35,000. The Earth's pole precesses by 1,002.5 arcseconds
in the 50 years (the IAU's precession model: 1,002.6) and ends 15 arcseconds from the IAU's mean
pole of 2026, by the nutation that the model leaves out; Mars' ends within 0.1. The tides move
Phobos 1.8 degrees further round its orbit in 50 years, and the Moon by 6 km.

The last column adds the two other realism options, which the hub offers for this scenario:

- **Relativity between all pairs** gives every body's relativistic field and the Sun's on the
  planets' motion around each other (the Einstein-Infeld-Hoffmann equations, which JPL
  integrates): the Moon ends 41 km from JPL's instead of 203, and is 0.8 km off after a year
  instead of 4.0; Venus 0.4 km instead of 1.8. It costs about three Newtonian steps' work a
  step (×0.25 with relativity). Ganymede and Callisto come within 0.1 and 2.5 km after a year (8.6
  and 9.3 without), while Io, Europa, Titan and Iapetus move 2-20 km away: JPL's satellite
  ephemerides fit models of their own.
- **The fourth-order integrator** removes the timestep's error, which at 12-second leapfrog steps
  is Phobos' 174 km after a year, Mimas' 126 and Io's 42 (the leapfrog at 6 s still makes 43, 32
  and 11): Phobos is then 50 km from JPL instead of 223, Mimas 174 instead of 300, Io 146 instead
  of 188 and Enceladus 45 instead of 99. After 50 years Mercury converges to about 1.6 km from JPL
  without the relativity between all pairs, 0.05 km with it: the leapfrog's own 2 km at 12 s had
  partly hidden the rest. At three times the timestep it runs as fast and is still far more
  accurate: in `solar-system` at its 92 s speed limit, the leapfrog leaves Phobos 9,100 km off
  after a year, the fourth order 12 km, and the leapfrog at a third of the step, as fast, 1,056 km.

What is left:

- **Phobos** ends 50 years on 3,000 km (18 degrees) from JPL's, losing about 0.2 degrees a year
  even with the fourth-order integrator: Phobos' own elongated figure, which Mars' pull turns, and
  its librations, which JPL models and a uniformly turning frame can't (the Moon's figure is left
  out for the same reason).
- **Higher harmonics.** The zonal harmonics stop at J6, the tesseral ones at Mars' 6th degree.
- **Asteroids.** JPL integrates hundreds of asteroids that the scenario leaves out, which pull on
  Mars most of the planets: a candidate, not tested, for its remaining 14 km.
- **Arithmetic noise.** Pluto's error is mostly this: its moons' phases move it round its
  system's barycentre. Titania's 1,940 km after a year is also the research reference
  integrator's.

The extra forces cost: the Solar System runs at 0.43x its Newtonian speed with relativity and
oblateness, 0.87x with relativity alone and 0.25x with the scenario's five options (bench, All
Pairs); with all seven, 0.05x (the 50 years take 32 minutes, the scenario's options 7).

## License

MIT, see [LICENSE](LICENSE). The Ubuntu fonts in `assets/fonts/` are under the Ubuntu Font
Licence, see [assets/fonts/LICENCE.txt](assets/fonts/LICENCE.txt).
