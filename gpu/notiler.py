# DXVK: desktop behaviour on this chip. The driver mostly draws straight to memory (autotune "profiled" picks), so holding back submissions and
# recording every pass into a secondary command buffer only leaves the chip waiting. dxvk.tilerMode = True brings the old way back.
import os
p=os.path.expanduser('~/wintc/nxd3d/thirdparty/dxvk/src/dxvk/dxvk_device.cpp'); s=open(p).read()
a='''    bool tilerMode = m_adapter->matchesDriver(VK_DRIVER_ID_MESA_TURNIP)
                  || m_adapter->matchesDriver(VK_DRIVER_ID_QUALCOMM_PROPRIETARY)'''
assert s.count(a)==1
s=s.replace(a,'''    // NX789J: not for Turnip, measured faster without
    bool tilerMode = m_adapter->matchesDriver(VK_DRIVER_ID_QUALCOMM_PROPRIETARY)'''); open(p,'w').write(s); print('ok')
