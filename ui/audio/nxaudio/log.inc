// a ring of lines, written to C:\Windows\Temp\<LOG_FILE> by LogFlush (PASSIVE_LEVEL)
#define LOG_LINES 256
static struct { volatile LONG ready; char t[200]; } gLine[LOG_LINES];
static volatile LONG gLogIn;
static LONG gLogOut;
NTSYSAPI NTSTATUS NTAPI ZwFlushBuffersFile(HANDLE, PIO_STATUS_BLOCK);
static void Log(const char *f, ...)
{
    va_list a;
    LONG i = InterlockedIncrement(&gLogIn) - 1;
    ULONGLONG ms = KeQueryUnbiasedInterruptTime() / 10000;
    char *t = gLine[i & (LOG_LINES - 1)].t;
    size_t n = 0;
    gLine[i & (LOG_LINES - 1)].ready = 0;
    RtlStringCbPrintfA(t, 198, "%6u.%03u ", (ULONG)(ms / 1000), (ULONG)(ms % 1000));
    RtlStringCbLengthA(t, 198, &n);
    va_start(a, f);
    RtlStringCbVPrintfA(t + n, 196 - n, f, a);
    va_end(a);
    RtlStringCbCatA(t, 198, "\n");
    KeMemoryBarrier();
    gLine[i & (LOG_LINES - 1)].ready = i + 1;
}
static void LogFlush(void)
{
    IO_STATUS_BLOCK io;
    HANDLE h;
    UNICODE_STRING n = RTL_CONSTANT_STRING(L"\\SystemRoot\\Temp\\" LOG_FILE);
    OBJECT_ATTRIBUTES oa;
    if (gLogOut >= gLogIn) return;
    InitializeObjectAttributes(&oa, &n, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    if (!NT_SUCCESS(ZwCreateFile(&h, FILE_APPEND_DATA | SYNCHRONIZE, &oa, &io, NULL, FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ,
                                 FILE_OPEN_IF, FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE, NULL, 0))) return;
    if (gLogIn - gLogOut > LOG_LINES) gLogOut = gLogIn - LOG_LINES;
    while (gLogOut < gLogIn && gLine[gLogOut & (LOG_LINES - 1)].ready == gLogOut + 1) {
        size_t c = 0;
        char *t = gLine[gLogOut & (LOG_LINES - 1)].t;
        RtlStringCbLengthA(t, 200, &c);
        ZwWriteFile(h, NULL, NULL, NULL, &io, t, (ULONG)c, NULL, NULL);
        gLogOut++;
    }
    ZwFlushBuffersFile(h, &io);
    ZwClose(h);
}
