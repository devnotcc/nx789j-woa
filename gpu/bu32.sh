ls /mnt/c/zte/woa-redmagic/gpu/build_x86.sh /mnt/c/zte/woa-redmagic/gpu/umd/build_x86.sh ~/wintc/build_x86.sh 2>/dev/null
F=$(ls /mnt/c/zte/woa-redmagic/gpu/build_x86.sh /mnt/c/zte/woa-redmagic/gpu/umd/build_x86.sh 2>/dev/null | head -1); J=5 T=280 bash $F d3d
