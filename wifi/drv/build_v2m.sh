#!/usr/bin/env bash
# stage_uefi.py + stage_v2m.py (root port on bus 0, MADT MSI frame, iMSI) -> UsbHostPeachV2m.efi
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
python3 -B "$here/stage_uefi.py"
python3 -B "$here/stage_v2m.py"
cp "$here/PeachV2m.h" "$here/PeachSmmu.h" "$here/build/usbhost/"
sed -e '/stage_uefi.py/d' -e 's#cp UsbHostPeach.efi "$here/UsbHostPeachImsi.efi"#cp UsbHostPeach.efi "$here/UsbHostPeachV2m.efi"#' "$here/build_uefi.sh" > "$here/.build_v2m_inner.sh"
bash "$here/.build_v2m_inner.sh"
