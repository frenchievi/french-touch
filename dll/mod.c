/*
 * Dub mod: replaces ranges of game archives (.rpf) in memory, as the game reads them.
 * No file on disk is modified.
 *
 * Loaded from a runner's mods\ folder as <name>.dll. At startup it reads <dll dir>\<name>\*.ftp,
 * so a fork only has to rename the DLL.
 * A patch holds the target archive name, the range, CRC32 of the original and of the result, and
 * ops (copy from the original / insert bytes / zeros / XOR with the original). It holds no game
 * data: the ops are applied to the player's own archive data as it is read, only if the original
 * and the result match their CRC; otherwise the patch is disabled. Any number of patches.
 *
 * Hooks ntdll!NtReadFile: reads that overlap a patched range get their buffer fixed before the caller
 * sees it. Pending reads are waited for (event or handle) and fixed; APC completions are left alone.
 *
 * It also serves texts from <dll dir>\<name>\*.ftt in place of the game's (text.c).
 *
 * Log: <dll dir>\<name>.log
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winternl.h>
#include <stdio.h>
#include <stdarg.h>
#include <wchar.h>

#ifndef FT_VERSION
#define FT_VERSION "dev"
#endif
#ifndef STATUS_PENDING
#define STATUS_PENDING ((NTSTATUS)0x00000103L)
#endif

typedef NTSTATUS (NTAPI *NtReadFile_t)(HANDLE, HANDLE, PVOID, PVOID, PIO_STATUS_BLOCK, PVOID, ULONG, PLARGE_INTEGER, PULONG);
typedef NTSTATUS (NTAPI *NtClose_t)(HANDLE);
typedef NTSTATUS (NTAPI *NtQueryInformationFile_t)(HANDLE, PIO_STATUS_BLOCK, PVOID, ULONG, ULONG);

static NtReadFile_t orig_read;
static NtClose_t orig_close;
static NtQueryInformationFile_t qif;
static DWORD tls_guard = TLS_OUT_OF_INDEXES;
static LARGE_INTEGER qpc_freq, qpc_start;
static WCHAR mod_name[MAX_PATH];

/* ------------------------------------------------------------------ log */
static HANDLE log_h = INVALID_HANDLE_VALUE;
static SRWLOCK log_lock = SRWLOCK_INIT;

static double now_ms(void) {
    LARGE_INTEGER t; QueryPerformanceCounter(&t);
    return (double)(t.QuadPart - qpc_start.QuadPart) * 1000.0 / (double)qpc_freq.QuadPart;
}

static void logf_(const char *fmt, ...) {
    if (log_h == INVALID_HANDLE_VALUE) return;
    char line[1024];
    int n = _snprintf(line, sizeof line, "[%10.1f ms] ", now_ms());
    va_list ap; va_start(ap, fmt);
    int m = _vsnprintf(line + n, sizeof line - n - 2, fmt, ap);
    va_end(ap);
    if (m < 0) m = (int)strlen(line + n);
    n += m; line[n++] = '\r'; line[n++] = '\n';
    AcquireSRWLockExclusive(&log_lock);
    DWORD w; WriteFile(log_h, line, (DWORD)n, &w, NULL);
    ReleaseSRWLockExclusive(&log_lock);
}

/* ------------------------------------------------------------------ CRC32 */
static DWORD crc_tbl[256];
static void crc_init(void) {
    for (DWORD i = 0; i < 256; i++) {
        DWORD c = i;
        for (int k = 0; k < 8; k++) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        crc_tbl[i] = c;
    }
}

/* ------------------------------------------------------------------ patches */
/* Patches are applied on the fly: nothing is rebuilt in memory. On first access the original range and
   the result are checked against their CRC32 (streamed, 1 MiB at a time); then each read gets only the
   ops that overlap it. A copy from the same offset costs nothing (the buffer already holds it). */
