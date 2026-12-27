# In WSL: small changes to Mesa for the OpenGL build (run once per fresh source)
cd ~/wintc/mesa || exit 1
sed -i 's/#if defined(_WIN32) \&\& defined(_WINDOWS_)$/#if defined(_WIN32) \&\& defined(_WINDOWS_) \&\& !defined(__arm64ec__)/' src/mesa/main/dd.h
grep -n -B2 'Should not include <windows' src/mesa/glapi/glapi/gen/gl_table.py src/mesa/glapi/mapi_abi.py
sed -i "/Should not include <windows/{x;s/.*//;x}; s/defined(_WINDOWS_)')/defined(_WINDOWS_) \&\& !defined(__arm64ec__)')/" src/mesa/glapi/glapi/gen/gl_table.py src/mesa/glapi/mapi_abi.py
grep -n -B2 'Should not include <windows' src/mesa/glapi/glapi/gen/gl_table.py src/mesa/glapi/mapi_abi.py src/mesa/main/dd.h
