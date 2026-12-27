// clk: how QueryPerformanceCounter and the processor's own counter relate
#include <windows.h>
#include <stdio.h>
int main(void)
{
    volatile unsigned char *k = (void *)(ULONG_PTR)0x7FFE0000; LARGE_INTEGER q, f; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&q);
    unsigned long long c = 0;
#if defined(__aarch64__)
    __asm__ volatile("isb; mrs %0, cntvct_el0" : "=r"(c));
#endif
    printf("qpc %lld counter %llu difference %lld bias %lld bypass %x shift %x qpf %lld shared-qpf %lld\n", q.QuadPart, c, (long long)c - q.QuadPart, *(volatile long long *)(k + 0x3B8), k[0x3C6], k[0x3C7], f.QuadPart, *(volatile long long *)(k + 0x300)); return 0;
}
