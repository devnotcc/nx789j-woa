#include "nxtouch.h"

#define BERLIN_BOOTOPTION_ADDR  0x10000UL
#define BERLIN_FW_VERSION_ADDR  0x10014UL
#define BERLIN_IC_INFO_ADDR     0x10070UL

#define BERLIN_SPI_WRITE_FLAG   0xF0
#define BERLIN_SPI_READ_FLAG    0xF1
#define BERLIN_READ_PREFIX_LEN  8   // 0xF1 + addr(4) + dummy(3) for GT9916 (Berlin-D)
#define BERLIN_WRITE_PREFIX_LEN 5   // 0xF0 + addr(4)

static USHORT Le16(const UCHAR *p) { return (USHORT)p[0] | ((USHORT)p[1] << 8); }
static ULONG Le32(const UCHAR *p) { ULONG v; RtlCopyMemory(&v, p, 4); return v; }

static BOOLEAN ChecksumValid(const UCHAR *data, ULONG len)
{
    ULONG sum = 0, i;
    if (len < 2) return FALSE;
    for (i = 0; i < len - 2; i++) sum += data[i];
    return (USHORT)sum == Le16(data + len - 2);
}

static BOOLEAN IsDummy(const UCHAR *data, ULONG len)
{
    for (ULONG i = 0; i < len; i++)
        if (data[i] > 0 && data[i] < 0xFF) return FALSE;
    return TRUE;
}

static NTSTATUS BerlinRead(NXTOUCH_DEV *d, ULONG Addr, UCHAR *Out, ULONG Len)
{
    UCHAR tx[BERLIN_READ_PREFIX_LEN + 1024];
    UCHAR rx[BERLIN_READ_PREFIX_LEN + 1024];
    NTSTATUS st;
    if (Len > 1024) return STATUS_INVALID_PARAMETER;
    RtlZeroMemory(tx, BERLIN_READ_PREFIX_LEN + Len);
    tx[0] = BERLIN_SPI_READ_FLAG;
    tx[1] = (UCHAR)(Addr >> 24);
    tx[2] = (UCHAR)(Addr >> 16);
    tx[3] = (UCHAR)(Addr >> 8);
    tx[4] = (UCHAR)(Addr);
    tx[5] = 0xFF; tx[6] = 0xFF; tx[7] = 0xFF;
    st = GeniSpiTransfer(d, tx, rx, BERLIN_READ_PREFIX_LEN + Len);
    if (NT_SUCCESS(st))
        RtlCopyMemory(Out, rx + BERLIN_READ_PREFIX_LEN, Len);
    return st;
}

static NTSTATUS BerlinWrite(NXTOUCH_DEV *d, ULONG Addr, const UCHAR *Data, ULONG Len)
{
    UCHAR tx[BERLIN_WRITE_PREFIX_LEN + 64];
    if (Len > 64) return STATUS_INVALID_PARAMETER;
    tx[0] = BERLIN_SPI_WRITE_FLAG;
    tx[1] = (UCHAR)(Addr >> 24);
    tx[2] = (UCHAR)(Addr >> 16);
    tx[3] = (UCHAR)(Addr >> 8);
    tx[4] = (UCHAR)(Addr);
    if (Len && Data) RtlCopyMemory(tx + BERLIN_WRITE_PREFIX_LEN, Data, Len);
    return GeniSpiTransfer(d, tx, NULL, BERLIN_WRITE_PREFIX_LEN + Len);
}