typedef struct { ULONGLONG w; DWORD n, src; BYTE t; const BYTE *data; } op_t;
typedef struct {
    WCHAR name[128];          /* .ftp file name */
    int group;                /* index in groups[] (target archive) */
    ULONGLONG off, len;
    DWORD crc_orig, crc_new, nops;
    BYTE *ops, *ops_end;      /* raw ops, inside the loaded file */
    op_t *idx;                /* parsed ops, sorted by output offset */
    volatile LONG state;      /* 0 = not prepared yet, 1 = ready, 2 = disabled */
    volatile LONG hits;
} patch_t;
typedef struct { WCHAR rpf[128]; HANDLE h; } group_t;   /* h: our own handle, to read original bytes */
static patch_t *patches;
static group_t *groups;
static int npatches, ngroups;
static SRWLOCK prep_lock = SRWLOCK_INIT;

static void *grow(void *p, int n, size_t sz) {
    if (n & (n - 1)) return p;                           /* capacity doubles at powers of two */
    return HeapReAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, p, (SIZE_T)(n ? 2 * n : 1) * sz);
}

static int group_of(const WCHAR *rpf) {
    for (int i = 0; i < ngroups; i++)
        if (_wcsicmp(groups[i].rpf, rpf) == 0) return i;
    groups = grow(groups, ngroups, sizeof *groups);
    wcsncpy(groups[ngroups].rpf, rpf, 127);
    groups[ngroups].h = INVALID_HANDLE_VALUE;
    return ngroups++;
}

static void load_patches(const WCHAR *dir) {
    WCHAR pat[MAX_PATH];
    _snwprintf(pat, MAX_PATH, L"%ls\\%ls\\*.ftp", dir, mod_name);
    WIN32_FIND_DATAW fd;
    HANDLE f = FindFirstFileW(pat, &fd);
    if (f == INVALID_HANDLE_VALUE) { logf_("no patch found (%ls)", pat); return; }
    patches = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof *patches);
    groups = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof *groups);
    do {
        WCHAR path[MAX_PATH];
        _snwprintf(path, MAX_PATH, L"%ls\\%ls\\%ls", dir, mod_name, fd.cFileName);
        HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
        if (h == INVALID_HANDLE_VALUE) { logf_("patch %ls: cannot open", fd.cFileName); continue; }
        /* mapped, not read: only the pages that reads need are loaded, and Windows can drop them */
        LARGE_INTEGER sz; GetFileSizeEx(h, &sz);
        HANDLE m = (sz.QuadPart >= 38 && sz.QuadPart < 0xFFFFFFFF) ? CreateFileMappingW(h, NULL, PAGE_READONLY, 0, 0, NULL) : NULL;
        BYTE *buf = m ? (BYTE *)MapViewOfFile(m, FILE_MAP_READ, 0, 0, 0) : NULL;
        DWORD got = (DWORD)sz.QuadPart;
        if (m) CloseHandle(m);
        CloseHandle(h);
        if (!buf || memcmp(buf, "FTPATCH1", 8) != 0) {
            logf_("patch %ls: invalid file", fd.cFileName);
            if (buf) UnmapViewOfFile(buf);
            continue;
        }
        patch_t pt = {0}, *p = &pt;
        memcpy(&p->off, buf + 8, 8); memcpy(&p->len, buf + 16, 8);
        memcpy(&p->crc_orig, buf + 24, 4); memcpy(&p->crc_new, buf + 28, 4); memcpy(&p->nops, buf + 32, 4);
        WORD nl; memcpy(&nl, buf + 36, 2);
        WCHAR rpf[128];
        if (38u + nl > got || nl == 0 || nl >= 127) { logf_("patch %ls: invalid header", fd.cFileName); UnmapViewOfFile(buf); continue; }
        int wn = MultiByteToWideChar(CP_UTF8, 0, (const char *)buf + 38, nl, rpf, 127);
        rpf[wn > 0 ? wn : 0] = 0;
        wcsncpy(p->name, fd.cFileName, 127);
        p->ops = buf + 38 + nl; p->ops_end = buf + got;
        int clash = -1;
        for (int i = 0; i < npatches; i++)
            if (_wcsicmp(groups[patches[i].group].rpf, rpf) == 0 &&
                p->off < patches[i].off + patches[i].len && patches[i].off < p->off + p->len) clash = i;
        if (clash >= 0) {
            logf_("patch %ls: overlaps %ls in %ls, skipped", p->name, patches[clash].name, rpf);
            UnmapViewOfFile(buf);
            continue;
        }
        p->group = group_of(rpf);
        patches = grow(patches, npatches, sizeof *patches);
        patches[npatches++] = pt;
        logf_("patch %ls: %ls, range 0x%llx + %llu bytes, %lu ops", pt.name, rpf, pt.off, pt.len, pt.nops);
    } while (FindNextFileW(f, &fd));
    FindClose(f);
}

