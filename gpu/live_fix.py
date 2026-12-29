import os
p=os.path.expanduser('~/wintc/mesa/src/freedreno/vulkan/tu_device.cc'); s=open(p).read()
def r(a,b):
    global s
    assert s.count(a)==1,(s.count(a),a[:70]); s=s.replace(a,b)
r('''static DWORD WINAPI nx_live_thread(void *p)
{
   struct tu_device *dev = (struct tu_device *) p; char b[256];
   for (;; Sleep(300)) {
      if (!nx_live_read(b, sizeof(b))) continue;
''','''static SRWLOCK nx_live_lock = SRWLOCK_INIT;
static struct tu_device *nx_live_dev;      /* the youngest device alive */
static void nx_live_set(struct tu_device *dev, bool on)
{
   AcquireSRWLockExclusive(&nx_live_lock);
   if (on) nx_live_dev = dev; else if (nx_live_dev == dev) nx_live_dev = NULL;
   ReleaseSRWLockExclusive(&nx_live_lock);
}
static DWORD WINAPI nx_live_thread(void *p)
{
   char b[256];
   for (;; ReleaseSRWLockExclusive(&nx_live_lock), Sleep(300)) {
      AcquireSRWLockExclusive(&nx_live_lock);
      struct tu_device *dev = nx_live_dev;
      if (!dev || !nx_live_read(b, sizeof(b))) continue;
''')
r('''{ char b[256]; if (nx_live_read(b, sizeof(b))) CloseHandle(CreateThread(NULL, 0, nx_live_thread, device, 0, NULL)); }''',
'''{
      static LONG once; char b[256];
      if (nx_live_read(b, sizeof(b))) { nx_live_set(device, true); if (!InterlockedExchange(&once, 1)) CloseHandle(CreateThread(NULL, 0, nx_live_thread, NULL, 0, NULL)); }
   }''')
i=s.find('tu_DestroyDevice(VkDevice'); j=s.find('if (!device)\n      return;\n',i); assert 0<j-i<500
j+=len('if (!device)\n      return;\n'); s=s[:j]+'#if DETECT_OS_WINDOWS\n   nx_live_set(device, false);\n#endif\n'+s[j:]
open(p,'w').write(s); print('ok')
