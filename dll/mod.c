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
 * A patch can also move an entry of an archive (FTPATCH2), to give it a new size: the entry is served
 * past the end of the archive file, which is reported that much bigger (NtQueryInformationFile), and the
 * game's index record of the entry, kept decrypted in its memory, is pointed there.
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
#include <stdint.h>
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
typedef NTSTATUS (NTAPI *NtQueryDirectoryFile_t)(HANDLE, HANDLE, PVOID, PVOID, PIO_STATUS_BLOCK, PVOID, ULONG, ULONG,
                                                 BOOLEAN, PVOID, BOOLEAN);
typedef NTSTATUS (NTAPI *NtQueryDirectoryFileEx_t)(HANDLE, HANDLE, PVOID, PVOID, PIO_STATUS_BLOCK, PVOID, ULONG, ULONG,
                                                   ULONG, PVOID);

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
    ULONGLONG off, len;       /* range served (a moved entry: past the end of the archive, set once moved) */
    ULONGLONG src, src_len;   /* original range, that copy ops read from (same as off/len unless moved) */
    ULONGLONG dir;            /* moved entry: offset of the archive that lists it */
    int moved;
    volatile LONG pinned;     /* moved entry the game read at its original place: no copy of its record moves any more */
    DWORD crc_orig, crc_new, nops;
    BYTE *ops, *ops_end;      /* raw ops, inside the loaded file */
    op_t *idx;                /* parsed ops, sorted by output offset */
    volatile LONG state;      /* 0 = not prepared yet, 1 = ready, 2 = disabled, 3 = ready, entry not moved yet */
    volatile LONG hits;
} patch_t;
typedef struct { WCHAR rpf[128]; HANDLE h; WCHAR *path; } group_t;   /* h: our own handle, to read original bytes */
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
        int v2 = buf && memcmp(buf, "FTPATCH2", 8) == 0;
        if (!buf || (!v2 && memcmp(buf, "FTPATCH1", 8) != 0)) {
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
        p->src = p->off; p->src_len = p->len;
        if (v2) {                    /* moved entry: + offset of its archive, new length */
            if (38u + nl + 16 > got) { logf_("patch %ls: invalid header", fd.cFileName); UnmapViewOfFile(buf); continue; }
            memcpy(&p->dir, p->ops, 8); memcpy(&p->len, p->ops + 8, 8);
            p->ops += 16;
            if (p->src < p->dir || ((p->src - p->dir) & 15) || p->len == 0 || p->len >= (1ull << 40)) {
                logf_("patch %ls: invalid moved entry", fd.cFileName); UnmapViewOfFile(buf); continue;
            }
            p->moved = 1;
            p->off = ~0ull >> 2;     /* serves nothing until the entry is moved */
        }
        int clash = -1;
        for (int i = 0; i < npatches && !p->moved; i++)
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
        if (pt.moved)
            logf_("patch %ls: %ls, entry 0x%llx + %llu bytes moved and grown to %llu bytes, %lu ops", pt.name, rpf, pt.src, pt.src_len, pt.len, pt.nops);
        else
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
        return read_at(h, p->src + o->src + k, buf, n);
    case 2: memcpy(buf, o->data + k, n); return TRUE;
    case 3: memset(buf, 0, n); return TRUE;
    case 4:
        if (!(have_orig && o->src == o->w) && !read_at(h, p->src + o->src + k, buf, n)) return FALSE;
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
            if ((ULONGLONG)o->src + o->n > p->src_len) return FALSE;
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
    for (ULONGLONG a = 0; a < p->src_len; a += CH) {
        DWORD n = (DWORD)min(p->src_len - a, CH);
        if (!read_at(g->h, p->src + a, tmp, n)) { logf_("%ls: short read of the original", p->name); goto done; }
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
    result = p->moved ? 3 : 1;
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
        if (!groups[g].path) {                  /* for the mover, which verifies the moved entries itself */
            WCHAR *c = HeapAlloc(GetProcessHeap(), 0, (n + 1) * sizeof(WCHAR));
            if (c) { memcpy(c, path, (n + 1) * sizeof(WCHAR)); if (InterlockedCompareExchangePointer((PVOID *)&groups[g].path, c, NULL)) HeapFree(GetProcessHeap(), 0, c); }
        }
        for (int i = 0; i < npatches; i++)
            if (patches[i].group == g && patches[i].state == 0 && !patches[i].moved) prepare(&patches[i], path);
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

/* Patches sorted by archive and range, and moved entries by original place: a read finds its patches by
   binary search, whatever their number. Rebuilt whole and swapped when moved entries get their place. */
static int *by_off, *by_src;
static int nsrc;

static int cmp_off(const void *x, const void *y) {
    const patch_t *a = &patches[*(const int *)x], *b = &patches[*(const int *)y];
    if (a->group != b->group) return a->group - b->group;
    return a->off < b->off ? -1 : a->off > b->off;
}
static int cmp_src(const void *x, const void *y) {
    const patch_t *a = &patches[*(const int *)x], *b = &patches[*(const int *)y];
    return a->src < b->src ? -1 : a->src > b->src;
}
static void sort_patches(void) {
    int *o = HeapAlloc(GetProcessHeap(), 0, (SIZE_T)(npatches + 1) * sizeof *o);
    if (!o) return;
    for (int i = 0; i < npatches; i++) o[i] = i;
    qsort(o, npatches, sizeof *o, cmp_off);
    InterlockedExchangePointer((PVOID *)&by_off, o);    /* the old one stays allocated: a read may still use it */
}
/* first patch of archive g whose range ends after pos */
static int first_at(const int *o, int g, ULONGLONG pos) {
    int lo = 0, hi = npatches;
    while (lo < hi) {
        int m = (lo + hi) / 2; const patch_t *p = &patches[o[m]];
        if (p->group < g || (p->group == g && p->off + p->len <= pos)) lo = m + 1; else hi = m;
    }
    return lo;
}

/* ------------------------------------------------------------------ moved entries */
#define M40 ((1ull << 40) - 1)
#define M44 ((1ull << 44) - 1)
static int move_group = -1;                 /* the archive that holds moved entries */
static ULONGLONG arch_size, fake_size;      /* its real size, and the size it is reported to have */
static SRWLOCK size_lock = SRWLOCK_INIT;
static HANDLE scan_ev;                      /* set when the game reads an index or an entry's original place */
static volatile LONG want_full, n_stale;
static BYTE *scan_buf;
static void *own_stack;

/* Moved entries go past the end of the archive file, at 1 MiB steps; it is reported that much bigger. Both
   follow from its real size alone, so whoever asks first (the game, the runner or the mover) sets them. */
static void set_sizes(ULONGLONG real) {
    AcquireSRWLockExclusive(&size_lock);
    if (!arch_size) {
        ULONGLONG at = (real + (2u << 20)) & ~((1ull << 20) - 1);
        for (int k = 0; k < npatches; k++) {
            patch_t *p = &patches[k];
            if (!p->moved || p->group != move_group) continue;
            p->off = at;
            at = (at + p->len + (2u << 20)) & ~((1ull << 20) - 1);
        }
        fake_size = at;
        arch_size = real;
        sort_patches();
        logf_("archive is 0x%llx bytes, reported as 0x%llx for the moved entries", real, fake_size);
    }
    ReleaseSRWLockExclusive(&size_lock);
}

/* Size queries on that archive: standard (5), all (18), network open (34), stat (68) and stat lx (70)
   information all hold AllocationSize then EndOfFile. A too small buffer for class 18 (the name does not
   fit) still gets its fixed part. */
static NtQueryInformationFile_t orig_query;
static volatile LONG n_size_reports;

static NTSTATUS NTAPI hook_query(HANDLE h, PIO_STATUS_BLOCK iosb, PVOID info, ULONG len, ULONG cls) {
    NTSTATUS st = orig_query(h, iosb, info, len, cls);
    if ((st < 0 && st != (NTSTATUS)0x80000005L) || !(cls == 5 || cls == 18 || cls == 34 || cls == 68 || cls == 70)) return st;
    ULONG at = cls == 5 ? 0 : cls == 34 ? 32 : 40;
    if (len < at + 16 || TlsGetValue(tls_guard)) return st;
    TlsSetValue(tls_guard, (LPVOID)1);
    if ((int)(lookup(h) & ~KNOWN) - 1 == move_group) {
        LARGE_INTEGER *alloc = (LARGE_INTEGER *)((BYTE *)info + at), *eof = alloc + 1;
        if (!arch_size) set_sizes((ULONGLONG)eof->QuadPart);
        if ((ULONGLONG)eof->QuadPart == arch_size) {
            eof->QuadPart = (LONGLONG)fake_size;
            if ((ULONGLONG)alloc->QuadPart < fake_size) alloc->QuadPart = (LONGLONG)fake_size;
            if (InterlockedIncrement(&n_size_reports) <= 5) logf_("archive size reported as 0x%llx (query class %lu)", fake_size, cls);
        }
    }
    TlsSetValue(tls_guard, NULL);
    return st;
}

/* Directory listings (FindFirstFile and the like) give each file's size too. The entries of these classes
   all hold EndOfFile at +40 and AllocationSize at +48; the name's place depends on the class. */
static NtQueryDirectoryFile_t orig_dir;
static NtQueryDirectoryFileEx_t orig_dir_ex;

static void fix_listing(NTSTATUS st, PIO_STATUS_BLOCK iosb, BYTE *buf, ULONG len, ULONG cls) {
    ULONG name_at = cls == 1 ? 64 : cls == 2 ? 68 : cls == 3 ? 94 : cls == 37 ? 104 : cls == 38 ? 80 :
                    cls == 60 ? 88 : cls == 63 ? 114 : 0;
    if (st < 0 || st == STATUS_PENDING || !name_at || TlsGetValue(tls_guard)) return;
    const WCHAR *want = groups[move_group].rpf;
    ULONG wl = (ULONG)wcslen(want) * 2, end = (ULONG)min((ULONG_PTR)len, iosb->Information);
    for (ULONG at = 0; at + name_at <= end;) {
        BYTE *e = buf + at;
        ULONG next = *(ULONG *)e, nl = *(ULONG *)(e + 60);
        if (nl == wl && at + name_at + nl <= end && _wcsnicmp((WCHAR *)(e + name_at), want, wl / 2) == 0) {
            LARGE_INTEGER *eof = (LARGE_INTEGER *)(e + 40), *alloc = eof + 1;
            if (!arch_size) set_sizes((ULONGLONG)eof->QuadPart);
            if ((ULONGLONG)eof->QuadPart == arch_size) {
                eof->QuadPart = (LONGLONG)fake_size;
                if ((ULONGLONG)alloc->QuadPart < fake_size) alloc->QuadPart = (LONGLONG)fake_size;
                if (InterlockedIncrement(&n_size_reports) <= 5) logf_("archive size reported as 0x%llx (directory listing, class %lu)", fake_size, cls);
            }
        }
        if (!next) break;
        at += next;
    }
}

static NTSTATUS NTAPI hook_dir(HANDLE h, HANDLE ev, PVOID apc, PVOID ctx, PIO_STATUS_BLOCK iosb, PVOID buf, ULONG len,
                               ULONG cls, BOOLEAN single, PVOID mask, BOOLEAN restart) {
    NTSTATUS st = orig_dir(h, ev, apc, ctx, iosb, buf, len, cls, single, mask, restart);
    fix_listing(st, iosb, (BYTE *)buf, len, cls);
    return st;
}

static NTSTATUS NTAPI hook_dir_ex(HANDLE h, HANDLE ev, PVOID apc, PVOID ctx, PIO_STATUS_BLOCK iosb, PVOID buf, ULONG len,
                                  ULONG cls, ULONG flags, PVOID mask) {
    NTSTATUS st = orig_dir_ex(h, ev, apc, ctx, iosb, buf, len, cls, flags, mask);
    fix_listing(st, iosb, (BYTE *)buf, len, cls);
    return st;
}

/* Called by hook_read on the archive with moved entries. */
static ULONGLONG *dirs;                     /* the archives (inside the .rpf) that list moved entries */
static int ndirs;

static void watch_read(LONGLONG pos, ULONG length) {
    for (int k = 0; k < ndirs; k++)
        if ((ULONGLONG)pos <= dirs[k] && dirs[k] < (ULONGLONG)pos + length) {
            InterlockedExchange(&want_full, 1); /* an index is being read: a new copy of its records may follow */
            SetEvent(scan_ev);
        }
    int lo = 0, hi = nsrc;                      /* first moved entry whose original place ends after pos */
    while (lo < hi) { int m = (lo + hi) / 2; const patch_t *p = &patches[by_src[m]]; if (p->src + p->src_len <= (ULONGLONG)pos) lo = m + 1; else hi = m; }
    for (int i = lo; i < nsrc; i++) {
        patch_t *p = &patches[by_src[i]];
        if (p->src >= (ULONGLONG)pos + length) break;
        /* the game found the entry through a copy of its record that was not moved, and now holds the original
           layout: moving that copy now would send its next reads to the new entry with the old offsets */
        if (p->state == 1) InterlockedIncrement(&n_stale);
        if (p->state == 1 && !InterlockedExchange(&p->pinned, 1))
            logf_("%ls: the game read the entry's original place (+0x%llx, %lu bytes) through a copy of its record that was not moved: "
                  "that copy is left as it is, those reads stay in the original language", p->name, (ULONGLONG)pos - p->src, length);
    }
}

/* The keys looked for, sorted, with a 64 Kbit filter on their low bits: the cost of a position does not grow
   with the number of moved entries. */
typedef struct { ULONGLONG key; int k; } want_t;
static want_t *wants;
static int nwants;
static BYTE *want_bits;

static int want_cmp(const void *x, const void *y) {
    ULONGLONG a = ((const want_t *)x)->key, b = ((const want_t *)y)->key;
    return a < b ? -1 : a > b;
}

/* Every 8-byte aligned position of the read-write private memory, in regions of at least min_region bytes,
   until every moved entry has a record moved (stop_when_done). Read through ReadProcessMemory, so memory
   freed meanwhile only fails a read. */
static ULONGLONG scan_records(int *moved) {
    const SIZE_T CH = 256u << 10;
    ULONGLONG bytes = 0;
    MEMORY_BASIC_INFORMATION mi;
    for (BYTE *r = NULL; VirtualQuery(r, &mi, sizeof mi) == sizeof mi; r = (BYTE *)mi.BaseAddress + mi.RegionSize) {
        if (mi.State != MEM_COMMIT || mi.Type != MEM_PRIVATE || mi.Protect != PAGE_READWRITE) continue;
        if ((BYTE *)mi.AllocationBase == scan_buf || mi.AllocationBase == own_stack) continue;
        BYTE *base = (BYTE *)mi.BaseAddress, *end = base + mi.RegionSize;
        for (BYTE *a = base; a < end; a += CH) {
            SIZE_T n = (SIZE_T)min((ULONGLONG)(end - a), (ULONGLONG)CH + 16), got = 0;
            bytes += min(n, CH);
            if (!ReadProcessMemory(GetCurrentProcess(), a, scan_buf, n, &got) || got < 24) continue;
            SIZE_T last = got > CH ? CH : got;
            for (SIZE_T i = 0; i < last && i + 24 <= got; i += 8) {
                ULONGLONG r0 = *(ULONGLONG *)(scan_buf + i) & M40;
                if (!(want_bits[(r0 >> 3) & 0x1FFF] & (1 << (r0 & 7)))) continue;
                int lo = 0, hi = nwants;
                while (lo < hi) { int m = (lo + hi) / 2; if (wants[m].key < r0) lo = m + 1; else hi = m; }
                for (int j = lo; j < nwants && wants[j].key == r0; j++) {
                    patch_t *p = &patches[wants[j].k];
                    if ((p->state != 1 && p->state != 3) || p->pinned) continue;
                    ULONGLONG rec[3]; memcpy(rec, scan_buf + i, 24);
                    if ((rec[1] & M40) != (p->src_len + 15) >> 4 || (rec[2] & M44) != p->src_len) continue;
                    ULONGLONG w[3] = { (rec[0] & ~M40) | ((p->off - p->dir) >> 4), (rec[1] & ~M40) | ((p->len + 15) >> 4),
                                       (rec[2] & ~M44) | p->len };
                    ULONGLONG cur[3]; SIZE_T g = 0;
                    if (ReadProcessMemory(GetCurrentProcess(), a + i, cur, 24, &g) && g == 24 && memcmp(cur, rec, 24) == 0 &&
                        WriteProcessMemory(GetCurrentProcess(), a + i, w, 24, &g) && g == 24) {
                        InterlockedExchange(&p->state, 1);
                        (*moved)++;
                        if (*moved <= 20) logf_("%ls: index record at %p moved to 0x%llx, %llu bytes", p->name, a + i, p->off, p->len);
                    }
                    SecureZeroMemory(w, sizeof w);
                }
            }
        }
    }
    return bytes;
}

static void scan(void) {
    double t0 = now_ms();
    int nm = 0;
    for (int k = 0; k < npatches; k++) nm += patches[k].moved && (patches[k].state == 1 || patches[k].state == 3) && !patches[k].pinned;
    scan_buf = VirtualAlloc(NULL, (256u << 10) + 16 + 8192 + (SIZE_T)nm * sizeof(want_t), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!scan_buf || !nm) { if (scan_buf) VirtualFree(scan_buf, 0, MEM_RELEASE); scan_buf = NULL; return; }
    want_bits = scan_buf + (256u << 10) + 16;
    wants = (want_t *)(want_bits + 8192);
    nwants = 0;
    for (int k = 0; k < npatches; k++)
        if (patches[k].moved && (patches[k].state == 1 || patches[k].state == 3) && !patches[k].pinned) {
            ULONGLONG key = (patches[k].src - patches[k].dir) >> 4;
            wants[nwants].key = key; wants[nwants++].k = k;
            want_bits[(key >> 3) & 0x1FFF] |= (BYTE)(1 << (key & 7));
        }
    qsort(wants, nwants, sizeof *wants, want_cmp);
    int moved = 0;
    ULONGLONG b = scan_records(&moved);
    VirtualFree(scan_buf, 0, MEM_RELEASE);
    scan_buf = NULL; wants = NULL; want_bits = NULL; nwants = 0;
    logf_("scan of %llu MB: %d index record(s) moved, %.0f ms", b >> 20, moved, now_ms() - t0);
}

/* The game keeps an open archive's index decrypted in memory, one 24-byte record per entry:
   [offset/16 from the archive start, 40 bits][stored size/16, 40 bits][size, 44 bits]. The mover finds
   the records of the moved entries (in the large blocks first, as soon as the game reads the index, then
   again later if needed) and points them to their new place and size. It sleeps the rest of the time. */
static DWORD WINAPI mover(LPVOID unused) {
    (void)unused;
    TlsSetValue(tls_guard, (LPVOID)1);         /* its own size query sees the real size */
    MEMORY_BASIC_INFORMATION mi;
    VirtualQuery(&mi, &mi, sizeof mi);
    own_stack = mi.AllocationBase;              /* its stack holds copies of the records it writes */
    while (!groups[move_group].path) Sleep(500);  /* the archive is opened: verify the moved entries here, not in a game read */
    for (int k = 0; k < npatches; k++)
        if (patches[k].moved && patches[k].state == 0) prepare(&patches[k], groups[move_group].path);
    if (!arch_size) {
        LARGE_INTEGER sz;
        if (!GetFileSizeEx(groups[move_group].h, &sz)) { logf_("moved entries: cannot read the archive size"); return 0; }
        set_sizes((ULONGLONG)sz.QuadPart);
    }
    for (int k = 0, shown = 0; k < npatches; k++)
        if (patches[k].moved && patches[k].state == 3 && ++shown <= 20) logf_("%ls: will be served at 0x%llx", patches[k].name, patches[k].off);
    /* Each scan reads all the memory and moves every copy of the records it finds (about 1 s for 10 GB). It
       runs when the game reads an index (once decrypted), then retries a few times while a record is missing. */
    for (int tries = 0;;) {
        int left = 0;
        for (int k = 0; k < npatches; k++) left |= patches[k].moved && patches[k].state == 3;
        DWORD wait = !left || tries >= 8 ? INFINITE : tries == 0 ? 60000 : tries < 4 ? 15000 : 120000;
        if (left && tries == 8) logf_("moved entries: index record not found after 8 scans, no more retries");
        DWORD w = WaitForSingleObject(scan_ev, wait);
        if (w == WAIT_OBJECT_0) Sleep(2000);    /* the index is being read: let it be decrypted */
        int index_read = InterlockedExchange(&want_full, 0);
        if (!left && !index_read) continue;
        scan();
        if (left) tries++;
    }
    return 0;
}

/* ------------------------------------------------------------------ hooks */
static volatile LONG n_patched_reads, n_pending, n_apc_skipped, first_bank_logged;

static int overlaps(int g, LONGLONG pos, ULONG length) {
    const int *o = by_off;
    for (int i = first_at(o, g, (ULONGLONG)pos); i < npatches; i++) {
        patch_t *p = &patches[o[i]];
        if (p->group != g || p->off >= (ULONGLONG)pos + length) break;
        if (p->state == 1) return 1;
    }
    return 0;
}

/* A read inside a moved entry: the game asks for bytes past the end of the archive. */
static patch_t *moved_at(int g, LONGLONG pos, ULONG length) {
    const int *o = by_off;
    for (int i = first_at(o, g, (ULONGLONG)pos); i < npatches; i++) {
        patch_t *p = &patches[o[i]];
        if (p->group != g || p->off >= (ULONGLONG)pos + length) break;
        if (p->moved && p->state == 1) return p;
    }
    return NULL;
}

static void apply(int g, LONGLONG pos, BYTE *buf, ULONG_PTR got, int pending) {
    const int *o = by_off;
    for (int i = first_at(o, g, (ULONGLONG)pos); i < npatches; i++) {
        patch_t *p = &patches[o[i]];
        if (p->group != g || p->off >= (ULONGLONG)pos + got) break;
        if (p->state != 1) continue;
        ULONGLONG a = max((ULONGLONG)pos, p->off), b = min((ULONGLONG)pos + got, p->off + p->len);
        if (a >= b) continue;
        if (p->moved) {              /* the buffer holds other bytes of the archive: zero what lies outside the entry */
            if (a > (ULONGLONG)pos) memset(buf, 0, a - (ULONGLONG)pos);
            if (b < (ULONGLONG)pos + got) memset(buf + (b - (ULONGLONG)pos), 0, (ULONGLONG)pos + got - b);
        }
        ULONGLONG ra = a - p->off, rb = b - p->off;     /* range inside the patch */
        DWORD lo = 0, hi = p->nops;                     /* first op that ends after ra */
        while (lo < hi) { DWORD m = (lo + hi) / 2; if (p->idx[m].w + p->idx[m].n <= ra) lo = m + 1; else hi = m; }
        BOOL ok = TRUE;
        for (DWORD j = lo; j < p->nops && p->idx[j].w < rb && ok; j++) {
            const op_t *o = &p->idx[j];
            ULONGLONG s = max(ra, o->w), e = min(rb, o->w + o->n);
            ok = op_bytes(p, o, (DWORD)(s - o->w), (DWORD)(e - s), buf + (p->off + s - (ULONGLONG)pos), !p->moved);
        }
        if (!ok) logf_("%ls: could not read original bytes for a read at +0x%llx", p->name, ra);
        if (InterlockedExchange(&first_bank_logged, 1) == 0)
            logf_("audio hook active: first read of a patched bank intercepted (%ls in %ls, range +0x%llx, %llu bytes%s)",
                  p->name, groups[p->group].rpf, ra, rb - ra, pending ? ", async" : "");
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
        if (pos >= 0 && g == move_group) watch_read(pos, length);
        if (pos < 0 || !overlaps(g, pos, length)) g = -1;
    }
    /* a moved entry lies past the end of the archive: the read is sent to its original place, which
       holds as many bytes, and its buffer is then filled from the patch */
    LARGE_INTEGER real; PLARGE_INTEGER use = off;
    patch_t *mv = g >= 0 ? moved_at(g, pos, length) : NULL;
    if (mv) {
        if (!off || off->QuadPart != pos) { logf_("%ls: read at the current position, not served", mv->name); g = -1; }
        else { real.QuadPart = pos - (LONGLONG)mv->off + (LONGLONG)mv->src; use = &real; }
    }
    if (g < 0) {
        TlsSetValue(tls_guard, NULL);
        return orig_read(h, ev, apc, ctx, iosb, buffer, length, off, key);
    }
    /* without an event we wait on our own: a handle bound to a completion port is only signalled once
       the app takes the packet, which it cannot do while we wait */
    HANDLE own = (!ev && !apc) ? CreateEventW(NULL, TRUE, FALSE, NULL) : NULL;
    NTSTATUS st = orig_read(h, own ? own : ev, apc, ctx, iosb, buffer, length, use, key);
    if (st == STATUS_PENDING) {
        if (apc) {
            if (InterlockedIncrement(&n_apc_skipped) <= 20) logf_("APC read not replaced (pos 0x%llx, %lu bytes)", pos, length);
            TlsSetValue(tls_guard, NULL);
            return st;
        }
        InterlockedIncrement(&n_pending);
        WaitForSingleObject(own ? own : ev ? ev : h, INFINITE);
        if (iosb->Status >= 0) apply(g, pos, (BYTE *)buffer, iosb->Information, 1);
        if (ev) SetEvent(ev);              /* our wait may have consumed an auto-reset event */
    } else if (st >= 0) {
        apply(g, pos, (BYTE *)buffer, iosb->Information, 0);
    }
    if (own) CloseHandle(own);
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

static void log_bytes(const char *name, const char *what, const BYTE *p, int n) {
    char hx[64]; int k = 0;
    for (int i = 0; i < n && k + 4 < (int)sizeof hx; i++)
        k += _snprintf(hx + k, sizeof hx - k, "%s%02x", i ? " " : "", p[i]);
    logf_("%s %s: %s", name, what, hx);
}

/* "module+0xoffset" of an address, for the log. */
static void module_of(const void *addr, char *out, size_t cap) {
    HMODULE m = NULL;
    char path[MAX_PATH];
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           (LPCSTR)addr, &m) && m && GetModuleFileNameA(m, path, MAX_PATH))
        _snprintf(out, cap, "%s+0x%llx", path, (unsigned long long)((const BYTE *)addr - (const BYTE *)m));
    else
        _snprintf(out, cap, "unknown module");
}

static int readable(const void *a) {
    MEMORY_BASIC_INFORMATION mi;
    return VirtualQuery(a, &mi, sizeof mi) && mi.State == MEM_COMMIT && !(mi.Protect & (PAGE_NOACCESS | PAGE_GUARD));
}

/* Follows the jumps of another mod's hook from `at`, for the log: E9 rel32, FF 25 [absolute]. */
static void log_chain(const char *name, const BYTE *at, int depth) {
    if (depth > 3 || !readable(at)) return;
    log_bytes(name, depth == 1 ? "existing hook target" : "hop", at, 16);
    if (at[0] == 0xE9) {
        int32_t r; memcpy(&r, at + 1, 4);
        const BYTE *t = at + 5 + r; char w[320]; module_of(t, w, sizeof w);
        logf_("%s hop: E9 -> %p (%s)", name, t, w);
        log_chain(name, t, depth + 1);
    } else if (at[0] == 0xFF && at[1] == 0x25) {
        const BYTE *t; memcpy(&t, at + 6, 8); char w[320]; module_of(t, w, sizeof w);
        logf_("%s hop: jmp [%p] -> %p (%s)", name, (const void *)(at + 6), t, w);
        log_chain(name, t, depth + 1);
    }
}

/* Overwrites the start of an ntdll function with a jump to our hook, and returns the trampoline that
   continues the original function:
   - untouched syscall stub (mov r10,rcx; mov eax,SSN ...): the trampoline performs the syscall itself;
   - function already hooked by another mod with a rel32 jump (E9): only its 5 bytes are replaced (the
     other mod's trampoline may resume at function+5); E9 -> our stub near ntdll -> our hook, and our
     trampoline jumps to the other mod's target, so both hooks run in a chain, ours first. */
static void *hook_syscall_stub(const char *name, void *hook) {
    BYTE *p = (BYTE *)GetProcAddress(GetModuleHandleA("ntdll.dll"), name);
    if (!p) { logf_("error: %s not found", name); return NULL; }
    log_bytes(name, "before hook", p, 16);
    int chained = p[0] == 0xE9;
    if (!chained && !(p[0] == 0x4C && p[1] == 0x8B && p[2] == 0xD1 && p[3] == 0xB8)) {
        logf_("error: %s already modified (%02x %02x %02x %02x), is another mod hooking file reads? hook skipped",
              name, p[0], p[1], p[2], p[3]);
        return NULL;
    }
    DWORD ssn = 0;
    BYTE *tr = NULL, *next = NULL, *stub = NULL;
    if (chained) {
        int32_t rel32; memcpy(&rel32, p + 1, 4);
        next = p + 5 + rel32;
        char where[320]; module_of(next, where, sizeof where);
        logf_("%s already hooked (E9 at %p): rel32 %ld (0x%08lx), next target %p (%s)",
              name, p, (long)rel32, (unsigned long)(DWORD)rel32, next, where);
        log_chain(name, next, 1);
        /* A page within rel32 reach of the function: the 5-byte E9 we write needs one, and stopping at 5
           bytes leaves the other mod's bytes from function+5 on untouched. Each hook takes two 16-byte
           slots: the stub the E9 lands in, and the trampoline that calls the other mod's target. */
        static BYTE *chain_page; static int chain_used;
        if (!chain_page) chain_page = near_page(p, 0x1000);
        if (!chain_page || chain_used + 32 > 4096) {
            logf_("error: %s: no executable page within 2 GB, hook skipped", name);
            return NULL;
        }
        stub = chain_page + chain_used; tr = stub + 16; chain_used += 32;
        LONGLONG d = (LONGLONG)stub - (LONGLONG)(p + 5);
        if (d < -0x7fffffffLL || d > 0x7fffffffLL) {
            logf_("error: %s: stub %p out of rel32 range of %p, hook skipped", name, stub, p);
            return NULL;
        }
        BYTE absjmp[14] = { 0xFF, 0x25, 0, 0, 0, 0 };
        void *h = hook, *nxt = next;
        memcpy(absjmp + 6, &h, 8); memcpy(stub, absjmp, sizeof absjmp);   /* stub -> our hook */
        memcpy(absjmp + 6, &nxt, 8); memcpy(tr, absjmp, sizeof absjmp);  /* trampoline -> other mod's target */
        FlushInstructionCache(GetCurrentProcess(), stub, 32);
        logf_("%s stub at %p (%.1f MB from %s), trampoline at %p -> existing hook %p", name, stub,
              (d < 0 ? -d : d) / 1048576.0, name, tr, next);
    } else {
        ssn = *(DWORD *)(p + 4);
        static BYTE *page; static int used;
        if (!page) {
            page = (BYTE *)VirtualAlloc(NULL, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
            if (!page) { logf_("error: trampoline page: VirtualAlloc failed (error %lu), %s skipped", GetLastError(), name); return NULL; }
        }
        if (used + 16 > 4096) { logf_("error: %s: trampoline page full, hook skipped", name); return NULL; }
        tr = page + used; used += 16;          /* one page holds every syscall trampoline */
        BYTE stub_code[] = { 0x4C, 0x8B, 0xD1, 0xB8, 0, 0, 0, 0, 0x0F, 0x05, 0xC3 };
        memcpy(stub_code + 4, &ssn, 4);
        memcpy(tr, stub_code, sizeof stub_code);
    }
    DWORD old;
    if (chained) {
        int32_t rel = (int32_t)((BYTE *)stub - (p + 5));
        BYTE j5[5] = { 0xE9, 0, 0, 0, 0 };
        memcpy(j5 + 1, &rel, 4);
        if (!VirtualProtect(p, sizeof j5, PAGE_EXECUTE_READWRITE, &old)) {
            logf_("error: %s: VirtualProtect failed (error %lu), hook skipped", name, GetLastError());
            return NULL;
        }
        memcpy(p, j5, sizeof j5);
        if (!VirtualProtect(p, sizeof j5, old, &old))
            logf_("warning: %s: restoring protection failed (error %lu)", name, GetLastError());
        FlushInstructionCache(GetCurrentProcess(), p, sizeof j5);
        log_bytes(name, "after hook", p, 16);
        logf_("%s hook chained successfully (french-touch %p -> %p)", name, hook, next);
        return tr;
    }
    BYTE jmp[14] = { 0xFF, 0x25, 0, 0, 0, 0 };
    memcpy(jmp + 6, &hook, 8);
    if (!VirtualProtect(p, sizeof jmp, PAGE_EXECUTE_READWRITE, &old)) {
        logf_("error: %s: VirtualProtect failed (error %lu), hook skipped", name, GetLastError());
        return NULL;
    }
    memcpy(p, jmp, sizeof jmp);
    if (!VirtualProtect(p, sizeof jmp, old, &old))
        logf_("warning: %s: restoring protection failed (error %lu)", name, GetLastError());
    FlushInstructionCache(GetCurrentProcess(), p, sizeof jmp);
    FlushInstructionCache(GetCurrentProcess(), tr, 16);
    log_bytes(name, "after hook", p, 16);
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
    sort_patches();
    by_src = HeapAlloc(GetProcessHeap(), 0, (SIZE_T)(npatches + 1) * sizeof *by_src);
    if (!by_off || !by_src) return;
    for (int k = 0; k < npatches; k++) if (patches[k].moved) by_src[nsrc++] = k;
    qsort(by_src, nsrc, sizeof *by_src, cmp_src);
    dirs = HeapAlloc(GetProcessHeap(), 0, (SIZE_T)(nsrc + 1) * sizeof *dirs);
    if (!dirs) return;
    for (int i = 0; i < nsrc; i++) {
        int seen = 0;
        for (int j = 0; j < ndirs; j++) seen |= dirs[j] == patches[by_src[i]].dir;
        if (!seen) dirs[ndirs++] = patches[by_src[i]].dir;
    }
    qif = (NtQueryInformationFile_t)GetProcAddress(GetModuleHandleA("ntdll.dll"), "NtQueryInformationFile");
    orig_close = (NtClose_t)hook_syscall_stub("NtClose", (void *)hook_close);
    if (orig_close) orig_read = (NtReadFile_t)hook_syscall_stub("NtReadFile", (void *)hook_read);
    for (int k = 0; k < npatches; k++) {
        if (!patches[k].moved) continue;
        if (move_group < 0) move_group = patches[k].group;
        else if (patches[k].group != move_group) {
            logf_("%ls: moved entries in a second archive are not supported, patch disabled", patches[k].name);
            patches[k].state = 2;
        }
    }
    if (move_group >= 0 && orig_read) {
        orig_query = (NtQueryInformationFile_t)hook_syscall_stub("NtQueryInformationFile", (void *)hook_query);
        if (orig_query) {
            qif = orig_query;
            orig_dir = (NtQueryDirectoryFile_t)hook_syscall_stub("NtQueryDirectoryFile", (void *)hook_dir);
            if (GetProcAddress(GetModuleHandleA("ntdll.dll"), "NtQueryDirectoryFileEx"))
                orig_dir_ex = (NtQueryDirectoryFileEx_t)hook_syscall_stub("NtQueryDirectoryFileEx", (void *)hook_dir_ex);
            scan_ev = CreateEventW(NULL, FALSE, FALSE, NULL);
            CloseHandle(CreateThread(NULL, 64u << 10, mover, NULL, STACK_SIZE_PARAM_IS_A_RESERVATION, NULL));
        }
    }
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID reserved) {
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(inst);
        start(inst);
    } else if (reason == DLL_PROCESS_DETACH) {
        logf_("exit: %ld reads replaced (%ld async), %ld APC reads skipped, %ld reads of a moved entry's original place; %ld of %d texts used",
              n_patched_reads, n_pending, n_apc_skipped, n_stale, texts_used, ntexts);
    }
    return TRUE;
}
