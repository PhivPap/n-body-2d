#!/usr/bin/env python3
# /// script
# requires-python = ">=3.10"
# dependencies = ["numpy", "scipy"]
# ///
"""The command of the scenario generator, the package scenario_generator/ next to it. `--help` shows
how to use it."""

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))  # with PYTHONSAFEPATH it isn't there

from scenario_generator.cli import main

if __name__ == "__main__":
    sys.exit(main())
