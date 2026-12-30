# SPDX-License-Identifier: GPL-2.0-or-later
"""The installation CD of MS-DOS 7.1 from WinWorld, for the setup.

The page of the download names its mirrors; the first that sends the archive
with the pinned SHA-256 is enough. The image is kept in a folder, so that the
site is asked only once. NEO98_MSDOS_URL is another page (tests).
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

PAGE = 'https://winworldpc.com/download/40c2bd6b-6618-c39a-11c3-a4e284a2c3a5'
ARCHIVE = 'dd6f7867ce65887d244259ba45008d60858ae72883eb2ddf44162366728e1d76'
IMAGE = '522ab8d624ee31f295d51a90a721eb5817c5255abd4e0fd5f352dc5c7f80adaa'
# Python has no reader for 7z, but this one archive is known to the byte: after
# a header of 32 bytes comes one LZMA stream with the image of the CD and two notes.
HEADER, SIZE = 32, 9455616
FILTER = {'id': lzma.FILTER_LZMA1, 'dict_size': 16 << 20, 'lc': 3, 'lp': 0, 'pb': 2}
LARGEST = 32 << 20
TIMEOUT = 20
# Where the certificate authorities are when the Python of the app, built for
# another system, does not find them by itself. macOS has the first one.
AUTHORITIES = ('/etc/ssl/cert.pem', '/etc/ssl/certs/ca-certificates.crt', '/etc/pki/tls/certs/ca-bundle.crt',
               '/etc/ssl/ca-bundle.pem', '/etc/pki/ca-trust/extracted/pem/tls-ca-bundle.pem')


class Unavailable(RuntimeError):
    """The site does not give the CD; the person has to."""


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


def download():
    """The contents of the image."""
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
            return lzma.LZMADecompressor(lzma.FORMAT_RAW, filters=[FILTER]).decompress(archive[HEADER:], SIZE)
        reason = 'it sent another file than expected'
    raise Unavailable(f'The installation CD of MS-DOS 7.1 cannot be downloaded from {site}: {reason}')


def fetch(folder, report):
    """The path of the image in `folder`, downloaded unless it is there."""
    path = Path(folder) / 'dos71cd.iso'
    if not path.is_file() or hashlib.sha256(path.read_bytes()).hexdigest() != IMAGE:
        report('Downloading the installation CD')
        image = download()
        path.parent.mkdir(parents=True, exist_ok=True)
        partial = path.with_name(path.name + '.new')
        partial.write_bytes(image)
        os.replace(partial, path)
    return path
