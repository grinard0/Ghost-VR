#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
"""Puts rebuilt files into a zip of the app's kit and leaves every other file in it as it is: a rebuilt kit changes
pieces whose sources didn't (LESSONS, 1.4.10), and sfpc.zip holds a client engine/build_kit.sh can't make.

  kit_swap.py <kit zip> <name in the zip>=<file> ...

Every name has to be in the zip already. A zip that has these files already isn't written again, only its time is
moved on, so release.py's age check knows it was looked at.
"""
import os, sys, time, zipfile
from pathlib import Path


def swap(archive, files):
    """The names that changed; files is {name in the zip: Path}."""
    with zipfile.ZipFile(archive) as old:
        lacks = sorted(set(files) - set(old.namelist()))
        if lacks:
            raise SystemExit(f"kit_swap: {archive} has no {', '.join(lacks)}")
        changed = [name for name, path in files.items() if old.read(name) != Path(path).read_bytes()]
        if not changed:
            os.utime(archive)
            return []
        fresh = Path(f'{archive}.new')
        with zipfile.ZipFile(fresh, 'w', zipfile.ZIP_DEFLATED, compresslevel=9) as new:
            for entry in old.infolist():
                data = old.read(entry)
                if entry.filename in changed:
                    path = Path(files[entry.filename])
                    data = path.read_bytes()
                    entry.date_time = time.localtime(path.stat().st_mtime)[:6]
                new.writestr(entry, data, entry.compress_type, 9 if entry.compress_type == zipfile.ZIP_DEFLATED else None)
    fresh.replace(archive)
    return changed


if __name__ == '__main__':
    if len(sys.argv) < 3 or not all('=' in arg for arg in sys.argv[2:]):
        sys.exit(__doc__)
    done = swap(Path(sys.argv[1]), dict(arg.split('=', 1) for arg in sys.argv[2:]))
    print(f"{Path(sys.argv[1]).name}: {', '.join(done) + ' changed' if done else 'nothing changed'}")
