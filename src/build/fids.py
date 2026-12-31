"""Read the same raw function IDs as the firmware, CLI and host SDK."""
from pathlib import Path
import re

import zpk


def registry(header):
    def define(name):
        match = re.search(rf'^#define {name} +(.+)$', header, re.M)
        if not match:
            raise ValueError(f'zfid.h: missing {name}')
        return match[1]

    first = int(define('ZOIB_FID_LOCAL_FIRST'))
    last = int(define('ZOIB_FID_LOCAL_LAST'))
    if not 0 <= first <= last <= 255:
        raise ValueError('zfid.h: invalid reserved range')
    retired = {int(v) for v in define('ZOIB_RETIRED_FIDS').split(',')}
    body = header.partition('enum zoib_fid {')[2].partition('};')[0]
    owners = {}
    for line in body.splitlines():
        if not line.strip():
            continue
        entry = re.fullmatch(r'\s*ZOIB_FID_([A-Z0-9_]+)\s*=\s*([0-9]+),', line)
        if not entry:
            raise ValueError(f'zfid.h: invalid assignment {line!r}')
        filename = zpk.module_target(entry[1].lower()).filename
        fid = int(entry[2])
        if fid > 255 or fid in retired:
            raise ValueError(f'zfid.h: invalid or retired function id {fid}')
        if fid in owners or filename in owners.values():
            raise ValueError(f'zfid.h: duplicate function id or package: {fid} {filename}')
        owners[fid] = filename
    if not owners:
        raise ValueError('zfid.h: missing assignments')
    return owners, range(first, last + 1), retired


HEADER = Path(__file__).resolve().parents[1] / 'shared/zfid.h'
OWNERS, RESERVED, RETIRED = registry(HEADER.read_text())


def check(filename, fid):
    for assigned, owner in OWNERS.items():
        if filename == owner and fid != assigned:
            raise ValueError(f'{filename}: expected function id {assigned}, got {fid}')
    if not 0 <= fid <= 255 or fid in RETIRED:
        raise ValueError(f'{filename}: invalid or retired function id {fid}')
    if (fid in RESERVED or fid in OWNERS) and OWNERS.get(fid) != filename:
        owner = OWNERS.get(fid, 'future ZoiB modules')
        raise ValueError(f'{filename}: function id {fid} is reserved for {owner}')
