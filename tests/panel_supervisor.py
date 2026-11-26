#!/usr/bin/env python3
"""Exercise panel crash recovery and cleanup without a desktop or system bus."""
import os
from pathlib import Path
import signal
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]


def eventually(check, timeout=7):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if check():
            return
        time.sleep(.05)
    raise AssertionError('Supervisor did not reach the expected state')


with tempfile.TemporaryDirectory(prefix='field-panel-test-') as directory:
    base = Path(directory)
    fake = base / 'panel'
    fake.write_text(f'#!{sys.executable}\n' + '''import os, pathlib, signal, sys
base = pathlib.Path(os.environ['FIELD_SIGNAL_RUN_DIR'])
with (base / 'starts').open('a') as log:
    log.write(str(os.getpid()) + '\\n')
if len((base / 'starts').read_text().splitlines()) == 1:
    sys.exit(7)
signal.pause()
''')
    fake.chmod(0o700)
    env = os.environ.copy()
    env.update(FIELD_SIGNAL_PANEL=str(fake), FIELD_SIGNAL_RUN_DIR=str(base))
    with (base / 'supervisor.log').open('w') as log:
        process = subprocess.Popen([str(ROOT / 'scripts/panel-supervise')], env=env,
                                   stdout=log, stderr=log, start_new_session=True)
        def starts():
            path = base / 'starts'
            return path.read_text().splitlines() if path.exists() else []
        try:
            eventually(lambda: len(starts()) >= 2)
            assert process.poll() is None
            second = int(starts()[-1])
            eventually(lambda: (base / 'panel.pid').exists()
                       and (base / 'panel.pid').read_text().strip() == str(second))
            os.kill(second, signal.SIGKILL)
            eventually(lambda: len(starts()) >= 3)
            third = int(starts()[-1])
            process.terminate()
            assert process.wait(timeout=3) == 0
            assert not (base / 'panel.pid').exists()
            try:
                os.kill(third, 0)
            except ProcessLookupError:
                pass
            else:
                raise AssertionError('Panel survived session cleanup')
            print('Panel restart after exit/crash and session cleanup: OK')
        finally:
            if process.poll() is None:
                os.killpg(process.pid, signal.SIGTERM)
                process.wait(timeout=3)