#include "text.c"

static BOOL read_at(HANDLE h, ULONGLONG pos, BYTE *dst, DWORD n) {
    while (n) {
        OVERLAPPED ov = {0}; DWORD got = 0;
        ov.Offset = (DWORD)pos; ov.OffsetHigh = (DWORD)(pos >> 32);
        if (!ReadFile(h, dst, n, &got, &ov) || got == 0) return FALSE;
        pos += got; dst += got; n -= got;
    }
    return TRUE;
}

static DWORD crc_update(DWORD c, const BYTE *p, size_t n) {
    while (n--) c = crc_tbl[(c ^ *p++) & 0xFF] ^ (c >> 8);
    return c;
}

/* Writes n output bytes of op o, starting k bytes into it. buf may already hold the original bytes at
   those offsets (have_orig): then a copy or XOR from the same offset needs no read. */
static BOOL op_bytes(const patch_t *p, const op_t *o, DWORD k, DWORD n, BYTE *buf, int have_orig) {
    HANDLE h = groups[p->group].h;
    switch (o->t) {
    case 1:
        if (have_orig && o->src == o->w) return TRUE;
        return read_at(h, p->off + o->src + k, buf, n);
    case 2: memcpy(buf, o->data + k, n); return TRUE;
    case 3: memset(buf, 0, n); return TRUE;
    case 4:
        if (!(have_orig && o->src == o->w) && !read_at(h, p->off + o->src + k, buf, n)) return FALSE;
        for (DWORD i = 0; i < n; i++) buf[i] ^= o->data[k + i];
        return TRUE;
    }
    return FALSE;
}

static BOOL parse_ops(patch_t *p) {
    p->idx = HeapAlloc(GetProcessHeap(), 0, (SIZE_T)(p->nops ? p->nops : 1) * sizeof(op_t));
    if (!p->idx) return FALSE;
    BYTE *q = p->ops; ULONGLONG w = 0;
    for (DWORD i = 0; i < p->nops; i++) {
        op_t *o = &p->idx[i];
        if (q + 5 > p->ops_end) return FALSE;
        o->t = q[0]; memcpy(&o->n, q + 1, 4); q += 5;
        o->w = w; o->src = 0; o->data = NULL;
        if (w + o->n > p->len) return FALSE;
        if (o->t == 1 || o->t == 4) {
            if (q + 4 > p->ops_end) return FALSE;
            memcpy(&o->src, q, 4); q += 4;
            if ((ULONGLONG)o->src + o->n > p->len) return FALSE;
        } else if (o->t != 2 && o->t != 3) return FALSE;
        if (o->t == 2 || o->t == 4) {
            if (q + o->n > p->ops_end) return FALSE;
            o->data = q; q += o->n;
        }
        w += o->n;
    }
    return w == p->len;
}

