/* Power log, and A/B tests of power saving while Windows sleeps (programs stand still in standby on battery, this thread does not).
   PowLog = REG_BINARY, ring of 1024 records of 16 bytes, one per sweep while on battery or while the screen is off:
     { ULONG seconds since start; SHORT mW (+ = out of the battery); USHORT capacity in 1/100 %; UCHAR screen, usb; USHORT step; ULONG mV | (deep idle etc. later) }
   PowAt = next record. LabMin (default 0 = off): with the screen off and no cable, step n lasts so many minutes; even steps = everything saves,
   odd steps = group (n / 2) % LABG does not (0 = Wi-Fi chip asleep while not connected; measured 12-30/31: display clocks 0, slow looks 32 mW, panel sleep 37 mW, Wi-Fi power save 0). After the screen is on again everything is back at its saving value. */
typedef struct { ULONG Sec; SHORT Mw; USHORT Cap; UCHAR Screen, Usb; USHORT Step; ULONG Mv; } POWREC;
static const struct { ULONG Group; PCWSTR Path, Name; ULONG Normal; } kLab[] = {
    { 0, L"nxpeach\\Parameters", L"WlanIdlePs", 1 },
};
#define LABG 1
#define LABN (sizeof(kLab) / sizeof(kLab[0]))
static POWREC *gPow; static ULONG gPowAt, gPowDirty, gLabStep = 0xFFFF; static LONGLONG gLabT0;
static ULONG gCalm = 1, gLab; static LONGLONG gMwSum; static ULONG gMwN;
static LONGLONG MwNow(NXB *x) { return -(LONGLONG)(LONG)x->Prop[9] * (LONGLONG)(x->Prop[7] / 1000) / 1000000; }
/* group g to 1 (saves) or 0; how = 2: back to its everyday value. g = LABG: all of them */
static void LabSet(ULONG g, ULONG how)
{
    ULONG i, v;
    for (i = 0; i < LABN; i++) if (g == LABG || kLab[i].Group == g) {
        v = how == 2 ? kLab[i].Normal : how;
        RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, kLab[i].Path, kLab[i].Name, REG_DWORD, &v, sizeof(v));
    }
}
static UCHAR MemLevelNow(void)                                  /* nxclk's present memory level, 15 = unknown */
{
    ULONG v = 15;
    RTL_QUERY_REGISTRY_TABLE q[2] = { 0 };
    q[0].Flags = RTL_QUERY_REGISTRY_DIRECT | RTL_QUERY_REGISTRY_TYPECHECK;
    q[0].Name = L"MemCur"; q[0].EntryContext = &v;
    q[0].DefaultType = (REG_DWORD << RTL_QUERY_REGISTRY_TYPECHECK_SHIFT) | REG_NONE;
    if (!NT_SUCCESS(RtlQueryRegistryValues(RTL_REGISTRY_SERVICES, L"nxclk", q, NULL, NULL)) || v > 15) v = 15;
    return (UCHAR)v;
}
static void PowStep(NXB *x)                                     /* once per sweep */
{
    ULONG min = RegRead(L"LabMin", 0), step = 0xFFFF;
    LONGLONG now = NowMs();
    BOOLEAN usb = x->LastUsbOnline != 0, off = x->Screen == 0;
    if (!gPow) {
        gPow = (POWREC *)ExAllocatePool2(POOL_FLAG_PAGED, 1024 * sizeof(POWREC), 'wpXN');
        if (!gPow) return;
        {                                                       /* keep the last run's log: PowLogOld, PowAtOld */
            static UCHAR room[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + 1024 * sizeof(POWREC)];
            KEY_VALUE_PARTIAL_INFORMATION *p = (KEY_VALUE_PARTIAL_INFORMATION *)room;
            UNICODE_STRING kn, vn;
            OBJECT_ATTRIBUTES oa; HANDLE h; ULONG n;
            RtlInitUnicodeString(&kn, L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\nxbatt\\Parameters"); RtlInitUnicodeString(&vn, L"PowLog");
            InitializeObjectAttributes(&oa, &kn, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
            if (NT_SUCCESS(ZwOpenKey(&h, KEY_READ, &oa))) {
                if (NT_SUCCESS(ZwQueryValueKey(h, &vn, KeyValuePartialInformation, p, sizeof(room), &n)) && p->DataLength == 1024 * sizeof(POWREC) && RegRead(L"PowAt", 0) > 20) {
                    RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, L"nxbatt\\Parameters", L"PowLogOld", REG_BINARY, p->Data, p->DataLength);
                    RegDword(L"PowAtOld", RegRead(L"PowAt", 0));
                }
                ZwClose(h);
            }
        }
    }
    if (min && off && !usb) {
        if (!gLabT0) gLabT0 = now;
        step = (ULONG)((now - gLabT0) / 60000 / min);
    } else gLabT0 = 0;
    if (step != gLabStep) {
        LabSet(LABG, step == 0xFFFF ? 2 : 1);
        if (step != 0xFFFF && (step & 1)) LabSet(step / 2 % LABG, 0);
        gLabStep = step;
    }
    gCalm = RegRead(L"Calm", 1); gLab = min != 0 && off;
    if (off || !usb) {
        POWREC *r = &gPow[gPowAt++ & 1023];
        LONGLONG mw = (gMwSum + MwNow(x)) / (gMwN + 1);         /* average since the last sweep */
        gMwSum = 0; gMwN = 0;
        r->Sec = (ULONG)(now / 1000); r->Mw = (SHORT)(mw > 32000 ? 32000 : mw < -32000 ? -32000 : mw);
        r->Cap = (USHORT)x->Prop[4]; r->Screen = (UCHAR)x->Screen; r->Usb = (UCHAR)(usb | MemLevelNow() << 4); r->Step = (USHORT)step; r->Mv = x->Prop[7] / 1000;
        gPowDirty++;
    }
    if (gPowDirty >= 20 || (gPowDirty && !off)) {
        RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, L"nxbatt\\Parameters", L"PowLog", REG_BINARY, gPow, 1024 * sizeof(POWREC));
        RegDword(L"PowAt", gPowAt); gPowDirty = 0;
    }
}
