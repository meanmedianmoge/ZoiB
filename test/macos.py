"""Check the universal Mac CLI, CoreMIDI transport, release ZIP and SDK."""
import ctypes
import os
from pathlib import Path
import re
import subprocess
import sys
import unittest
from zipfile import ZipFile

from cli import CommandTestCase, OfflineTests


build = Path(sys.argv.pop(1)).resolve()
cli = Path(sys.argv.pop(1)).resolve()
library = build / 'libzoib.dylib'
src = Path(__file__).resolve().parents[1] / 'src'
header = src / 'host/libzoib/include/zoib.h'


class SDK(unittest.TestCase):
    def test_exports(self):
        slices = subprocess.check_output(['lipo', '-archs', library], text=True).split()
        self.assertCountEqual(slices, ['arm64', 'x86_64'])
        declarations = header.read_text()
        expected = set(re.findall(r'^ZOIB_API [^;()]*?\b(zoib_\w+)\(', declarations, re.M))
        self.assertEqual(len(expected), declarations.count('\nZOIB_API '))
        self.assertTrue({'zoib_abi_version', 'zoib_compile', 'zoib_compiled_free',
                         'zoib_metrics', 'zoib_patch_meter', 'zoib_patch_checked_set'} <= expected)
        for arch in slices:
            with self.subTest(arch=arch):
                names = subprocess.check_output(['nm', '-arch', arch, '-gjU', library], text=True)
                self.assertEqual(set(names.splitlines()), {'_' + name for name in expected})

    def test_abi(self):
        sdk = ctypes.CDLL(str(library))
        sdk.zoib_abi_version.restype = ctypes.c_uint
        self.assertEqual(sdk.zoib_abi_version(), 5)


class MacCLI(OfflineTests, CommandTestCase):
    executable = cli

    def test_standalone(self):
        arches = subprocess.check_output(['lipo', '-archs', cli], text=True).split()
        self.assertCountEqual(arches, ['arm64', 'x86_64'])
        subprocess.run(['codesign', '--verify', '--all-architectures', '--strict', cli], check=True)
        for arch in arches:
            load = subprocess.check_output(['otool', '-arch', arch, '-L', cli], text=True)
            self.assertIn('/CoreMIDI.framework/', load)
            for line in load.splitlines()[1:]:
                self.assertTrue(line.strip().startswith(('/usr/lib/', '/System/Library/')), line)

    def test_package(self):
        with ZipFile(cli.with_suffix('.zip')) as bundle:
            name = 'zoib-macos/zoib-macos'
            self.assertCountEqual(bundle.namelist(), [name, 'zoib-macos/LICENSE'])
            self.assertEqual(bundle.read(name), cli.read_bytes())
            self.assertEqual(bundle.getinfo(name).external_attr >> 16, 0o100755)

        sys.path.insert(0, str(src / 'build'))
        self.addCleanup(sys.path.pop, 0)
        import release
        for path in (library, header):
            with self.assertRaises(ValueError):
                release.macos_binary(path)
        thin = self.device.with_name('intel')
        subprocess.run(['lipo', cli, '-thin', 'x86_64', '-output', thin], check=True)
        with self.assertRaises(ValueError):
            release.macos_binary(thin)

    def test_help(self):
        manual = self.cli('manual').stdout
        self.assertIn(b'coremidi:INPUT_ID,OUTPUT_ID', manual)
        self.assertNotIn(b'/dev/snd', manual)
        self.assertNotIn(b'zoib live run', manual)
        self.assertIn(b'type 271 "I/Q"', self.cli('help', 'patch', '271').stdout)
        self.assertIn(b'type 272 "Sync Gate"', self.cli('help', 'patch', '272').stdout)
        self.assertIn(b'type 273 "Buffer"', self.cli('help', 'patch', '273').stdout)
        self.assertIn(b'type 274 "Head"', self.cli('help', 'patch', '274').stdout)
        self.assertIn(b'type 448 "Slope Filter"', self.cli('help', 'patch', '448').stdout)
        self.assertIn(b'coremidi', self.cli('help', 'midi', 'list').stdout)

    def test_addresses(self):
        env = os.environ.copy()
        env.pop('ZOIB_DEV', None)
        result = subprocess.run([cli, 'ping'], env=env, capture_output=True, timeout=3)
        self.assertEqual(result.returncode, 2)
        self.assertIn(b'coremidi:', result.stderr)
        self.cli('midi', 'list', 'jack', status=2)
        self.cli('ping', status=2)  # Invalid ZOIB_DEV from the test harness.
        for address in ('winmm:1,2', 'coremidi:', 'coremidi:1', 'coremidi:1,0', 'coremidi:0,2',
                        'coremidi:1, 2', 'coremidi:1,2,3', 'coremidi:1,2x', 'coremidi:-,2',
                        'coremidi:2147483648,2', 'coremidi:1,-2147483649'):
            with self.subTest(address=address):
                self.assertIn(b'coremidi:', self.cli('--dev', address, 'ping', status=2).stderr)

    def test_virtual_ports(self):
        with subprocess.Popen([build / 'coremidi', '--fixture'], text=True,
                              stdin=subprocess.PIPE, stdout=subprocess.PIPE) as peer:
            try:
                line = peer.stdout.readline()
                if not line and peer.wait(timeout=3) == 77:
                    self.skipTest('CoreMIDI server unavailable')
                source, dest = line.split()
                ports = self.cli('midi', 'list', 'coremidi').stdout.decode()
                self.assertIn(f'input\t{source}\t', ports)
                self.assertIn(f'output\t{dest}\t', ports)
                self.cli('--dev', f'coremidi:{dest},{source}', 'ping', status=1)
                device = f'coremidi:{source},{dest}'
                result = self.cli('--dev', device, 'metrics', 'PoWf.hi')
                self.assertEqual(result.stdout, b'POWF.hits 42\n')
                ping = subprocess.run([cli, '--tries', '1', 'ping'], capture_output=True,
                                      env=dict(os.environ, ZOIB_DEV=device), timeout=5)
                self.assertEqual((ping.returncode, ping.stdout), (0, b'ok\n'), ping.stderr)
                self.cli('--dev', device, '--tries', '1', '--timeout', '0.05', 'ping', status=3)
                self.cli('--dev', device, 'panel', '--channel', '2', 'turn', '-3')
            finally:
                peer.communicate(timeout=4)
            self.assertEqual(peer.returncode, 0)


if __name__ == '__main__':
    unittest.main(verbosity=2)
