# SPDX-License-Identifier: GPL-2.0-or-later
"""What a package of a program needs on macOS and on Linux: its icon, the
libraries it links, its version. For tools/msdos_app.py."""
import hashlib
import os
from pathlib import Path
import shutil
import struct
import subprocess
import urllib.request
import zlib

ROOT = Path(__file__).resolve().parents[1]
SYSTEM_PREFIXES = ('/usr/lib/', '/System/')


# --- The icon -------------------------------------------------------------

class Canvas:
    def __init__(self, size):
        self.size = size
        self.rows = [bytearray(size * 4) for _ in range(size)]

    def span(self, y, x0, x1, colour):
        if 0 <= y < self.size:
            x0, x1 = max(0, int(x0)), min(self.size, int(x1))
            if x1 > x0:
                self.rows[y][x0 * 4:x1 * 4] = bytes(colour) * (x1 - x0)

    def rect(self, x0, y0, x1, y1, colour):
        for y in range(int(y0), int(y1)):
            self.span(y, x0, x1, colour)

    def rounded(self, x0, y0, x1, y1, radius, top, bottom):
        """A rounded rectangle with a vertical gradient from `top` to `bottom`."""
        height = y1 - y0
        for y in range(int(y0), int(y1)):
            t = (y - y0) / max(1, height - 1)
            colour = tuple(int(a + (b - a) * t) for a, b in zip(top, bottom)) + (255,)
            inset = 0
            if y < y0 + radius:
                d = y0 + radius - y - 0.5
                inset = radius - (radius * radius - d * d) ** 0.5
            elif y >= y1 - radius:
                d = y - (y1 - radius) + 0.5
                inset = radius - (radius * radius - d * d) ** 0.5
            self.span(y, x0 + inset, x1 - inset, colour)

    def png(self, path):
        raw = b''.join(b'\0' + bytes(row) for row in self.rows)

        def chunk(kind, data):
            body = kind + data
            return struct.pack('>I', len(data)) + body + struct.pack('>I', zlib.crc32(body))
        Path(path).write_bytes(b'\x89PNG\r\n\x1a\n'
                               + chunk(b'IHDR', struct.pack('>IIBBBBB', self.size, self.size, 8, 6, 0, 0, 0))
                               + chunk(b'IDAT', zlib.compress(raw, 6)) + chunk(b'IEND', b''))


def build_icon(target, work, draw):
    shutil.rmtree(work, ignore_errors=True)
    iconset = work / 'Neo-DOS.iconset'
    iconset.mkdir(parents=True)
    master = work / 'icon-2048.png'
    draw(master)
    for points in (16, 32, 128, 256, 512):
        for factor in (1, 2):
            pixels = points * factor
            name = f'icon_{points}x{points}' + ('@2x' if factor == 2 else '') + '.png'
            subprocess.run(['/usr/bin/sips', '-z', str(pixels), str(pixels), str(master), '--out', str(iconset / name)],
                           check=True, capture_output=True)
    subprocess.run(['/usr/bin/iconutil', '-c', 'icns', str(iconset), '-o', str(target)], check=True)
    shutil.rmtree(work, ignore_errors=True)
    return target


# --- Libraries -------------------------------------------------------------

def tool(*command):
    return subprocess.run(command, check=True, capture_output=True, text=True).stdout


def dependencies(binary):
    """The libraries `otool -L` names, without the binary's own id."""
    lines = tool('otool', '-L', str(binary)).splitlines()[1:]
    names = [line.strip().split(' (')[0] for line in lines if line.strip()]
    own = tool('otool', '-D', str(binary)).splitlines()[1:]
    return [name for name in names if name not in own]


def rpaths(binary):
    out, lines = [], tool('otool', '-l', str(binary)).splitlines()
    for index, line in enumerate(lines):
        if 'LC_RPATH' in line:
            out.append(lines[index + 2].strip().split(' ', 1)[1].rsplit(' (offset', 1)[0])
    return out


