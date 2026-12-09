#include "nxtouch.h"

#define REPORT_ID_TOUCH      1
#define REPORT_ID_MAX_COUNT  2
#define REPORT_ID_THQA       3

#define FINGER_BLOCK_DEF \
    0x09, 0x22,             /* Usage (Finger) */ \
    0xA1, 0x02,             /* Collection (Logical) */ \
    0x05, 0x0D,             /*   Usage Page (Digitizers) */ \
    0x09, 0x42,             /*   Usage (Tip Switch) */ \
    0x15, 0x00,             /*   Logical Minimum (0) */ \
    0x25, 0x01,             /*   Logical Maximum (1) */ \
    0x75, 0x01,             /*   Report Size (1) */ \
    0x95, 0x01,             /*   Report Count (1) */ \
    0x81, 0x02,             /*   Input (Data,Var,Abs) */ \
    0x95, 0x07,             /*   Report Count (7) - padding */ \
    0x81, 0x03,             /*   Input (Const,Var,Abs) */ \
    0x09, 0x51,             /*   Usage (Contact Identifier) */ \
    0x26, 0xFF, 0x00,       /*   Logical Maximum (255) */ \
    0x75, 0x08,             /*   Report Size (8) */ \
    0x95, 0x01,             /*   Report Count (1) */ \
    0x81, 0x02,             /*   Input (Data,Var,Abs) */ \
    0x05, 0x01,             /*   Usage Page (Generic Desktop) */ \
    0x09, 0x30,             /*   Usage (X) */ \
    0x26, 0xBF, 0x04,       /*   Logical Maximum (1215) */ \
    0x35, 0x00,             /*   Physical Minimum (0) */ \
    0x46, 0xA8, 0x02,       /*   Physical Maximum (680 = 68.0mm) */ \
    0x55, 0x0E,             /*   Unit Exponent (-2) */ \
    0x65, 0x11,             /*   Unit (SI Lin: cm) */ \
    0x75, 0x10,             /*   Report Size (16) */ \
    0x81, 0x02,             /*   Input (Data,Var,Abs) */ \
    0x09, 0x31,             /*   Usage (Y) */ \
    0x26, 0x7F, 0x0A,       /*   Logical Maximum (2687) */ \
    0x46, 0xE6, 0x05,       /*   Physical Maximum (1510 = 151.0mm) */ \
    0x81, 0x02,             /*   Input (Data,Var,Abs) */ \
    0x05, 0x0D,             /*   Usage Page (Digitizers) */ \
    0x09, 0x48,             /*   Usage (Width) */ \
    0x26, 0xFF, 0x00,       /*   Logical Maximum (255) */ \
    0x45, 0x00,             /*   Physical Maximum (0) */ \
    0x65, 0x00,             /*   Unit (None) */ \
    0x55, 0x00,             /*   Unit Exponent (0) */ \
    0x81, 0x02,             /*   Input (Data,Var,Abs) */ \
    0xC0                    /* End Collection */

