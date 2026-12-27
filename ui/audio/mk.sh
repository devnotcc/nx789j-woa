#!/usr/bin/env bash
# WSL: mk.sh: builds nxaudio.sys (C++)
CXX="-std=c++17 -fno-exceptions -fno-rtti -fno-threadsafe-statics -Wno-writable-strings -Wno-missing-braces -Wno-sizeof-array-div -Wno-inconsistent-missing-override -Wno-delete-non-abstract-non-virtual-dtor" LIBS="portcls.lib ks.lib" bash $(dirname $0)/nxaudio/build.sh nxaudio