def resolve(name, binary, executable):
    """The file behind an install name of `binary`."""
    if name.startswith('@rpath/'):
        for base in rpaths(binary) + rpaths(executable):
            base = base.replace('@loader_path', str(Path(binary).parent)).replace('@executable_path',
                                                                                 str(Path(executable).parent))
            candidate = Path(base) / name[len('@rpath/'):]
            if candidate.exists():
                return candidate.resolve()
        raise RuntimeError(f'{binary}: cannot find {name} in its rpaths')
    if name.startswith('@loader_path/'):
        return (Path(binary).parent / name[len('@loader_path/'):]).resolve()
    if name.startswith('@executable_path/'):
        return (Path(executable).parent / name[len('@executable_path/'):]).resolve()
    return Path(name).resolve()


def sdl3_library(sdl2):
    """sdl2-compat opens SDL3 at run time, first as @loader_path/libSDL3.dylib."""
    if b'@loader_path/libSDL3.dylib' not in Path(sdl2).read_bytes():
        return None
    for base in [*(p.replace('@loader_path', str(Path(sdl2).parent)) for p in rpaths(sdl2)),
                 '/opt/homebrew/opt/sdl3/lib', '/usr/local/opt/sdl3/lib', '/opt/homebrew/lib', '/usr/local/lib']:
        candidate = Path(base) / 'libSDL3.dylib'
        if candidate.exists():
            return candidate.resolve()
    raise RuntimeError('sdl2-compat needs libSDL3.dylib and it was not found; brew install sdl3')


def collect_libraries(executable, frameworks, extra=()):
    """Copy every non-system library the program and its libraries name into
    `frameworks`. Returns {original install name or path: bundled file name}."""
    bundled = {}       # resolved source -> name in Frameworks
    renames = {}       # consumer (bundled path) -> [(old name, new name)]
    queue = [(Path(executable), Path(executable))]
    seen = set()

    def add(source, name=None):
        source = Path(source).resolve()
        if source not in bundled:
            bundled[source] = name or source.name
            target = frameworks / bundled[source]
            shutil.copyfile(source, target)
            target.chmod(0o755)
            queue.append((source, target))
        return bundled[source]

    for source, name in extra:
        add(source, name)
    while queue:
        source, target = queue.pop(0)
        if target in seen:
            continue
        seen.add(target)
        for name in dependencies(source):
            if name.startswith(SYSTEM_PREFIXES):
                continue
            library = resolve(name, source, executable)
            renames.setdefault(target, []).append((name, add(library)))
            if library.name.startswith('libSDL2'):
                sdl3 = sdl3_library(library)
                if sdl3:
                    add(sdl3, 'libSDL3.dylib')
    return bundled, renames


def fix_install_names(program, frameworks, renames):
    for library in sorted(frameworks.iterdir()):
        subprocess.run(['install_name_tool', '-id', f'@rpath/{library.name}', str(library)],
                       check=True, capture_output=True)
        for path in rpaths(library):
            subprocess.run(['install_name_tool', '-delete_rpath', path, str(library)], check=True, capture_output=True)
        subprocess.run(['install_name_tool', '-add_rpath', '@loader_path', str(library)], check=True, capture_output=True)
    for consumer, changes in renames.items():
        consumer = program if consumer.name == Path(program).name and consumer.parent != frameworks else consumer
        for old, new in changes:
            subprocess.run(['install_name_tool', '-change', old, f'@rpath/{new}', str(consumer)],
                           check=True, capture_output=True)
    for path in rpaths(program):
        subprocess.run(['install_name_tool', '-delete_rpath', path, str(program)], check=True, capture_output=True)
    subprocess.run(['install_name_tool', '-add_rpath', '@executable_path/../Frameworks', str(program)],
                   check=True, capture_output=True)


# --- The bundle ------------------------------------------------------------

