/* Scaling bench for moved entries: N entries, their index records scattered in a 128 MiB block allocated after
   <junk MiB> of other memory. Prints the time until every record is moved, the cost of a game read, and the
   DLL's own scan log (<work dir>\mods\french-touch.log). Takes a few GB of RAM at 1024 MiB of junk.
   Usage: bench_move <dll> <work dir> <N> <junk MiB> */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winioctl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static DWORD tbl[256];
static DWORD crc(DWORD c, const BYTE *p, size_t n) { c = ~c; while (n--) c = tbl[(c ^ *p++) & 0xff] ^ (c >> 8); return ~c; }
static ULONGLONG rng = 88172645463325252ull;
static ULONGLONG xr(void) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return rng; }

#define E 8192
#define GROW 4096
#define DIR 0x200000000ull

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IONBF, 0);
    for (DWORD i = 0; i < 256; i++) { DWORD c = i; for (int k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1; tbl[i] = c; }
    const char *dll = argv[1], *w = argv[2]; int N = atoi(argv[3]); int junk = atoi(argv[4]);
    char p[1024], mods[512], sub[600], rpf[512];
    snprintf(mods, sizeof mods, "%s\\mods", w); CreateDirectoryA(w, NULL); CreateDirectoryA(mods, NULL);
    snprintf(sub, sizeof sub, "%s\\french-touch", mods); CreateDirectoryA(sub, NULL);
    snprintf(p, sizeof p, "%s\\french-touch.dll", mods); CopyFileA(dll, p, FALSE);
    snprintf(rpf, sizeof rpf, "%s\\story000.rpf", w);

    /* archive: N entries of E bytes, 64 KiB apart, after DIR + 1 MiB */
    HANDLE f = CreateFileA(rpf, GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    DWORD r; DeviceIoControl(f, FSCTL_SET_SPARSE, NULL, 0, NULL, 0, &r, NULL);
    BYTE *ent = malloc(E + GROW), hdr[80];
    for (int k = 0; k < N; k++) {
        ULONGLONG off = DIR + 0x100000 + (ULONGLONG)k * 0x10000;
        for (int i = 0; i < E; i++) ent[i] = (BYTE)xr();
        LARGE_INTEGER q; q.QuadPart = off; SetFilePointerEx(f, q, NULL, FILE_BEGIN); WriteFile(f, ent, E, &r, NULL);
        memset(ent + E, 0, GROW);
        DWORD co = crc(0, ent, E), cn = crc(0, ent, E + GROW);
        snprintf(p, sizeof p, "%s\\b%04d-lines-story000-%llx.ftp", sub, k, off);
        HANDLE pf = CreateFileA(p, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
        ULONGLONG len = E, dir = DIR, nlen = E + GROW; DWORD nops = 2; WORD nl = 12;
        memcpy(hdr, "FTPATCH2", 8); memcpy(hdr + 8, &off, 8); memcpy(hdr + 16, &len, 8); memcpy(hdr + 24, &co, 4);
        memcpy(hdr + 28, &cn, 4); memcpy(hdr + 32, &nops, 4); memcpy(hdr + 36, &nl, 2); memcpy(hdr + 38, "story000.rpf", 12);
        memcpy(hdr + 50, &dir, 8); memcpy(hdr + 58, &nlen, 8);
        BYTE ops[14] = { 1 }; DWORD n = E, z = 0, g = GROW; memcpy(ops + 1, &n, 4); memcpy(ops + 5, &z, 4); ops[9] = 3; memcpy(ops + 10, &g, 4);
        WriteFile(pf, hdr, 66, &r, NULL); WriteFile(pf, ops, 14, &r, NULL); CloseHandle(pf);
    }
    LARGE_INTEGER end; end.QuadPart = DIR + 0x100000 + (ULONGLONG)N * 0x10000 + 0x100000;
    SetFilePointerEx(f, end, NULL, FILE_BEGIN); SetEndOfFile(f); CloseHandle(f);

    /* junk memory first (random 8-byte words), then the index block: 5.3M records of random entries */
    for (int j = 0; j < junk / 128; j++) {
        ULONGLONG *b = VirtualAlloc(NULL, 128 << 20, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        for (size_t i = 0; i < (128u << 20) / 8; i++) b[i] = xr();
    }
    size_t nrec = (128u << 20) / 24;
    volatile ULONGLONG *idx = VirtualAlloc(NULL, 128 << 20, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    for (size_t i = 0; i < nrec; i++) {
        ULONGLONG o = (xr() & 0xFFFFFFF) | 0x10000000;      /* never one of ours */
        idx[3 * i] = 0x0000ff0000000000ull | o; idx[3 * i + 1] = 0x10; idx[3 * i + 2] = 0x100;
    }
    size_t *slot = malloc(N * sizeof *slot);
    for (int k = 0; k < N; k++) {
        size_t s; int again;
        do { s = xr() % nrec; again = 0; for (int m = 0; m < k; m++) again |= slot[m] == s; } while (again);
        slot[k] = s;
        ULONGLONG off = DIR + 0x100000 + (ULONGLONG)k * 0x10000;
        idx[3 * s] = 0x0000ff0000000000ull | ((off - DIR) >> 4); idx[3 * s + 1] = (E + 15) >> 4; idx[3 * s + 2] = E;
    }
    printf("N=%d junk=%d MiB, index block at %p\n", N, junk, (void *)idx);

    snprintf(p, sizeof p, "%s\\french-touch.dll", mods);
    if (!LoadLibraryA(p)) { printf("LoadLibrary failed\n"); return 1; }
    HANDLE h = CreateFileA(rpf, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    BYTE buf[4096]; DWORD got; OVERLAPPED ov = {0};
    LARGE_INTEGER fq, t0, t1; QueryPerformanceFrequency(&fq);
    QueryPerformanceCounter(&t0);
    ov.Offset = 0x1000; ReadFile(h, buf, 4096, &got, &ov);                  /* prepares every patch */
    QueryPerformanceCounter(&t1);
    printf("  first read (verifies %d patches): %.0f ms\n", N, (t1.QuadPart - t0.QuadPart) * 1000.0 / fq.QuadPart);
    ov.Offset = (DWORD)DIR; ov.OffsetHigh = (DWORD)(DIR >> 32); ReadFile(h, buf, 4096, &got, &ov);   /* index read */
    DWORD s0 = GetTickCount(); int left = N;
    while (GetTickCount() - s0 < 600000 && left) {
        left = 0;
        for (int k = 0; k < N; k++) left += (idx[3 * slot[k] + 2] & 0xFFFFFFFFFFFull) == E;
        if (left) Sleep(20);
    }
    printf("  all moved: %s, %.2f s after the index read (incl. the DLL's 2 s wait)\n", left ? "NO" : "yes", (GetTickCount() - s0) / 1000.0);
    /* cost of a plain game read (outside every patch), and of a read of a moved entry */
    int R = 20000;
    QueryPerformanceCounter(&t0);
    for (int i = 0; i < R; i++) { ov.Offset = 0x2000; ov.OffsetHigh = 0; ReadFile(h, buf, 4096, &got, &ov); }
    QueryPerformanceCounter(&t1);
    printf("  plain read: %.2f us\n", (t1.QuadPart - t0.QuadPart) * 1e6 / fq.QuadPart / R);
    ULONGLONG v = DIR + ((idx[3 * slot[N - 1]] & 0xFFFFFFFFFFull) << 4);
    QueryPerformanceCounter(&t0);
    for (int i = 0; i < 2000; i++) { ov.Offset = (DWORD)v; ov.OffsetHigh = (DWORD)(v >> 32); ReadFile(h, buf, 4096, &got, &ov); }
    QueryPerformanceCounter(&t1);
    printf("  moved-entry read: %.2f us\n", (t1.QuadPart - t0.QuadPart) * 1e6 / fq.QuadPart / 2000);
    CloseHandle(h);
    return left != 0;
}
