/*
 * natspy: logs the script natives the game calls, to find which one starts a line of dialogue. Development use only.
 *
 * Loaded from a runner's mods\ folder. Once the game image is mapped, hooks the script VM's native call site
 * (image+0x3de7503: lea rcx,[rsp+0xa8]; vzeroupper; call r15, found by the Deezer Radio mod): every native goes
 * through dispatch(), which runs it and queues {time, native, first 5 arguments, return value}.
 * Can run together with the dub mod DLL (different code).
 *
 * Logs, in <dll dir>:
 *   natspy-YYYYMMDD-HHMMSS.csv   always: each (native, argument, string) once, when an argument points to text
 *       #natspy,start=<local time>,pid=<pid>,image=<base>
 *       S,<t_ms>,<native rva>,<arg index>,<string>
 *       MARK,<t_ms>,<n>,on|off      F8 key (beeps): starts / stops the full record
 *   natspy-YYYYMMDD-HHMMSS.bin   between F8 presses: every call, 64-byte records
 *       int64 qpc ticks since start; uint32 native rva; uint32 thread id; uint64 args[5]; uint64 return value
 *       (the .csv header line "#qpc_freq,<f>" gives the tick rate)
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <psapi.h>
#include <stdio.h>
#include <string.h>

#define SITE_RVA 0x3de7503u
static const BYTE site_orig[14] = { 0x48, 0x8d, 0x8c, 0x24, 0xa8, 0x00, 0x00, 0x00, 0xc5, 0xf8, 0x77, 0x41, 0xff, 0xd7 };

typedef struct { LONGLONG qpc; DWORD rva; DWORD tid; ULONGLONG a[5]; ULONGLONG ret; } rec_t;   /* 64 bytes */
#define RING (1 << 20)
static rec_t *ring;
static volatile LONG64 head;           /* next slot to fill */
static LONG64 tail;                    /* next slot to read (writer thread only) */
static volatile LONG64 dropped;
static volatile LONG recording;
static volatile LONG running = 1;
static BYTE *image;
static LARGE_INTEGER qpc_freq, qpc_start;
static HANDLE csv_h = INVALID_HANDLE_VALUE, bin_h = INVALID_HANDLE_VALUE;
static WCHAR bin_path[MAX_PATH];

static double ms_of(LONGLONG ticks) { return (double)ticks * 1000.0 / (double)qpc_freq.QuadPart; }

static void out_csv(const char *s, int n) { DWORD w; if (n > 0) WriteFile(csv_h, s, (DWORD)n, &w, NULL); }

static int ok_ptr(ULONGLONG p) { return p > 0x10000 && p < 0x7fffffff0000ull && (p & 7) == 0; }

/* Runs the native, then queues the call. Called from our stub instead of "call r15". */
static void dispatch(ULONGLONG *ctx, void (*native)(ULONGLONG *)) {
    ULONGLONG args = ctx[0], retp = ctx[1], a[5] = { 0 };
    if (ok_ptr(args)) {
        int n = (int)((0x1000 - (args & 0xFFF)) / 8);          /* stay on the arguments' page */
        for (int i = 0; i < 5 && i < n; i++) a[i] = ((ULONGLONG *)args)[i];
    }
    native(ctx);
    LONG64 i = InterlockedIncrement64(&head) - 1;
    if (i - tail >= RING) { InterlockedIncrement64(&dropped); return; }
    rec_t *r = &ring[i & (RING - 1)];
    LARGE_INTEGER t; QueryPerformanceCounter(&t);
    r->rva = (DWORD)((BYTE *)native - image);
    r->tid = GetCurrentThreadId();
    memcpy(r->a, a, sizeof a);
    r->ret = ok_ptr(retp) ? *(ULONGLONG *)retp : 0;
    MemoryBarrier();
    r->qpc = t.QuadPart - qpc_start.QuadPart + 1;             /* written last: non-zero = ready */
}

/* ------------------------------------------------------------------ strings (writer thread only) */
#define SEEN (1 << 18)
static ULONGLONG *seen_ptr;            /* pointers already examined */
static unsigned *seen_str;             /* (native, arg, text) already logged */

static unsigned mix(ULONGLONG x) { x ^= x >> 33; x *= 0xff51afd7ed558ccdull; x ^= x >> 33; return (unsigned)x; }

static int printable_at(ULONGLONG p, char *s, int max) {
    SIZE_T got = 0;
    if (!ReadProcessMemory(GetCurrentProcess(), (void *)p, s, max, &got) || got == 0) return 0;
    int n = 0;
    while (n < (int)got && s[n] >= 0x20 && s[n] < 0x7f) n++;
    if (n < 3 || n >= (int)got || s[n] != 0) return 0;
    return n;
}

