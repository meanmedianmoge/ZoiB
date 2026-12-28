"""Sign the tested universal CLI and submit only its standalone ZIP to Apple."""
import json
import os
from pathlib import Path
import re
import subprocess
from tempfile import TemporaryDirectory
from uuid import UUID

import release


def signing_identity():
    listing = subprocess.check_output(['security', 'find-identity', '-v', '-p', 'codesigning'], text=True)
    identities = re.findall(r'([a-fA-F0-9]{40}) "(Developer ID Application: [^"]+)"', listing)
    selected = os.environ.get('ZOIA_CODESIGN_IDENTITY')
    matches = [key for key, name in identities if not selected or selected == name]
    if len(matches) != 1:
        raise SystemExit('Set ZOIA_CODESIGN_IDENTITY to one valid Developer ID Application name.')
    return matches[0]


def sign(binary):
    subprocess.run(['codesign', '--force', '--sign', signing_identity(), '--options', 'runtime',
                    '--timestamp', '--identifier', 'com.github.meanmedianmoge.zoib.cli', binary], check=True)
    subprocess.run(['codesign', '--verify', '--strict', '--all-architectures', binary], check=True)
    for arch in ('arm64', 'x86_64'):
        details = subprocess.check_output(['codesign', '-d', '--verbose=4', '--arch', arch, binary],
                                          stderr=subprocess.STDOUT, text=True)
        for required in ('Authority=Developer ID Application:', '(runtime)', 'Timestamp='):
            if required not in details:
                raise SystemExit(f'{arch}: signature missing {required}')


def notary(action, item):
    profile = os.environ.get('ZOIA_NOTARY_PROFILE', 'ZOIA-notary')
    output = subprocess.check_output(['xcrun', 'notarytool', action, item,
                                      '--keychain-profile', profile, '--output-format', 'json'])
    return json.loads(output)


def main():
    parent = release.ROOT / 'release' / 'macos'
    if parent.parent.is_symlink() or parent.is_symlink():
        raise SystemExit('Refusing to follow a release directory link.')
    parent.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(dir=parent) as tmp:
        binary = Path(tmp) / 'zoib-macos'
        binary.write_bytes(release.macos_binary(release.OUT / binary.name))
        binary.chmod(0o755)
        sign(binary)
        archive = release.write_zip(binary.with_suffix('.zip'), {
            Path(binary.name): release.macos_binary(binary),
            Path('LICENSE'): release.read(release.ROOT / 'LICENSE'),
        })
        submission = str(UUID(notary('submit', archive)['id']))
        print(f'Apple submission {submission}', flush=True)
        # Keep the exact upload even if the connection drops during the wait.
        directory = parent / submission
        directory.mkdir()
        archive.rename(directory / archive.name)
        binary = binary.rename(directory / binary.name)

    result = notary('wait', submission)
    (directory / 'notarization.json').write_text(json.dumps(result, indent=2) + '\n')
    if result.get('status') != 'Accepted':
        raise SystemExit(f'Apple did not accept {submission}. Check the notarytool log.')
    subprocess.run(['codesign', '--verify', '--strict', '--all-architectures',
                    '--check-notarization', binary], check=True)
    print(f'Notarized CLI and ZIP in {directory}')


if __name__ == '__main__':
    main()