def minimum_macos(path):
    """The oldest macOS a Mach-O file names, as (major, minor, patch): the
    minos of LC_BUILD_VERSION or the version of LC_VERSION_MIN_MACOSX, of a
    universal file the newest among its parts. None for any other file."""
    data = Path(path).read_bytes()
    if data[:4] == b'\xca\xfe\xba\xbe':
        count = struct.unpack_from('>I', data, 4)[0]
        starts = [struct.unpack_from('>I', data, 8 + 20 * index + 8)[0] for index in range(count)]
    else:
        starts = [0]
    found = []
    for start in starts:
        if data[start:start + 4] != b'\xcf\xfa\xed\xfe':
            continue
        commands, at = struct.unpack_from('<I', data, start + 16)[0], start + 32
        for _ in range(commands):
            command, size, first, second = struct.unpack_from('<4I', data, at)
            # LC_BUILD_VERSION names the platform first, 1 for macOS.
            value = second if command == 0x32 and first == 1 else first if command == 0x24 else None
            if value is not None:
                found.append((value >> 16, value >> 8 & 255, value & 255))
            at += size
    return max(found, default=None)


def app_minimum(folder):
    """The oldest macOS an app may name, such as '15.0': the major version of
    the newest its files name. The libraries are those of the machine that
    builds the app, so its macOS decides, and the app said 13 while they were
    made for 15. The version behind the point does not count: macOS starts such a file all
    the same; it compares only what the app names."""
    versions = [version for path in Path(folder).rglob('*') if path.is_file() and not path.is_symlink()
                and (version := minimum_macos(path))]
    if not versions:
        raise RuntimeError(f'{folder}: no program of macOS')
    return f'{max(versions)[0]}.0'


def release_version():
    """The newest release tag reachable from HEAD (v0.2.0 gives 0.2.0); 0.0 for a checkout without tags."""
    try:
        tag = subprocess.check_output(['git', 'describe', '--tags', '--abbrev=0', '--match', 'v[0-9]*'],
                                      cwd=ROOT, text=True, stderr=subprocess.DEVNULL).strip()
    except (OSError, subprocess.CalledProcessError):
        return '0.0'
    return tag[1:]


def revision():
    try:
        return subprocess.check_output(['git', 'rev-parse', '--short', 'HEAD'], cwd=ROOT, text=True).strip()
    except (OSError, subprocess.CalledProcessError):
        return 'unknown'


def signing_identity():
    """Use ad hoc signing unless the builder explicitly selects an identity.

    Do not include a developer's personal certificate merely because it is
    available in their login keychain.
    """
    return os.environ.get('NEODOS_SIGN_IDENTITY') or '-'


# --- Linux -----------------------------------------------------------------

# Libraries every desktop Linux provides. Bundling them would tie the package to
# the build machine's graphics stack (libstdc++ and the Mesa drivers, for one).
DESKTOP_LIBRARIES = (
    'linux-vdso', 'ld-linux', 'libc.so', 'libm.so', 'libdl.so', 'libpthread.so', 'librt.so', 'libresolv.so',
    'libutil.so', 'libstdc++', 'libgcc_s', 'libatomic', 'libgtk-3', 'libgdk', 'libatk', 'libatspi', 'libcairo',
    'libpango', 'libharfbuzz', 'libfontconfig', 'libfreetype', 'libglib-2', 'libgobject', 'libgio', 'libgmodule',
    'libX', 'libxcb', 'libxkbcommon', 'libwayland', 'libdbus', 'libsystemd', 'libGL', 'libEGL', 'libOpenGL',
    'libvulkan', 'libdrm', 'libgbm', 'libasound', 'libpulse', 'libepoxy', 'libfribidi', 'libthai', 'libdatrie',
    'libgraphite2', 'libpng16', 'libz.so', 'libexpat', 'libffi', 'libpcre2', 'libmount', 'libblkid',
    'libselinux', 'libbrotli', 'libbz2', 'liblcms2', 'libpixman', 'libglycin', 'libseccomp', 'libuuid',
    'libudev', 'libinput', 'libgudev', 'libevdev', 'libmtdev', 'libwacom', 'libmvec')


