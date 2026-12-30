// The Wi-Fi firmware's own voltage requests (capability reply, TLV 0x22) turned into messages for the power processor (AOP).
// Tables: this phone's device tree (qcom,cnss-peach: pmu_vreg_map, vreg_pdc_map, vdd-wlan-*-config). No I/O in here, so the PC can test it.
#ifndef PEACH_VOLT_H
#define PEACH_VOLT_H
enum { VoltRails = 4, VoltPins = 10, VoltEntry = 48, VoltMaxEntries = 16, VoltText = 64 };
typedef struct { const char *Name, *Pdc; ULONG Min, Max; } VOLT_RAIL;       // mV
static const VOLT_RAIL VoltRail[VoltRails] = {
    { "s5f", "rf", 876, 1000 }, { "s4d", "bb", 876, 1036 }, { "s3g", "rf", 1860, 2000 }, { "s7i", "rf", 1312, 1340 } };
static const struct { const char *Pin; UCHAR Rail; } VoltPin[VoltPins] = {
    { "VDDD_AON_0P9", 0 }, { "VDDA_RFA_1P9", 2 }, { "VDDA_RFA_1P3", 3 }, { "VDDA_RFA_0P9", 0 }, { "VDDD_WLMX_0P9", 1 },
    { "VDDD_WLCX_0P9", 0 }, { "VDDD_BTCX_0P9", 0 }, { "VDDD_BTCMX_0P9", 0 }, { "VDDA_PCIE_1P2", 3 }, { "VDDA_PCIE_0P9", 3 } };
static const char *const VoltInit[4] = {
    "{class: wlan_pdc, ss: rf, res: s5f.m, enable: 1}", "{class: wlan_pdc, ss: rf, res: s5f.v, enable: 1}",
    "{class: wlan_pdc, ss: rf, res: s5f.v, upval: 876}", "{class: wlan_pdc, ss: rf, res: s5f.v, dwnval: 876}" };
typedef struct { ULONG Up[VoltRails], Down[VoltRails], Entries, Unknown, Refused; } VOLT_PLAN;   // 0 = nothing asked

static ULONG VoltGet(const UCHAR *p) { return p[0] | (ULONG)p[1] << 8 | (ULONG)p[2] << 16 | (ULONG)p[3] << 24; }

static BOOLEAN VoltAsk(ULONG *Slot, ULONG Raw, ULONG Drop, ULONG Max)        // what Android does: up to the next 4 mV, - 16 headroom, + line loss
{
    ULONG v;
    if (Raw < 100 || Raw > 3000) return FALSE;
    v = ((Raw + 3) & ~3UL) - 16 + Drop;
    if (v > Max) return FALSE;                                                // above what Android allows on this rail: not sent
    if (v > *Slot) *Slot = v;
    return TRUE;
}

static BOOLEAN VoltParse(const UCHAR *Data, ULONG Size, VOLT_PLAN *Plan)
{
    ULONG i, k, n;
    for (i = 0; i < VoltRails; i++) Plan->Up[i] = Plan->Down[i] = 0;
    Plan->Entries = Plan->Unknown = Plan->Refused = 0;
    if (!Data || !Size || !(n = Data[0]) || n > VoltMaxEntries || Size != 1 + n * VoltEntry) return FALSE;
    for (i = 0; i < n; i++) {
        const UCHAR *e = Data + 1 + i * VoltEntry;
        ULONG hit = VoltPins;
        for (k = 0; k < VoltPins && hit == VoltPins; k++) {
            const char *s = VoltPin[k].Pin; ULONG c = 0;
            while (c < 32 && s[c] && (UCHAR)s[c] == e[c]) c++;
            if (!s[c] && c < 32 && !e[c]) hit = k;
        }
        if (!VoltGet(e + 32) && !VoltGet(e + 40)) continue;                   // nothing asked for this pin
        Plan->Entries++;
        if (hit == VoltPins) { Plan->Unknown++; continue; }
        k = VoltPin[hit].Rail;
        if (VoltGet(e + 32) && !VoltAsk(&Plan->Up[k], VoltGet(e + 36), 30, VoltRail[k].Max)) Plan->Refused++;
        if (VoltGet(e + 40) && !VoltAsk(&Plan->Down[k], VoltGet(e + 44), 10, VoltRail[k].Max)) Plan->Refused++;
    }
    return Plan->Entries != 0;
}

static VOID VoltMessage(char Out[VoltText], ULONG Rail, BOOLEAN Up, ULONG Value)
{
    const char *part[7] = { "{class: wlan_pdc, ss: ", VoltRail[Rail].Pdc, ", res: ", VoltRail[Rail].Name, Up ? ".v, upval: " : ".v, dwnval: ", 0, "}" };
    char num[12]; ULONG n = 0, i, at = 0, d = 1;
    while (Value / d >= 10) d *= 10;
    for (; d; d /= 10) num[n++] = (char)('0' + Value / d % 10);
    num[n] = 0; part[5] = num;
    for (i = 0; i < 7; i++) for (n = 0; part[i][n] && at < VoltText - 1; n++) Out[at++] = part[i][n];
    while (at < VoltText) Out[at++] = 0;
}
#endif
