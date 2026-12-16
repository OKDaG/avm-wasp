#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Get the WASP's network boot firmware (netboot.fw) out of a FRITZ!OS image.

avm-wasp may not ship AVM's firmware, so every user takes it once from the
official FRITZ!OS image for their own box, on their own PC:

    python3 -I tools/wasp-fw-extract.py FRITZ.Box_7490-07.63.image

The image is a tar archive; its var/tmp/filesystem.image is a SquashFS that
holds the root filesystem as a SquashFS of its own, and in that one the file
is /lib/firmware/ath_tgt_fw1.fw. It is written as ./netboot.fw and checked
against the builds known to boot the WASP (SHA-256, the same list as
host/files/usr/share/avm-wasp/firmware.sh). Python 3 standard library only.
"""
import hashlib
import os
import sys
import tarfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from sqfs_be import Sqfs  # noqa: E402  (the reader next to this file)

NAME = 'ath_tgt_fw1.fw'
KNOWN = {
    '9236a31330250ae39f406194a0da4d4220ecb4d6e26a3bda02425c48f40d65e6': '07.63-7490',
}
MAGICS = (b'hsqs', b'sqsh')
DEPTH = 2                       # SquashFS inside SquashFS, this deep


def readers(data):
    """Sqfs readers to try for data[0]: AVM writes big-endian SquashFS with
    little-endian metadata block headers."""
    yield Sqfs(data)
    if data[:4] == b'sqsh':
        fs = Sqfs(data)
        fs.he = '<'
        yield fs


def search(data, depth=0):
    if data[:4] not in MAGICS:
        return None
    for fs in readers(data):
        try:
            nested = []
            for path, ino in fs.walk():
                if ino.get('type') not in (2, 9):
                    continue
                if os.path.basename(path) == NAME:
                    return fs.read(ino)
                if depth < DEPTH and ino['size'] >= 96:
                    nested.append(ino)
        except Exception:       # not readable this way: try the next reader
            continue
        for ino in nested:
            try:
                head = fs.read(ino)
            except Exception:
                continue
            found = search(head, depth + 1)
            if found:
                return found
        return None
    return None


def find(path):
    if tarfile.is_tarfile(path):
        with tarfile.open(path) as tar:
            for m in tar.getmembers():
                if not m.isfile():
                    continue
                data = tar.extractfile(m).read()
                if os.path.basename(m.name) == NAME:
                    return data
                found = search(data)
                if found:
                    return found
        return None
    with open(path, 'rb') as f:
        return search(f.read())


def main():
    if len(sys.argv) not in (2, 3):
        sys.exit('usage: wasp-fw-extract.py FRITZ.Box_7490-<version>.image [OUT]')
    out = sys.argv[2] if len(sys.argv) == 3 else 'netboot.fw'
    fw = find(sys.argv[1])
    if not fw:
        sys.exit('%s not found in %s' % (NAME, sys.argv[1]))
    digest = hashlib.sha256(fw).hexdigest()
    with open(out, 'wb') as f:
        f.write(fw)
    print('%s: %d bytes, sha256 %s' % (out, len(fw), digest))
    if digest in KNOWN:
        print('known build (FRITZ!OS %s): boots the WASP' % KNOWN[digest])
    else:
        print('not a build known to boot the WASP: it may work, but is untested')


if __name__ == '__main__':
    main()