static void look_for_text(const rec_t *r) {
    for (int k = 0; k < 5; k++) {
        ULONGLONG p = r->a[k];
        if (p <= 0x10000 || p >= 0x7fffffff0000ull) continue;
        unsigned h = mix(p ^ ((ULONGLONG)r->rva << 40) ^ ((ULONGLONG)k << 60)) & (SEEN - 1);
        if (seen_ptr[h] == (p ^ r->rva ^ ((ULONGLONG)k << 60))) continue;
        seen_ptr[h] = p ^ r->rva ^ ((ULONGLONG)k << 60);
        char s[128];
        int n = printable_at(p, s, sizeof s);
        if (!n) continue;
        unsigned th = 2166136261u;
        for (int j = 0; j < n; j++) th = (th ^ (BYTE)s[j]) * 16777619u;
        unsigned key = mix(th ^ ((ULONGLONG)r->rva << 8) ^ k) | 1, slot = key & (SEEN - 1);
        while (seen_str[slot] && seen_str[slot] != key) slot = (slot + 1) & (SEEN - 1);
        if (seen_str[slot]) continue;
        seen_str[slot] = key;
        char line[256];
        int len = _snprintf(line, sizeof line, "S,%.3f,%lx,%d,%.*s\n", ms_of(r->qpc), r->rva, k, n, s);
        out_csv(line, len);
    }
}

