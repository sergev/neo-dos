#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The download of the installation CD, from a server on this machine.

It needs no file of MS-DOS and no internet: an archive of the same shape, with
an image of random bytes, takes the place of the real one, and another ZIP
archive that of Volkov Commander.

    python3 tools/test_msdos_download.py
"""
import contextlib
import http.server
import io
import lzma
import os
from pathlib import Path
import random
import subprocess
import sys
import tempfile
import threading
import zipfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
from build_env import program    # noqa: E402
from test_msdos_files import FILTER, call, sha    # noqa: E402

NOWHERE = 'http://127.0.0.1:1/download/x'


@contextlib.contextmanager
def site(answers):
    """answers: {path: bytes, an address to redirect to, or an error code}."""
    asked = []

    class Handler(http.server.BaseHTTPRequestHandler):
        def do_GET(self):
            asked.append(self.path)
            answer = answers.get(self.path, 404)
            self.send_response(answer if isinstance(answer, int) else 302 if isinstance(answer, str) else 200)
            if isinstance(answer, str):
                self.send_header('Location', answer)
            data = answer if isinstance(answer, bytes) else b''
            self.send_header('Content-Length', str(len(data)))
            self.end_headers()
            self.wfile.write(data)

        def log_message(self, *_):
            pass

    server = http.server.ThreadingHTTPServer(('127.0.0.1', 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    os.environ['NEODOS_URL'] = f'http://127.0.0.1:{server.server_port}/download/x'
    os.environ['NEODOS_COMMANDER_URL'] = f'http://127.0.0.1:{server.server_port}/vc.zip'
    try:
        yield asked
    finally:
        server.shutdown()
        server.server_close()


def main():
    image = random.Random(1).randbytes(1 << 20)
    packer = lzma.LZMACompressor(lzma.FORMAT_RAW, filters=[{**FILTER, 'preset': 0, 'dict_size': 3 << 20}])
    packed = packer.compress(image + b'a note') + packer.flush()
    archive = bytes(32) + packed + b'the end'
    files = {'VC.COM': b'commander', 'VCSETUP.COM': b'its setup'}
    # The program has the real pins; this test gives it those of its own files.
    pins = [sha(archive), sha(image), len(image), *map(sha, files.values())]
    page = b'<a href="/release/x">Back</a> <a href="/download/x/from/a">2</a> <a href="/download/x/from/b">1</a>'
    with tempfile.TemporaryDirectory() as folder:
        folder = Path(folder)
        program_of_files = program('test-msdos-files')
        images, other = folder / 'app' / 'images', folder / 'other'

        def fetch(verb='fetch', target=images, code=0):
            return call(program_of_files, verb, target, *pins, code=code)

        def refused(reason, verb='fetch'):
            output = fetch(verb, other, code=3)
            assert reason in output, output
            assert not other.exists()

        # The first mirror is down, the second redirects to the file.
        with site({'/download/x': page, '/download/x/from/a': 503, '/download/x/from/b': '/file.7z', '/file.7z': archive}) as asked:
            path = images / 'dos71cd.iso'
            assert fetch().splitlines() == ['Downloading the installation CD', str(path)]
            assert path.read_bytes() == image
            assert asked == ['/download/x', '/download/x/from/a', '/download/x/from/b', '/file.7z'], asked
            assert sorted(path.name for path in images.iterdir()) == ['dos71cd.iso']
            # Kept: no second request. A damaged one is downloaded again.
            assert fetch().splitlines() == [str(path)] and len(asked) == 4
            path.write_bytes(image[:-1])
            fetch()
            assert path.read_bytes() == image and len(asked) == 8

        with site({'/download/x': page, '/download/x/from/a': archive[:-1], '/download/x/from/b': archive + b'!'}):
            refused('another file than expected')
        for address in ('http://example.invalid/x', 'http://127.0.0.1@example.invalid/x', 'file:///etc/hosts'):
            with site({'/download/x': b'<a href="/download/x/from/a">1</a>', '/download/x/from/a': address}):
                refused('not encrypted')
        with site({'/download/x': b'Down for maintenance'}):
            refused('names no download')
        with site({'/download/x': 500}):
            refused('error 500')
        with site({'/download/x': '/download/x'}):
            refused('from one address to the next')
        with site({'/download/x': bytes((32 << 20) + 1)}):
            refused('cannot be downloaded')

        # Volkov Commander: kept as well, and only the pinned files are taken.
        def packed_files(**files):
            data = io.BytesIO()
            with zipfile.ZipFile(data, 'w') as made:
                for name, text in files.items():
                    made.writestr(name + '.COM', text)
            return data.getvalue()
        with site({'/vc.zip': packed_files(VC='commander', VCSETUP='its setup', MORE='more')}) as asked:
            for _ in range(2):
                assert fetch('commander').splitlines()[-2:] == ['VC.COM=commander', 'VCSETUP.COM=its setup'] and asked == ['/vc.zip'], asked
        for answer, reason in ((packed_files(VC='changed', VCSETUP='its setup'), 'another version'), (packed_files(VC='commander'), 'another version'),
                               (b'no archive', 'another version'), (404, 'error 404')):
            with site({'/vc.zip': answer}):
                refused(reason, 'commander')

        # The setup says it with an exit code of its own; the app asks then.
        environment = {**os.environ, 'NEODOS_URL': NOWHERE, 'NEODOS_HOME': str(folder / 'home')}
        result = subprocess.run([str(program('neo-dos')), '--install', '--folder', str(folder / 'out')], env=environment,
                                capture_output=True, text=True, timeout=60)
        assert result.returncode == 3 and 'cannot be downloaded from 127.0.0.1' in result.stderr, result
        assert not (folder / 'home').exists() and not (folder / 'out').exists()
    print('MSDOS DOWNLOAD PASS')


if __name__ == '__main__':
    main()
