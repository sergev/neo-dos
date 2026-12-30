#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Build Neo-DOS, MS-DOS 7.1 on macOS ARM64 or Linux x64.

    python3 build.py         build/neo-dos, the window and the setup
    python3 build.py app     the package: build/Neo-DOS.app; Linux: build/Neo-DOS.AppDir and a .tar.gz
    python3 build.py app --pkg    on macOS: also build/Neo-DOS.pkg, for the Installer

docs/BUILDING.md. The scripts import tools/build_env.py, not this file.
"""
import argparse
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parent
sys.path.insert(0, str(ROOT / 'tools'))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('command', nargs='?', default='build', choices=['build', 'app'])
    parser.add_argument('--no-build', action='store_true', help='app: package the programs that are built already')
    parser.add_argument('--appimage', action='store_true', help='app, on Linux: also build/Neo-DOS-x86_64.AppImage')
    parser.add_argument('--pkg', action='store_true', help='app, on macOS: also build/Neo-DOS.pkg, for the Installer')
    arguments = parser.parse_args()
    if arguments.command == 'build' and (arguments.no_build or arguments.appimage or arguments.pkg):
        parser.error('--no-build, --appimage and --pkg are options of app')
    try:
        if arguments.command == 'app':
            import msdos_app
            msdos_app.package(not arguments.no_build, arguments.appimage, arguments.pkg)
        else:
            from native_app import build_dos_host
            print(f'MS-DOS: {build_dos_host()}')
    except (RuntimeError, OSError, subprocess.SubprocessError) as error:
        print(f'Neo-DOS: {error}', file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
