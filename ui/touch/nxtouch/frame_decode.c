#include "nxtouch.h"

// Exact Goodix Berlin THP frame payload decryptor from libgdix_tsa.so:
// gdix_decrypt @ 0x57120..0x572dc:
//   - Processes 64-byte blocks (16 x 32-bit LE words):
//       dst_words[PERM[i]] = src_words[i] ^ 0x5A5A5A5A
//     where PERM[16] = { 5, 0, 15, 6, 1, 8, 9, 14, 13, 2, 7, 4, 3, 10, 11, 12 }.
//   - Remaining tail bytes (Len & 63) are copied verbatim without XOR.
static const ULONG g_GdixPerm[16] = {
    5, 0, 15, 6, 1, 8, 9, 14, 13, 2, 7, 4, 3, 10, 11, 12
};

VOID GoodixFrameDecrypt(const UCHAR *Src, UCHAR *Dst, ULONG Len)
{
    ULONG off = 0;

    if (!Src || !Dst || Len == 0) return;

    while (off + 64UL <= Len) {
        ULONG tmp[16];
        for (ULONG i = 0; i < 16UL; i++) {
            ULONG w;
            RtlCopyMemory(&w, Src + off + i * 4UL, sizeof(ULONG));
            tmp[g_GdixPerm[i]] = w ^ 0x5A5A5A5AUL;
        }
        RtlCopyMemory(Dst + off, tmp, sizeof(tmp));
        off += 64UL;
    }

    if (off < Len && Dst != Src)
        RtlCopyMemory(Dst + off, Src + off, Len - off);
}
