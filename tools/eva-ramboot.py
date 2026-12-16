#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Boot an AVM EVA kernel image from RAM (flash stays untouched).

Same FTP sequence as OpenWrt's scripts/flashing/eva_ramboot.py, but it
keeps knocking at the boot loader with a short connect timeout: EVA only
listens for a few seconds after power-on, and a plain connect() that waits
for the TCP timeout misses that window.

Usage: eva-ramboot.py <image> [--ip 192.168.178.1] [--wait 180]
Start it, then switch the box off and on.
"""
import argparse
import os
import socket
import sys
import time
from ftplib import FTP

RAM_START = 0x80000000
RAM_SIZE = 0x8000000  # as eva_ramboot.py: the image goes below 128 MiB


def try_once(ip, image):
    sock = socket.create_connection((ip, 21), timeout=0.5)
    sock.close()
    size = os.path.getsize(image)
    memsize = (RAM_SIZE - size) & ~0xFFF
    start = RAM_START + memsize
    end = RAM_START + RAM_SIZE
    ftp = FTP()
    ftp.connect(ip, 21, timeout=30)
    ftp.login("adam2", "adam2")

    def adam(cmd):
        print("> " + cmd)
        resp = ftp.sendcmd(cmd)
        print("< " + resp)
        if not resp.startswith("200"):
            raise RuntimeError(resp)

    ftp.set_pasv(True)
    adam("SETENV memsize 0x%08x" % memsize)
    adam("SETENV kernel_args_tmp mtdram1=0x%08x,0x%08x" % (start, end))
    adam("MEDIA SDRAM")
    with open(image, "rb") as f:
        ftp.storbinary("STOR 0x%08x 0x%08x" % (start, end), f)
    ftp.close()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("image")
    ap.add_argument("--ip", default="192.168.178.1")
    ap.add_argument("--wait", type=int, default=180)
    a = ap.parse_args()
    if os.path.getsize(a.image) >= 0x2000000:
        sys.exit("image too large")
    deadline = time.time() + a.wait
    print("waiting for EVA on %s:21 - power-cycle the box now" % a.ip, flush=True)
    while time.time() < deadline:
        try:
            try_once(a.ip, a.image)
            print("image sent, EVA boots it", flush=True)
            return
        except (OSError, EOFError) as e:
            if isinstance(e, ConnectionRefusedError) or isinstance(e, socket.timeout):
                time.sleep(0.1)
                continue
            print("retry after: %r" % e, flush=True)
            time.sleep(0.2)
    sys.exit("EVA not reached within %d s" % a.wait)


if __name__ == "__main__":
    main()
