"""Exercise the desktop Librarian against the native MONITOR/PATCHMID test pedal."""
import json
import os
from pathlib import Path
import select
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory
from threading import Event
import unittest


# The desktop app resolves its schemas relative to the project root.
root, runner, sdk = (Path(arg).resolve() for arg in sys.argv[1:4])
del sys.argv[1:4]
native_modules = None
if len(sys.argv) > 1 and not sys.argv[1].startswith("-") and Path(sys.argv[1]).is_file():
    native_modules = Path(sys.argv.pop(1)).resolve()
archive_path = Path(os.environ["ZOIB_RELEASE_ZIP"]).resolve() if os.environ.get("ZOIB_RELEASE_ZIP") else None
if not (root / "zoia_lib/backend/zoib.py").is_file():
    raise SystemExit("Set LIBRARIAN to the desktop zoia_lib checkout.")
os.environ["ZOIB_LIBRARY"] = str(sdk)
sys.path.insert(0, str(root))
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "src/build"))
import fids

os.chdir(root)
from zoia_lib.backend import zoib, zoib_release as release
from zoia_lib.backend.patch_binary import PatchBinary
from zoia_lib.backend.patch_encode import PatchEncoder
from zoia_lib.backend.zoib_layouts import change_options, new_custom_module, resolve_offline_jacks


class LibrarianRegistry(unittest.TestCase):
    def test_package_and_editor_identities(self):
        packages = {fid: Path(filename).stem.upper() for fid, filename in fids.OWNERS.items()}
        self.assertEqual(release.MODULE_PACKAGES, packages)
        self.assertEqual(set(packages.values()), set(release.EXTRAS))
        layouts = json.loads((root / "zoia_lib/common/schemas/ZoiBLayouts.json").read_text())
        expected = {str(fid): release.PACKAGES[name].title for fid, name in packages.items()
                    if release.PACKAGES[name].group == release.MODULE}
        self.assertEqual({key: spec["name"] for key, spec in layouts.items()}, expected)

    def check_record(self, module, options, knobs):
        module["position"] = [0]
        doc = PatchBinary().parse_data(image(b"Layout"))
        doc["modules"] = [module]
        doc["meta"]["n_modules"] = 1
        raw = PatchEncoder().encode(doc, terminate_names=True)
        # Six patch header words, then the module record. No private DSP
        # bytes are saved. Only enabled CV inputs add words before the name.
        words, proxy, _, _, _, _, count, saved, encoded = struct.unpack_from("<8I8s", raw, 24)
        self.assertEqual((proxy, encoded), (250, options))
        self.assertEqual((words, count, saved), (14 + len(knobs), len(knobs), 0))
        self.assertEqual(struct.unpack_from(f"<{count}I", raw, 64), tuple(knobs))
        parsed, = PatchBinary().parse_data(raw)["modules"]
        self.assertEqual(parsed["function_id"], options[7])
        self.assertEqual(bytes(parsed["options_binary"]), options)
        self.assertEqual((parsed["size_of_saveable_data"], parsed["saved_data"]), (0, []))
        self.assertEqual(parsed["parameters_raw"], knobs)
        return parsed

    @unittest.skipUnless(native_modules, "run make test/librarian with the native module runner")
    def test_saved_native_layouts(self):
        layouts = json.loads((root / "zoia_lib/common/schemas/ZoiBLayouts.json").read_text())
        rows = subprocess.check_output([native_modules, "--saved-layouts"], text=True).splitlines()
        seen = set()
        for row in rows:
            encoded, overrides, *ports = row.split("\t")
            options = bytes.fromhex(encoded)
            fid = options[7]
            seen.add(str(fid))
            with self.subTest(fid=fid, options=encoded):
                layout = layouts[str(fid)]
                module = new_custom_module(fid, layout, layout)
                if int(overrides):
                    module, _ = change_options(module, layout, dict(enumerate(options[:int(overrides)])), 0, [])
                expected = []
                knobs = []
                for port in ports:
                    index, role, name, knob = port.split(":")
                    expected.append((f"{name} [{index}]", int(index), role))
                    if role == "cv_in":
                        knobs.append(int(knob))
                parsed = self.check_record(module, options, knobs)
                resolve_offline_jacks([parsed])
                for item in (module, parsed):
                    self.assertEqual([(key, b["position"], b["type"]) for key, b in item["blocks"].items()],
                                     expected)
                if len(knobs) > 1:
                    # Equal defaults can conceal a permutation of serialized controls.
                    distinct = [1000 + pos for _, pos, kind in expected if kind == "cv_in"]
                    self.check_record(dict(module, parameters_raw=distinct), options, distinct)
        self.assertEqual(seen, set(layouts))

    def test_pedal_only_file_keys_round_trip(self):
        # File selectors store an asset stem in bytes 1..6, not a private payload.
        for fid in (9, 14):
            for key in (0, 1):
                options = bytes([0, key, 0, 0, 0, 0, 0, fid])
                with self.subTest(fid=fid, key=key):
                    raw = struct.pack("<I16sI8I8s16sIII", 23, b"Asset", 1,
                                      14, 250, 0, 0, 1, 0, 0, 0, options, b"", 0, 0, 0)
                    module, = PatchBinary().parse_data(raw.ljust(32768, b"\0"))["modules"]
                    self.check_record(module, options, [])

    @unittest.skipUnless(archive_path, "optional ZoiB release artifact")
    def test_shipped_descriptors(self):
        import wire
        import zmods
        layouts = json.loads((root / "zoia_lib/common/schemas/ZoiBLayouts.json").read_text())
        pedal = {9: [("send", "audio_in"), ("wet L", "audio_out"), ("wet R", "audio_out"),
                     ("status", "cv_out"), ("peak", "cv_out")],
                 14: [("in", "audio_in"), ("out", "audio_out"), ("status", "cv_out")]}
        with release.verified_archive(archive_path.read_bytes()) as archive:
            for fid, package in release.MODULE_PACKAGES.items():
                with self.subTest(package=package):
                    raw = archive.read(release.package_path(package))
                    m = zmods.validate_module(wire.parse_package(raw, bytes.fromhex(release.BUILD_ID)))
                    self.assertEqual(m.fid, fid)
                    ports = [(j.name, f"{j.kind}_{j.direction}", j.when, j.mask) for j in m.jacks]
                    if fid in pedal:
                        self.assertEqual(ports, [(name, role, None, 0) for name, role in pedal[fid]])
                        self.assertEqual([(o.name, o.default, o.values) for o in m.options],
                                         [("file", 0, ("browse",))])
                        continue
                    layout = layouts[str(fid)]
                    self.assertEqual(m.name, layout["name"])
                    self.assertEqual([o.default for o in m.options], layout["defaults"])
                    self.assertEqual([[o.name, list(o.values)] for o in m.options], layout["options"])
                    self.assertEqual(ports, [(j["name"], j["type"], j.get("when"), j.get("mask", 0))
                                             for j in layout["jacks"]])


