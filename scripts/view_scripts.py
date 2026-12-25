"""The scripts that compare-builds.py drives the app with, in n-body-drive's commands (its --help
has them), and how they look at each scenario. Whoever adds a key, a panel or a move of the camera
adds it to one of them.

They stay out of the scenario hub, whose pictures depend on more than the build: it reads its lists
in the background, and shows the folder that the build's source is in."""

import functools
import json
import math
from typing import NamedTuple

WIDTH, HEIGHT = 1280, 720
CX, CY = WIDTH // 2, HEIGHT // 2


class View(NamedTuple):
    """How the scripts look at a scenario: the simulation's steps before a frame, two bodies to go
    to, distances from the first one's centre, one inside it and one near it [m], and whether it has
    named bodies, which the finder finds."""
    steps: int
    first: str | None = None
    second: str | None = None
    inside_m: float = 0.0
    near_m: float = 0.0
    named: bool = True


VIEWS = {
    "solar-system": View(3000, "Earth", "Moon", 3e6, 2e7),
    "kepler-16": View(80, "Kepler-16b", "Kepler-16B", 3e7, 2e8),
    "saturn-rings": View(4, "Saturn", "Titan", 3e7, 2e8),
    "tidal-disruption": View(6, "black-hole", "star-0", 1e9, 2e10),
    "three-body-figure-eight": View(4000, "star-1", "star-2", 3e8, 3e9),
    "trappist-1": View(3000, "TRAPPIST-1e", "TRAPPIST-1g", 3e6, 2e7),
    "sgr-a-star": View(2000, "S2", "S55", 3e8, 3e10),
    "maxwell-ring-stable": View(200, "Saturn", "moonlet-3", 3e7, 2e8),
    "solar-system-belts": View(20, "Jupiter", "Mars", 3e7, 2e8),
    "solar-system-full": View(3, "Saturn", "Titan", 3e7, 2e8),
    "binary-black-hole": View(10, "BH-1", "gas-5", 1e10, 1e12),
    "stellar-flyby": View(8, "Star-A", "A-planet-1", 3e8, 3e9),
    "protoplanetary-disk": View(3, "Star", "disk-7", 3e8, 3e9),
    "galaxy-spiral": View(2, named=False),
    "galaxy-collision": View(1, "G1-b0", "G2-d5", named=False),
    "tidal-stream": View(2, named=False)}


class Script:
    """A script as it is written. The stats panel is hidden: its speeds are the machine's."""

    def __init__(self, steps):
        self.lines = ["key F3", f"steps {steps}"]
        self.states = 0

    def __call__(self, *commands):
        self.lines += commands

    def frames(self, count):
        self(f"frames {count}")

    def state(self):
        self.states += 1
        self(f"state {self.states}")

    def keys(self, *chords, frames=2, state=True):
        """Each pressed, and drawn for that many frames."""
        for chord in chords:
            self(f"key {chord}")
            self.frames(frames)
        if state:
            self.state()

    def hold(self, *held, frames, rest):
        """Keys held together for that many frames, and as many more to rest."""
        self(*(f"down {key}" for key in held), f"frames {frames}", *(f"up {key}" for key in held),
                f"frames {rest}")
        self.state()

    def drag(self, button, dx, dy, steps=5, at=(CX, CY), rest=10):
        self(f"press {button} {at[0]} {at[1]}")
        for k in range(1, steps + 1):
            self(f"move {at[0] + dx * k // steps} {at[1] + dy * k // steps}", "frames 1")
        self(f"release {button} {at[0] + dx} {at[1] + dy}")
        self.frames(rest)
        self.state()

    def wheel(self, steps, x=CX, y=CY, frames=3):
        self(f"wheel {steps} {x} {y}", f"frames {frames}")

    def click(self, x, y, frames=2):
        self(f"click right {x} {y}", f"frames {frames}")
        self.state()

    def box(self, x0, y0, x1, y1, frames=2, state=True):
        """Bodies selected in a box, whose far corner the cursor goes to in a frame."""
        self(f"press right {x0} {y0}", f"move {x1} {y1}", "frames 1", f"release right {x1} {y1}")
        self.frames(frames)
        if state:
            self.state()

    def select(self, body, frames=2):
        self(f"select {body}", f"frames {frames}")

    def camera(self, settings, frames=3, state=True):
        self(f"camera {settings}", f"frames {frames}")
        if state:
            self.state()

    def sweep(self, y, x0=20, x1=WIDTH - 20, step=23):
        """The cursor along a line, over whatever there is."""
        for x in range(x0, x1, step):
            self(f"move {x} {y}", "frames 1")
        self.state()


