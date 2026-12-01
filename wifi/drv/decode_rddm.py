#!/usr/bin/env python3
"""Read the raw, concatenated BHIe RX segments saved by nxpeach."""
import argparse
import re
import struct
from pathlib import Path

CAPACITY = 0x780000
HEADER = struct.Struct("<II")
ENTRY = struct.Struct("<QQQ20s20s")
MAX_ENTRIES = 32

TEXT = re.compile(rb"[\x20-\x7e]{5,}")
ASSERT = re.compile(
    rb"\bassert(?:ion|ed)?\b|err[_ -]?fatal|crash[_ -]?(?:info|reason)|"
    rb"(?:watchdog|exception|subsystem failure)", re.I,
)
FILE_LINE = re.compile(
    rb"(?:[A-Za-z0-9_./\\-]+\.(?:c|cc|cpp|h|S|asm))"
    rb"(?:[:(]\s*[0-9]+|\s*,?\s+line\s*[:=]?\s*[0-9]+)", re.I,
)
PC = re.compile(
    rb"\b(?:pc|elr|lr|program counter)\b\s*(?::|=|\bat\b)\s*(?:0x)?[0-9a-f]{6,16}\b", re.I,
)
CRASH_MEMBER = re.compile(r"sfr|crash[-_ ]?info|fatal|assert", re.I)


def member_text(data):
    return data.split(b"\0", 1)[0].decode("ascii", "backslashreplace")


def read_table(data):
    if len(data) < HEADER.size:
        return None
    version, header_size = HEADER.unpack_from(data)
    table_bytes = header_size - HEADER.size
    if (header_size > len(data)
            or not ENTRY.size <= table_bytes <= MAX_ENTRIES * ENTRY.size
            or table_bytes % ENTRY.size):
        return None
    items = []
    offset = header_size
    for pos in range(HEADER.size, header_size, ENTRY.size):
        base, pa, size, desc, name = ENTRY.unpack_from(data, pos)
        items.append((offset, size, base, pa, member_text(name), member_text(desc)))
        offset += size
    if (offset >= (1 << 64)
            or not any(size and name and "!" <= name[0] <= "~" for _, size, _, _, name, _ in items)):
        return None
    return version, offset, items


def report(data, limit):
    table = read_table(data)
    candidates = []
    printed = set()
    if table is None:
        print("No validated Qualcomm RDDM table. Scanning the raw bytes.")
        regions = [(0, len(data), "raw")]
    else:
        version, end, items = table
        print(f"Qualcomm RDDM table v{version}, declared {end:,} bytes, file {len(data):,} bytes")
        if end > len(data):
            print(f"Truncated capture: {end - len(data):,} declared bytes are absent.")
        regions = []
        for offset, size, base, pa, name, desc in items:
            print(f"  0x{offset:07x} {size:8,d}  base=0x{base:x} phys=0x{pa:x}  {name} {desc}")
            if not size or offset >= len(data):
                continue
            stop = min(offset + size, len(data))
            regions.append((offset, stop, name or "unnamed"))
            if CRASH_MEMBER.search(name + " " + desc):
                # The vendor's Q6-SFR is a NUL-terminated string inside this member.
                # Other crash members can contain binary data followed by strings.
                excerpt = data[offset:min(stop, offset + 4096)]
                if name.lower() == "q6-sfr.bin":
                    excerpt = excerpt.split(b"\0", 1)[0]
                strings = list(TEXT.finditer(excerpt))[:8]
                if strings:
                    print(f"Crash record {name or desc}")
                    for match in strings:
                        address = offset + match.start()
                        print(f"  0x{address:07x} {member_text(match.group()[:400])}")
                        printed.add(address)

    for begin, end, label in regions:
        for match in TEXT.finditer(data, begin, end):
            address = match.start()
            if address in printed:
                continue
            text = match.group()
            if not (ASSERT.search(text) or FILE_LINE.search(text) or PC.search(text)):
                continue
            high_confidence = int(bool(FILE_LINE.search(text))) + int(bool(PC.search(text)))
            snippet = FILE_LINE.search(text) or PC.search(text) or ASSERT.search(text)
            first = max(0, snippet.start() - 72)
            candidates.append((-high_confidence, address, label, text[first:first + 360]))

    if candidates:
        print("Candidate diagnostic strings (may include firmware format strings)")
        for _, address, label, text in sorted(candidates)[:limit]:
            print(f"  0x{address:07x} [{label}] {member_text(text)}")
    elif not printed:
        print("No readable assert reason, file:line or text-labeled PC found.")
    print("A binary PC requires a documented crash-context layout or matching symbols.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("dump", type=Path, help="raw rddm.bin from nxpeach")
    parser.add_argument("--max-matches", type=int, default=24, help="limit heuristic strings")
    args = parser.parse_args()
    if not 1 <= args.max_matches <= 256:
        parser.error("--max-matches must be between 1 and 256")
    try:
        with args.dump.open("rb") as stream:
            data = stream.read(CAPACITY + 1)
    except OSError as error:
        parser.exit(1, f"{error}\n")
    if len(data) > CAPACITY or not data:
        parser.exit(1, f"Expected a raw nxpeach dump between 1 and {CAPACITY} bytes.\n")
    report(data, args.max_matches)


if __name__ == "__main__":
    main()
