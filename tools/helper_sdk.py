#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
"""Prints the folder of the payload SDK the helpers are built with (engine/helper_sdk.json), fetched once.

  sdk=$(python3 tools/helper_sdk.py)

It never reads PS5_PAYLOAD_SDK: a shell that exports an older SDK would bring back helpers that quit on newer
firmware without a word. GV_HELPER_SDK names another folder, and tools/helper_fw.py still checks what comes out.
"""
import fcntl
import hashlib
import json
import os
import shutil
import sys
import tempfile
import urllib.request
import zipfile
from pathlib import Path

PIN = json.loads((Path(__file__).resolve().parents[1] / 'engine/helper_sdk.json').read_text())
HOME = Path(os.environ.get('GV_HELPER_SDK_HOME', Path.home() / 'ps5sdk-helpers'))


def folder():
    if os.environ.get('GV_HELPER_SDK'):
        return Path(os.environ['GV_HELPER_SDK']).expanduser().resolve()
    ready = HOME / PIN['version']
    sdk = ready / 'ps5-payload-sdk'
    if sdk.is_dir():
        return sdk
    HOME.mkdir(parents=True, exist_ok=True)
    with open(HOME / '.lock', 'w') as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        if sdk.is_dir():
            return sdk
        work = Path(tempfile.mkdtemp(prefix='.new-', dir=HOME))
        try:
            print(f"helper_sdk: fetching {PIN['url']}", file=sys.stderr)
            with urllib.request.urlopen(PIN['url'], timeout=60) as answer, open(work / 'sdk.zip', 'wb') as out:
                shutil.copyfileobj(answer, out)
            found = hashlib.sha256((work / 'sdk.zip').read_bytes()).hexdigest()
            if found != PIN['sha256']:
                sys.exit(f"helper_sdk: {PIN['url']} is {found}, not the pinned {PIN['sha256']}")
            with zipfile.ZipFile(work / 'sdk.zip') as archive:
                for item in archive.infolist():
                    path = Path(archive.extract(item, work / 'out'))
                    mode = item.external_attr >> 16
                    if (mode & 0o170000) == 0o120000:   # a link is stored as a file holding its target
                        target = path.read_text()
                        path.unlink()
                        path.symlink_to(target)
                    elif mode & 0o777 and not item.is_dir():
                        path.chmod(mode & 0o777)
            (work / 'out').rename(ready)
        finally:
            shutil.rmtree(work, ignore_errors=True)
    if not (sdk / 'bin/prospero-clang').exists():
        sys.exit(f'helper_sdk: no bin/prospero-clang in {sdk}')
    return sdk


if __name__ == '__main__':
    print(folder())