/* Checks the original and the result against their CRC32; runs once, on first access. */
static void prepare(patch_t *p, const WCHAR *rpf_path) {
    AcquireSRWLockExclusive(&prep_lock);
    if (p->state != 0) { ReleaseSRWLockExclusive(&prep_lock); return; }
    LONG result = 2;
    group_t *g = &groups[p->group];
    if (g->h == INVALID_HANDLE_VALUE)
        g->h = CreateFileW(rpf_path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    const DWORD CH = 1u << 20;
    BYTE *tmp = (BYTE *)VirtualAlloc(NULL, CH, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!tmp || g->h == INVALID_HANDLE_VALUE) { logf_("%ls: cannot prepare (memory or open failed)", p->name); goto done; }
    if (!parse_ops(p)) { logf_("%ls: invalid ops, patch disabled", p->name); goto done; }
    DWORD c = 0xFFFFFFFFu;
    for (ULONGLONG a = 0; a < p->len; a += CH) {
        DWORD n = (DWORD)min(p->len - a, CH);
        if (!read_at(g->h, p->off + a, tmp, n)) { logf_("%ls: short read of the original", p->name); goto done; }
        c = crc_update(c, tmp, n);
    }
    if ((c ^ 0xFFFFFFFFu) != p->crc_orig) {
        logf_("%ls: original CRC mismatch (%08lx, expected %08lx): different game version? patch disabled",
              p->name, c ^ 0xFFFFFFFFu, p->crc_orig);
        goto done;
    }
    c = 0xFFFFFFFFu;
    for (DWORD i = 0; i < p->nops; i++)
        for (DWORD k = 0; k < p->idx[i].n; k += CH) {
            DWORD n = min(p->idx[i].n - k, CH);
            if (!op_bytes(p, &p->idx[i], k, n, tmp, 0)) { logf_("%ls: short read of the original", p->name); goto done; }
            c = crc_update(c, tmp, n);
        }
    if ((c ^ 0xFFFFFFFFu) != p->crc_new) { logf_("%ls: result CRC mismatch (%08lx): patch disabled", p->name, c ^ 0xFFFFFFFFu); goto done; }
    result = 1;
    logf_("%ls: ready (original and result verified, %lu ops) for %ls", p->name, p->nops, rpf_path);
done:
    if (tmp) VirtualFree(tmp, 0, MEM_RELEASE);
    InterlockedExchange(&p->state, result);
    ReleaseSRWLockExclusive(&prep_lock);
}

/* ------------------------------------------------------------------ handles */
/* Each open file handle maps to the group of its archive (+1), or to 0 when no patch targets it. */
#define TBL 16384
#define KNOWN (1u << 31)
static struct { ULONG_PTR h; DWORD v; } tbl[TBL];
static SRWLOCK tbl_lock = SRWLOCK_INIT;

static int slot_find(ULONG_PTR h) {
    unsigned i = (unsigned)((h >> 2) * 2654435761u) % TBL;
    for (int k = 0; k < TBL; k++, i = (i + 1) % TBL)
        if (tbl[i].h == h || tbl[i].h == 0) return (int)i;
    return -1;
}

static DWORD classify(HANDLE h) {
    if (!npatches || GetFileType(h) != FILE_TYPE_DISK) return KNOWN;
    WCHAR path[1024];
    DWORD n = GetFinalPathNameByHandleW(h, path, 1024, FILE_NAME_NORMALIZED);
    if (n == 0 || n >= 1024) return KNOWN;
    const WCHAR *base = wcsrchr(path, L'\\'); base = base ? base + 1 : path;
    for (int g = 0; g < ngroups; g++) {
        if (_wcsicmp(base, groups[g].rpf) != 0) continue;
        for (int i = 0; i < npatches; i++)
            if (patches[i].group == g && patches[i].state == 0) prepare(&patches[i], path);
        return KNOWN | (DWORD)(g + 1);
    }
    return KNOWN;
}

static DWORD lookup(HANDLE h) {
    ULONG_PTR k = (ULONG_PTR)h;
    AcquireSRWLockShared(&tbl_lock);
    int s = slot_find(k);
    DWORD v = (s >= 0 && tbl[s].h == k) ? tbl[s].v : 0;
    ReleaseSRWLockShared(&tbl_lock);
    if (v) return v;
    v = classify(h);
    AcquireSRWLockExclusive(&tbl_lock);
    s = slot_find(k);
    if (s >= 0) { tbl[s].h = k; tbl[s].v = v; }
    ReleaseSRWLockExclusive(&tbl_lock);
    return v;
}

/* ------------------------------------------------------------------ hooks */
static volatile LONG n_patched_reads, n_pending, n_apc_skipped;

static int overlaps(int g, LONGLONG pos, ULONG length) {
    for (int i = 0; i < npatches; i++) {
        patch_t *p = &patches[i];
        if (p->group == g && p->state == 1 && (ULONGLONG)pos < p->off + p->len && (ULONGLONG)pos + length > p->off) return 1;
    }
    return 0;
}

static void apply(int g, LONGLONG pos, BYTE *buf, ULONG_PTR got, int pending) {
    for (int i = 0; i < npatches; i++) {
        patch_t *p = &patches[i];
        if (p->group != g || p->state != 1) continue;
        ULONGLONG a = max((ULONGLONG)pos, p->off), b = min((ULONGLONG)pos + got, p->off + p->len);
        if (a >= b) continue;
        ULONGLONG ra = a - p->off, rb = b - p->off;     /* range inside the patch */
        DWORD lo = 0, hi = p->nops;                     /* first op that ends after ra */
        while (lo < hi) { DWORD m = (lo + hi) / 2; if (p->idx[m].w + p->idx[m].n <= ra) lo = m + 1; else hi = m; }
        BOOL ok = TRUE;
        for (DWORD j = lo; j < p->nops && p->idx[j].w < rb && ok; j++) {
            const op_t *o = &p->idx[j];
            ULONGLONG s = max(ra, o->w), e = min(rb, o->w + o->n);
            ok = op_bytes(p, o, (DWORD)(s - o->w), (DWORD)(e - s), buf + (p->off + s - (ULONGLONG)pos), 1);
        }
        if (!ok) logf_("%ls: could not read original bytes for a read at +0x%llx", p->name, ra);
        LONG n = InterlockedIncrement(&p->hits);
        InterlockedIncrement(&n_patched_reads);
        if (n <= 200)
            logf_("%ls: read #%ld replaced, range +0x%llx, %llu bytes%s", p->name, n, ra, rb - ra, pending ? " (async)" : "");
    }
}

static NTSTATUS NTAPI hook_read(HANDLE h, HANDLE ev, PVOID apc, PVOID ctx, PIO_STATUS_BLOCK iosb,
                                PVOID buffer, ULONG length, PLARGE_INTEGER off, PULONG key) {
    if (TlsGetValue(tls_guard)) return orig_read(h, ev, apc, ctx, iosb, buffer, length, off, key);
    TlsSetValue(tls_guard, (LPVOID)1);
    int g = (int)(lookup(h) & ~KNOWN) - 1;
    LONGLONG pos = -1;
    if (g >= 0) {
        if (off && !(off->HighPart == -1 && (off->LowPart == 0xFFFFFFFE || off->LowPart == 0xFFFFFFFF)))
            pos = off->QuadPart;
        else {
            IO_STATUS_BLOCK io; LARGE_INTEGER cur;
            if (qif && qif(h, &io, &cur, sizeof cur, 14 /* FilePositionInformation */) >= 0) pos = cur.QuadPart;
        }
        if (pos < 0 || !overlaps(g, pos, length)) g = -1;
    }
    if (g < 0) {
        TlsSetValue(tls_guard, NULL);
        return orig_read(h, ev, apc, ctx, iosb, buffer, length, off, key);
    }
    NTSTATUS st = orig_read(h, ev, apc, ctx, iosb, buffer, length, off, key);
    if (st == STATUS_PENDING) {
        if (apc) {
            if (InterlockedIncrement(&n_apc_skipped) <= 20) logf_("APC read not replaced (pos 0x%llx, %lu bytes)", pos, length);
            TlsSetValue(tls_guard, NULL);
            return st;
        }
        InterlockedIncrement(&n_pending);
        WaitForSingleObject(ev ? ev : h, INFINITE);
        if (iosb->Status >= 0) apply(g, pos, (BYTE *)buffer, iosb->Information, 1);
        if (ev) SetEvent(ev);              /* our wait may have consumed an auto-reset event */
    } else if (st >= 0) {
        apply(g, pos, (BYTE *)buffer, iosb->Information, 0);
    }
    TlsSetValue(tls_guard, NULL);
    return st;
}

static NTSTATUS NTAPI hook_close(HANDLE h) {
    ULONG_PTR k = (ULONG_PTR)h;
    AcquireSRWLockExclusive(&tbl_lock);
    int s = slot_find(k);
    if (s >= 0 && tbl[s].h == k) {
        tbl[s].h = 0; tbl[s].v = 0;
        unsigned i = (unsigned)(s + 1) % TBL;
        while (tbl[i].h) {
            ULONG_PTR hh = tbl[i].h; DWORD vv = tbl[i].v;
            tbl[i].h = 0; tbl[i].v = 0;
            int t = slot_find(hh); tbl[t].h = hh; tbl[t].v = vv;
            i = (i + 1) % TBL;
        }
    }
    ReleaseSRWLockExclusive(&tbl_lock);
    return orig_close(h);
}

/* Overwrites an ntdll syscall stub (mov r10,rcx; mov eax,SSN ...) with a jump to our hook.
   The returned trampoline performs the original syscall. */
static void *hook_syscall_stub(const char *name, void *hook) {
    BYTE *p = (BYTE *)GetProcAddress(GetModuleHandleA("ntdll.dll"), name);
    if (!p) { logf_("error: %s not found", name); return NULL; }
    if (!(p[0] == 0x4C && p[1] == 0x8B && p[2] == 0xD1 && p[3] == 0xB8)) {
        logf_("error: %s already modified (%02x %02x %02x %02x), is another mod hooking file reads? hook skipped",
              name, p[0], p[1], p[2], p[3]);
        return NULL;
    }
    DWORD ssn = *(DWORD *)(p + 4);
    BYTE *tr = (BYTE *)VirtualAlloc(NULL, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!tr) return NULL;
    BYTE stub[] = { 0x4C, 0x8B, 0xD1, 0xB8, 0, 0, 0, 0, 0x0F, 0x05, 0xC3 };
    memcpy(stub + 4, &ssn, 4);
    memcpy(tr, stub, sizeof stub);
    BYTE jmp[14] = { 0xFF, 0x25, 0, 0, 0, 0 };
    memcpy(jmp + 6, &hook, 8);
    DWORD old;
    if (!VirtualProtect(p, sizeof jmp, PAGE_EXECUTE_READWRITE, &old)) return NULL;
    memcpy(p, jmp, sizeof jmp);
    VirtualProtect(p, sizeof jmp, old, &old);
    FlushInstructionCache(GetCurrentProcess(), p, sizeof jmp);
    logf_("hooked %s (ssn=%lu)", name, ssn);
    return tr;
}

static void start(HMODULE self) {
    QueryPerformanceFrequency(&qpc_freq); QueryPerformanceCounter(&qpc_start);
    crc_init();
    tls_guard = TlsAlloc();
    if (tls_guard == TLS_OUT_OF_INDEXES) return;
    WCHAR dir[MAX_PATH], path[MAX_PATH];
    GetModuleFileNameW(self, dir, MAX_PATH);
    WCHAR *slash = wcsrchr(dir, L'\\'); if (slash) *slash = 0;
    wcsncpy(mod_name, slash ? slash + 1 : dir, MAX_PATH - 1);
    WCHAR *dot = wcsrchr(mod_name, L'.'); if (dot) *dot = 0;
    _snwprintf(path, MAX_PATH, L"%ls\\%ls.log", dir, mod_name);
    log_h = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    SYSTEMTIME st; GetLocalTime(&st);
    logf_("%ls %s, %04d-%02d-%02d %02d:%02d:%02d, pid %lu", mod_name, FT_VERSION,
          st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, GetCurrentProcessId());
    load_patches(dir);
    start_texts(dir);
    if (!npatches) return;
    qif = (NtQueryInformationFile_t)GetProcAddress(GetModuleHandleA("ntdll.dll"), "NtQueryInformationFile");
    orig_close = (NtClose_t)hook_syscall_stub("NtClose", (void *)hook_close);
    if (orig_close) orig_read = (NtReadFile_t)hook_syscall_stub("NtReadFile", (void *)hook_read);
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID reserved) {
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(inst);
        start(inst);
    } else if (reason == DLL_PROCESS_DETACH) {
        logf_("exit: %ld reads replaced (%ld async), %ld APC reads skipped; %ld of %d texts used",
              n_patched_reads, n_pending, n_apc_skipped, texts_used, ntexts);
    }
    return TRUE;
}
