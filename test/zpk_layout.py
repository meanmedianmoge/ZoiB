"""Check ZPK v4 layout agreement and read Python-built bytes with the public SDK."""
import ctypes as c
from dataclasses import replace
from pathlib import Path
import struct
import sys
import unittest
from unittest.mock import patch
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'src/build'))
import fids
import publish
import wire
import zpk
import zrelease


class ModuleIds(unittest.TestCase):
    def test_saved_patch_assignments(self):
        # Independent compatibility fixture. Never derive this from the header.
        expected = {2: 'repitch', 3: 'transprt', 4: 'sync_lfo', 9: 'conv', 14: 'nam',
                    15: 'iq', 16: 'syncgate', 17: 'buffer', 18: 'head',
                    192: 'slope', 193: 'pitchcv'}
        self.assertEqual(fids.OWNERS, {fid: name + '.zpk' for fid, name in expected.items()})
        self.assertEqual(fids.RESERVED, range(192, 224))
        self.assertEqual(fids.RETIRED, {0, 1, 6, 7, 8, 13})
        for fid, name in fids.OWNERS.items():
            publish.check_reserved_fid(name, fid)
            with self.assertRaisesRegex(ValueError, 'reserved'):
                publish.check_reserved_fid('other.zpk', fid)
            with self.assertRaisesRegex(ValueError, 'expected function id'):
                publish.check_reserved_fid(name, 191)
        for fid in (*fids.RETIRED, -1, 256):
            with self.assertRaisesRegex(ValueError, 'invalid or retired'):
                publish.check_reserved_fid('other.zpk', fid)

    def test_bad_registry_entries(self):
        header = fids.HEADER.read_text()
        for entry in ('EXTRA = 2', 'EXTRA = 13', 'EXTRA = 256', 'SLOPE = 194', 'EXTRA = -1'):
            with self.subTest(entry=entry), self.assertRaises(ValueError):
                fids.registry(header.replace('};', f'    ZOIB_FID_{entry},\n}};'))

    def test_registry_requires_one_decimal_assignment_per_line(self):
        # These are valid C spellings but not the format read by build/fids.py.
        header = fids.HEADER.read_text()
        for spelling in ('0xC0,', '192, /* local */', '192, ZOIB_FID_EXTRA = 194,'):
            with self.subTest(spelling=spelling), self.assertRaisesRegex(ValueError, 'invalid assignment'):
                fids.registry(header.replace('ZOIB_FID_SLOPE = 192,', 'ZOIB_FID_SLOPE = ' + spelling))

    def test_zoib_reservations(self):
        for fid in range(192, 224):
            with self.subTest(fid=fid), self.assertRaisesRegex(ValueError, 'reserved'):
                publish.check_reserved_fid('other.zpk', fid)
        for fid in (191, 224, 255):
            publish.check_reserved_fid('other.zpk', fid)

    def test_reserved_owners(self):
        for module, active, reserved in [('slope', 17, 192), ('pitchcv', 16, 193)]:
            name = zpk.module_target(module).filename
            with self.assertRaisesRegex(ValueError, "expected function id"):
                publish.check_reserved_fid(name, active)
            publish.check_reserved_fid(name, reserved)
            with self.assertRaisesRegex(ValueError, 'expected function id'):
                publish.check_reserved_fid(name, 193 if reserved == 192 else 192)


class PlanAdmission(unittest.TestCase):
    def test_clear_owner_and_hooks(self):
        clear = wire.Interface('ZCLEAR', 1, 1)
        manifest = wire.InterfaceManifest('PLAN', 'system', requires=(clear,))
        meta = wire.Metadata(manifest, bytes(16), 3, 256, 256, 0, 1, 0, 6)
        sites = zpk.base.FIRMWARE
        entries = tuple(wire.Hook(sites[name], 0, 0, 0) for name in
                        ('fw_cable_pass', 'fw_cable_maintain', 'fw_insert_wire',
                         'fw_jack_delete', 'fw_set_strength'))
        jump = wire.Hook(sites['fw_disconnect'], 0xe964e109, 0, wire.C['JUMP'])
        pkg = wire.Package(b'', meta, (), 0, entries + (jump,))
        zpk.check_target(pkg, zpk.PLAN)
        with self.assertRaisesRegex(ValueError, 'missing SD interface ZCLEAR'):
            zrelease.check_dependencies({'plan.zpk': pkg}, (), sd=True)
        zrelease.check_dependencies({'plan.zpk': pkg}, (clear,), sd=True)
        with self.assertRaisesRegex(ValueError, 'clear generation'):
            zpk.check_target(replace(pkg, metadata=replace(meta, manifest=replace(manifest, requires=()))),
                             zpk.PLAN)
        for hooks in (entries, entries + (jump, jump), entries + (jump._replace(trampoline=0),),
                      entries + (jump._replace(site=sites['fw_clear_graph']),)):
            with self.assertRaisesRegex(ValueError, 'invalidation hooks'):
                zpk.check_target(replace(pkg, hooks=hooks), zpk.PLAN)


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
        with patch.object(zpk, 'CONTRACT', struct.Struct('<I8sIII')), self.assertRaisesRegex(ValueError, 'KIND'):
            zpk.validate_layout()

    def test_interface_with_packed_counts_is_rejected(self):
        with patch.object(zpk, 'INTERFACE', struct.Struct('<8sI')), self.assertRaisesRegex(ValueError, 'record format'):
            zpk.validate_layout()

    def test_wrong_byte_order(self):
        with patch.object(zpk, 'CONTRACT', struct.Struct('>8sIIII')), self.assertRaisesRegex(ValueError, 'layout'):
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
    tail = (wire.CONTRACT.pack(b'abcdefgh', 0, 2, 0, 0) + wire.INTERFACE.pack(b'SCHED', 1, 3) +
            wire.RECORD.pack(constants['TEXT'], 0, len(body)) +
            wire.RECORD.pack(constants['DATA'], len(body), 4) + body)
    header = wire.HEADER.pack(constants['MAGIC'], 4, wire.HEADER.size + len(tail), len(body) + 4,
                              bytes(range(16)), 0, 2, 0, 0, b'TRANSPRT', 3, 0, 1)
    raw = bytearray(header + tail)
    struct.pack_into('<I', raw, constants['SUM_OFFSET'], wire.checksum(raw))
    return raw


