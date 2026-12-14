/*
 * iospy: logs every read the game makes from .rpf archives. Read-only, development use only.
 *
 * Loaded from a runner's mods\ folder. Hooks ntdll!NtReadFile and ntdll!NtClose.
 * Cannot run together with the dub mod DLL (both hook the same stub).
 *
 * Log: <dll dir>\iospy-YYYYMMDD-HHMMSS.csv
 *   #file,<idx>,<path>          once per archive seen
 *   <t_ms>,<idx>,<offset>,<len>,<tid>
 *   MARK,<t_ms>,<n>             F8 key (beeps)
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winternl.h>
#include <stdio.h>
#include <wchar.h>

typedef NTSTATUS (NTAPI *NtReadFile_t)(HANDLE, HANDLE, PVOID, PVOID, PIO_STATUS_BLOCK, PVOID, ULONG, PLARGE_INTEGER, PULONG);
typedef NTSTATUS (NTAPI *NtClose_t)(HANDLE);
typedef NTSTATUS (NTAPI *NtQueryInformationFile_t)(HANDLE, PIO_STATUS_BLOCK, PVOID, ULONG, ULONG);

static NtReadFile_t orig_read;
static NtClose_t orig_close;
static NtQueryInformationFile_t qif;
static LARGE_INTEGER qpc_freq, qpc_start;

/* handle -> file index (-1 = ignored, 0 = unknown) */
#define TBL 16384
static struct { ULONG_PTR h; int idx; } tbl[TBL];
static SRWLOCK tbl_lock = SRWLOCK_INIT;
#define MAXFILES 512
static int nfiles;

/* log double buffer */
#define BUFSZ (8 << 20)
static char *buf_a, *buf_b;
static size_t buf_len;
static SRWLOCK buf_lock = SRWLOCK_INIT;
static HANDLE log_h = INVALID_HANDLE_VALUE;
static volatile LONG running = 1;
static DWORD tls_guard = TLS_OUT_OF_INDEXES;

static double now_ms(void) {
    LARGE_INTEGER t; QueryPerformanceCounter(&t);
    return (double)(t.QuadPart - qpc_start.QuadPart) * 1000.0 / (double)qpc_freq.QuadPart;
}

static void emit(const char *s, int n) {
    AcquireSRWLockExclusive(&buf_lock);
    if (buf_len + n < BUFSZ) { memcpy(buf_a + buf_len, s, n); buf_len += n; }
    ReleaseSRWLockExclusive(&buf_lock);
}

static int slot_find(ULONG_PTR h) {
    unsigned i = (unsigned)((h >> 2) * 2654435761u) % TBL;
    for (int k = 0; k < TBL; k++, i = (i + 1) % TBL)
        if (tbl[i].h == h || tbl[i].h == 0) return (int)i;
    return -1;
}

static int classify(HANDLE h) {
    if (GetFileType(h) != FILE_TYPE_DISK) return -1;
    WCHAR path[1024];
    DWORD n = GetFinalPathNameByHandleW(h, path, 1024, FILE_NAME_NORMALIZED);
    if (n == 0 || n >= 1024 || n < 4 || _wcsicmp(path + n - 4, L".rpf") != 0) return -1;
    int idx;
    AcquireSRWLockExclusive(&buf_lock);
    idx = ++nfiles;
    ReleaseSRWLockExclusive(&buf_lock);
    char line[1200];
    int len = _snprintf(line, sizeof line, "#file,%d,%ls\n", idx, path);
    if (len > 0) emit(line, len);
    return idx;
}

static int lookup(HANDLE h) {
    ULONG_PTR k = (ULONG_PTR)h;
    AcquireSRWLockShared(&tbl_lock);
    int s = slot_find(k);
    int v = (s >= 0 && tbl[s].h == k) ? tbl[s].idx : 0;
    ReleaseSRWLockShared(&tbl_lock);
    if (v) return v;
    v = classify(h);
    AcquireSRWLockExclusive(&tbl_lock);
    s = slot_find(k);
    if (s >= 0) { tbl[s].h = k; tbl[s].idx = v; }
    ReleaseSRWLockExclusive(&tbl_lock);
    return v;
}

static NTSTATUS NTAPI hook_read(HANDLE h, HANDLE ev, PVOID apc, PVOID ctx, PIO_STATUS_BLOCK iosb,
                                PVOID buffer, ULONG length, PLARGE_INTEGER off, PULONG key) {
    if (TlsGetValue(tls_guard)) return orig_read(h, ev, apc, ctx, iosb, buffer, length, off, key);
    TlsSetValue(tls_guard, (LPVOID)1);
    int idx = lookup(h);
    if (idx > 0) {
        LONGLONG pos = -1;
        if (off && !(off->HighPart == -1 && (off->LowPart == 0xFFFFFFFE || off->LowPart == 0xFFFFFFFF)))
            pos = off->QuadPart;
        else {
            IO_STATUS_BLOCK io; LARGE_INTEGER cur;
            if (qif && qif(h, &io, &cur, sizeof cur, 14 /* FilePositionInformation */) >= 0) pos = cur.QuadPart;
        }
        char line[96];
        int len = _snprintf(line, sizeof line, "%.3f,%d,%lld,%lu,%lu\n", now_ms(), idx, pos, length, GetCurrentThreadId());
        if (len > 0) emit(line, len);
    }
    TlsSetValue(tls_guard, NULL);
    return orig_read(h, ev, apc, ctx, iosb, buffer, length, off, key);
}

