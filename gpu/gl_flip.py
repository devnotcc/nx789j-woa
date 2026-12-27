# WSL: OpenGL's vsync = Vulkan's vsync (nx_flip.inc) in place of a sleep per picture.  usage: python3 gl_flip.py
import os,shutil
M=os.path.expanduser('~/wintc/mesa/src/gallium/')
def edit(f,pairs):
    if not os.path.exists(M+f+'.preflip'): shutil.copy2(M+f,M+f+'.preflip')
    s=open(M+f+'.preflip').read()
    for a,b in pairs:
        assert s.count(a)==1,(f,s.count(a),a); s=s.replace(a,b)
    if open(M+f).read()!=s: open(M+f,'w').write(s)
edit('frontends/wgl/stw_framebuffer.c',[
 ('   if (interval != 0 && !fb->winsys_framebuffer) {','   nx_swap_interval = interval;\n   if (interval > 1 && !fb->winsys_framebuffer) {        /* 1: the Vulkan driver shows it with the screen (nx_flip) */'),
 ('BOOL\nstw_framebuffer_swap_locked(HDC hdc,','extern int nx_swap_interval;                             /* zink_kopper.c */\n\nBOOL\nstw_framebuffer_swap_locked(HDC hdc,')])
edit('drivers/zink/zink_kopper.c',[
 ('static void\nzink_kopper_set_present_mode_for_interval(','int nx_swap_interval = 1;                                /* what the program asked for last (stw_framebuffer.c) */\n\nstatic void\nzink_kopper_set_present_mode_for_interval('),
 ('    // not hooked up yet so let\'s not sabotage benchmarks\n    cdt->present_mode = VK_PRESENT_MODE_IMMEDIATE_KHR;','    cdt->present_mode = nx_swap_interval || !(cdt->present_modes & BITFIELD_BIT(VK_PRESENT_MODE_IMMEDIATE_KHR)) ? VK_PRESENT_MODE_FIFO_KHR : VK_PRESENT_MODE_IMMEDIATE_KHR;'),
 ('   /* pick up pending present mode updates here */\n','   /* pick up pending present mode updates here */\n   zink_kopper_set_present_mode_for_interval(cdt, 0);\n')])
print('gl ok')