class Interface(c.Structure):
    _fields_ = [('name', c.c_char * 64), ('version', c.c_uint16), ('slots', c.c_uint16), ('provided', c.c_int)]


Visitor = c.CFUNCTYPE(c.c_int, c.c_void_p, c.POINTER(Interface))


class SDK(unittest.TestCase):
    def test_interface_visitor(self):
        raw = fixture()
        info = Info()
        calls = []

        @Visitor
        def visit(context, ptr):
            item = ptr.contents
            calls.append((context, item.name, item.version, item.slots, item.provided))
            return context or 0

        def inspect(context):
            blob = Blob(bytes(raw), len(raw))
            return sdk.zoib_pkg_info_with_interfaces(c.byref(blob), c.byref(info), visit, context)

        self.assertEqual(inspect(5), 5)
        self.assertEqual(info.name, b'')
        self.assertEqual(inspect(None), 0)
        self.assertEqual(info.name, b'TRANSPRT')
        raw[-1] ^= 1
        self.assertNotEqual(inspect(None), 0)
        self.assertEqual(calls, [(ctx, b'SCHED', 1, 3, 0) for ctx in (5, None)])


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

    def test_v3_and_invalid_metric_extents_are_refused_with_valid_checksums(self):
        for version, offset, count in ((3, 0, 0), (4, 32, 0), (4, 2, 1),
                                       (4, 32, 1), (4, 4, 0xffffffff)):
            with self.subTest(version=version, offset=offset, count=count):
                raw = fixture()
                struct.pack_into('<I', raw, 4, version)
                struct.pack_into('<II', raw, 80, offset, count)
                struct.pack_into('<I', raw, 32, wire.checksum(raw))
                with self.assertRaises(ValueError):
                    wire.parse_package(bytes(raw), bytes(range(16)))
                self.assertNotEqual(self.inspect(raw)[0], 0)

    def test_package_metrics_are_file_backed_and_relocated(self):
        raw = fixture()
        meta = wire.parse_metadata(raw, len(raw), bytes(range(16)))
        raw[meta.body_offset:] = bytes(32) + wire.METRIC.pack(b'hits', 0x11, 1, 1, 0, 0)
        struct.pack_into('<I', raw, meta.records_offset + wire.RECORD.size + 8, 24)
        struct.pack_into('<II', raw, 80, 32, 1)
        raw[meta.body_offset:meta.body_offset] = wire.RECORD.pack(wire.C['ABS32'], 44, 48)
        struct.pack_into('<II', raw, 8, len(raw), 56)
        struct.pack_into('<I', raw, 40, 1)
        struct.pack_into('<I', raw, 32, wire.checksum(raw))
        pkg = wire.parse_package(bytes(raw), bytes(range(16)))
        self.assertEqual(pkg.metrics, (wire.Metric('hits', 1, 1, 48),))
        self.assertEqual(self.inspect(raw)[0], 0)
        for at, value in ((80, 16), (80, 36), (pkg.metadata.body_offset + 40, 0),
                          (meta.body_offset + 4, 40)):
            broken = raw.copy()
            struct.pack_into('<I', broken, at, value)
            struct.pack_into('<I', broken, 32, wire.checksum(broken))
            with self.assertRaises(ValueError):
                wire.parse_package(bytes(broken), bytes(range(16)))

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
    sdk.zoib_pkg_info_with_interfaces.argtypes = [c.POINTER(Blob), c.POINTER(Info), Visitor, c.c_void_p]
    sdk.zoib_pkg_info_with_interfaces.restype = c.c_int
    unittest.main()