NTSTATUS GoodixInit(NXTOUCH_DEV *d, BOOLEAN DoReset)
{
    UCHAR confirm[8] = { 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA };
    UCHAR rx[8], fw[28], ic[1024];
    ULONG icLen, off;
    NTSTATUS st;

    if (DoReset) {
        NtFlushBreadcrumb(L"goodix-reset");
        GoodixHwReset(d);
    }

    NtFlushBreadcrumb(L"goodix-confirm");
    RtlZeroMemory(rx, sizeof(rx));
    {
        NTSTATUS txSt = STATUS_UNSUCCESSFUL, rxSt = 0xFFFFFFFFUL;
        for (ULONG r = 0; r < 3; r++) {
            txSt = BerlinWrite(d, BERLIN_BOOTOPTION_ADDR, confirm, sizeof(confirm));
            rxSt = 0xFFFFFFFFUL;
            if (NT_SUCCESS(txSt)) {
                rxSt = BerlinRead(d, BERLIN_BOOTOPTION_ADDR, rx, sizeof(rx));
                st = rxSt;
            } else {
                st = txSt;
            }
            if (NT_SUCCESS(st) && RtlCompareMemory(confirm, rx, sizeof(confirm)) == sizeof(confirm))
                break;
            st = STATUS_DEVICE_NOT_READY;
        }
        NtRegDword(L"GoodixConfirmTxStatus", (ULONG)txSt);
        NtRegDword(L"GoodixConfirmRxStatus", (ULONG)rxSt);
    }
    NtRegDword(L"GoodixConfirmOk", NT_SUCCESS(st) ? 1 : 0);
    NtRegBin(L"GoodixConfirmRx", rx, sizeof(rx));
    if (!NT_SUCCESS(st)) return st;

    NtFlushBreadcrumb(L"goodix-fwver");
    st = BerlinRead(d, BERLIN_FW_VERSION_ADDR, fw, sizeof(fw));
    if (!NT_SUCCESS(st)) return st;
    NtRegBin(L"GoodixFwVer", fw, sizeof(fw));
    if (IsDummy(fw, sizeof(fw)) || !ChecksumValid(fw, sizeof(fw))) {
        NtRegDword(L"GoodixFwCsumOk", 0);
        return STATUS_DEVICE_DATA_ERROR;
    }
    NtRegDword(L"GoodixFwCsumOk", 1);

    NtFlushBreadcrumb(L"goodix-icinfo");
    st = BerlinRead(d, BERLIN_IC_INFO_ADDR, ic, 2);
    if (!NT_SUCCESS(st)) return st;
    icLen = Le16(ic);
    NtRegDword(L"GoodixIcInfoLen", icLen);
    if (icLen < 32 || icLen >= sizeof(ic)) return STATUS_INVALID_BUFFER_SIZE;
    st = BerlinRead(d, BERLIN_IC_INFO_ADDR, ic, icLen);
    if (!NT_SUCCESS(st)) return st;
    if (IsDummy(ic, icLen) || !ChecksumValid(ic, icLen)) {
        NtRegDword(L"GoodixIcCsumOk", 0);
        return STATUS_DEVICE_DATA_ERROR;
    }
    NtRegDword(L"GoodixIcCsumOk", 1);
    NtRegBin(L"GoodixIcInfoRaw", ic, icLen);

    // Parse IC_INFO matching upstream goodix_berlin_parse_ic_info:
    // [0..1]=len, [2..17]=ic_info_version(16), [18..27]=ic_info_feature(10),
    // [28..31]=drv_num, sen_num, button_num, force_num (4 bytes)
    off = 2 + 16 + 10;
    if (off + 4 >= icLen) return STATUS_DEVICE_DATA_ERROR;
    d->DrvNum = ic[off];
    d->SenNum = ic[off + 1];
    NtRegDword(L"DrvNum", d->DrvNum);
    NtRegDword(L"SenNum", d->SenNum);
    NtRegDword(L"GoodixIcDrvSen", (ULONG)ic[off] | ((ULONG)ic[off + 1] << 8));
    off += 4;
    for (ULONG p = 0; p < 5; p++) {
        if (off >= icLen) return STATUS_DEVICE_DATA_ERROR;
        off += 1 + (ULONG)ic[off] * 2UL; // 5 u16 arrays: active_scan_rate, mutual_freq, self_tx, self_rx, stylus
    }
    if (off + 48 > icLen) return STATUS_DEVICE_DATA_ERROR;
    NtRegDword(L"GoodixIcMiscOff", off);

    // goodix_berlin_ic_info_misc:
    // +0: cmd_addr(4), ..., +24: frame_data_addr(4), ..., +44: touch_data_addr(4)
    d->CmdAddr = Le32(ic + off + 0);
    d->FrameDataAddr = Le32(ic + off + 24);
    d->TouchDataAddr = Le32(ic + off + 44);
    NtRegDword(L"GoodixCmdAddr", d->CmdAddr);
    NtRegDword(L"GoodixFrameAddr", d->FrameDataAddr);
    NtRegDword(L"GoodixTouchAddr", d->TouchDataAddr);

    if (off + 64 <= icLen) {
        d->FrameHeadLen = Le16(ic + off + 28);
        d->FwAttrLen = Le16(ic + off + 30);
        d->FwLogLen = Le16(ic + off + 32);
        d->MutualStructLen = Le16(ic + off + 38);
        d->SelfStructLen = Le16(ic + off + 40);
        d->MutualRawAddr = Le32(ic + off + 56);
        d->MutualDiffAddr = Le32(ic + off + 60);
        NtRegDword(L"GoodixFrameHeadLen", d->FrameHeadLen);
        NtRegDword(L"GoodixFwAttrLen", d->FwAttrLen);
        NtRegDword(L"GoodixFwLogLen", d->FwLogLen);
        NtRegDword(L"GoodixMutualStructLen", d->MutualStructLen);
        NtRegDword(L"GoodixSelfStructLen", d->SelfStructLen);
        NtRegDword(L"GoodixTouchHeadLen", Le16(ic + off + 48));
        NtRegDword(L"GoodixPointStructLen", Le16(ic + off + 50));
        NtRegDword(L"GoodixMutualRawAddr", d->MutualRawAddr);
        NtRegDword(L"GoodixMutualDiffAddr", d->MutualDiffAddr);
    }
    NtRegBin(L"GoodixIcMiscRaw", ic + off, min(icLen - off, 64UL));
    return d->TouchDataAddr ? STATUS_SUCCESS : STATUS_NOT_SUPPORTED;
}

