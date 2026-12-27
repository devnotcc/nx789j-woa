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
cd ~/wintc && tar --exclude='nxd3d/build*' --exclude='*.d361' --exclude='*.clean*' --exclude='*.pre*' --exclude='*.nxkeep' --exclude='.git' -cJf $G/release/nxd3d-source.tar.xz nxd3d; ls -la $G/release/nxd3d-source.tar.xz
