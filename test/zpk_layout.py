"""Check ZPK v3 layout agreement and read Python-built bytes with the public SDK."""
import ctypes as c
from pathlib import Path
import struct
import sys
import unittest
from unittest.mock import patch
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'src/build'))
import wire
import zpk


class Layout(unittest.TestCase):
    def test_all_offsets_match_the_c_headers(self):
        zpk.validate_layout()
        for name in wire.FIELDS:
            key = name + '_OFFSET'
            with self.subTest(field=name), patch.dict(wire.C, {key: wire.C[key] + 1}):
                with self.assertRaisesRegex(ValueError, key):
                    zpk.validate_layout()

    def test_same_size_shifted_build_id(self):
        header = struct.Struct('<5I16s3I8sI2H')
        self.assertEqual(header.size, wire.HEADER.size)
        with patch.object(zpk, 'HEADER', header), self.assertRaisesRegex(ValueError, 'BUILD'):
            zpk.validate_layout()

    def test_same_size_reordered_contract(self):
        with patch.object(zpk, 'CONTRACT', struct.Struct('<I8sI')), self.assertRaisesRegex(ValueError, 'KIND'):
            zpk.validate_layout()

    def test_interface_with_packed_counts_is_rejected(self):
        with patch.object(zpk, 'INTERFACE', struct.Struct('<8sI')), self.assertRaisesRegex(ValueError, 'record format'):
            zpk.validate_layout()

    def test_wrong_byte_order(self):
        with patch.object(zpk, 'CONTRACT', struct.Struct('>8sII')), self.assertRaisesRegex(ValueError, 'layout'):
            zpk.validate_layout()


class Blob(c.Structure):
    _fields_ = [('bytes', c.c_char_p), ('size', c.c_size_t)]


class Info(c.Structure):
    _fields_ = [('name', c.c_char * 64), ('kind', c.c_char * 64), ('build_id', c.c_ubyte * 16),
                ('size', c.c_uint32), ('image_size', c.c_uint32), ('checksum', c.c_uint32),
                ('crc', c.c_uint32), ('fixups', c.c_uint32), ('hooks', c.c_uint32)]


def fixture():
    # One TEXT block and a zero-filled DATA import slot. Both strings fill
    # all eight bytes. The SDK must terminate them when producing Info.
    constants = wire.C
    body = bytes(32)
    tail = (wire.CONTRACT.pack(b'abcdefgh', 0, 2) + wire.INTERFACE.pack(b'SCHED', 1, 3) +
            wire.RECORD.pack(constants['TEXT'], 0, len(body)) +
            wire.RECORD.pack(constants['DATA'], len(body), 4) + body)
    header = wire.HEADER.pack(constants['MAGIC'], 3, wire.HEADER.size + len(tail), len(body) + 4,
                              bytes(range(16)), 0, 2, 0, 0, b'TRANSPRT', 3, 0, 1)
    raw = bytearray(header + tail)
    struct.pack_into('<I', raw, constants['SUM_OFFSET'], wire.checksum(raw))
    return raw


class SDK(unittest.TestCase):
    def inspect(self, raw):
        blob = Blob(bytes(raw), len(raw))
        info = Info()
        return sdk.zoib_pkg_info(c.byref(blob), c.byref(info)), info

    def test_package_info_matches_packer(self):
        raw = fixture()
        meta = wire.parse_package(bytes(raw), bytes(range(16))).metadata
        result, info = self.inspect(raw)
        self.assertEqual(result, 0)
        self.assertEqual(info.name, meta.manifest.name.encode())
        self.assertEqual(info.kind, meta.manifest.kind.encode())
        self.assertEqual(bytes(info.build_id), meta.build_id)
        self.assertEqual((info.size, info.image_size, info.checksum, info.crc, info.fixups, info.hooks),
                         (meta.size, meta.image_size, meta.checksum, zlib.crc32(raw), meta.nfix, meta.nhook))

    def test_corruption_and_truncation_are_rejected(self):
        raw = fixture()
        raw[-1] ^= 1
        for data in (raw, raw[:wire.HEADER.size - 1], raw[:-1]):
            with self.subTest(size=len(data)):
                with self.assertRaises(ValueError):
                    wire.parse_package(bytes(data), bytes(range(16)))
                self.assertNotEqual(self.inspect(data)[0], 0)


if __name__ == '__main__':
    sdk = c.CDLL(str(Path(sys.argv.pop(1)).resolve()))
    sdk.zoib_pkg_info.argtypes = [c.POINTER(Blob), c.POINTER(Info)]
    sdk.zoib_pkg_info.restype = c.c_int
    unittest.main()
