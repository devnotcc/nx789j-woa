// Windows service: tells nxwdt that Windows is shutting down. nxstop.exe install | remove | (started by Windows)
#include <windows.h>
#include <stdio.h>

static SERVICE_STATUS_HANDLE gH;
static HANDLE gEnd;

static void Flag(void)
{
    HKEY k;
    DWORD one = 1;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Services\\nxwdt\\Parameters", 0, KEY_SET_VALUE, &k)) return;
    RegSetValueExW(k, L"Stopping", 0, REG_DWORD, (BYTE *)&one, 4);
    one = GetTickCount() / 1000;
    RegSetValueExW(k, L"StopSeen", 0, REG_DWORD, (BYTE *)&one, 4);          // uptime in seconds, only to check that this ran
    RegCloseKey(k);
}
static void State(DWORD s)
{
    SERVICE_STATUS st = { SERVICE_WIN32_OWN_PROCESS, s, s == SERVICE_RUNNING ? SERVICE_ACCEPT_STOP | SERVICE_ACCEPT_SHUTDOWN : 0, 0, 0, 0, 0 };
    SetServiceStatus(gH, &st);
}
static DWORD WINAPI Ctl(DWORD c, DWORD t, void *d, void *x)
{
    if (c == SERVICE_CONTROL_SHUTDOWN) Flag();
    if (c == SERVICE_CONTROL_SHUTDOWN || c == SERVICE_CONTROL_STOP) { State(SERVICE_STOP_PENDING); SetEvent(gEnd); return NO_ERROR; }
    return c == SERVICE_CONTROL_INTERROGATE ? NO_ERROR : ERROR_CALL_NOT_IMPLEMENTED;
}
static void WINAPI Main(DWORD n, LPWSTR *a)
{
    gEnd = CreateEventW(0, TRUE, FALSE, 0);
    gH = RegisterServiceCtrlHandlerExW(L"nxstop", Ctl, 0);
    if (!gH) return;
    State(SERVICE_RUNNING);
    WaitForSingleObject(gEnd, INFINITE);
    State(SERVICE_STOPPED);
}
int wmain(int n, wchar_t **a)
{
    SC_HANDLE m, s;
    if (n < 2) { SERVICE_TABLE_ENTRYW t[] = { { L"nxstop", Main }, { 0, 0 } }; return !StartServiceCtrlDispatcherW(t); }
    m = OpenSCManagerW(0, 0, SC_MANAGER_ALL_ACCESS);
    if (!m) { printf("needs an administrator\n"); return 1; }
    if (!wcscmp(a[1], L"install")) {
        wchar_t p[MAX_PATH + 2] = L"\"";
        GetModuleFileNameW(0, p + 1, MAX_PATH); wcscat(p, L"\"");
        s = CreateServiceW(m, L"nxstop", L"NX789J shutdown watch", SERVICE_ALL_ACCESS, SERVICE_WIN32_OWN_PROCESS, SERVICE_AUTO_START, SERVICE_ERROR_NORMAL, p, 0, 0, 0, 0, 0);
        if (!s) s = OpenServiceW(m, L"nxstop", SERVICE_ALL_ACCESS);
        printf("installed %d started %d\n", s != 0, s && (StartServiceW(s, 0, 0) || GetLastError() == ERROR_SERVICE_ALREADY_RUNNING));
    } else if (!wcscmp(a[1], L"remove")) {
        SERVICE_STATUS st;
        s = OpenServiceW(m, L"nxstop", SERVICE_ALL_ACCESS);
        if (s) { ControlService(s, SERVICE_CONTROL_STOP, &st); printf("removed %d\n", DeleteService(s)); }
    }
    return 0;
}
