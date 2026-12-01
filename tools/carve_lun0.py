#!/usr/bin/env python3
"""Build new LUN0 GPT blobs (primary + backup) that shrink userdata and append ESP + win at the END of LUN0.
Nothing else moves: every other entry is copied byte-for-byte, userdata keeps its start LBA, GUIDs and attrs.

  carve_lun0.py <gpt_main.bin> <gpt_backup.bin> <outdir> --win-gib 100 --esp-mib 512

4K sectors. primary blob = LBA0 (PMBR) + LBA1 header + LBA2..5 entries; backup blob = 4 entry sectors + header (last LBA).
Outputs: <outdir>/lun0_gpt_main_new.bin, lun0_gpt_backup_new.bin, layout.txt (+ the numbers the EDL XMLs need).
"""
import argparse, struct, uuid, zlib, os, sys
SS = 4096
ALIGN = 256  # 1 MiB in 4K sectors
ESP_TYPE = uuid.UUID("C12A7328-F81F-11D2-BA4B-00A0C93EC93B")
MSDATA_TYPE = uuid.UUID("EBD0A0A2-B9E5-4433-87C0-68B6B72699C7")

ap = argparse.ArgumentParser()
ap.add_argument("main"); ap.add_argument("backup"); ap.add_argument("outdir")
ap.add_argument("--win-gib", type=int, default=100); ap.add_argument("--esp-mib", type=int, default=512)
a = ap.parse_args()
main = bytearray(open(a.main, "rb").read()); back = bytearray(open(a.backup, "rb").read())
assert len(main) == 6 * SS and len(back) == 5 * SS

def hdr(blob, off):
    h = blob[off:off + 92]; assert h[:8] == b"EFI PART"
    f = dict(zip("hsize my alt first last entlba n esz ecrc".split(),
                 (struct.unpack_from("<I", h, 12)[0],) + struct.unpack_from("<QQQQ", h, 24) +
                 struct.unpack_from("<QIII", h, 72)))
    return f
H = hdr(main, SS); HB = hdr(back, 4 * SS)
assert H["esz"] == 128 and H["n"] * 128 <= 4 * SS and H["entlba"] == 2
assert main[2 * SS:2 * SS + H["n"] * 128] == back[:H["n"] * 128], "primary/backup entries differ - stop"
ents = main[2 * SS:2 * SS + H["n"] * 128]

def ent(i): return ents[i * 128:(i + 1) * 128]
def name(e): return e[56:128].decode("utf-16le").rstrip("\0")
used = [(i, name(ent(i)), *struct.unpack_from("<QQ", ent(i), 32)) for i in range(H["n"]) if ent(i)[:16] != bytes(16)]
ud = [u for u in used if u[1] == "userdata"]; assert len(ud) == 1
ui, _, ufirst, ulast = ud[0]
assert ulast == H["last"], "userdata is not the last partition - layout differs from what this tool expects"
assert all(l < ufirst for (_, n, f, l) in used if n != "userdata")
assert not any(n in ("esp", "win") for (_, n, _, _) in used), "esp/win already exist"
free = [i for i in range(H["n"]) if ent(i)[:16] == bytes(16)]; assert len(free) >= 2

esp_n = a.esp_mib * 256; win_n = a.win_gib * 262144
end = H["last"] + 1                                   # first LBA past usable area
win_first = (end - win_n) // ALIGN * ALIGN; win_last = end - 1
esp_first = (win_first - esp_n) // ALIGN * ALIGN; esp_last = win_first - 1
ud_last = esp_first - 1
assert ud_last - ufirst > 32 * 262144, "userdata would be < 32 GiB"

def mk(typ, nm, first, last):
    e = bytearray(128); e[0:16] = typ.bytes_le; e[16:32] = uuid.uuid4().bytes_le
    struct.pack_into("<QQQ", e, 32, first, last, 0); e[56:56 + 2 * len(nm)] = nm.encode("utf-16le"); return e
ne = bytearray(ents)
struct.pack_into("<Q", ne, ui * 128 + 40, ud_last)
ne[free[0] * 128:free[0] * 128 + 128] = mk(ESP_TYPE, "esp", esp_first, esp_last)
ne[free[1] * 128:free[1] * 128 + 128] = mk(MSDATA_TYPE, "win", win_first, win_last)
ecrc = zlib.crc32(ne) & 0xffffffff

def fixhdr(blob, off):
    struct.pack_into("<I", blob, off + 88, ecrc); struct.pack_into("<I", blob, off + 16, 0)
    struct.pack_into("<I", blob, off + 16, zlib.crc32(blob[off:off + H["hsize"]]) & 0xffffffff)
main[2 * SS:2 * SS + len(ne)] = ne; fixhdr(main, SS)
back[:len(ne)] = ne; fixhdr(back, 4 * SS)
os.makedirs(a.outdir, exist_ok=True)
open(os.path.join(a.outdir, "lun0_gpt_main_new.bin"), "wb").write(main)
open(os.path.join(a.outdir, "lun0_gpt_backup_new.bin"), "wb").write(back)
g = lambda n: n * SS / 2**30
rep = [f"LUN0: {H['alt'] + 1} sectors x 4K = {g(H['alt'] + 1):.1f} GiB; usable {H['first']}..{H['last']}",
       f"userdata {ufirst}..{ulast} ({g(ulast - ufirst + 1):.1f} GiB)  ->  {ufirst}..{ud_last} ({g(ud_last - ufirst + 1):.1f} GiB)",
       f"esp      {esp_first}..{esp_last} ({(esp_last - esp_first + 1) * SS >> 20} MiB)  entry #{free[0]}",
       f"win      {win_first}..{win_last} ({g(win_last - win_first + 1):.1f} GiB)  entry #{free[1]}",
       f"backup GPT stays at LBA {HB['entlba']}..{H['alt']} (unchanged position)",
       f"EDL: main -> start_sector 0 num 6; backup -> start_sector {H['alt'] - 4} num 5",
       f"EDL erase: metadata + first 64 MiB of userdata (start {ufirst}) so Android reformats both on boot"]
md = [u for u in used if u[1] == "metadata"][0]
rep.append(f"metadata {md[2]}..{md[3]} ({(md[3] - md[2] + 1) * SS >> 20} MiB)")
open(os.path.join(a.outdir, "layout.txt"), "w").write("\n".join(rep) + "\n"); print("\n".join(rep))
