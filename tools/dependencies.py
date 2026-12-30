#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 Andreas Horvath
"""Download the pinned sources Neo-DOS is built with into third_party/."""
from pathlib import Path, PurePosixPath
import hashlib
import json
import shutil
import tarfile
import tempfile
import urllib.request

ROOT = Path(__file__).resolve().parents[1]
PINS = json.loads((ROOT / 'tools/dependencies.json').read_text())


def selected(parts):
    """The path of a file of the archive, or None for one the build does not need: the CI
    descriptions, the pictures of the README and the Visual Studio projects."""
    if parts[0] in ('.github', 'images', '.gitlab-ci.yml'): return None
    if parts[-1].endswith(('.sln', '.vcxproj', '.vcxproj.filters')): return None
    return PurePosixPath(*parts)


def ensure(name):
    pin = PINS[name]
    destination = ROOT / 'third_party' / name
    manifest = destination / 'neo-dos-import.json'
    if manifest.exists():
        previous = json.loads(manifest.read_text())
        if previous['archive_sha256'] != pin['sha256']: raise RuntimeError(f'{name} dependency pin changed')
        for relative, digest in previous['files'].items():
            path = destination / relative
            if not path.is_file() or hashlib.sha256(path.read_bytes()).hexdigest() != digest:
                raise RuntimeError(f'{name} dependency differs: {path}')
        return previous
    destination.parent.mkdir(parents=True, exist_ok=True)
    print(f'Importing {name}: {pin["version"]}', flush=True)
    digest = hashlib.sha256()

    class HashedStream:
        def __init__(self, response): self.response = response
        def read(self, size):
            data = self.response.read(size); digest.update(data); return data

    with tempfile.TemporaryDirectory(prefix=f'neo-dos-{name}-', dir=destination.parent) as directory:
        temporary = Path(directory)
        files = {}
        with urllib.request.urlopen(pin['url'], timeout=60) as response:
            stream = HashedStream(response)
            with tarfile.open(fileobj=stream, mode='r|*') as archive:
                for member in archive:
                    parts = PurePosixPath(member.name).parts
                    if not member.isfile() or len(parts) < 2: continue
                    if member.name.startswith('/') or '..' in parts: raise ValueError('Unsafe dependency archive path')
                    relative = selected(parts[1:])
                    if relative is None: continue
                    data = archive.extractfile(member).read()
                    output = temporary / relative
                    output.parent.mkdir(parents=True, exist_ok=True); output.write_bytes(data)
                    files[str(relative)] = hashlib.sha256(data).hexdigest()
            while stream.read(1024 * 1024): pass
        if digest.hexdigest() != pin['sha256']: raise RuntimeError(f'{name} archive checksum mismatch')
        # Merge only our selected files. Keep unrelated existing audit files.
        destination.mkdir(exist_ok=True)
        for relative in files:
            target = destination / relative; target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(temporary / relative, target)
        result = {'version': pin['version'], 'url': pin['url'], 'archive_sha256': pin['sha256'], 'files': files}
        manifest.write_text(json.dumps(result, indent=2) + '\n')
    return result


if __name__ == '__main__':
    for name in PINS: ensure(name)
