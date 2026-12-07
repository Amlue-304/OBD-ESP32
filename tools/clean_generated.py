#!/usr/bin/env python3
"""Preview removal of known rebuildable output; --apply actually removes it."""
import argparse
from pathlib import Path
import shutil
import subprocess

ROOT = Path(__file__).resolve().parents[1]
GENERATED = ('build/host', 'build/firmware', 'build/ios-simulator', 'build/ios-device',
             'build/firmware-build.log', 'build/ios-build.log', 'firmware/mini-gauge/build')

def size(path):
    if path.is_symlink():
        raise SystemExit(f'Refusing symlink: {path}')
    if path.is_file():
        return path.stat().st_size
    return sum(p.stat().st_size for p in path.rglob('*') if p.is_file() and not p.is_symlink())

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--apply', action='store_true')
    args = parser.parse_args()
    tracked = subprocess.check_output(['git', 'ls-files', '-z'], cwd=ROOT).decode().split('\0')
    targets = []
    for name in GENERATED:
        path = ROOT/name
        if not path.exists() and not path.is_symlink():
            continue
        if path.resolve() != path or any(p == name or p.startswith(name+'/') for p in tracked):
            raise SystemExit(f'Refusing non-generated or redirected path: {name}')
        amount = size(path)
        targets.append((path, amount))
    for path, amount in targets:
        print(f'{amount/1024**2:8.1f} MiB  {path.relative_to(ROOT)}')
    if args.apply:
        for path, _ in targets:
            shutil.rmtree(path) if path.is_dir() else path.unlink()
    print(f'{"Removed" if args.apply else "Preview"}: {sum(n for _,n in targets)/1024**2:.1f} MiB')
    print('Releases, SDKs, dependencies, references and local data are outside this allowlist.')

if __name__ == '__main__':
    main()