static NTSTATUS NTAPI hook_close(HANDLE h) {
    ULONG_PTR k = (ULONG_PTR)h;
    AcquireSRWLockExclusive(&tbl_lock);
    int s = slot_find(k);
    if (s >= 0 && tbl[s].h == k) {
        tbl[s].h = 0; tbl[s].idx = 0;
        unsigned i = (unsigned)(s + 1) % TBL;
        while (tbl[i].h) {
            ULONG_PTR hh = tbl[i].h; int vv = tbl[i].idx;
            tbl[i].h = 0; tbl[i].idx = 0;
            int t = slot_find(hh); tbl[t].h = hh; tbl[t].idx = vv;
            i = (i + 1) % TBL;
        }
    }
    ReleaseSRWLockExclusive(&tbl_lock);
    return orig_close(h);
}

/* Overwrites an ntdll syscall stub (mov r10,rcx; mov eax,SSN ...) with a jump to our hook.
   The returned trampoline performs the original syscall. */
static void *hook_syscall_stub(const char *name, void *hook, char *msg, size_t msgsz) {
    BYTE *p = (BYTE *)GetProcAddress(GetModuleHandleA("ntdll.dll"), name);
    if (!p) { _snprintf(msg, msgsz, "#error,%s not found\n", name); return NULL; }
    if (!(p[0] == 0x4C && p[1] == 0x8B && p[2] == 0xD1 && p[3] == 0xB8)) {
        _snprintf(msg, msgsz, "#error,%s already modified (%02x %02x %02x %02x), hook skipped\n", name, p[0], p[1], p[2], p[3]);
        return NULL;
    }
    DWORD ssn = *(DWORD *)(p + 4);
    BYTE *tr = (BYTE *)VirtualAlloc(NULL, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!tr) { _snprintf(msg, msgsz, "#error,VirtualAlloc\n"); return NULL; }
    BYTE stub[] = { 0x4C, 0x8B, 0xD1, 0xB8, 0, 0, 0, 0, 0x0F, 0x05, 0xC3 };
    memcpy(stub + 4, &ssn, 4);
    memcpy(tr, stub, sizeof stub);
    BYTE jmp[14] = { 0xFF, 0x25, 0, 0, 0, 0 };
    memcpy(jmp + 6, &hook, 8);
    DWORD old;
    if (!VirtualProtect(p, sizeof jmp, PAGE_EXECUTE_READWRITE, &old)) { _snprintf(msg, msgsz, "#error,VirtualProtect\n"); return NULL; }
    memcpy(p, jmp, sizeof jmp);
    VirtualProtect(p, sizeof jmp, old, &old);
    FlushInstructionCache(GetCurrentProcess(), p, sizeof jmp);
    _snprintf(msg, msgsz, "#hook,%s,ssn=%lu\n", name, ssn);
    return tr;
}

static DWORD WINAPI writer(LPVOID unused) {
    (void)unused;
    int marks = 0; SHORT prev = 0;
    while (running) {
        Sleep(50);
        SHORT k = GetAsyncKeyState(VK_F8);
        if ((k & 0x8000) && !(prev & 0x8000)) {
            char line[64];
            int len = _snprintf(line, sizeof line, "MARK,%.3f,%d\n", now_ms(), ++marks);
            emit(line, len);
            MessageBeep(MB_OK);
        }
        prev = k;
        AcquireSRWLockExclusive(&buf_lock);
        char *full = buf_a; size_t n = buf_len;
        buf_a = buf_b; buf_b = full; buf_len = 0;
        ReleaseSRWLockExclusive(&buf_lock);
        if (n) { DWORD w; WriteFile(log_h, full, (DWORD)n, &w, NULL); }
    }
    return 0;
}

static void start(HMODULE self) {
    QueryPerformanceFrequency(&qpc_freq); QueryPerformanceCounter(&qpc_start);
    tls_guard = TlsAlloc();
    buf_a = (char *)VirtualAlloc(NULL, BUFSZ, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    buf_b = (char *)VirtualAlloc(NULL, BUFSZ, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!buf_a || !buf_b || tls_guard == TLS_OUT_OF_INDEXES) return;

    WCHAR dir[MAX_PATH], path[MAX_PATH];
    GetModuleFileNameW(self, dir, MAX_PATH);
    WCHAR *slash = wcsrchr(dir, L'\\'); if (slash) *slash = 0;
    SYSTEMTIME st; GetLocalTime(&st);
    _snwprintf(path, MAX_PATH, L"%ls\\iospy-%04d%02d%02d-%02d%02d%02d.csv", dir, st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    log_h = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (log_h == INVALID_HANDLE_VALUE) return;

    char line[512];
    int len = _snprintf(line, sizeof line, "#iospy,start=%04d-%02d-%02d %02d:%02d:%02d.%03d,pid=%lu\n",
                        st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, GetCurrentProcessId());
    emit(line, len);
    emit("t_ms,file,offset,length,tid\n", 28);

    qif = (NtQueryInformationFile_t)GetProcAddress(GetModuleHandleA("ntdll.dll"), "NtQueryInformationFile");
    orig_close = (NtClose_t)hook_syscall_stub("NtClose", (void *)hook_close, line, sizeof line);
    emit(line, (int)strlen(line));
    if (orig_close) {
        orig_read = (NtReadFile_t)hook_syscall_stub("NtReadFile", (void *)hook_read, line, sizeof line);
        emit(line, (int)strlen(line));
    }
    CreateThread(NULL, 0, writer, NULL, 0, NULL);
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID reserved) {
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(inst);
        start(inst);
    } else if (reason == DLL_PROCESS_DETACH) {
        running = 0;
        AcquireSRWLockExclusive(&buf_lock);
        if (buf_len && log_h != INVALID_HANDLE_VALUE) { DWORD w; WriteFile(log_h, buf_a, (DWORD)buf_len, &w, NULL); buf_len = 0; }
        ReleaseSRWLockExclusive(&buf_lock);
    }
    return TRUE;
}
