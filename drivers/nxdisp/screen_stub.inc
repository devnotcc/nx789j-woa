// The screen side of nxdisp (mode 2). For now: entry points that say "no screens".
NTSTATUS ScrStart(void) { return STATUS_NOT_SUPPORTED; }
void ScrStop(void) { }
static NTSTATUS ChildRelations(const PVOID c, PDXGK_CHILD_DESCRIPTOR r, ULONG n) { UNREFERENCED_PARAMETER(c); UNREFERENCED_PARAMETER(r); UNREFERENCED_PARAMETER(n); return STATUS_SUCCESS; }
static NTSTATUS ChildStatus(const PVOID c, PDXGK_CHILD_STATUS s, BOOLEAN nd) { UNREFERENCED_PARAMETER(c); UNREFERENCED_PARAMETER(s); UNREFERENCED_PARAMETER(nd); return STATUS_NOT_SUPPORTED; }
static NTSTATUS ChildDescriptor(const PVOID c, ULONG uid, PDXGK_DEVICE_DESCRIPTOR d) { UNREFERENCED_PARAMETER(c); UNREFERENCED_PARAMETER(uid); UNREFERENCED_PARAMETER(d); return STATUS_MONITOR_NO_DESCRIPTOR; }
static NTSTATUS APIENTRY ControlInterrupt(const HANDLE h, const DXGK_INTERRUPT_TYPE t, BOOLEAN on) { UNREFERENCED_PARAMETER(h); UNREFERENCED_PARAMETER(t); UNREFERENCED_PARAMETER(on); return STATUS_SUCCESS; }
static void ScreenEntries(DRIVER_INITIALIZATION_DATA *d)
{
    d->DxgkDdiQueryChildRelations = ChildRelations;
    d->DxgkDdiQueryChildStatus = ChildStatus;
    d->DxgkDdiQueryDeviceDescriptor = ChildDescriptor;
    d->DxgkDdiControlInterrupt = ControlInterrupt;
}
