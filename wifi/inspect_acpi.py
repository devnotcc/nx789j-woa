"""Inspect offline NX789J ACPI tables using ACPICA's iasl disassembler."""

import argparse
from pathlib import Path
import re
import struct
import subprocess
import tempfile


def read_table(path, signature, minimum_length=36):
    data = path.read_bytes()
    if len(data) < minimum_length or data[:4] != signature:
        raise ValueError(f"{path}: expected a {signature.decode()} table")
    length, = struct.unpack_from("<I", data, 4)
    if length != len(data) or sum(data) % 256:
        raise ValueError(f"{path}: invalid ACPI length or checksum")
    return data


def read_dsdt(path, iasl):
    read_table(path, b"DSDT")
    workspace = Path(__file__).resolve().parent
    with tempfile.TemporaryDirectory(dir=workspace) as directory:
        prefix = Path(directory) / "dsdt"
        result = subprocess.run(
            [iasl, "-d", "-p", str(prefix), str(path)], capture_output=True, text=True
        )
        if result.returncode:
            raise ValueError(f"iasl could not disassemble {path}: {result.stderr.strip()}")
        source = prefix.with_suffix(".dsl").read_text(encoding="ascii", errors="replace")
    source = re.sub(r"/\*.*?\*/|//[^\n]*", "", source, flags=re.S)
    flag = re.search(r"\bName\s*\(\s*PCIE\s*,\s*(Zero|One|0x[\dA-F]+|\d+)\s*\)", source, re.I)
    if not flag:
        raise ValueError("DSDT does not contain the NP05J PCIE flag")
    value = flag[1].lower()
    pcie = {"zero": 0, "one": 1}[value] if value in ("zero", "one") else int(value, 0)
    devices = {
        name for name in ("PCI0", "RP00", "WCN0")
        if re.search(rf"\bDevice\s*\(\s*{name}\s*\)", source)
    }
    return pcie, devices


def inspect_mcfg(path):
    data = read_table(path, b"MCFG", 44)
    if (len(data) - 44) % 16:
        raise ValueError("MCFG contains a partial allocation")
    allocations = list(struct.iter_unpack("<QHBBI", data[44:]))
    for base, segment, start, end, _ in allocations:
        print(f"MCFG segment {segment}, buses {start:02X}–{end:02X}, base 0x{base:X}")
    return any(row[:4] == (0x40000000, 0, 0, 1) for row in allocations)


def inspect_iort(path):
    data = read_table(path, b"IORT", 48)
    count, offset = struct.unpack_from("<II", data, 36)
    node_types = []
    if offset < 48 or offset > len(data):
        raise ValueError("IORT has an invalid node offset")
    for _ in range(count):
        if offset + 16 > len(data):
            raise ValueError("IORT has a truncated node header")
        kind, length = struct.unpack_from("<BH", data, offset)
        if length < 16 or offset + length > len(data):
            raise ValueError("IORT has an invalid node length")
        node_types.append(kind)
        offset += length
    print(f"IORT PCI root complex nodes {node_types.count(2)}, ITS groups {node_types.count(0)}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("dsdt", type=Path)
    parser.add_argument("--mcfg", type=Path)
    parser.add_argument("--iort", type=Path)
    parser.add_argument("--iasl", default="iasl", help="ACPICA iasl executable")
    args = parser.parse_args()
    try:
        pcie, devices = read_dsdt(args.dsdt.resolve(), args.iasl)
        print(f"DSDT PCIE=0x{pcie:X}, devices {', '.join(sorted(devices)) or 'none'}")
        mcfg_matches = inspect_mcfg(args.mcfg) if args.mcfg else False
        if not args.mcfg:
            print("MCFG not supplied")
        if args.iort:
            inspect_iort(args.iort)
        else:
            print("IORT not supplied")
    except (OSError, ValueError) as error:
        parser.exit(2, f"{error}\n")
    if pcie and len(devices) == 3 and mcfg_matches:
        print("Expected static PCIe exposure fields present. Verify link and routing independently.")
        return 0
    print("Expected static PCIe exposure fields are incomplete or disabled.")
    return 1


if __name__ == "__main__":
    raise SystemExit(main())
