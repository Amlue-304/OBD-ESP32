#!/usr/bin/env python3
"""Exercise release ancestry checks in an isolated local Git history."""
from pathlib import Path
import subprocess
import tempfile
import firmware_baseline


def git(repo, *args):
    return subprocess.check_output(['git', '-C', str(repo), *args], text=True).strip()


with tempfile.TemporaryDirectory() as folder:
    repo = Path(folder)
    git(repo, 'init', '-q', '-b', 'main')
    git(repo, 'config', 'user.name', 'Firmware Test')
    git(repo, 'config', 'user.email', 'firmware-test@example.invalid')
    (repo/'base').write_text('base')
    git(repo, 'add', 'base')
    git(repo, 'commit', '-qm', 'base')
    base = git(repo, 'rev-parse', 'HEAD')
    git(repo, 'checkout', '-qb', 'feature')
    (repo/'voice').write_text('voice')
    git(repo, 'add', 'voice')
    git(repo, 'commit', '-qm', 'voice')
    old_feature = git(repo, 'rev-parse', 'HEAD')
    git(repo, 'checkout', '-q', 'main')
    (repo/'ui').write_text('new interface')
    git(repo, 'add', 'ui')
    git(repo, 'commit', '-qm', 'new interface')
    release = git(repo, 'rev-parse', 'HEAD')
    git(repo, 'update-ref', 'refs/remotes/origin/main', release)
    firmware_baseline.ROOT = repo
    try:
        firmware_baseline.check_baseline(old_feature)
    except ValueError:
        pass
    else:
        raise AssertionError('Feature missing the UI baseline was accepted')
    assert firmware_baseline.check_baseline(release)[0] == release
    assert firmware_baseline.check_main_release(release)[0] == release
    git(repo, 'checkout', '-q', 'feature')
    git(repo, 'merge', '-q', '--no-ff', 'main', '-m', 'merge released UI')
    assert firmware_baseline.check_baseline('HEAD')[1] == release
    try:
        firmware_baseline.check_main_release('HEAD')
    except ValueError:
        pass
    else:
        raise AssertionError('Unpublished feature branch was accepted for flashing')
    try:
        firmware_baseline.check_main_release(release)
    except ValueError:
        pass
    else:
        raise AssertionError('Published commit in a feature worktree was accepted for flashing')
    assert git(repo, 'merge-base', base, 'HEAD') == base

print('Firmware guard passed: merged features build, only published main flashes')
