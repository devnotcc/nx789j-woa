// small crash-style file of a running program (threads, stacks, modules; no heap): nxdump <pid> <file>
#include <windows.h>
#include <dbghelp.h>
#include <stdio.h>
#include <stdlib.h>
int main(int n, char **a)
{
    if (n < 3) return 1;
    HANDLE p = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | PROCESS_DUP_HANDLE, FALSE, atoi(a[1]));
    HANDLE f = CreateFileA(a[2], GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    DWORD t = GetTickCount();
    BOOL ok = p && MiniDumpWriteDump(p, atoi(a[1]), f, (MINIDUMP_TYPE)(MiniDumpWithThreadInfo | MiniDumpWithUnloadedModules), NULL, NULL, NULL);
    printf("dump %d error %lu in %lu ms\n", ok, GetLastError(), GetTickCount() - t);
    return !ok;
}
