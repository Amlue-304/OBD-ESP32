#!/usr/bin/env python3
"""Build without flashing; reuse build/firmware and replace the pending image."""
import glob
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--direct-tiles', action='store_true', help='enable the R2 direct tile renderer prototype')
    parser.add_argument('--obd-bench', action='store_true', help='build a desk-only OBD display replay')
    args = parser.parse_args()
    subprocess.run([sys.executable, str(ROOT/'tools/firmware_baseline.py')], cwd=ROOT, check=True)
    env = os.environ.copy()
    bundled = ROOT/'build/esp-idf'
    idf = Path(env.get('IDF_PATH', str(bundled)))
    if not (idf/'tools/idf.py').is_file():
        raise SystemExit('Activate ESP-IDF 5.5 first (IDF_PATH is not available).')
    env['IDF_PATH'] = str(idf)
    tools = Path(env.get('IDF_TOOLS_PATH', str(ROOT/'build/espressif-tools')))
    if tools.is_dir():
        env['IDF_TOOLS_PATH'] = str(tools)
    pyenv = env.get('IDF_PYTHON_ENV_PATH')
    if not pyenv:
        candidates = sorted(tools.glob('python_env/idf5.5_*_env'))
        if candidates:
            pyenv = str(candidates[-1])
    python = sys.executable
    paths = []
    if pyenv:
        env['IDF_PYTHON_ENV_PATH'] = pyenv
        python = str(Path(pyenv)/'bin/python')
        paths.append(str(Path(pyenv)/'bin'))
    paths += sorted(glob.glob(str(tools/'tools/xtensa-esp-elf/*/xtensa-esp-elf/bin')))
    env['PATH'] = os.pathsep.join(paths+[env.get('PATH', '')])
    out = ROOT/'build/firmware'
    config = ROOT/'build/support/active-sdkconfig'
    config.parent.mkdir(parents=True, exist_ok=True)
    # Existing sdkconfig values override defaults, including the old XiP
    # switch that selects rodata relocation. Migrate only these two options.
    if config.is_file():
        previous = config.read_text()
        updated = previous
        for option in ('CONFIG_SPIRAM_XIP_FROM_PSRAM', 'CONFIG_SPIRAM_RODATA'):
            updated = updated.replace(f'{option}=y\n', f'# {option} is not set\n')
        if updated != previous:
            config.write_text(updated)
    cmd = [python, str(idf/'tools/idf.py'), '-C', str(ROOT/'firmware/mini-gauge'),
           '-B', str(out), '-D', f'SDKCONFIG={config}', '-D', 'IDF_TARGET=esp32s3',
           '-D', f'OBD_DESK_BENCH={"ON" if args.obd_bench else "OFF"}',
           '-D', f'OBD_DIRECT_MAP_TILES={"ON" if args.direct_tiles else "OFF"}', 'build']
    log = ROOT/'build/firmware-build.log'
    with log.open('w') as stream:
        result = subprocess.run(cmd, cwd=ROOT, env=env, stdout=stream, stderr=subprocess.STDOUT)
    if result.returncode:
        print('\n'.join(log.read_text().splitlines()[-20:]), file=sys.stderr)
        raise SystemExit(f'Firmware build failed; see {log}')
    pending = ROOT/'build/releases/pending'
    pending.mkdir(parents=True, exist_ok=True)
    image = pending/'mini_gauge.bin'
    shutil.copy2(out/'mini_gauge.bin', image)
    def git(*args):
        result = subprocess.run(['git', *args], cwd=ROOT, capture_output=True, text=True)
        return result.stdout.strip() if result.returncode == 0 else ''
    manifest = dict(source_commit=git('rev-parse', 'HEAD'), branch=git('branch', '--show-current'),
                    source_dirty=bool(git('status', '--porcelain', '--untracked-files=normal')),
                    firmware_bytes=image.stat().st_size,
                    firmware_sha256=hashlib.sha256(image.read_bytes()).hexdigest(),
                    flash_offset='0x10000', device_updated=False,
                    map_renderer='direct-tiles' if args.direct_tiles else 'mosaic',
                    obd_bench=args.obd_bench)
    (pending/'manifest.json').write_text(json.dumps(manifest, indent=2)+'\n')
    # A previous deployment receipt belongs to the old image, not this build.
    (pending/'deployment.json').unlink(missing_ok=True)
    print('Build passed. Pending image replaced; no device was updated.')

if __name__ == '__main__':
    main()
