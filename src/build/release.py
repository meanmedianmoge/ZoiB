"""Archive the admitted build, not whatever happens to be in out/."""
from pathlib import Path
import re
import stat
import struct
import subprocess
from tempfile import TemporaryDirectory
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo

import base
import manual
from zhost import Host

ROOT = base.ROOT.parent
OUT = ROOT / 'out'


def version() -> str:
    major = base.layout.RESIDENT_REVISION
    if not (ROOT / '.git').exists():
        return f'R{major}-local'
    name = subprocess.check_output(
        ['git', '--no-optional-locks', 'describe', '--tags', '--always', '--dirty',
         '--match', 'v[0-9]*.[0-9]*.[0-9]*', '--match', '[0-9]*.[0-9]*.[0-9]*'],
        cwd=ROOT, text=True).strip()
    # GitHub uses numeric tags. Keep the archive prefix stable for Librarian.
    if name[0].isdigit() and '.' in name:
        name = 'v' + name
    tag = re.fullmatch(r'v([1-9][0-9]*)\.(?:0|[1-9][0-9]*)\.(?:0|[1-9][0-9]*)(?:-\d+-g[0-9a-f]+)?(?:-dirty)?', name)
    if tag:
        if int(tag[1]) != major:
            raise ValueError(f'{name} does not match resident R{major}')
    elif not re.fullmatch(r'[0-9a-f]+(?:-dirty)?', name):
        raise ValueError(f'invalid release version: {name!r}')
    return name


def read(path: Path) -> bytes:
    info = path.lstat()
    if not stat.S_ISREG(info.st_mode) or info.st_nlink != 1 or not info.st_size:
        raise ValueError(f'{path}: expected a nonempty regular file, not a link')
    return path.read_bytes()


def macos_binary(path: Path) -> bytes:
    """Check the universal Mach-O and both executable headers on either build host."""
    data = read(path)
    error = ValueError(f'{path}: expected a universal arm64 + x86_64 Mach-O CLI')
    if len(data) < 48 or struct.unpack_from('>II', data) != (0xcafebabe, 2):
        raise error
    expected = {0x01000007, 0x0100000c}
    for index in range(2):
        cpu, _, offset, size, _ = struct.unpack_from('>5I', data, 8 + 20 * index)
        if cpu not in expected or offset < 48 or size < 32 or offset + size > len(data):
            raise error
        magic, arch, _, kind = struct.unpack_from('<4I', data, offset)
        if (magic, arch, kind) != (0xfeedfacf, cpu, 2):  # MH_MAGIC_64, MH_EXECUTE
            raise error
        expected.remove(cpu)
    return data


def archive(pedal: dict[Path, bytes], pages: dict[str, bytes], portable: set[int],
            native: Path, cli: Path, windows: Path, sources: list[Path],
            macos: Path = None) -> Path:
    files = {path.relative_to(OUT): data for path, data in pedal.items()}
    if base.sha256(files[Path('sdcard') / base.FILENAME]) != base.layout.RESIDENT_SHA256:
        raise ValueError('release flash SHA-256 differs from the pinned resident image')
    for path, data in pedal.items():
        if read(path) != data:
            raise ValueError(f'{path}: changed since admission')
    files[Path('zoib')] = read(cli)
    files[Path('zoib.exe')] = read(windows)
    if macos is not None:
        files[Path('zoib-macos')] = macos_binary(macos)
        files[Path('LICENSE')] = read(ROOT / 'LICENSE')
    files[Path('LICENSE.zlib')] = read(base.ROOT / 'host/zoib/windows/LICENSE.zlib')
    files[Path('sdk/Makefile')] = read(base.ROOT / 'host/libzoib/sdk.mk')
    files[Path('sdk/include/zoib.h')] = read(base.ROOT / 'host/libzoib/include/zoib.h')
    for header in ('zoib_result.h', 'zfid.h'):
        files[Path('sdk/include') / header] = read(base.ROOT / 'shared' / header)
    for path in sources:
        if ('..' in path.parts or not path.parts or path.parts[0] not in ('host', 'shared') or
                (path.name != 'Makefile' and path.suffix not in ('.c', '.h'))):
            raise ValueError(f'{path}: invalid SDK source path')
        files[Path('sdk') / path] = read(base.ROOT / path)

    # Stray files in a distribution tree indicate a stale or mixed build.
    for tree in ('sdcard', 'extras'):
        for path in (OUT / tree).rglob('*'):
            if path.is_symlink() or (not path.is_dir() and path.relative_to(OUT) not in files):
                raise ValueError(f'{path}: unexpected deliverable')

    # Listing is offline: no JACK, MIDI or pedal required.
    listing = subprocess.check_output([cli, 'live', 'list'], text=True)
    ids = sorted(map(int, re.findall(r'^(\d+) ', listing, re.M)))
    if not ids == sorted(portable) == sorted(m.fid for m in Host(native).modules()):
        raise ValueError('native registry, CLI and pedal module IDs differ')

    for path in ('README.md', 'doc/README.md', 'doc/BUILDING.md', 'doc/metrics.md'):
        files[Path(path)] = read(ROOT / path)
    guide = Path('doc/zoib.md')
    files[guide] = manual.render(cli, read(ROOT / guide))
    for name, data in pages.items():
        files[Path('doc/packages') / name] = data

    directory = ROOT / 'release'
    if directory.is_symlink():
        raise ValueError(f'{directory}: refusing to follow release directory link')
    destination = directory / f'zoib-{version()}.zip'
    return write_zip(destination, files)


def write_zip(destination: Path, files: dict[Path, bytes]) -> Path:
    directory = destination.parent
    directory.mkdir(exist_ok=True)
    with TemporaryDirectory(dir=directory) as tmp:
        candidate = Path(tmp) / destination.name
        with ZipFile(candidate, 'w') as bundle:
            for path, data in sorted(files.items()):
                # Fixed timestamps and modes make repeated archives identical.
                entry = ZipInfo(f'{destination.stem}/{path}')
                entry.external_attr = (0o100755 if path in (Path('zoib'), Path('zoib-macos')) else 0o100644) << 16
                bundle.writestr(entry, data, compress_type=ZIP_DEFLATED)
        candidate.replace(destination)
    return destination


if __name__ == '__main__':
    write_zip(OUT / 'zoib-macos.zip', {
        Path('zoib-macos'): macos_binary(OUT / 'zoib-macos'),
        Path('LICENSE'): read(ROOT / 'LICENSE'),
    })
