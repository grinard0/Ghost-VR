#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
"""The helpers start on every firmware we name (engine/helper_sdk.json): what tools/helper_fw.py refuses, which SDK
tools/helper_sdk.py gives, how engine/kit_swap.py changes a kit zip and which of PS5 React's build commands
engine/build_app.py gives the helper SDK. Up to 1.4.12 no helper started on 14.x."""
import hashlib, importlib, io, json, os, struct, subprocess, sys, tempfile, zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / 'tools'), str(ROOT / 'engine')]
work = Path(tempfile.mkdtemp())
os.environ['GV_HELPER_SDK_HOME'] = str(work / 'home')
os.environ['PS5_PAYLOAD_SDK'] = '/an/older/sdk'
os.environ.pop('GV_HELPER_SDK', None)
import helper_fw, helper_sdk, kit_swap   # noqa: E402

ok = bad = 0


def check(what, passed):
    global ok, bad
    ok, bad = ok + bool(passed), bad + (not passed)
    if not passed:
        print('FAIL', what)


def stops(call, *args):
    try:
        call(*args)
    except SystemExit as stop:
        return str(stop.code)
    return ''


def elf(code, flags=5):
    """a payload with one segment"""
    head = bytearray(64)
    head[:4] = b'\x7fELF'
    struct.pack_into('<Q', head, 32, 64)
    struct.pack_into('<HH', head, 54, 56, 1)
    return bytes(head) + struct.pack('<IIQQQQQQ', 1, flags, 120, 0, 0, len(code), len(code), 16) + code


def cmp_eax(name):
    return b'\x3d' + struct.pack('<I', helper_fw.number(name))


def cmp_ecx(name):
    return b'\x81\xf9' + struct.pack('<I', helper_fw.number(name))


def zipped(**files):
    out = io.BytesIO()
    with zipfile.ZipFile(out, 'w') as archive:
        for name, data in files.items():
            archive.writestr(name.replace('__', '.'), data)
    return out.getvalue()


# the firmware list
every = helper_fw.FIRMWARE
check('14.23 is in the list', '14.23' in every)
check('the kernel writes 14.23 as 0x14230000', helper_fw.number('14.23') == 0x14230000)
full = elf(b'\x90'.join(cmp_eax(name) for name in every))
check('a helper that compares with every firmware passes', helper_fw.missing(full) == [])
check('both forms of the compare count', helper_fw.missing(elf(b''.join(cmp_ecx(name) for name in every))) == [])
to_1360 = elf(b''.join(cmp_eax(name) for name in every if float(name) <= 13.6))
check('a helper of the SDK to 13.60 lacks 14.x', helper_fw.missing(to_1360) == [name for name in every if float(name) >= 14])
number_only = elf(b''.join(cmp_eax(name) for name in every if name != '14.23') + b'\x90\x90' + struct.pack('<I', 0x14230000))
check('the number without a compare is not enough', helper_fw.missing(number_only) == ['14.23'])
check('a compare in data is not enough', helper_fw.missing(elf(b''.join(map(cmp_eax, every)), flags=6)) == every)

# files, folders, zips in zips
(work / 'app/kit').mkdir(parents=True)
(work / 'app/good.elf').write_bytes(full)
(work / 'app/kit/shell.zip').write_bytes(zipped(lapy__elf=to_1360, bdj__elf=b'\x4f\x15\x3d\x1d signed', eboot__bin=b'\x7fELF'))
(work / 'release.zip').write_bytes(zipped(shell__zip=(work / 'app/kit/shell.zip').read_bytes(), gv__elf=full))
found = dict(helper_fw.check([work / 'app']))
check('a signed module and an eboot are passed over', len(found) == 2)
check('the old helper in the kit zip is named', [n for n, lacks in found.items() if lacks] == [f'{work}/app/kit/shell.zip/lapy.elf'])
check('a zip in a zip is read', [n for n, lacks in helper_fw.check([work / 'release.zip']) if lacks] == [f'{work}/release.zip/shell.zip/lapy.elf'])
tool = [sys.executable, '-I', str(ROOT / 'tools/helper_fw.py')]
run = lambda *args: subprocess.run([*tool, *map(str, args)], capture_output=True, text=True)   # noqa: E731
check('the tool passes a good helper', run(work / 'app/good.elf').returncode == 0)
late = run(work / 'release.zip')
check('the tool stops for the old one and says what it lacks', late.returncode == 1 and '14.23' in late.stderr)
(work / 'empty').mkdir()
check('no helper at all is not a pass', run(work / 'empty').returncode == 1)

