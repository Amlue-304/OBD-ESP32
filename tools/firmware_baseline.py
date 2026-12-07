#!/usr/bin/env python3
"""Check firmware ancestry and require the published main commit for flashing."""
import argparse
import json
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[1]


def git(*args, check=True):
    return subprocess.run(['git', *args], cwd=ROOT, capture_output=True, text=True, check=check)


def check_baseline(source, fetch=False):
    if fetch:
        git('fetch', '--quiet', '--no-tags', 'origin', 'main')
    candidate = git('rev-parse', f'{source}^{{commit}}').stdout.strip()
    remote = git('rev-parse', '--verify', '--quiet', 'refs/remotes/origin/main', check=False)
    if remote.returncode:
        return candidate, candidate   # fresh clone or fork without origin/main: nothing to compare
    baseline = remote.stdout.strip()
    if git('merge-base', '--is-ancestor', baseline, candidate, check=False).returncode:
        raise ValueError(f'Firmware source {candidate[:8]} lacks current main baseline {baseline[:8]}; merge main and rebuild.')
    return candidate, baseline


def check_main_release(source, fetch=False):
    candidate, baseline = check_baseline(source, fetch)
    branch = git('branch', '--show-current').stdout.strip()
    if branch != 'main':
        raise ValueError(f'Flashing requires the main worktree, not {branch or "detached HEAD"}.')
    if candidate != baseline:
        raise ValueError(f'Firmware source {candidate[:8]} is not published origin/main {baseline[:8]}; merge and push main, then rebuild.')
    return candidate, baseline


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source', default='HEAD', help='source commit to check when no manifest is supplied')
    parser.add_argument('--manifest', type=Path, help='pending image manifest; also require a clean matching HEAD')
    parser.add_argument('--fetch', action='store_true', help='refresh origin/main before checking')
    parser.add_argument('--require-main', action='store_true', help='require the current published main commit and main worktree')
    args = parser.parse_args()
    try:
        source = args.source
        if args.manifest:
            manifest = json.loads(args.manifest.read_text())
            source = manifest['source_commit']
            if args.require_main and manifest.get('branch') != 'main':
                raise ValueError('Pending firmware was not built on main; rebuild from main before flashing.')
            if manifest.get('source_dirty') is not False:
                raise ValueError('Firmware was built from dirty source; commit and rebuild.')
            if git('rev-parse', 'HEAD').stdout.strip() != source:
                raise ValueError('Pending firmware is not from the current HEAD; rebuild before flashing.')
            if git('status', '--porcelain', '--untracked-files=normal').stdout.strip():
                raise ValueError('Working tree is dirty; commit and rebuild before flashing.')
        checker = check_main_release if args.require_main else check_baseline
        candidate, baseline = checker(source, args.fetch)
    except (OSError, KeyError, ValueError, subprocess.CalledProcessError) as exc:
        parser.exit(1, f'Firmware baseline check failed: {exc}\n')
    if args.require_main:
        print(f'Firmware main release OK: {candidate[:8]}')
    else:
        print(f'Firmware baseline OK: main {baseline[:8]} -> source {candidate[:8]}')


if __name__ == '__main__':
    main()
