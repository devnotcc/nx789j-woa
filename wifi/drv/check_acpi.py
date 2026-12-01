"""Validate the expected NX789J one-shot tables from the Windows boot."""
import argparse
from pathlib import Path
from struct import error as StructError, unpack_from


def need(condition, message):
    if not condition:
        raise ValueError(message)


def table(path, signature, minimum):
    data = path.read_bytes()
    need(len(data) >= minimum and data[:4] == signature, f"{path}: invalid signature/size")
    need(unpack_from("<I", data, 4)[0] == len(data), f"{path}: length mismatch")
    need(sum(data) % 256 == 0, f"{path}: bad checksum")
    return data


def madt(data):
    at = 44
    distributors, cpus = 0, 0
    its = None
    while at < len(data):
        kind, size = unpack_from("<BB", data, at)
        need(2 <= size <= len(data) - at, f"MADT: bad subtable at 0x{at:x}")
        entry = data[at:at + size]
        if kind == 11:
            need(size >= 76, "MADT: short GICC")
            if unpack_from("<I", entry, 12)[0] & 1:
                need(unpack_from("<Q", entry, 60)[0] != 0, "MADT: enabled CPU lacks GICR base")
                cpus += 1
        elif kind == 12:
            need(size == 24 and entry[20] == 3 and
                 unpack_from("<Q", entry, 8)[0] == 0x16000000, "MADT: unexpected GICD")
            distributors += 1
        elif kind == 15:
            need(size == 20 and its is None and at + size == len(data), "MADT: invalid ITS placement")
            reserved, its, address, trailing = unpack_from("<HIQI", entry, 2)
            need(not reserved and not trailing and its == 0 and address == 0x16040000,
                 "MADT: wrong ITS ID, base or reserved fields")
        else:
            raise ValueError(f"MADT: unexpected entry type {kind}")
        at += size
    need(distributors == 1 and cpus and its is not None, "MADT: GICD, GICC or ITS missing")
    return its, cpus


def iort(data, its_id):
    need(data[8] == 6 and unpack_from("<III", data, 36) == (2, 48, 0),
         "IORT: unexpected revision or node directory")
    its_at = 48
    need(unpack_from("<BHBI4I", data, its_at) == (0, 24, 1, 0, 0, 0, 1, its_id),
         "IORT: ITS group must reference the MADT ITS")
    root_at = 72
    need(unpack_from("<BHBIII", data, root_at) == (2, 60, 4, 1, 1, 40),
         "IORT: expected one root complex mapping")
    need(unpack_from("<IBHBII", data, root_at + 16) == (1, 0, 0, 1, 0, 0),
         "IORT: unexpected coherency, ATS or segment")
    need(unpack_from("<BHBI", data, root_at + 32) == (36, 0, 0, 0),
         "IORT: unexpected memory width, PASID or flags")
    need(unpack_from("<5I", data, root_at + 40) == (0x0100, 0, 0x1401, its_at, 0),
         "IORT: expected RID 0100 -> DeviceID 1401 for one ID")
    need(len(data) == root_at + 60, "IORT: unexpected trailing bytes")


def mcfg(data):
    need(len(data) == 60 and data[36:44] == bytes(8) and
         unpack_from("<QHBBI", data, 44) == (0x40000000, 0, 1, 1, 0),
         "MCFG: expected only segment 0, bus 1, ECAM base 0x40000000")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("madt", type=Path)
    parser.add_argument("iort", type=Path)
    parser.add_argument("--mcfg", type=Path)
    parser.add_argument("--baseline", type=Path, help="MADT from the same setup without the one-shot")
    args = parser.parse_args()
    try:
        apic = table(args.madt, b"APIC", 44)
        its_id, cpus = madt(apic)
        iort(table(args.iort, b"IORT", 132), its_id)
        if args.mcfg:
            mcfg(table(args.mcfg, b"MCFG", 60))
        if args.baseline:
            base = table(args.baseline, b"APIC", 44)
            need(len(apic) == len(base) + 20 and apic[:4] == base[:4] and
                 apic[8] == base[8] and apic[10:-20] == base[10:],
                 "MADT: original bytes changed beyond length/checksum/added ITS")
    except (OSError, ValueError, StructError) as exc:
        parser.exit(1, f"ACPI check failed: {exc}\n")
    print(f"OK: {cpus} enabled GICCs, ITS {its_id} at 0x16040000, segment 0 RID 0100 -> DeviceID 1401")


if __name__ == "__main__":
    main()