def bundle_libraries(binaries, libraries):
    """Copy what the programs link beyond the desktop (SDL 2, for one) into
    usr/lib/neo-dos and let them find it there."""
    pending, done = list(binaries), set()
    while pending:
        binary = pending.pop()
        if binary in done: continue
        done.add(binary)
        listing = subprocess.run(['ldd', str(binary)], capture_output=True, text=True).stdout
        located = {}
        for line in listing.splitlines():
            name, arrow, location = line.strip().partition(' => ')
            if arrow: located[name] = location.split(' (')[0].strip()
        # Only what this file names itself: what a desktop library needs comes
        # with the desktop.
        needed = subprocess.run(['patchelf', '--print-needed', str(binary)], capture_output=True, text=True,
                                check=True).stdout.split()
        for name in needed:
            if name.startswith(DESKTOP_LIBRARIES): continue
            location = located.get(name, 'not found')
            if location == 'not found': raise RuntimeError(f'{binary.name}: {name} not found')
            target = libraries / name
            if not target.exists():
                shutil.copy2(Path(location).resolve(), target); target.chmod(0o755)
                pending.append(target)
    for binary in done:
        rpath = '$ORIGIN' if binary.parent == libraries else '$ORIGIN/../lib/neo-dos'
        subprocess.run(['patchelf', '--set-rpath', rpath, str(binary)], check=True)


# The program at the head of an AppImage: it mounts the package that follows
# it in the file and starts AppRun (https://github.com/AppImage/type2-runtime,
# MIT). It is linked statically and brings its own FUSE and squashfs code, so
# the file starts on a system that has only fusermount.
APPIMAGE_RUNTIME = {
    'url': 'https://github.com/AppImage/type2-runtime/releases/download/20251108/runtime-x86_64',
    'sha256': '2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d',
    'revision': 'dd6cebedcbddde9c82f89b011e8e1d40b6e43868',
}


def appimage(appdir, out):
    """The AppDir as one file to download and start: the runtime, then the
    folder as a squashfs image. The same input gives the same bytes."""
    if not shutil.which('mksquashfs'): raise RuntimeError('The AppImage needs mksquashfs (squashfs-tools).')
    cache = ROOT / 'build/release-downloads' / (APPIMAGE_RUNTIME['sha256'] + '.appimage-runtime')
    cache.parent.mkdir(parents=True, exist_ok=True)
    if not cache.exists():
        with urllib.request.urlopen(APPIMAGE_RUNTIME['url'], timeout=120) as response: data = response.read()
        if hashlib.sha256(data).hexdigest() != APPIMAGE_RUNTIME['sha256']:
            raise RuntimeError('AppImage runtime checksum mismatch')
        temporary = cache.with_name(cache.name + f'.{os.getpid()}')
        temporary.write_bytes(data); temporary.replace(cache)
    runtime = cache.read_bytes()
    if hashlib.sha256(runtime).hexdigest() != APPIMAGE_RUNTIME['sha256']:
        raise RuntimeError('Cached AppImage runtime checksum mismatch')
    image = ROOT / f'build/.Neo-DOS-{os.getpid()}.squashfs'
    try:
        subprocess.run(['mksquashfs', str(appdir), str(image), '-root-owned', '-noappend', '-no-xattrs',
                        '-comp', 'zstd', '-Xcompression-level', '19', '-b', '1M',
                        '-mkfs-time', '0', '-all-time', '0', '-quiet', '-no-progress'], check=True)
        temporary = out.with_name(out.name + f'.{os.getpid()}')
        temporary.write_bytes(runtime + image.read_bytes()); temporary.chmod(0o755); temporary.replace(out)
    finally:
        image.unlink(missing_ok=True)
    print(f'AppImage: {out}')
    return out
