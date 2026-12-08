#!/usr/bin/env python3
"""Automated string-xref hunt for the sprite pipeline (Route B, Spike S2 follow-up).

Finds keyword strings in a PE image and every code address that references
them by immediate operand, with a small disassembly window around each xref.
Output is a report for a human to pick candidate functions from; the report
itself is derived from the binary, so keep it out of the repository.

Usage:
  python tools/scan_strings.py <exe> [--keywords slp,drs,...] [--max-xrefs 10]

Requires: pefile, capstone (pip install pefile capstone).
"""
import argparse
import re
import struct
import sys

import pefile
from capstone import Cs, CS_ARCH_X86, CS_MODE_32


def section_at(pe, offset):
    for s in pe.sections:
        if s.PointerToRawData <= offset < s.PointerToRawData + s.SizeOfRawData:
            return s
    return None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("exe")
    ap.add_argument("--keywords", default=".slp,.drs,gamedata,graphics,palette,.pal,interfac,terrain")
    ap.add_argument("--max-xrefs", type=int, default=8)
    args = ap.parse_args()

    keywords = [k.strip().lower() for k in args.keywords.split(",") if k.strip()]
    pe = pefile.PE(args.exe, fast_load=True)
    base = pe.OPTIONAL_HEADER.ImageBase
    data = pe.get_memory_mapped_image(cut_trailing_bytes=False) if False else None
    # Work on raw file bytes + section table (VA = base + section VA + in-section offset).
    raw = open(args.exe, "rb").read()
    text_secs = [s for s in pe.sections if s.Characteristics & 0x20000000]
    if not text_secs:
        print("no executable section found", file=sys.stderr)
        return 2
    text = text_secs[0]
    text_bytes = raw[text.PointerToRawData:text.PointerToRawData + text.SizeOfRawData]
    text_base = base + text.VirtualAddress

    # 1. keyword strings with their VAs
    hits = []  # (va, string)
    for m in re.finditer(rb"[\x20-\x7e]{4,}", raw):
        s = m.group().decode("ascii", "replace")
        low = s.lower()
        if any(k in low for k in keywords):
            sec = section_at(pe, m.start())
            if sec is None:
                continue
            va = base + sec.VirtualAddress + (m.start() - sec.PointerToRawData)
            hits.append((va, s))
    print(f"keyword strings: {len(hits)}")

    # 2. xrefs: immediate little-endian VA occurrences in .text
    md = Cs(CS_ARCH_X86, CS_MODE_32)
    md.detail = False
    reported = 0
    for va, s in hits:
        needle = struct.pack("<I", va)
        xrefs = []
        start = 0
        while True:
            i = text_bytes.find(needle, start)
            if i < 0:
                break
            xrefs.append(text_base + i)
            start = i + 1
        if not xrefs:
            continue
        reported += 1
        print(f"\nSTRING 0x{va:08x} {s!r}  xrefs={len(xrefs)}")
        for xv in xrefs[:args.max_xrefs]:
            print(f"  xref 0x{xv:08x}:")
            off = xv - text_base
            lo = max(0, off - 28)
            try:
                insns = list(md.disasm(text_bytes[lo:off + 32], text_base + lo, 10))
            except Exception:
                insns = []
            for ins in insns:
                mark = ">>" if ins.address <= xv < ins.address + ins.size else "  "
                print(f"    {mark} 0x{ins.address:08x}  {ins.mnemonic} {ins.op_str}")
    print(f"\nstrings with xrefs: {reported} of {len(hits)} keyword strings")
    return 0


if __name__ == "__main__":
    sys.exit(main())
