#!/usr/bin/env python3
"""Checks that a prepared UniXNU-ci tree really holds every patch of unixnu-patches/. Reads only; the tree is never changed.

    tools/verify-patches.py UNIXNU_CI

For each patched file the pinned commit's version is taken, all patches are applied to it in order in a temporary directory, and the
result is compared with the file in the tree. Exit 1 when a patch is missing or a file has edits that no patch holds."""
import subprocess
import sys
import tempfile
from pathlib import Path

DEV = Path(__file__).resolve().parents[1]
# tools/build-local.sh itself adds the codesign workaround to these two after the patches.
LOCAL = {'scripts/build-adreno-metal-plugin.py', 'scripts/build-boot-runtime.py'}


def git(*args, cwd=None, check=True):
    return subprocess.run(['git', *map(str, args)], cwd=cwd, check=check, capture_output=True)


def touched(patch):
    out = git('apply', '--numstat', '-z', patch, cwd='/').stdout.decode()
    return [entry.split('\t', 2)[2] for entry in out.split('\0') if entry.count('\t') >= 2]


def verify(repo, patches, label):
    bad = []
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        files = sorted({f for p in patches for f in touched(p)})
        for f in files:
            shown = git('show', f'HEAD:{f}', cwd=repo, check=False)
            if shown.returncode == 0:
                (tmp / f).parent.mkdir(parents=True, exist_ok=True)
                (tmp / f).write_bytes(shown.stdout)
        for p in patches:
            done = git('apply', '--whitespace=nowarn', p, cwd=tmp, check=False)
            if done.returncode:
                return [f'{label}{p.name} does not apply to the pinned source: {done.stderr.decode().strip().splitlines()[0]}']
        for f in files:
            want = (tmp / f).read_bytes() if (tmp / f).exists() else None
            have = (repo / f).read_bytes() if (repo / f).exists() else None
            if want == have or f in LOCAL:
                continue
            names = ', '.join(p.name for p in patches if f in touched(p))
            bad.append(f'{label}{f} differs from its patches ({names})')
    return bad


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    ci = Path(sys.argv[1]).resolve()
    root = DEV / 'unixnu-patches'
    groups = [(ci, sorted(root.glob('*.patch')), '')]
    for d in sorted(p for p in root.iterdir() if p.is_dir()):
        repo = next((ci / base / d.name for base in ('drivers', 'kits') if (ci / base / d.name).is_dir()), None)
        if repo is None:
            sys.exit(f'verify-patches: no checkout for {d.name}')
        groups.append((repo, sorted(d.glob('*.patch')), d.name + '/'))
    bad = [line for repo, patches, label in groups for line in verify(repo, patches, label)]
    for line in bad:
        print('verify-patches: ' + line, file=sys.stderr)
    if bad:
        sys.exit(1)
    print(f'verify-patches: all {sum(len(p) for _, p, _ in groups)} patches are in the source')


if __name__ == '__main__':
    main()