def camera(scenario, view):
    """Every move of the camera by hand: each kind of drag, what cancels one, the wheel, the views,
    each flight key, and all that again while paused."""
    s = Script(view.steps)
    s.frames(15)
    s.drag("middle", 90, -50)
    s("down Shift")
    s.drag("left", -60, 70)
    s("up Shift")
    s.drag("left", 110, 45)
    # Another button during a drag: the middle one changes nothing, the right one cancels it
    s(f"press left {CX} {CY}", f"move {CX + 40} {CY}", "frames 2", f"press middle {CX + 40} {CY}",
            f"release middle {CX + 40} {CY}", f"move {CX + 40} {CY + 60}", "frames 2",
            f"release left {CX + 40} {CY + 60}", "frames 1", "frames 6")
    s.state()
    s(f"press left {CX} {CY}", f"move {CX + 80} {CY}", "frames 1", f"press right {CX + 80} {CY}",
            "frames 6", f"move {CX + 200} {CY + 90}", "frames 2",
            f"release right {CX + 200} {CY + 90}", f"release left {CX} {CY}", "frames 3")
    s.state()
    # And a drag cancels a box
    s(f"press right {CX - 100} {CY - 60}", f"move {CX + 100} {CY + 60}", "frames 2",
            f"press middle {CX} {CY}", f"move {CX + 30} {CY}", "frames 2",
            f"release right {CX} {CY}", f"release middle {CX + 30} {CY}", "frames 4")
    s.state()
    s.wheel(4, CX + 200, CY - 100)
    s.wheel(-7, CX - 150, CY + 80, frames=5)
    s.state()
    s.keys("P", frames=4)
    s.wheel(3, CX - 90, CY, frames=2)
    s.drag("middle", 50, 30)
    s.drag("left", 70, -40)
    s.keys("U", frames=5)
    s.drag("left", 45, 30)
    s.keys("Backspace", frames=4)
    s.keys("P", "U", "P", "Backspace", "P", frames=3)
    s.camera("pitch=90 yaw=30", state=False)
    s.drag("left", 20, 20)
    s.camera("roll=25 pitch=-20", state=False)
    s.drag("left", 30, 0)
    s.drag("middle", 0, 40)
    s.keys("Backspace", frames=60)
    s.keys("W", frames=1)  # out of flight it says how to fly
    s.keys("Tab")
    for key in "WSADQE":
        s.hold(key, frames=6, rest=3)
    s("down Shift", "frames 1", "down W", "frames 6", "up Shift", "frames 3", "up W", "frames 15")
    s.state()
    s.hold("R", frames=8, rest=12)
    s.drag("left", 60, 20)
    s.hold("F", frames=14, rest=12)
    s.hold("R", "F", frames=40, rest=5)
    s.wheel(2, frames=2)  # the speed
    s.wheel(-5, CX + 99, CY, frames=2)
    s.hold("D", frames=8, rest=10)
    s.drag("left", 70, 30)
    s.drag("middle", 40, -20)
    s("down Shift")
    s.drag("left", 30, 30)
    s("up Shift")
    s("down E", "frames 4", "focus lost", "frames 12", "focus gained", "up E", "frames 2")
    s.state()
    s("down Tab", "down Tab", "up Tab", "frames 3")  # held, a key repeats
    s.state()
    s.keys("P", "Tab", frames=3)
    s.hold("W", frames=5, rest=5)
    s.keys("Tab", "P", "Backspace", frames=3)
    s.keys("Space")
    s.drag("left", 60, 30)
    s.wheel(3)
    s.keys("Tab", frames=1)
    s("down W", "frames 6", "up W", "frames 8")
    s.keys("Tab", "Space", frames=6)
    return s.lines