static UCHAR gTouchReportDesc[] = {
    0x05, 0x0D,             // Usage Page (Digitizers)
    0x09, 0x04,             // Usage (Touch Screen)
    0xA1, 0x01,             // Collection (Application)
    0x85, REPORT_ID_TOUCH,  //   Report ID (1)
    FINGER_BLOCK_DEF,
    FINGER_BLOCK_DEF,
    FINGER_BLOCK_DEF,
    FINGER_BLOCK_DEF,
    FINGER_BLOCK_DEF,
    FINGER_BLOCK_DEF,
    FINGER_BLOCK_DEF,
    FINGER_BLOCK_DEF,
    FINGER_BLOCK_DEF,
    FINGER_BLOCK_DEF,
    0x05, 0x0D,             //   Usage Page (Digitizers)
    0x09, 0x56,             //   Usage (Scan Time)
    0x55, 0x0C,             //   Unit Exponent (-4)
    0x66, 0x01, 0x10,       //   Unit (Seconds)
    0x15, 0x00,             //   Logical Minimum (0)
    0x27, 0xFF, 0xFF, 0x00, 0x00, // Logical Maximum (65535)
    0x75, 0x10,             //   Report Size (16)
    0x95, 0x01,             //   Report Count (1)
    0x81, 0x02,             //   Input (Data,Var,Abs)
    0x09, 0x54,             //   Usage (Contact Count)
    0x25, GOODIX_MAX_CONTACTS, // Logical Maximum (10)
    0x75, 0x08,             //   Report Size (8)
    0x81, 0x02,             //   Input (Data,Var,Abs)
    // Feature Report: Contact Count Maximum
    0x85, REPORT_ID_MAX_COUNT, // Report ID (2)
    0x09, 0x55,             //   Usage (Contact Count Maximum)
    0x25, GOODIX_MAX_CONTACTS,
    0x75, 0x08,
    0x95, 0x01,
    0xB1, 0x02,             //   Feature (Data,Var,Abs)
    // Feature Report: THQA Device Certification Status
    0x85, REPORT_ID_THQA,   //   Report ID (3)
    0x06, 0x00, 0xFF,       //   Usage Page (Vendor Defined 0xFF00)
    0x09, 0xC5,             //   Usage (0xC5)
    0x15, 0x00,
    0x26, 0xFF, 0x00,
    0x75, 0x08,
    0x96, 0x00, 0x01,       //   Report Count (256)
    0xB1, 0x02,             //   Feature (Data,Var,Abs)
    0xC0                    // End Collection
};

#pragma pack(push, 1)
typedef struct _HID_TOUCH_SLOT {
    UCHAR TipSwitch;
    UCHAR ContactId;
    USHORT X;
    USHORT Y;
    USHORT Width;
} HID_TOUCH_SLOT;

typedef struct _HID_TOUCH_REPORT {
    UCHAR ReportId;
    HID_TOUCH_SLOT Slots[GOODIX_MAX_CONTACTS];
    USHORT ScanTime;
    UCHAR ContactCount;
} HID_TOUCH_REPORT;
#pragma pack(pop)

C_ASSERT(sizeof(HID_TOUCH_REPORT) == 84);

static VOID EvtVhfGetFeature(
    PVOID VhfClientContext,
    VHFOPERATIONHANDLE VhfOperationHandle,
    PVOID VhfOperationContext,
    PHID_XFER_PACKET HidTransferPacket)
{
    NTSTATUS st = STATUS_INVALID_PARAMETER;
    UNREFERENCED_PARAMETER(VhfClientContext);
    UNREFERENCED_PARAMETER(VhfOperationContext);

    if (HidTransferPacket->reportId == REPORT_ID_MAX_COUNT && HidTransferPacket->reportBufferLen >= 2) {
        HidTransferPacket->reportBuffer[0] = REPORT_ID_MAX_COUNT;
        HidTransferPacket->reportBuffer[1] = GOODIX_MAX_CONTACTS;
        st = STATUS_SUCCESS;
    } else if (HidTransferPacket->reportId == REPORT_ID_THQA && HidTransferPacket->reportBufferLen >= 257) {
        static const UCHAR thqaHead[12] = { 0xFC, 0x28, 0xFE, 0x84, 0x40, 0xCB, 0x9A, 0x87, 0x0D, 0xBE, 0x57, 0x3C };
        RtlZeroMemory(HidTransferPacket->reportBuffer, HidTransferPacket->reportBufferLen);
        HidTransferPacket->reportBuffer[0] = REPORT_ID_THQA;
        RtlCopyMemory(HidTransferPacket->reportBuffer + 1, thqaHead, sizeof(thqaHead));
        st = STATUS_SUCCESS;
    }
    VhfAsyncOperationComplete(VhfOperationHandle, st);
}

