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


class LibrarianRegistry(unittest.TestCase):
    def test_package_and_editor_identities(self):
        packages = {fid: Path(filename).stem.upper() for fid, filename in fids.OWNERS.items()}
        self.assertEqual(release.MODULE_PACKAGES, packages)
        self.assertEqual(set(packages.values()), set(release.EXTRAS))
        layouts = json.loads((root / "zoia_lib/common/schemas/ZoiBLayouts.json").read_text())
        expected = {str(fid): release.PACKAGES[name].title for fid, name in packages.items()
                    if release.PACKAGES[name].group == release.MODULE}
        self.assertEqual({key: spec["name"] for key, spec in layouts.items()}, expected)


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