def follow(scenario, view):
    """What the camera goes to, follows and tracks, a body or many, with the trails fixed in space
    and moving along, and what interrupts it."""
    s = Script(view.steps)
    s.frames(10)
    s.keys("C", "Z", "Y", "T")  # nothing is selected

    def select_first():
        if view.first:
            s.select(view.first)
        else:
            s.box(CX - 60, CY - 40, CX + 60, CY + 40, state=False)

    def select_second():
        if view.first:
            s.select(view.second)
        else:
            s.box(CX + 20, CY - 90, CX + 160, CY - 10, state=False)

    select_first()
    s.keys("Y", frames=12)
    s.keys("K", frames=8)
    s.keys("K", frames=4)
    select_second()
    s.keys("T", frames=36)
    s.keys("K", frames=10)
    s.keys("V", frames=8)
    s.keys("V", frames=8)
    s.keys("V", "V", "V", frames=2)
    s.keys("K", frames=4)
    s.drag("left", 50, 20)
    s.wheel(3, CX + 50, CY)
    s.state()
    s.keys("Y", frames=6)
    s.keys("Y", frames=3)
    s.keys("T", frames=3)
    # A go-to, and what stops it
    select_first()
    s.keys("C", frames=8)
    s.wheel(1, frames=4)
    s.state()
    s.keys("C", frames=8)
    s.drag("left", 20, 0, steps=2, rest=4)
    s.keys("C", frames=8)
    s.keys("P", frames=3)
    s.keys("C", frames=8)
    s.keys("P", frames=3)
    s.keys("Z", frames=8)
    s.keys("U", frames=3)
    s.keys("Z", frames=8)
    s.keys("Backspace", frames=3)
    s.keys("C", frames=8)
    select_second()
    s.state()
    select_first()
    s.keys("Z", frames=8)
    s("key Tab", "down W", "frames 3", "up W", "frames 8", "key Tab", "frames 2")
    s.state()
    s.keys("Z", frames=40)
    s.drag("left", 60, -25)
    select_second()
    s.keys("Z", frames=40)
    s.keys("K", frames=6)
    select_first()
    s.keys("C", frames=40)
    s.keys("Backspace", frames=5)
    s.keys("K", frames=3)
    # One body followed and another tracked, which a go-to leaves
    select_first()
    s.keys("Y")
    select_second()
    s.keys("T", frames=33)
    select_first()
    s.keys("C", frames=40)
    s.keys("T", frames=33)
    s("key Tab", "frames 2", "down W", "down D", "frames 12", "up W", "up D", "frames 10")
    s.state()
    s.drag("left", 40, 20)
    s.keys("Tab")
    s.keys("T", "U", frames=33)
    s.keys("T", "Backspace", frames=3)
    s("key U")  # tracking slides the view then, which looks straight down
    select_second()
    s.keys("T", frames=35)
    s.keys("T", "Backspace")
    # Many at once
    s.box(CX - 200, CY - 120, CX + 200, CY + 120)
    s.keys("Y", frames=6)
    s.keys("T", frames=33)
    s.keys("Z", frames=36)
    s.keys("K", frames=5)
    s.keys("C", frames=10)
    s.wheel(-3)
    s.keys("V", frames=5)
    s.keys("K", "Backspace", frames=3)
    # Near a body, and inside it
    if view.near_m:
        s.camera(f"target={view.first} distance={view.near_m}")
        s(f"select {view.first}")
        s.keys("Y", frames=6)
        s.camera(f"distance={view.inside_m}", frames=4)
        s.keys("O", "N", frames=4)
        s.keys("P", frames=4)
        s.camera(f"distance={view.near_m}", frames=4)
        s.keys("P", "Space", frames=4)
        s.camera(f"distance={view.near_m / 2}", frames=4, state=False)
        s.keys("Space", frames=4)
    return s.lines


