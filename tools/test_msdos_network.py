#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The network of a machine started from a disk: an NE2000 and the modem.

Without MS-DOS (needs nasm): a boot sector programs the card and gets an ARP
answer from the router of the host; without the option there is no card.
With the installation disks: MODEM.COM dials a server of this host. With a
folder of the packet driver and mTCP as well (NEO98_MSDOS_NET, with
NE2000.COM, DHCP.EXE and HTGET.EXE; nothing of it is in the repository):
an address by DHCP, a large file from a server of this host byte for byte,
again after a state saved with the driver loaded went into a new process, and
after one saved in the middle of a download, whose connection is gone.

    NEO98_MSDOS_NET=.../NET build/analysis-venv/bin/python tools/test_msdos_network.py
"""
from concurrent.futures import ThreadPoolExecutor
import http.server
import os
from pathlib import Path
import random
import shutil
import socketserver
import subprocess
import sys
import tempfile
import threading
import time

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
import msdos_images    # noqa: E402
import setup_msdos    # noqa: E402
from native_app import build_dos_tool    # noqa: E402

CARD = ('--option', 'neo98_network_card=ne2000')
PROMPT = 'Now you are in MS-DOS 7.10 prompt'
TOOLS = ('NE2000.COM', 'DHCP.EXE', 'HTGET.EXE')
DATA = random.Random(2000).randbytes(1_000_001)


class Files(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        self.send_response(200)
        self.send_header('Content-Length', str(len(DATA)))
        self.end_headers()
        try:
            for at in range(0, len(DATA), 20000):
                self.wfile.write(DATA[at:at + 20000])
                if self.path == '/slow':
                    time.sleep(0.1)
        except OSError:
            pass

    def log_message(self, *arguments):
        pass


class Capitals(socketserver.StreamRequestHandler):
    def handle(self):
        self.wfile.write(self.rfile.readline().upper())


def serve(server):
    threading.Thread(target=server.serve_forever, daemon=True).start()
    return server.server_address[1]


def nasm(name):
    return subprocess.run(['nasm', '-f', 'bin', str(ROOT / 'tools' / name), '-o', '/dev/stdout'], check=True, capture_output=True).stdout


def main():
    if not shutil.which('nasm'):
        print('SKIP: needs nasm')
        return 77
    def run(binary, *arguments):
        result = subprocess.run([str(binary), '--seconds', '25', *map(str, arguments)], capture_output=True, text=True, errors='replace',
                                timeout=100, cwd=ROOT)
        output = result.stdout + result.stderr
        assert result.returncode == 0 and 'Sanitizer' not in output and 'runtime error' not in output, f'{result.returncode}\n{output}'
        return output

    checked = build_dos_tool(name='msdos-run-sanitized', sanitized=True)
    left_out = []
    with tempfile.TemporaryDirectory() as folder, ThreadPoolExecutor() as pool:
        folder = Path(folder)
        image = folder / 'arp.img'
        image.write_bytes(nasm('dos_guest/arp_fixture.asm').ljust(1474560, b'\0'))
        jobs = [pool.submit(run, checked, '--boot', 'A', '--floppy-read-only', image, *CARD, '--expect', 'ARP ANSWER 52550A000202')]
        without = pool.submit(run, checked, '--boot', 'A', '--floppy-read-only', image, '--wait', '1500', '--screen', 'none')
        if all((msdos_images.FOLDER / f'disk{number}.img').is_file() for number in (1, 2)):
            originals = msdos_images.disks()
            binary = build_dos_tool()
            disk = folder / 'c.img'
            setup_msdos.make_disk(disk)
            placed = setup_msdos.layout(*(msdos_images.package(path, number) for number, path in enumerate(originals, 1)))
            placed['/MODEM.COM'] = nasm('dos_modem_fixture.asm')
            setup_msdos.copy_files(disk, placed, folder)
            setup_msdos.boot_records(binary, originals[0], disk, folder)
            capitals = serve(socketserver.ThreadingTCPServer(('127.0.0.1', 0), Capitals))
            jobs.append(pool.submit(run, binary, '--boot', 'C', '--disk-read-only', disk, '--option', 'neo98_modem=com1', '--expect', PROMPT,
                                    '--type', f'cls{{ENTER}}modem 127.0.0.1:{capitals}{{ENTER}}', '--wait', '4000',
                                    '--type', 'type c:\\modem.txt{ENTER}', '--expect', 'HELLO'))
            tools = Path(os.environ.get('NEO98_MSDOS_NET') or '/nonexistent')
            if all((tools / name).is_file() for name in TOOLS):
                def network():
                    machine = folder / 'machine'
                    shared = machine / 'share'
                    shared.mkdir(parents=True)
                    own = machine / 'c.img'
                    if subprocess.run(['cp', '-c', disk, own], capture_output=True).returncode:
                        subprocess.run(['cp', disk, own], check=True)
                    for name in TOOLS:
                        shutil.copyfile(tools / name, shared / name)
                    (shared / 'TCP.CFG').write_text('PACKETINT 0x60\r\nHOSTNAME DOS\r\nMTU 1500\r\n', newline='')
                    web = serve(http.server.ThreadingHTTPServer(('127.0.0.1', 0), Files))
                    (shared / 'GET.BAT').write_text(f'@htget -o %2 http://10.0.2.2:{web}/%1\r\n@echo GET %2 DONE\r\n', newline='')
                    run(binary, '--boot', 'C', '--disk', own, '--share', shared, *CARD, '--expect', PROMPT,
                        '--type', 'cls{ENTER}h:{ENTER}set mtcpcfg=h:\\tcp.cfg{ENTER}ne2000 0x60 10 0x300{ENTER}', '--expect', '52:54:00:12:34:56',
                        '--type', 'cls{ENTER}dhcp{ENTER}', '--expect', '10.0.2.15',
                        '--type', 'cls{ENTER}get file one.bin{ENTER}', '--expect', 'GET one.bin DONE', '--save', 'loaded',
                        '--type', 'cls{ENTER}get slow part.bin{ENTER}', '--wait', '2500', '--save', 'middle')
                    assert (shared / 'ONE.BIN').read_bytes() == DATA, 'the download differs'
                    run(binary, '--state', machine / 'states/loaded', '--type', 'cls{ENTER}get file two.bin{ENTER}', '--expect', 'GET two.bin DONE')
                    assert (shared / 'TWO.BIN').read_bytes() == DATA, 'the download after a load differs'
                    run(binary, '--state', machine / 'states/middle', '--expect', 'GET part.bin DONE',
                        '--type', 'cls{ENTER}get file three.bin{ENTER}', '--expect', 'GET three.bin DONE')
                    assert (shared / 'THREE.BIN').read_bytes() == DATA, 'no download after a broken one'
                jobs.append(pool.submit(network))
            else:
                left_out.append('no packet driver in NEO98_MSDOS_NET')
        else:
            left_out.append('no installation disks')
        for job in jobs:
            job.result()
        assert 'ARP ANSWER' not in without.result(), 'a network card nobody asked for'
    print('MSDOS NETWORK PASS' + (f' ({", ".join(left_out)})' if left_out else ''))
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
