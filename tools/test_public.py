#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Run the tests side by side and print one line for each.

    python3 tools/test_public.py                 every test, 4 at a time
    python3 tools/test_public.py --only msdos    tests whose file name contains 'msdos'
    python3 tools/test_public.py --list          the selected tests, without running them

This is what CI runs. A test that ends with code 77 has skipped itself. The
programs are built first, so the tests only reuse them. A test that takes
longer than --timeout is stopped, and its log says where it was.
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import signal
import subprocess
import sys
import time

TOOLS = Path(__file__).resolve().parent
sys.path.insert(0, str(TOOLS))
import build_env  # noqa: E402


def run(script, logs, timeout):
    started, log = time.monotonic(), logs / (script.stem + '.log')
    environment = {'SDL_VIDEODRIVER': 'dummy', **build_env.tool_environment(), 'PYTHONUNBUFFERED': '1', 'PYTHONFAULTHANDLER': '1'}
    with log.open('wb') as output:
        process = subprocess.Popen([sys.executable, str(script)], cwd=build_env.ROOT, env=environment, stdin=subprocess.DEVNULL,
                                   stdout=output, stderr=subprocess.STDOUT, start_new_session=True)
        try:
            code = process.wait(timeout)
        except subprocess.TimeoutExpired:
            process.send_signal(signal.SIGABRT)  # Python writes its stack into the log
            time.sleep(2)
            try:
                os.killpg(process.pid, signal.SIGKILL)  # and what the test has started
            except ProcessLookupError:
                pass
            process.wait()
            code = None
    status = {0: 'PASS', 77: 'SKIP', None: 'TIMEOUT'}.get(code, 'FAIL')
    lines = [line for line in log.read_text(errors='replace').splitlines() if line.strip()] or ['no output']
    print(f'{status:8}{time.monotonic() - started:6.1f}s  {script.name}  {lines[-1][:110]}', flush=True)
    return status, log


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--jobs', type=int, default=4, help='tests at the same time (default 4)')
    parser.add_argument('--timeout', type=int, default=300, help='seconds for one test (default 300)')
    parser.add_argument('--only', action='append', default=[], help='substring of a test file name; repeatable')
    parser.add_argument('--list', action='store_true', help='print the selected tests and stop')
    options = parser.parse_args()
    selected = [path for path in sorted(TOOLS.glob('test_*.py')) if path != Path(__file__).resolve()
                and (not options.only or any(part in path.name for part in options.only))]
    if options.list:
        print('\n'.join(path.name for path in selected))
        return 0
    if not selected:
        parser.error('no test matches --only')
    from native_app import build_dos_host, build_dos_setup, build_dos_tool
    build_dos_tool()
    build_dos_tool(name='msdos-run-sanitized', sanitized=True)
    build_dos_setup()
    build_dos_host()
    build_dos_host(sanitized=True)
    logs = build_env.output_directory('public-tests')
    with ThreadPoolExecutor(max(1, options.jobs)) as pool:
        results = list(pool.map(lambda script: run(script, logs, options.timeout), selected))
    failed = [log for status, log in results if status not in ('PASS', 'SKIP')]
    for log in failed:
        print(f'\n--- {log}\n' + '\n'.join(log.read_text(errors='replace').splitlines()[-40:]))
    print(f'\n{len(results)} tests, {sum(status == "SKIP" for status, _ in results)} skipped, {len(failed)} failed')
    return 1 if failed else 0


if __name__ == '__main__':
    raise SystemExit(main())