NTSTATUS NxtouchVhfCreate(NXTOUCH_DEV *d)
{
    VHF_CONFIG cfg;
    NTSTATUS st;

    VHF_CONFIG_INIT(&cfg, WdfDeviceWdmGetDeviceObject(d->Device),
                    sizeof(gTouchReportDesc), gTouchReportDesc);
    cfg.VhfClientContext = d;
    cfg.VendorID = 0x27C6;  // Goodix
    cfg.ProductID = 0x9916; // GT9916
    cfg.VersionNumber = 0x0001;
    cfg.EvtVhfAsyncOperationGetFeature = EvtVhfGetFeature;

    st = VhfCreate(&cfg, &d->Vhf);
    if (!NT_SUCCESS(st)) return st;
    st = VhfStart(d->Vhf);
    if (!NT_SUCCESS(st)) {
        VhfDelete(d->Vhf, TRUE);
        d->Vhf = NULL;
        return st;
    }
    d->PrevContactCount = 0;
    d->VhfStarted = TRUE;
    return STATUS_SUCCESS;
}

VOID NxtouchVhfDelete(NXTOUCH_DEV *d)
{
    if (d->Vhf) {
        VhfDelete(d->Vhf, TRUE);
        d->Vhf = NULL;
        d->VhfStarted = FALSE;
        d->PrevContactCount = 0;
    }
}

NTSTATUS NxtouchVhfSubmit(NXTOUCH_DEV *d, const NXTOUCH_CONTACT *Contacts, ULONG Count)
{
    HID_TOUCH_REPORT rep;
    HID_XFER_PACKET pkt;
    ULONG i, j, activeN = min(Count, (ULONG)GOODIX_MAX_CONTACTS), outN = 0;
    NTSTATUS st;

    if (!d->VhfStarted) return STATUS_DEVICE_NOT_READY;
    RtlZeroMemory(&rep, sizeof(rep));
    rep.ReportId = REPORT_ID_TOUCH;

    for (i = 0; i < activeN; i++) {
        rep.Slots[outN].TipSwitch = 1;
        rep.Slots[outN].ContactId = Contacts[i].Id;
        rep.Slots[outN].X = Contacts[i].X;
        rep.Slots[outN].Y = Contacts[i].Y;
        rep.Slots[outN].Width = (USHORT)min(Contacts[i].W, 255);
        outN++;
    }

    // Emit explicit TipSwitch=0 for any previously active contact ID that lifted
    for (i = 0; i < d->PrevContactCount && outN < GOODIX_MAX_CONTACTS; i++) {
        BOOLEAN stillPresent = FALSE;
        for (j = 0; j < activeN; j++) {
            if (Contacts[j].Id == d->PrevContacts[i].Id) {
                stillPresent = TRUE;
                break;
            }
        }
        if (!stillPresent) {
            rep.Slots[outN].TipSwitch = 0;
            rep.Slots[outN].ContactId = d->PrevContacts[i].Id;
            rep.Slots[outN].X = d->PrevContacts[i].X;
            rep.Slots[outN].Y = d->PrevContacts[i].Y;
            rep.Slots[outN].Width = 0;
            outN++;
        }
    }

    if (outN == 0) return STATUS_SUCCESS;

    d->ScanTime += 80; // ~8 ms in 100 us units
    rep.ScanTime = d->ScanTime;
    rep.ContactCount = (UCHAR)outN;

    pkt.reportBuffer = (PUCHAR)&rep;
    pkt.reportBufferLen = sizeof(rep);
    pkt.reportId = REPORT_ID_TOUCH;
    st = VhfReadReportSubmit(d->Vhf, &pkt);
    if (NT_SUCCESS(st)) {
        d->VhfReportCount++;
        d->PrevContactCount = activeN;
        if (activeN > 0) RtlCopyMemory(d->PrevContacts, Contacts, activeN * sizeof(NXTOUCH_CONTACT));
    }
    return st;
}