/* ------------------------------------------------------------------ hook */
static BYTE *near_page(BYTE *base, SIZE_T size) {
    for (LONGLONG d = 0x10000; d < 0x70000000; d += 0x10000) {
        BYTE *c[2] = { base - d, base + size + d };
        for (int i = 0; i < 2; i++) {
            if ((ULONG_PTR)c[i] < 0x10000) continue;
            BYTE *p = VirtualAlloc((BYTE *)((ULONG_PTR)c[i] & ~(ULONG_PTR)0xFFFF), 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
            if (p) return p;
        }
    }
    return NULL;
}

/* site -> stub: the displaced lea and vzeroupper, then dispatch(ctx, r15), then back after the call. */
static int install(BYTE *base, SIZE_T size, char *msg, size_t msgsz) {
    BYTE *site = base + SITE_RVA;
    if (memcmp(site, site_orig, sizeof site_orig) != 0) {
        _snprintf(msg, msgsz, "#error,unexpected code at image+%x\n", SITE_RVA);
        return 0;
    }
    BYTE *page = near_page(base, size);
    if (!page) { _snprintf(msg, msgsz, "#error,no free page near the image\n"); return 0; }
    BYTE c[64]; int n = 0;
    memcpy(c, site_orig, 11); n = 11;                                   /* lea rcx,[rsp+0xa8]; vzeroupper */
    c[n++] = 0x4c; c[n++] = 0x89; c[n++] = 0xfa;                        /* mov rdx, r15 */
    c[n++] = 0x48; c[n++] = 0xb8;                                       /* mov rax, dispatch */
    void *d = (void *)dispatch; memcpy(c + n, &d, 8); n += 8;
    c[n++] = 0xff; c[n++] = 0xd0;                                       /* call rax */
    c[n++] = 0xff; c[n++] = 0x25; memset(c + n, 0, 4); n += 4;          /* jmp [rip+0] */
    void *back = site + sizeof site_orig; memcpy(c + n, &back, 8); n += 8;
    memcpy(page, c, n);
    FlushInstructionCache(GetCurrentProcess(), page, n);
    BYTE j[14];
    LONG rel = (LONG)(page - (site + 5));
    j[0] = 0xE9; memcpy(j + 1, &rel, 4);
    memset(j + 5, 0x90, 9);
    DWORD prot;
    if (!VirtualProtect(site, sizeof j, PAGE_EXECUTE_READWRITE, &prot)) { _snprintf(msg, msgsz, "#error,cannot write the game code\n"); return 0; }
    memcpy(site + 5, j + 5, 9);                 /* the jump last: a thread on the old code runs to the old call */
    MemoryBarrier();
    memcpy(site, j, 5);
    VirtualProtect(site, sizeof j, prot, &prot);
    FlushInstructionCache(GetCurrentProcess(), site, sizeof j);
    _snprintf(msg, msgsz, "#hook,image+%x,stub=%p\n", SITE_RVA, page);
    return 1;
}

static BYTE *find_image(SIZE_T *size) {
    HMODULE mods[1024];
    DWORD need = 0;
    if (!K32EnumProcessModules(GetCurrentProcess(), mods, sizeof mods, &need)) return NULL;
    for (DWORD i = 0; i < need / sizeof *mods && i < 1024; i++) {
        MODULEINFO mi;
        if (!K32GetModuleInformation(GetCurrentProcess(), mods[i], &mi, sizeof mi)) continue;
        if (mi.SizeOfImage < 0x4000000 || mi.SizeOfImage <= SITE_RVA + 16) continue;
        BYTE *s = (BYTE *)mi.lpBaseOfDll + SITE_RVA;
        MEMORY_BASIC_INFORMATION mb;
        if (!VirtualQuery(s, &mb, sizeof mb) || mb.State != MEM_COMMIT || (mb.Protect & (PAGE_NOACCESS | PAGE_GUARD))) continue;
        if (memcmp(s, site_orig, sizeof site_orig) == 0) { *size = mi.SizeOfImage; return mi.lpBaseOfDll; }
    }
    return NULL;
}

/* ------------------------------------------------------------------ writer */
static void drain(void) {
    while (tail < head) {
        rec_t *r = &ring[tail & (RING - 1)];
        if (!r->qpc) break;                     /* reserved, not written yet */
        MemoryBarrier();
        rec_t copy = *r;
        r->qpc = 0;
        tail++;
        copy.qpc -= 1;
        look_for_text(&copy);
        if (recording && bin_h != INVALID_HANDLE_VALUE) { DWORD w; WriteFile(bin_h, &copy, sizeof copy, &w, NULL); }
    }
}

static DWORD WINAPI writer(LPVOID unused) {
    (void)unused;
    int marks = 0; SHORT prev = 0;
    LONG64 last_dropped = 0;
    while (running) {
        Sleep(20);
        SHORT k = GetAsyncKeyState(VK_F8);
        if ((k & 0x8000) && !(prev & 0x8000)) {
            drain();
            if (!recording && bin_h == INVALID_HANDLE_VALUE)
                bin_h = CreateFileW(bin_path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
            recording = !recording;
            LARGE_INTEGER t; QueryPerformanceCounter(&t);
            char line[64];
            int len = _snprintf(line, sizeof line, "MARK,%.3f,%d,%s\n", ms_of(t.QuadPart - qpc_start.QuadPart), ++marks, recording ? "on" : "off");
            out_csv(line, len);
            MessageBeep(MB_OK);
        }
        prev = k;
        drain();
        if (dropped != last_dropped) {
            char line[64];
            int len = _snprintf(line, sizeof line, "#dropped,%lld\n", (long long)dropped);
            out_csv(line, len);
            last_dropped = dropped;
        }
    }
    return 0;
}

static DWORD WINAPI hooker(LPVOID unused) {
    (void)unused;
    SIZE_T size = 0;
    BYTE *base = NULL;
    while (!(base = find_image(&size))) Sleep(200);
    image = base;
    char msg[160], line[200];
    int len = _snprintf(line, sizeof line, "#image,%p,%llu MB\n", base, (ULONGLONG)size >> 20);
    out_csv(line, len);
    install(base, size, msg, sizeof msg);
    out_csv(msg, (int)strlen(msg));
    CreateThread(NULL, 0, writer, NULL, 0, NULL);
    return 0;
}

/* For tests: hook a fake image instead of waiting for the game. */
__declspec(dllexport) int natspy_test(BYTE *base, SIZE_T size) {
    image = base;
    char msg[160];
    int ok = install(base, size, msg, sizeof msg);
    out_csv(msg, (int)strlen(msg));
    CreateThread(NULL, 0, writer, NULL, 0, NULL);
    return ok;
}
__declspec(dllexport) void natspy_record(int on) { recording = on; if (on && bin_h == INVALID_HANDLE_VALUE)
    bin_h = CreateFileW(bin_path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL); }

static void start(HMODULE self, int wait_for_game) {
    QueryPerformanceFrequency(&qpc_freq); QueryPerformanceCounter(&qpc_start);
    ring = VirtualAlloc(NULL, sizeof(rec_t) * RING, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    seen_ptr = VirtualAlloc(NULL, sizeof(ULONGLONG) * SEEN, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    seen_str = VirtualAlloc(NULL, sizeof(unsigned) * SEEN, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!ring || !seen_ptr || !seen_str) return;
    WCHAR dir[MAX_PATH], path[MAX_PATH];
    GetModuleFileNameW(self, dir, MAX_PATH);
    WCHAR *slash = wcsrchr(dir, L'\\'); if (slash) *slash = 0;
    SYSTEMTIME st; GetLocalTime(&st);
    _snwprintf(path, MAX_PATH, L"%ls\\natspy-%04d%02d%02d-%02d%02d%02d.csv", dir, st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    _snwprintf(bin_path, MAX_PATH, L"%ls\\natspy-%04d%02d%02d-%02d%02d%02d.bin", dir, st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    csv_h = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (csv_h == INVALID_HANDLE_VALUE) return;
    char line[200];
    int len = _snprintf(line, sizeof line, "#natspy,start=%04d-%02d-%02d %02d:%02d:%02d.%03d,pid=%lu\n#qpc_freq,%lld\n",
                        st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, st.wMilliseconds,
                        GetCurrentProcessId(), (long long)qpc_freq.QuadPart);
    out_csv(line, len);
    if (wait_for_game) CreateThread(NULL, 0, hooker, NULL, 0, NULL);
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID reserved) {
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(inst);
        WCHAR exe[MAX_PATH];
        GetModuleFileNameW(NULL, exe, MAX_PATH);
        const WCHAR *b = wcsrchr(exe, L'\\');
        start(inst, !(b && _wcsicmp(b + 1, L"test_natspy.exe") == 0));
    } else if (reason == DLL_PROCESS_DETACH) {
        running = 0;
    }
    return TRUE;
}
