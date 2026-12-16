#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Split an AVM EVA kernel image (as written by OpenWrt's lzma2eva) into the
kernel binary and its appended device tree blob.

Usage: eva-split.py <eva-image> <out-kernel.bin> <out.dtb>

Checks the EVA record checksum and the data CRC, decompresses the LZMA
stream and cuts the raw appended DTB (CONFIG_MIPS_RAW_APPENDED_DTB) off
the end. Prints load address, entry and the LZMA properties.
"""
import lzma
import struct
import sys
import zlib

EVA_MAGIC = 0xFEED1281
FDT_MAGIC = b"\xd0\x0d\xfe\xed"


def main():
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    img = open(sys.argv[1], "rb").read()

    magic, reclen, load, etype, compsize, datasize, crc = struct.unpack_from("<7I", img, 0)
    if magic != EVA_MAGIC:
        sys.exit("not an EVA image (magic %#x)" % magic)
    props = img[28]
    dictsize = struct.unpack_from("<I", img, 29)[0]
    data_off = 36
    comp = img[data_off:data_off + compsize]
    if len(comp) != compsize or reclen != compsize + 24:
        sys.exit("inconsistent EVA lengths")
    if zlib.crc32(comp) != crc:
        sys.exit("data CRC mismatch")

    end = data_off + compsize
    csum, zero, entry = struct.unpack_from("<3I", img, end)
    s = reclen + load
    for v in (etype, compsize, datasize, crc):
        s += sum(struct.pack("<I", v))
    s += sum(img[28:end])
    if ((s + csum) & 0xFFFFFFFF) != 0:
        sys.exit("EVA record checksum mismatch")

    alone = bytes([props]) + struct.pack("<IQ", dictsize, datasize) + comp
    raw = lzma.decompress(alone, format=lzma.FORMAT_ALONE)
    if len(raw) != datasize:
        sys.exit("decompressed size mismatch")

    pos = raw.rfind(FDT_MAGIC)
    while pos >= 0:
        total = struct.unpack_from(">I", raw, pos + 4)[0]
        if pos + total == len(raw):
            break
        pos = raw.rfind(FDT_MAGIC, 0, pos)
    if pos < 0:
        sys.exit("no appended DTB found at the end of the kernel")

    open(sys.argv[2], "wb").write(raw[:pos])
    open(sys.argv[3], "wb").write(raw[pos:])
    lc = props % 9
    lp = (props // 9) % 5
    pb = props // 45
    print("load=%#x entry=%#x lzma lc=%d lp=%d pb=%d dict=%#x" % (load, entry, lc, lp, pb, dictsize))
    print("kernel=%d bytes dtb=%d bytes eva_end=%#x" % (pos, len(raw) - pos, end + 12))


if __name__ == "__main__":
    main()
