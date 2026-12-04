#!/usr/bin/env bash
# build_v2m.sh + stage_adsp.py (one-shot ADSP load via PILDxe) -> UsbHostPeachAdsp.efi
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
python3 -B "$here/stage_uefi.py"
python3 -B "$here/stage_v2m.py"
python3 -B "$here/stage_adsp.py"
cp "$here/PeachV2m.h" "$here/PeachSmmu.h" "$here/AdspPil.h" "$here/build/usbhost/"
sed -e '/stage_uefi.py/d' -e 's#cp UsbHostPeach.efi "$here/UsbHostPeachImsi.efi"#cp UsbHostPeach.efi "$here/UsbHostPeachAdsp.efi"#' "$here/build_uefi.sh" > "$here/.build_adsp_inner.sh"
bash "$here/.build_adsp_inner.sh"
