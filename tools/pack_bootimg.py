#!/usr/bin/env python3
"""Pack Android boot image v2 for Infinix HOT 30i (X669C) — InnovaTexProject.

Header constants are copied 1:1 from the proven stock-derived
boot_a_b47.img (page 2048, CY-X669C-H6127). The id field is the standard
mkbootimg SHA1 over kernel/ramdisk/second/recovery_dtbo/dtb, each
followed by its LE32 size (verified byte-identical against b47).
Output is zero-padded to the exact 32 MiB boot_a partition size.
"""
import argparse
import hashlib
import struct
import sys

PAGE = 2048
KERNEL_ADDR = 0x40080000
RAMDISK_ADDR = 0x51B00000
TAGS_ADDR = 0x47880000
DTB_ADDR = 0x41F78000
NAME = b"CY-X669C-H6127"
CMDLINE = b"bootopt=64S3,32N2,64N2 buildvariant=user buildvariant=eng"
OS_VERSION = 0x18000191  # Android 12.0.0, patch 2025-01
HEADER_SIZE = 1660
FMT = "<8s10I16s512s8I1024sIQIIQ"


def pad_len(n: int) -> int:
    return ((n + PAGE - 1) // PAGE) * PAGE


def main() -> int:
    ap = argparse.ArgumentParser(description="Pack X669C boot.img v2")
    ap.add_argument("--kernel", required=True, help="Image.gz (gzip kernel)")
    ap.add_argument("--ramdisk", required=True, help="ramdisk.cpio.gz (gzip cpio)")
    ap.add_argument("--dtb", required=True, help="x669c.dtb")
    ap.add_argument("--out", required=True)
    ap.add_argument("--pad-to", type=int, default=33554432)
    args = ap.parse_args()

    kernel = open(args.kernel, "rb").read()
    ramdisk = open(args.ramdisk, "rb").read()
    dtb = open(args.dtb, "rb").read()

    h = hashlib.sha1()
    for sec in (kernel, ramdisk, b"", b"", dtb):
        h.update(sec)
        h.update(struct.pack("<I", len(sec)))
    id_words = list(struct.unpack("<5I", h.digest())) + [0, 0, 0]

    header = struct.pack(
        FMT,
        b"ANDROID!",
        len(kernel), KERNEL_ADDR,
        len(ramdisk), RAMDISK_ADDR,
        0, 0,               # second_size, second_addr
        TAGS_ADDR,
        PAGE,
        2,                  # header_version
        OS_VERSION,
        NAME,
        CMDLINE,
        *id_words,
        b"",                # extra_cmdline
        0, 0,               # recovery_dtbo_size, recovery_dtbo_offset
        HEADER_SIZE,
        len(dtb),
        DTB_ADDR,
    )
    assert len(header) == HEADER_SIZE, len(header)

    out = bytearray()
    out += header
    out += b"\0" * (PAGE - len(header))
    for sec in (kernel, ramdisk, dtb):
        out += sec
        out += b"\0" * (pad_len(len(sec)) - len(sec))
    if len(out) > args.pad_to:
        sys.exit(f"packed image {len(out)} exceeds pad-to {args.pad_to}")
    out += b"\0" * (args.pad_to - len(out))
    open(args.out, "wb").write(out)
    print(f"wrote {args.out}: {len(out)} bytes "
          f"(kernel={len(kernel)} ramdisk={len(ramdisk)} dtb={len(dtb)})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