def display(scenario, view):
    """Every option, each step and row, and each panel; then again while paused."""
    s = Script(view.steps)
    s.frames(20)
    if view.first:
        s.select(view.first)
    for paused in (False, True):
        if paused:
            s.keys("Space", frames=4)
        for key in "GHJONLMBI":
            s.keys(key, frames=3)
            s.keys(key)
        s.keys("X", frames=3)
        s.wheel(4)
        s.keys("]", "[", "[")
        s.keys("X", frames=6)
        s(f"wheel -4 {CX} {CY}")
        s.keys(*["]"] * 3, *["["] * 3)
        s.keys(*["Ctrl+Up"] * 3, *["Ctrl+Down"] * 6, *["Ctrl+Up"] * 3, frames=1)
        s.keys("Up", "Up", "Up")
        s.keys("G", "N")
        s.keys("G", "N", "Down", "Down", "Down", "Down")
        s.keys("Ctrl+Left", "Ctrl+Left", "Ctrl+Right")
        s.keys(*["Ctrl+Right"] * 5, frames=1)
        for _ in range(5):  # the colour modes, each in either light
            s.keys("V", frames=5)
            s.keys("I", "I", state=False)
        s.keys("1", "2", "0", "Ctrl+1", "Ctrl+2", "0", "9", "Ctrl+9", "0")
        s.keys("I", frames=3)
        s.keys("1", "0", "V", "V", "V", "V", "V", "I")
        for panel in ("F1", "F2", "F4", "F5", "F6"):
            s.keys(panel)
            s.keys(panel)
        s.keys("Left", "Left", "Right", "Right", "Right")
        if view.second:
            s(f"select {view.second}", "frames 3", f"select {view.first}", "frames 3")
            s.state()
        s.click(5, HEIGHT - 5, frames=3)
        if view.first:
            s.select(view.first, frames=3)
        if paused:
            s.keys("Space", frames=10)
    s.keys(*["Ctrl+Left"] * 40, frames=1)  # no trails
    s.frames(5)
    s.keys("Ctrl+Right", frames=5)
    s("exposure -3", "frames 3")
    s.state()
    s("exposure 0", "frames 3")
    s.keys(*["Up"] * 60, frames=1)
    s.keys(*["Down"] * 12, frames=1)
    s("frames 640")  # the messages fade
    s.state()
    return s.lines


