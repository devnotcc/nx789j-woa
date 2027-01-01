#!/usr/bin/env bash
# In WSL: writes our exact changes to Mesa, DXVK and vkd3d-proton as patches into gpu/patches, and the whole source of nxd3d (AGPL) as an archive
G=/mnt/c/zte/woa-redmagic; P=$G/gpu/patches; mkdir -p $P $G/release
one() {  # folder  output  upstream
  cd ~/wintc/$1 || exit 1; export GIT_INDEX_FILE=$(mktemp -u); git read-tree HEAD; git add -A . ':!*.orig' ':!*.preflip' ':!*.pre32' ':!*__pycache__*' ':!*tu_knl_darwin*' ':!subprojects/*/' 2>/dev/null
  { echo "Base: $3 commit $(git rev-parse HEAD)"; echo "Apply: git checkout <commit> && git apply <this file>"; echo; git diff --cached --ignore-submodules HEAD; } > $P/$2; rm -f $GIT_INDEX_FILE; unset GIT_INDEX_FILE
  ls -la $P/$2; git -C ~/wintc/$1 submodule status 2>/dev/null | head -8; }
one mesa mesa-nx789j.patch https://gitlab.freedesktop.org/mesa/mesa
one dxvk dxvk-nx789j.patch https://github.com/doitsujin/dxvk
one vkd3d-proton vkd3d-proton-nx789j.patch https://github.com/HansKristian-Work/vkd3d-proton
# Microsoft's WDK headers stay out: whoever builds it takes them from their own WDK (winddk_compat.h is not Microsoft's)
cd ~/wintc && W=nxd3d/include/winddk && cat > $W/README.txt <<'NOTE'
Not included, because they belong to Microsoft. Copy them here from the Windows Driver Kit / SDK (folders um, shared and km):
  d3d10TokenizedProgramFormat.hpp d3d10umddi.h d3d11TokenizedProgramFormat.hpp d3d12TokenizedProgramFormat.hpp (also under the name
  d3d12tokenizedprogramformat.hpp) d3dkmddi.h d3dkmdt.h d3dkmthk.h d3dukmdt.h d3dumddi.h dxgiddi.h dxgiformat.h dxgitype.h dxmini.h wmidata.h
Some of the ones used here are newer than WDK 10.0.26100. d3dkmddi.h also needs this near the top:
  #if !defined(_NTDEF_) && !defined(_NTSECAPI_)
  typedef struct _UNICODE_STRING UNICODE_STRING, *PUNICODE_STRING;
  #endif
NOTE
tar --exclude='nxd3d/build*' --exclude='*.d361' --exclude='*.clean*' --exclude='*.pre*' --exclude='*.nxkeep' --exclude='*.v[0-9]*' --exclude='.git' --exclude="$W/d3d*" --exclude="$W/dxgi*" --exclude="$W/dxmini.h" --exclude="$W/wmidata.h" \
  -cJf $G/release/nxd3d-source.tar.xz nxd3d; tar -tJf $G/release/nxd3d-source.tar.xz | grep winddk; ls -la $G/release/nxd3d-source.tar.xz
