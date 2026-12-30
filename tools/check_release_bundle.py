#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Reject private build paths and product keys in packages."""
from pathlib import Path
import argparse
import re

PATTERNS = [re.compile(pattern) for pattern in (
    rb'/Use[r]s/[^/\x00\n]+/', rb'(?<![:/])/ho[m]e/[^/\x00\n]+/',
    # Product keys use only this alphabet; Unicode character names in bundled
    # libraries (1DOTS-2DOTS-...) do not.
    rb'\b[BCDFGHJKMPQRTVWXY2346789]{5}(?:-[BCDFGHJKMPQRTVWXY2346789]{5}){4}\b')]


# Fixed example text inside bundled third-party code, not a path of a machine:
# the docstring of ntpath.splitroot in Python's standard library.
HARMLESS = (b"/User" b"s/Barney') == ('C:', '/', 'User" b"s/Barney')",)


def check(bundle):
    errors = []
    for path in sorted(bundle.rglob('*')):
        if path.is_file():
            data = path.read_bytes()
            for text in HARMLESS:
                data = data.replace(text, b'')
            if any(pattern.search(data) for pattern in PATTERNS):
                errors.append(path.relative_to(bundle).as_posix() + ': private path or key pattern')
    return errors


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('bundle', type=Path)
    args = parser.parse_args()
    errors = check(args.bundle)
    if errors: parser.exit(1, '\n'.join(errors) + '\n')
    print('Release bundle scan: zero violations')