NTSTATUS GoodixPollTouch(NXTOUCH_DEV *d, NXTOUCH_CONTACT *Out, ULONG *OutCount)
{
    UCHAR buf[8 + 8 * GOODIX_MAX_CONTACTS + 2];
    UCHAR zero = 0;
    ULONG n, i;
    NTSTATUS st;

    *OutCount = 0;
    if (!d->TouchDataAddr) return STATUS_DEVICE_NOT_READY;

    // Read header (8) + 2 contacts (16) + csum (2) = 26 bytes
    st = BerlinRead(d, d->TouchDataAddr, buf, 26);
    if (!NT_SUCCESS(st)) return st;
    RtlCopyMemory(d->LastPollHdr, buf, 8);
    if (buf[0] == 0) {
        d->EvTypeEmpty++;
        return STATUS_NO_MORE_ENTRIES;
    }
    RtlCopyMemory(d->LastEventHdr, buf, 8);
    d->LastEventHdrValid = TRUE;
    if (!ChecksumValid(buf, 8)) {
        (void)BerlinWrite(d, d->TouchDataAddr, &zero, 1);
        d->TouchErrCount++;
        return STATUS_CRC_ERROR;
    }
    if (!(buf[0] & 0x80)) {
        if (buf[0] & 0x40) d->EvTypeRequest++;
        else d->EvTypeOther++;
        (void)BerlinWrite(d, d->TouchDataAddr, &zero, 1);
        return STATUS_NO_MORE_ENTRIES;
    }
    d->EvTypeTouch++;

    n = buf[2] & 0x0F;
    if (n > GOODIX_MAX_CONTACTS) {
        (void)BerlinWrite(d, d->TouchDataAddr, &zero, 1);
        d->TouchErrCount++;
        return STATUS_DATA_ERROR;
    }
    if (n > 2) {
        st = BerlinRead(d, d->TouchDataAddr + 26, buf + 26, (n - 2) * 8);
        if (!NT_SUCCESS(st)) {
            (void)BerlinWrite(d, d->TouchDataAddr, &zero, 1);
            return st;
        }
    }
    if (n > 0 && !ChecksumValid(buf + 8, n * 8 + 2)) {
        (void)BerlinWrite(d, d->TouchDataAddr, &zero, 1);
        d->TouchErrCount++;
        return STATUS_CRC_ERROR;
    }

    for (i = 0; i < n; i++) {
        const UCHAR *t = buf + 8 + i * 8;
        ULONG rawX = Le16(t + 2), rawY = Le16(t + 4), rawW = Le16(t + 6);
        UCHAR type = t[0] & 0x0F;
        if (type == 1 || type == 3) continue; // skip stylus
        Out[*OutCount].Active = TRUE;
        Out[*OutCount].Id = (t[0] >> 4) & 0x0F;
        Out[*OutCount].X = (USHORT)min((rawX * DISP_WIDTH) / TOUCH_MAX_X, DISP_WIDTH - 1);
        Out[*OutCount].Y = (USHORT)min((rawY * DISP_HEIGHT) / TOUCH_MAX_Y, DISP_HEIGHT - 1);
        Out[*OutCount].W = (USHORT)rawW;
        (*OutCount)++;
    }

    (void)BerlinWrite(d, d->TouchDataAddr, &zero, 1);
    d->TouchEventCount++;
    return STATUS_SUCCESS;
}

