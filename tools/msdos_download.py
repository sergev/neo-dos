# SPDX-License-Identifier: GPL-2.0-or-later
"""The two installation disks of MS-DOS 7.1 from WinWorld, for the setup.

The page of the download names its mirrors; the first that sends the archive
with the pinned SHA-256 is enough. The disks are kept in a folder, so that
the site is asked only once. NEO98_MSDOS_URL is another page (tests).
"""
import hashlib
import http.client
import lzma
import os
from pathlib import Path
import re
import ssl
import urllib.parse
import urllib.request

PAGE = 'https://winworldpc.com/download/40c395e2-8093-c2a9-18c3-9a11c3a4efbf'
ARCHIVE = '7645f087d91506e8f8921e6578e9940502708911c97e2a8b628d2bf9811f89d4'
# Python has no reader for 7z, but this one archive is known to the byte: after
# a header of 32 bytes comes one LZMA stream with disk 1, disk 2 and a note.
HEADER, PACKED = 32, 2742528
FILTER = {'id': lzma.FILTER_LZMA1, 'dict_size': 3 << 20, 'lc': 3, 'lp': 0, 'pb': 2}
DISK = 1474560
LARGEST = 16 << 20
TIMEOUT = 20
# Where the certificate authorities are when the Python of the app, built for
# another system, does not find them by itself. macOS has the first one.
AUTHORITIES = ('/etc/ssl/cert.pem', '/etc/ssl/certs/ca-certificates.crt', '/etc/pki/tls/certs/ca-bundle.crt',
               '/etc/ssl/ca-bundle.pem', '/etc/pki/ca-trust/extracted/pem/tls-ca-bundle.pem')


class Unavailable(RuntimeError):
    """The site does not give the disks; the person has to."""


def check(address):
    """HTTPS, or a server on this machine (the tests)."""
    parts = urllib.parse.urlsplit(address)
    if parts.scheme != 'https' and not (parts.scheme == 'http' and parts.hostname == '127.0.0.1'):
        raise OSError('the address is not encrypted')


class Redirects(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, request, file, code, message, headers, address):
        check(address)
        return super().redirect_request(request, file, code, message, headers, address)


def get(address):
    check(address)
    context = ssl.create_default_context()
    if not context.cert_store_stats().get('x509_ca'):
        for path in AUTHORITIES:
            if os.path.isfile(path):
                context.load_verify_locations(cafile=path)
                break
    opener = urllib.request.build_opener(Redirects, urllib.request.HTTPSHandler(context=context))
    with opener.open(address, timeout=TIMEOUT) as response:
        return response.read(LARGEST)


def unpack(archive):
    data = lzma.LZMADecompressor(lzma.FORMAT_RAW, filters=[FILTER]).decompress(archive[HEADER:HEADER + PACKED], 2 * DISK)
    return data[:DISK], data[DISK:]


def download():
    """The contents of disk 1 and disk 2."""
    page = os.environ.get('NEO98_MSDOS_URL') or PAGE
    site = urllib.parse.urlsplit(page).hostname
    try:
        text = get(page).decode('utf-8', 'replace')
        mirrors = re.findall(r'href="([^"]*/download/[^"]*/from/[^"]*)"', text)
        reason = 'its page names no download'
    except (OSError, http.client.HTTPException, ValueError) as error:
        mirrors, reason = [], getattr(error, 'reason', None) or error
    for mirror in mirrors:
        try:
            archive = get(urllib.parse.urljoin(page, mirror))
        except (OSError, http.client.HTTPException, ValueError) as error:
            reason = getattr(error, 'reason', None) or error
            continue
        if hashlib.sha256(archive).hexdigest() == ARCHIVE:
            return unpack(archive)
        reason = 'it sent another file than expected'
    raise Unavailable(f'The installation disks cannot be downloaded from {site}: {reason}')


def fetch(folder, known, report):
    """The paths of both disks in `folder`, downloaded unless they are there.
    `known` has the SHA-256 of the right ones: {1: {...}, 2: {...}}."""
    paths = {number: Path(folder) / f'disk{number}.img' for number in (1, 2)}
    if all(path.is_file() and hashlib.sha256(path.read_bytes()).hexdigest() in known[number] for number, path in paths.items()):
        return list(paths.values())
    report('Downloading the installation disks')
    disks = download()
    Path(folder).mkdir(parents=True, exist_ok=True)
    for path, data in zip(paths.values(), disks):
        partial = path.with_name(path.name + '.new')
        partial.write_bytes(data)
        os.replace(partial, path)
    return list(paths.values())
