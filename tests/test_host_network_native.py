#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Host unit tests for the network of a DOS machine: src/machine/ethernet.h,
the router behind its packet driver (DHCP, BOOTP, ARP, ICMP echo, DNS, UDP and TCP
against servers of this host, TCP with lost segments), and
src/machine/modem.h, the modem on its COM port (AT commands, dialing a
server of this host, +++, hanging up). Under ASan/UBSan.

    python3 tests/test_host_network_native.py
"""
from pathlib import Path
import os
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
import build_env  # noqa: E402

out = build_env.output_directory('host-network')
env = {**os.environ, 'UBSAN_OPTIONS': 'halt_on_error=1:print_stacktrace=1', 'ASAN_OPTIONS': 'halt_on_error=1'}
for name in ('host-ethernet', 'host-modem'):
    run = subprocess.run([str(build_env.program(f'test-{name}'))], env=env, capture_output=True, text=True, timeout=180)
    (out / f'{name}-run.log').write_text(run.stdout + run.stderr)
    if run.returncode:
        print(run.stdout + run.stderr)
    run.check_returncode()
    print(run.stdout.strip())
