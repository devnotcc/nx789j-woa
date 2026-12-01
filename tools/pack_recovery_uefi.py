#!/usr/bin/env python3
"""Turn a WyUEFI boot image (header v4, kernel = BootShim+FD+DTB) into a recovery_a image that passes
NX789J ABL's LoadImageAndAuthVB2 the same way the known-good TWRP image does.

  pack_recovery_uefi.py <uefi.img> <twrp_recovery_a.img> <out.img> <avbtool.py>

ABL facts (reverse-engineered from our abl_a LinuxLoader.efi, see PLAN.md):
  * os_version == 0 in the header -> "Boot image header OS version == 0" -> VB2 error exit -> the active
    slot is marked UNBOOTABLE (HandleActiveSlotUnbootable) -> fastboot.  This killed attempt 1.
  * ABL prefers the AVB footer props com.android.build.boot.os_version / security_patch.
  * Every image that boots here has an AVB footer; TWRP's: Algorithm NONE, hash descriptor 'recovery',
    those two props, partition size 100 MiB.
Changes vs. the WyUEFI image (nothing else is touched):
  1. header os_version  := TWRP's header value (same partition, accepted by this ABL many times)
  2. header signature_size := 0            (as boot_a / init_boot / TWRP; NP05J's repacker does the same)
  3. Linux Image header image_size (@0x10 in the kernel) := full kernel payload size, so ABL maps
     BootShim+FD+DTB (NP05J's repacker does the same: "so ABL maps entire payload")
  4. avbtool add_hash_footer: partition 'recovery', size = partition size, Algorithm NONE,
     props copied from TWRP's footer.
"""
import struct, subprocess, sys, shutil, hashlib
src, twrp, out, avbtool = sys.argv[1:5]
PART = 104857600

img = bytearray(open(src, "rb").read())
tw = open(twrp, "rb").read()
assert img[:8] == b"ANDROID!" and tw[:8] == b"ANDROID!"
ks, rs, osv, hs = struct.unpack_from("<4I", img, 8)
hv = struct.unpack_from("<I", img, 40)[0]
assert hv == 4 and struct.unpack_from("<I", tw, 40)[0] == 4, "both must be header v4"
tw_osv = struct.unpack_from("<I", tw, 16)[0]
assert tw_osv != 0

struct.pack_into("<I", img, 16, tw_osv)          # 1
struct.pack_into("<I", img, 1580, 0)             # 2  (v4: signature_size at 44+1536)
k0 = 4096
assert img[k0 + 0x38:k0 + 0x3C] == b"ARMd", "kernel is not an arm64 Image"
old = struct.unpack_from("<Q", img, k0 + 0x10)[0]
struct.pack_into("<Q", img, k0 + 0x10, ks)       # 3
# keep exactly header page + kernel (page-padded); there is no ramdisk/signature
body_len = 4096 + (ks + 4095) // 4096 * 4096
img = img[:body_len] + bytes(max(0, body_len - len(img)))
open(out, "wb").write(img)

# 4. footer: read TWRP's props with avbtool, then add_hash_footer
info = subprocess.run([sys.executable, avbtool, "info_image", "--image", twrp], capture_output=True, text=True, check=True).stdout
props = [l.split("Prop: ", 1)[1] for l in info.splitlines() if "Prop: com.android.build.boot." in l]
args = [sys.executable, avbtool, "add_hash_footer", "--image", out, "--partition_name", "recovery",
        "--partition_size", str(PART), "--algorithm", "NONE"]
for p in props:
    k, v = p.split(" -> ", 1)
    args += ["--prop", f"{k}:{v.strip(chr(39))}"]
subprocess.run(args, check=True)

o = open(out, "rb").read()
assert len(o) == PART and o[-64:-60] == b"AVBf"
print(f"os_version {osv:#x} -> {tw_osv:#x}; signature_size -> 0; Image image_size {old:#x} -> {ks:#x}; "
      f"footer props {props}; size {len(o)}; sha256 {hashlib.sha256(o).hexdigest()}")
