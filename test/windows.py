"""Offline Windows CLI and mock WinMM checks. Run make -C src test-windows."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

from cli import OfflineTests


cli, mock = (Path(arg).resolve() for arg in sys.argv[1:])
launcher = []
if os.name != 'nt':
    launcher = [shutil.which('wine64') or shutil.which('wine') or '/usr/lib/wine/wine64']

with tempfile.TemporaryDirectory() as tmp:
    env = dict(os.environ, WINEPREFIX=tmp + '/prefix', WINEDEBUG='-all',
               WINEDLLOVERRIDES='mscoree,mshtml=')
    env.pop('DISPLAY', None)
    env.pop('ZOIB_DEV', None)

    def invoke(exe, *args, status=0):
        p = subprocess.run([*launcher, exe, *args], env=env, cwd=tmp, timeout=60,
                           stdin=subprocess.DEVNULL, capture_output=True)
        if p.returncode != status:
            raise RuntimeError((exe, args, p.returncode, p.stdout, p.stderr))
        return p

    def run(exe, *args, status=0):
        return invoke(exe, *args, status=status).stdout

    class WindowsOffline(OfflineTests, unittest.TestCase):
        device = Path(tmp) / 'midi'

        def cli(self, *args, status=0):
            # Run from the fixture directory under both Wine and native Windows.
            args = [f'.\\{arg.name}' if isinstance(arg, Path) else arg for arg in args]
            return invoke(cli, *args, status=status)

    help_text = run(cli, '--help')
    assert b'winmm:INPUT_ID,OUTPUT_ID' in help_text and b'raw port' not in help_text
    assert b'[winmm]' in run(cli, 'midi', 'list', '-h')
    assert b'--format' in run(cli, 'panel', 'display', '-f', 'y4m', '-h')
    assert b'JACK' not in run(cli, 'help', 'patch', 'session')
    manual = run(cli, 'manual')
    assert b'zoib nam compile' in manual and b'zoib live' not in manual
    assert b'zoib ir compile' in manual and b'--peak-db' in manual
    assert b'winmm:2,10' in manual and b'/dev/snd' not in manual
    assert b'\r' not in manual and b'JACK' not in manual
    run(cli, 'live', 'list', status=2)
    run(cli, 'midi', 'list', 'jack', status=2)
    assert b'zoib metrics [options] [<filter>]' in manual
    run(cli, 'ping', status=2)
    run(cli, '-d', 'winmm:1,x', 'ping', status=2)
    result = run(mock, '-v')
    assert result.startswith(b'\x00\n\r\x1a\xff') and result.endswith(b'passed\n')
    print(result[5:].decode().strip())

    suite = unittest.defaultTestLoader.loadTestsFromTestCase(WindowsOffline)
    if not unittest.TextTestRunner().run(suite).wasSuccessful():
        sys.exit(1)