def pick(scenario, view):
    """The cursor over everything, clicks, boxes and the finder, near and far, in both projections,
    and a resize."""
    s = Script(view.steps)
    s.frames(10)
    s.sweep(CY)
    s.sweep(CY - 47)
    s("leave", "frames 2")
    s.state()
    for x, y in ((CX, CY), (CX + 31, CY - 12), (CX - 57, CY + 23), (CX + 120, CY + 60),
            (CX - 200, CY - 90), (5, 5), (CX + 2, CY + 1)):
        s.click(x, y)
    s("steps 0")
    for _ in range(3):
        s.keys("Up", frames=1)
    s.sweep(CY + 13, CX - 200, CX + 200, 7)
    s.keys("Down", "Down", "Down", "L", "M", frames=1)
    s.sweep(CY + 13, CX - 200, CX + 200, 11)
    s.keys("L", "M")
    s(f"steps {view.steps}")
    for x0, y0, x1, y1 in ((CX - 50, CY - 50, CX + 60, CY + 40),
            (CX + 160, CY + 90, CX - 100, CY - 90), (0, 0, WIDTH - 1, HEIGHT - 1), (3, 3, 5, 4),
            (3, 3, 9, 9)):  # the last but one is a click
        s(f"press right {x0} {y0}", f"move {(x0 + x1) // 2} {(y0 + y1) // 2}", "frames 1",
                f"move {x1} {y1}", "frames 1", f"release right {x1} {y1}", "frames 2")
        s.state()
    s.keys("1")
    s.box(0, 0, WIDTH - 1, HEIGHT - 1, frames=3)  # not the hidden ones
    s.click(CX, CY)
    s.keys("0")
    s.keys("Enter", frames=3)  # the finder, or that there is nobody to find
    if view.named:
        s.keys("Down", "Down", "Enter", frames=3)
        s.keys("Enter", frames=3)
        s(f"type {view.first.lower()[:4]}", "frames 7")
        s.keys("Enter", frames=3)
    elif view.first:
        s.select(view.first)
    if view.first:
        s.keys("Z", frames=36)
        s.sweep(CY, CX - 420, CX + 420, 17)
        for x, y in ((CX, CY), (CX + 100, CY + 60), (5, HEIGHT - 5)):
            s.click(x, y)
        s.keys("P", frames=3)
        s.sweep(CY + 40, CX - 420, CX + 420, 23)
        s.click(CX, CY)
        s.keys("P")
        s.select(view.second, frames=1)
        s.keys("Z", frames=36)
        s.sweep(CY + 9, CX - 420, CX + 420, 29)
        s.click(CX, CY)
    if view.near_m:
        s.camera(f"target={view.first} distance={view.near_m} pitch=8", frames=2, state=False)
        s.sweep(CY - 30, CX - 420, CX + 420, 21)
        for x, y in ((CX + 20, CY), (CX - 180, CY + 9)):
            s.click(x, y)
        s.camera(f"distance={view.inside_m}", frames=2, state=False)
        s.sweep(CY - 30, CX - 420, CX + 420, 31)
        s.click(CX, CY)
        s.keys("Backspace")
    if view.named:  # without a finder to close, Esc opens the hub
        s.keys("Enter", "Esc", frames=3)
    width, height = WIDTH - 300, HEIGHT + 60
    s(f"resize {width} {height}", "frames 5")
    s.state()
    s.click(width // 2, height // 2, frames=3)
    s.drag("left", 30, 30, at=(400, 300))
    s.keys("Backspace", "P", frames=5)
    return s.lines


@functools.lru_cache
def start(scenario):
    """The heaviest body's id, and where the bodies are at the start, by their ids: in a big
    universe the first and the last few thousand."""
    config = json.loads(scenario.read_text())
    rows = (scenario.parent / config["IO"]["universe_infile"]).read_text().splitlines()[1:]
    rows = [row.split(",") for row in (rows if len(rows) < 9000 else rows[:4000] + rows[-4000:])]
    mass = {row[0]: float(row[1]) for row in rows}
    return max(mass, key=mass.get), {row[0]: tuple(map(float, row[2:5])) for row in rows}


def behind(scenario, view):
    """A body in front of the heaviest one: what its disc hides of it, and what is picked there, in
    both projections, near and from inside, with time standing still. Then a particle selected and
    left again in the velocity colours, running."""
    s = Script(0)
    heaviest, at = start(scenario)
    ids = list(at)
    particle, another = ids[-7:][0], ids[-9:][0]
    if view.first:
        front = view.first if view.first != heaviest else view.second
        offset = [a - b for a, b in zip(at[front], at[heaviest])]
        yaw = math.degrees(math.atan2(offset[1], offset[0]))
        pitch = math.degrees(math.asin(offset[2] / math.dist(at[front], at[heaviest])))
        s("frames 3")
        s.select(front)
        s.keys("Z", frames=40)
        for turned in (0, 0.5, 20):
            s.camera(f"target={front} yaw={yaw + turned} pitch={pitch}")
            for _ in ("perspective", "orthographic"):
                for k in range(-12, 13):
                    s(f"move {CX + 25 * k} {CY}", "frames 1", f"move {CX + 3} {CY + 28 * k}",
                            "frames 1")
                s.state()
                for x, y in ((CX, CY), (CX + 150, CY + 40), (CX + 290, CY)):
                    s.click(x, y)
                s.box(CX - 9, CY - 9, CX + 9, CY + 9, frames=3)
                s.keys("G", "N", "L", "J", "I", frames=3)
                s.keys("G", "N", "L", "J", "I")
                s.select(heaviest, frames=3)
                s.state()
                s.select(front)
                s.keys("P", frames=3)
        for turned in (-18.5, 18.5):  # its centre just beside the disc, 288 px wide
            side = 1 if turned > 0 else -1
            s.camera(f"target={front} yaw={yaw + turned} pitch={pitch}", frames=2, state=False)
            for x in range(272, 304, 2):
                s(f"move {CX + side * x} {CY}", "frames 1", f"move {CX - side * x} {CY}",
                        "frames 1")
            s.state()
            for x in (-284, 284):
                s.click(CX + x, CY, frames=1)
        if view.inside_m:
            s.camera(f"distance={view.inside_m} yaw={yaw}")
            s.keys("P", frames=3)
            s.keys("P", "Backspace")
    s(f"steps {view.steps}")
    s.keys("V", "V", "H", frames=10)
    for body in (particle, another, heaviest, particle):
        s.select(body, frames=9)
        s.drag("left", 30, 10, steps=2, rest=20)
    s.keys("V", "H", "Space", frames=5)
    s.select(heaviest, frames=5)
    s.state()
    s.keys("Space", frames=12)
    return s.lines


SCRIPTS = {"camera": camera, "follow": follow, "display": display, "pick": pick, "behind": behind}