class Connection:
    """Replace the two MIDI ports with a pipe carrying complete SysEx messages."""

    def __init__(self, process):
        self.input = process.stdout
        self.output = process.stdin

    def send_sysex(self, message):
        self.output.write(bytes([len(message)]) + bytes(message))
        self.output.flush()

    def receive(self):
        if not select.select([self.input], [], [], 2)[0]:
            raise TimeoutError("No response from the test pedal")
        header = self.input.read(1)
        if not header:
            raise EOFError("Test pedal closed the MIDI stream")
        if header[0]:
            yield self.input.read(header[0]), 0


def image(name):
    # Native empty patch with one named page and no stars.
    return struct.pack("<I16sIII16sI", 13, name, 0, 0, 1, b"Page 1", 0).ljust(32768, b"\0")


class LibrarianTransfers(unittest.TestCase):
    def setUp(self):
        tmp = TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.backups = Path(tmp.name)
        self.cancelled = Event()

    def connect(self, mode="--midi"):
        process = subprocess.Popen([runner, mode], stdin=subprocess.PIPE, stdout=subprocess.PIPE)

        def close():
            process.stdin.close()
            try:
                self.assertEqual(process.wait(timeout=5), 0)
            finally:
                if process.poll() is None:
                    process.kill()
                    process.wait()
                process.stdout.close()

        self.addCleanup(close)
        self.connection = Connection(process)
        self.original = self.read()
        self.assertEqual(self.original, struct.pack("<I16s", 9, b"Original").ljust(32768, b"\0"))

    def read(self):
        return zoib.read_patch(self.connection, self.cancelled)

    def send(self, name, confirm):
        return zoib.send_patch(self.connection, self.cancelled, image(name), self.backups, confirm)

    def test_backup_send_and_download(self):
        self.connect()

        def confirm(path, slot):
            self.assertEqual(slot, 40)
            self.assertEqual(path.read_bytes(), self.original)
            return True

        backup = self.send(b"From editor", confirm)
        self.assertEqual(backup.read_bytes(), self.original)
        self.assertEqual(self.read(), image(b"From editor"))

    def test_euroburo_editor_round_trip(self):
        self.connect()
        # Dedicated panel module 97 occupies page 127, key 44.
        source = struct.pack("<I16sI10I4x16s3I", 24, b"Euroburo", 1,
                             15, 97, 0, 127, 1, 44, 0, 1, 0, 0,
                             b"Module", 0, 0, 0).ljust(32768, b"\0")
        encoded = PatchEncoder().encode(PatchBinary().parse_data(source), terminate_names=True)
        zoib.send_patch(self.connection, self.cancelled, encoded, self.backups, lambda path, slot: True)
        downloaded = self.read()
        self.assertEqual(downloaded, encoded)
        self.assertEqual(PatchBinary().parse_data(downloaded)["modules"][0]["panel_key"], 44)

    def test_declining_keeps_backup_and_active_patch(self):
        self.connect()
        self.assertIsNone(self.send(b"Declined", lambda path, slot: False))
        backup, = self.backups.glob("*.bin")
        self.assertEqual(backup.read_bytes(), self.original)
        self.assertEqual(self.read(), self.original)

    def test_intervening_replacement_prevents_stale_send(self):
        self.connect()

        def confirm(path, slot):
            self.send(b"Other edit", lambda path, slot: True)
            return True

        with self.assertRaisesRegex(RuntimeError, "changed after the backup"):
            self.send(b"Stale", confirm)
        self.assertEqual(self.read(), image(b"Other edit"))

    def test_failed_load_preserves_recovery_file(self):
        self.connect("--restore")
        with self.assertRaises(zoib.PatchSendError) as failure:
            self.send(b"Rejected", lambda path, slot: True)
        self.assertEqual(failure.exception.backup.read_bytes(), self.original)
        self.assertEqual(self.read(), self.original)


if __name__ == "__main__":
    unittest.main()
