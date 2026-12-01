import sys; sys.path.insert(0,'drivers')
from peek import run
import pcie_up as p
R,W,D=p.R,p.W,p.D; A,DM=p.PARF,p.DM
def st(tag):
    ops=[R(A+0x1b0),R(DM+0x728),R(DM+0x72c),R(A+0x230),R(A+0x24),R(A+0x2c48),R(p.PHY+0x414),R(DM+0x80)]
    o=run(ops); print(tag,' '.join(f'{a&0xffffff:x}={v:08x}' for (_,a,_),v in zip(ops,o)))
def relaunch(extra):
    ops=[W(A+0x1b0,0)]+p.gpio_out(102,0)+extra+[W(A+0x1b0,0x100),D(2000)]+p.gpio_out(102,1)+[D(100000),D(100000),D(100000)]
    run(ops)
st('now        ')
