"""Check both Mach-O slices and exercise the native one through the SDK."""
import ctypes
from pathlib import Path
import re
import subprocess
import sys
import unittest

from cli import CommandTestCase, CompilerTests


build = Path(sys.argv.pop(1)).resolve()
library = build / 'libzoib.dylib'
header = Path(__file__).resolve().parents[1] / 'src/host/libzoib/include/zoib.h'


class SDK(unittest.TestCase):
    def test_exports(self):
        slices = subprocess.check_output(['lipo', '-archs', library], text=True).split()
        self.assertCountEqual(slices, ['arm64', 'x86_64'])
        declarations = header.read_text()
        expected = set(re.findall(r'^ZOIB_API [^;()]*?\b(zoib_\w+)\(', declarations, re.M))
        self.assertEqual(len(expected), declarations.count('\nZOIB_API '))
        self.assertTrue({'zoib_abi_version', 'zoib_compile', 'zoib_compiled_free',
                         'zoib_patch_meter', 'zoib_patch_checked_set'} <= expected)
        for arch in slices:
            with self.subTest(arch=arch):
                names = subprocess.check_output(['nm', '-arch', arch, '-gjU', library], text=True)
                self.assertEqual(set(names.splitlines()), {'_' + name for name in expected})

    def test_abi(self):
        sdk = ctypes.CDLL(str(library))
        sdk.zoib_abi_version.restype = ctypes.c_uint
        self.assertEqual(sdk.zoib_abi_version(), 5)


class Assets(CompilerTests, CommandTestCase):
    executable = build / 'assets'


if __name__ == '__main__':
    unittest.main(verbosity=2)