NTSTATUS GoodixSendCmd(NXTOUCH_DEV *d, UCHAR Cmd, const UCHAR *Data, ULONG DataLen, UCHAR *AckOut, UCHAR *ReplyBuf8)
{
    UCHAR pkt[16];
    UCHAR rx[8];
    ULONG cmdLen, sum = 0, i;
    NTSTATUS st;
    LARGE_INTEGER delay;

    if (AckOut) *AckOut = 0xFF;
    if (ReplyBuf8) RtlZeroMemory(ReplyBuf8, 8);
    if (!d->CmdAddr || DataLen > 8) return STATUS_INVALID_PARAMETER;

    RtlZeroMemory(pkt, sizeof(pkt));
    cmdLen = 4 + DataLen; // len(1) + cmd(1) + data(DataLen) + csum(2)
    pkt[0] = 0;           // state
    pkt[1] = 0;           // ack
    pkt[2] = (UCHAR)cmdLen;
    pkt[3] = Cmd;
    if (DataLen > 0 && Data)
        RtlCopyMemory(pkt + 4, Data, DataLen);

    for (i = 2; i < 2 + cmdLen - 2; i++)
        sum += pkt[i];
    pkt[2 + cmdLen - 2] = (UCHAR)(sum & 0xFF);
    pkt[2 + cmdLen - 1] = (UCHAR)((sum >> 8) & 0xFF);

    st = BerlinWrite(d, d->CmdAddr, pkt, 2 + cmdLen);
    if (!NT_SUCCESS(st)) return st;

    RtlZeroMemory(rx, sizeof(rx));
    delay.QuadPart = -20000LL; // 2 ms
    for (i = 0; i < 25; i++) {
        KeDelayExecutionThread(KernelMode, FALSE, &delay);
        st = BerlinRead(d, d->CmdAddr, rx, sizeof(rx));
        if (!NT_SUCCESS(st)) continue;
        if (rx[1] == 0x80) {
            if (AckOut) *AckOut = rx[1];
            if (ReplyBuf8) RtlCopyMemory(ReplyBuf8, rx, sizeof(rx));
            return STATUS_SUCCESS;
        }
        if (rx[1] != 0x00 && rx[1] != 0x02) {
            if (AckOut) *AckOut = rx[1];
            if (ReplyBuf8) RtlCopyMemory(ReplyBuf8, rx, sizeof(rx));
            return STATUS_UNSUCCESSFUL;
        }
    }

    if (AckOut) *AckOut = rx[1];
    if (ReplyBuf8) RtlCopyMemory(ReplyBuf8, rx, sizeof(rx));
    return STATUS_IO_TIMEOUT;
}

NTSTATUS GoodixReadFrameDiag(NXTOUCH_DEV *d, UCHAR *Frame64, UCHAR *TouchHdr8)
{
    NTSTATUS st;
    if (!d->FrameDataAddr || !d->TouchDataAddr) return STATUS_DEVICE_NOT_READY;
    st = BerlinRead(d, d->FrameDataAddr, Frame64, 64);
    if (!NT_SUCCESS(st)) return st;
    return BerlinRead(d, d->TouchDataAddr, TouchHdr8, 8);
}

NTSTATUS GoodixReadRaw(NXTOUCH_DEV *d, ULONG Addr, UCHAR *Out, ULONG Len, UCHAR *TxScratch, UCHAR *RxScratch)
{
    NTSTATUS st;
    if (!Addr || !Out || !TxScratch || !RxScratch || Len == 0 || Len > (GOODIX_FRAME_SPI_MAX - BERLIN_READ_PREFIX_LEN))
        return STATUS_INVALID_PARAMETER;

    RtlZeroMemory(TxScratch, BERLIN_READ_PREFIX_LEN + Len);
    TxScratch[0] = BERLIN_SPI_READ_FLAG;
    TxScratch[1] = (UCHAR)(Addr >> 24);
    TxScratch[2] = (UCHAR)(Addr >> 16);
    TxScratch[3] = (UCHAR)(Addr >> 8);
    TxScratch[4] = (UCHAR)(Addr);
    TxScratch[5] = 0xFF;
    TxScratch[6] = 0xFF;
    TxScratch[7] = 0xFF;

    st = GeniSpiTransfer(d, TxScratch, RxScratch, BERLIN_READ_PREFIX_LEN + Len);
    if (NT_SUCCESS(st))
        RtlCopyMemory(Out, RxScratch + BERLIN_READ_PREFIX_LEN, Len);
    return st;
}
