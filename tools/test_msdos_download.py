#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The download of the installation disks, from a server on this machine.

It needs no file of MS-DOS and no internet: an archive of the same shape, with
two disks of random bytes, takes the place of the real one.

    python3 tools/test_msdos_download.py
"""
import contextlib
import hashlib
import http.server
import lzma
import os
from pathlib import Path
import random
import subprocess
import sys
import tempfile
import threading

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
import msdos_download    # noqa: E402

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
    os.environ['NEO98_MSDOS_URL'] = f'http://127.0.0.1:{server.server_port}/download/x'
    try:
        yield asked
    finally:
        server.shutdown()
        server.server_close()


def refused(folder, known, reason):
    try:
        msdos_download.fetch(folder, known, lambda _: None)
    except msdos_download.Unavailable as error:
        assert reason in str(error), error
    else:
        raise AssertionError(f'no error with: {reason}')
    assert not folder.exists() or not list(folder.glob('*.new'))


def main():
    disks = [random.Random(number).randbytes(msdos_download.DISK) for number in (1, 2)]
    packer = lzma.LZMACompressor(lzma.FORMAT_RAW, filters=[{**msdos_download.FILTER, 'preset': 0, 'dict_size': 3 << 20}])
    packed = packer.compress(b''.join(disks) + b'a note') + packer.flush()
    archive = bytes(32) + packed + b'the end'
    msdos_download.ARCHIVE, msdos_download.PACKED = hashlib.sha256(archive).hexdigest(), len(packed)
    known = {number: {hashlib.sha256(data).hexdigest()} for number, data in enumerate(disks, 1)}
    page = b'<a href="/release/x">Back</a> <a href="/download/x/from/a">2</a> <a href="/download/x/from/b">1</a>'
    with tempfile.TemporaryDirectory() as folder:
        folder = Path(folder)
        images = folder / 'app' / 'images'

        # The first mirror is down, the second redirects to the file.
        with site({'/download/x': page, '/download/x/from/a': 503, '/download/x/from/b': '/file.7z', '/file.7z': archive}) as asked:
            paths = msdos_download.fetch(images, known, lambda _: None)
            assert [path.read_bytes() for path in paths] == disks
            assert asked == ['/download/x', '/download/x/from/a', '/download/x/from/b', '/file.7z'], asked
            assert sorted(path.name for path in images.iterdir()) == ['disk1.img', 'disk2.img']
            # Kept: no second request. A damaged one is downloaded again.
            assert msdos_download.fetch(images, known, lambda _: None) == paths and len(asked) == 4
            paths[1].write_bytes(disks[1][:-1])
            msdos_download.fetch(images, known, lambda _: None)
            assert paths[1].read_bytes() == disks[1] and len(asked) == 8

        other = folder / 'other'
        with site({'/download/x': page, '/download/x/from/a': archive[:-1], '/download/x/from/b': archive + b'!'}):
            refused(other, known, 'another file than expected')
        with site({'/download/x': b'<a href="/download/x/from/a">1</a>', '/download/x/from/a': 'http://example.invalid/x'}):
            refused(other, known, 'not encrypted')
        with site({'/download/x': b'Down for maintenance'}):
            refused(other, known, 'names no download')
        with site({'/download/x': 500}):
            refused(other, known, 'Internal Server Error')
        assert not other.exists()

        # The setup says it with an exit code of its own; the app asks then.
        environment = {**os.environ, 'NEO98_MSDOS_URL': NOWHERE, 'NEO98_DOS_HOME': str(folder / 'home'),
                       'NEO98_OUTPUT_DIR': str(folder / 'out')}
        result = subprocess.run([sys.executable, str(ROOT / 'tools/setup_msdos.py')], env=environment, capture_output=True,
                                text=True, timeout=60)
        assert result.returncode == 3 and 'cannot be downloaded' in result.stderr and '--floppy1' in result.stderr, result
        assert not (folder / 'home').exists() and not (folder / 'out').exists()
    print('MSDOS DOWNLOAD PASS')


if __name__ == '__main__':
    main()
