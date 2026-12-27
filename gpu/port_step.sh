#!/usr/bin/env bash
# In WSL: applies one step of turnip_nxgpu_port.py to the live tree, then rebuilds.  usage: port_step.sh <function>
P=/mnt/c/zte/woa-redmagic/gpu/turnip_nxgpu_port.py; cd ~/wintc/mesa
(sed -n "/^def edit/,/^V=/p" $P; sed -n "/^def $1(/,/^$1()/p" $P) > ../step_$1.py; python3 ../step_$1.py || exit 1
bash /mnt/c/zte/woa-redmagic/gpu/bt.sh
