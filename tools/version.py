#!/usr/bin/env python3
"""Zählt die Version automatisch hoch und gibt sie aus.

    python3 tools/version.py

Im Code steht die Grundversion, z. B. FIRMWARE_VERSION "1.2.0" (src/config.h). Die letzte Stelle wächst mit jedem
Commit danach um eins: 1.2.1, 1.2.2 ... Nicht gezählt werden reine Text- und Doku-Änderungen (*.md, docs/),
Abläufe (.github/) und Commits des automatischen Baus.
Vorne: 0 = noch nicht am Board getestet, 1 = getestet, 2 = getestet und auf einem fremden Projekt aufgebaut.
Mitte: größere Änderungen. Dafür die Grundversion von Hand erhöhen, z. B. auf 1.3.0, dann zählt es von dort weiter.

Beim Bauen landet die Zahl als BUILD_VERSION in Firmware, Installer und Projektseite. Ohne Git (ZIP, Arduino IDE)
gilt die Grundversion.
"""
import os
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
FILE = "src/config.h"
IGNORE = [":(exclude,glob)**/*.md", ":(exclude).github", ":(exclude)docs"]


def git(*args):
    return subprocess.run(["git", "-C", str(ROOT), *args], capture_output=True, text=True, check=True).stdout.strip()


def version(file=FILE):
    base = re.search(r'define FIRMWARE_VERSION "([\d.]+)"', (ROOT / file).read_text(encoding="utf-8"))[1]
    major, minor, patch = (base + ".0.0").split(".")[:3]
    try:
        inside = Path(git("rev-parse", "--show-toplevel")).resolve() == ROOT
    except (OSError, subprocess.CalledProcessError):
        inside = False
    if not inside:
        return f"{major}.{minor}.{patch}"
    if git("rev-parse", "--is-shallow-repository") == "true":
        message = "version.py: Git-Historie unvollständig, Version nicht bestimmbar (git fetch --unshallow, in Actions fetch-depth: 0)"
        if os.environ.get("CI"):
            sys.exit(message)
        print(message, file=sys.stderr)
        return f"{major}.{minor}.{patch}"
    paths = ["--", ".", *IGNORE]
    changed = git("log", "-1", "--format=%H", "-Gdefine FIRMWARE_VERSION \"", "--", file)
    count = 0
    if changed:
        count = int(git("rev-list", "--count", "--full-history", "--no-merges", "--invert-grep", "--grep=neu gebaut",
                        f"{changed}..HEAD", *paths))
    # Vor dem Commit gebaut: schon die Nummer nehmen, die der nächste Commit bekommt
    if changed and not os.environ.get("CI") and git("status", "--porcelain", *paths):
        line = f'define FIRMWARE_VERSION "{base}"'
        count = 0 if line not in git("show", f"HEAD:{file}") else count + 1
    return f"{major}.{minor}.{int(patch) + count}"


if __name__ == "__main__":
    print(version())
