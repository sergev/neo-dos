#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The download of the installation CD, from a server on this machine.

It needs no file of MS-DOS and no internet: an archive of the same shape, with
an image of random bytes, takes the place of the real one, and another ZIP
archive that of Volkov Commander.

    python3 tools/test_msdos_download.py
"""
import contextlib
import hashlib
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
    os.environ['NEO98_COMMANDER_URL'] = f'http://127.0.0.1:{server.server_port}/vc.zip'
    try:
        yield asked
    finally:
        server.shutdown()
        server.server_close()


def refused(folder, reason):
    try:
        msdos_download.fetch(folder, lambda _: None)
    except msdos_download.Unavailable as error:
        assert reason in str(error), error
    else:
        raise AssertionError(f'no error with: {reason}')
    assert not folder.exists() or not list(folder.glob('*.new'))


def main():
    image = random.Random(1).randbytes(1 << 20)
    packer = lzma.LZMACompressor(lzma.FORMAT_RAW, filters=[{**msdos_download.FILTER, 'preset': 0, 'dict_size': 3 << 20}])
    packed = packer.compress(image + b'a note') + packer.flush()
    archive = bytes(32) + packed + b'the end'
    msdos_download.ARCHIVE, msdos_download.IMAGE = (hashlib.sha256(data).hexdigest() for data in (archive, image))
    msdos_download.SIZE = len(image)
    page = b'<a href="/release/x">Back</a> <a href="/download/x/from/a">2</a> <a href="/download/x/from/b">1</a>'
    with tempfile.TemporaryDirectory() as folder:
        folder = Path(folder)
        images = folder / 'app' / 'images'

        # The first mirror is down, the second redirects to the file.
        with site({'/download/x': page, '/download/x/from/a': 503, '/download/x/from/b': '/file.7z', '/file.7z': archive}) as asked:
            path = msdos_download.fetch(images, lambda _: None)
            assert path.read_bytes() == image
            assert asked == ['/download/x', '/download/x/from/a', '/download/x/from/b', '/file.7z'], asked
            assert sorted(path.name for path in images.iterdir()) == ['dos71cd.iso']
            # Kept: no second request. A damaged one is downloaded again.
            assert msdos_download.fetch(images, lambda _: None) == path and len(asked) == 4
            path.write_bytes(image[:-1])
            msdos_download.fetch(images, lambda _: None)
            assert path.read_bytes() == image and len(asked) == 8

        other = folder / 'other'
        with site({'/download/x': page, '/download/x/from/a': archive[:-1], '/download/x/from/b': archive + b'!'}):
            refused(other, 'another file than expected')
        with site({'/download/x': b'<a href="/download/x/from/a">1</a>', '/download/x/from/a': 'http://example.invalid/x'}):
            refused(other, 'not encrypted')
        with site({'/download/x': b'Down for maintenance'}):
            refused(other, 'names no download')
        with site({'/download/x': 500}):
            refused(other, 'Internal Server Error')
        assert not other.exists()

        # Volkov Commander: kept as well, and only the pinned files are taken.
        def packed_files(**files):
            data = io.BytesIO()
            with zipfile.ZipFile(data, 'w') as made:
                for name, text in files.items():
                    made.writestr(name + '.COM', text)
            return data.getvalue()
        files = {'VC.COM': b'commander', 'VCSETUP.COM': b'its setup'}
        msdos_download.COMMANDER_FILES = {name: hashlib.sha256(data).hexdigest() for name, data in files.items()}
        with site({'/vc.zip': packed_files(VC='commander', VCSETUP='its setup', MORE='more')}) as asked:
            for _ in range(2):
                assert msdos_download.fetch_commander(images, lambda _: None) == files and asked == ['/vc.zip'], asked
        for answer, reason in ((packed_files(VC='changed', VCSETUP='its setup'), 'another version'), (packed_files(VC='commander'), 'another version'),
                               (b'no archive', 'another version'), (404, 'Not Found')):
            with site({'/vc.zip': answer}):
                try:
                    msdos_download.fetch_commander(other, lambda _: None)
                except msdos_download.Unavailable as error:
                    assert reason in str(error), error
                else:
                    raise AssertionError(f'no error with: {reason}')
        assert not other.exists()

        # The setup says it with an exit code of its own; the app asks then.
        environment = {**os.environ, 'NEO98_MSDOS_URL': NOWHERE, 'NEO98_DOS_HOME': str(folder / 'home'),
                       'NEO98_OUTPUT_DIR': str(folder / 'out')}
        result = subprocess.run([sys.executable, str(ROOT / 'tools/setup_msdos.py')], env=environment, capture_output=True,
                                text=True, timeout=60)
        assert result.returncode == 3 and 'cannot be downloaded' in result.stderr and '--iso' in result.stderr, result
        assert not (folder / 'home').exists() and not (folder / 'out').exists()
    print('MSDOS DOWNLOAD PASS')


if __name__ == '__main__':
    main()