# the SDK: fetched once, by hash, whatever the shell has
source = zipped(**{'ps5-payload-sdk/bin/prospero-clang': '#!/bin/sh\n'})
(work / 'sdk.zip').write_bytes(source)
helper_sdk.PIN.update(version='test-1', url=(work / 'sdk.zip').as_uri(), sha256='0' * 64)
check('an SDK with another hash is refused', 'not the pinned' in stops(helper_sdk.folder))
check('and leaves nothing behind', not (work / 'home/test-1').exists() and not list((work / 'home').glob('.new-*')))
helper_sdk.PIN['sha256'] = hashlib.sha256(source).hexdigest()
check('PS5_PAYLOAD_SDK is not used', helper_sdk.folder() == work / 'home/test-1/ps5-payload-sdk')
(work / 'sdk.zip').unlink()
check('the second time nothing is fetched', helper_sdk.folder() == work / 'home/test-1/ps5-payload-sdk')

# a kit zip: the rebuilt file changes, the client beside it doesn't
kit = work / 'sfpc.zip'
with zipfile.ZipFile(kit, 'w', zipfile.ZIP_DEFLATED) as archive:
    archive.writestr('eboot.bin', b'client' * 100)
    archive.writestr('gv-sfpc-helper.elf', to_1360)
with zipfile.ZipFile(kit) as archive:
    client = archive.getinfo('eboot.bin')
check('the helper is swapped', kit_swap.swap(kit, {'gv-sfpc-helper.elf': work / 'app/good.elf'}) == ['gv-sfpc-helper.elf'])
with zipfile.ZipFile(kit) as archive:
    same = archive.getinfo('eboot.bin')
    check('the new helper is in', archive.read('gv-sfpc-helper.elf') == full and archive.testzip() is None)
    check('the client is as it was', (same.CRC, same.date_time) == (client.CRC, client.date_time) and archive.namelist() == ['eboot.bin', 'gv-sfpc-helper.elf'])
once = kit.read_bytes()
check('nothing to change leaves the zip', kit_swap.swap(kit, {'gv-sfpc-helper.elf': work / 'app/good.elf'}) == [] and kit.read_bytes() == once)
check('a name the zip lacks is refused', 'has no' in stops(kit_swap.swap, kit, {'helper.elf': work / 'app/good.elf'}))

# the app's build: PS5 React's own SDK for the eboot, the helper SDK for what the app sends
react = work / 'react'
(react / 'tools').mkdir(parents=True)
(react / 'tools/build_ps5.py').write_text('ran = []\ndef run(command, env=None, log=None, cwd=None): ran.append((command, env))\n'
                                         'def build_rar_worker(output, compiler, flags, libraries, env): ran.append((compiler, env))\n')
os.environ['PS5_REACT'] = str(react)
build_app = importlib.import_module('build_app')
ran = sys.modules['build_ps5'].ran
sdk, old = str(helper_sdk.folder()), '/an/older/sdk'
env = {'PS5_PAYLOAD_SDK': old, 'KEPT': '1'}
plain = lambda command: [part for part in command if not str(part).startswith('-ffile-prefix-map=')]   # noqa: E731
for name in build_app.HELPERS:
    build_app.run([f'{old}/bin/prospero-clang', '-O2', 'main.c', '-o', f'/out/{name}'], env=env)
    check(f'{name} gets the helper SDK', plain(ran[-1][0]) == [f'{sdk}/bin/prospero-clang', '-O2', 'main.c', '-o', f'/out/{name}']
          and ran[-1][1] == {'PS5_PAYLOAD_SDK': sdk, 'KEPT': '1'})
build_app.run(['python3', 'tools/build_filesystem_helper.py', '--sdk', old, '--out', '/out'], env=env)
check('lapy gets the helper SDK', ran[-1][0] == ['python3', 'tools/build_filesystem_helper.py', '--sdk', sdk, '--out', '/out'] and ran[-1][1]['PS5_PAYLOAD_SDK'] == sdk)
sys.modules['build_ps5'].build_rar_worker('out', [f'{old}/bin/prospero-clang++'], [], [], env)
check('the RAR unpacker gets the helper SDK', ran[-1][0] == [Path(sdk) / 'bin/prospero-clang++'] and ran[-1][1]['PS5_PAYLOAD_SDK'] == sdk)
build_app.run([f'{old}/bin/prospero-clang', '-c', 'text_shaper.cpp', '-o', '/out/text_shaper.o'], env=env)
check("the eboot's objects keep PS5 React's SDK", plain(ran[-1][0]) == [f'{old}/bin/prospero-clang', '-c', 'text_shaper.cpp', '-o', '/out/text_shaper.o']
      and ran[-1][1] == env)
check('a PS5 React from before 14.23 is refused', 'lstat_compat.c' in stops(build_app.main))

# every script that makes a helper asks for the SDK here
for script in ('pc/build.sh', 'engine/build_tool.sh', 'remote/capture/build_ps5.sh', 'remote/client/build_ps5.sh', 'ps4/payload/Makefile'):
    text = (ROOT / script).read_text()
    check(f'{script} builds with it and checks what comes out', 'helper_sdk.py' in text and 'helper_fw.py' in text)

print(f'test_helper_sdk: {ok} ok, {bad} failed')
sys.exit(bad > 0)
