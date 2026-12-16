/* Offline test of a moved entry (FTPATCH2 patch): fake sparse archive holding the original entry, the
   game's index record of it in a large memory block and a copy in a small one, then reads of the new
   place the DLL gives the entry, the way the game and the runners read. Then the two cases seen in game:
   a copy made when the index is read again (moved), and a copy the game used before it was moved (left as
   it is, so the game keeps reading the original consistently).
   Usage: test_move <dll> <fake .rpf to create> <original entry> <expected entry> <patch .ftp> */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winioctl.h>
#include <psapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static BYTE *slurp(const char *p, DWORD *n) {
    HANDLE h = CreateFileA(p, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) { printf("cannot open %s\n", p); exit(1); }
    *n = GetFileSize(h, NULL); BYTE *b = malloc(*n); DWORD g; ReadFile(h, b, *n, &g, NULL); CloseHandle(h); return b;
}
static BYTE pat(ULONGLONG a) { return (BYTE)((a * 2654435761u) >> 13); }
static int fails;
static void ok(int cond, const char *what) { printf(cond ? "  ok   %s\n" : "  FAIL %s\n", what); fails += !cond; }
/* the entry at [v, v+n), zeros after it */
static void check(const char *what, const BYTE *got, ULONGLONG abs, DWORD n, ULONGLONG v, const BYTE *exp, DWORD explen) {
    for (DWORD i = 0; i < n; i++) {
        ULONGLONG a = abs + i; BYTE e = (a >= v && a < v + explen) ? exp[a - v] : 0;
        if (got[i] != e) { printf("  FAIL %s: byte %lu (abs 0x%llx) = %02x, expected %02x\n", what, i, a, got[i], e); fails++; return; }
    }
    printf("  ok   %s (%lu bytes)\n", what, n);
}
static SIZE_T private_bytes(void) {
    PROCESS_MEMORY_COUNTERS_EX m = { sizeof m };
    GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS *)&m, sizeof m);
    return m.PrivateUsage;
}
static void read_at(HANDLE h, ULONGLONG a, BYTE *buf, DWORD n, DWORD *got) {
    OVERLAPPED ov = {0}; ov.Offset = (DWORD)a; ov.OffsetHigh = (DWORD)(a >> 32);
    ReadFile(h, buf, n, got, &ov);
}

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc < 6) return 2;
    DWORD on, nn, pn; BYTE *orig = slurp(argv[3], &on), *exp = slurp(argv[4], &nn), *ftp = slurp(argv[5], &pn);
    if (pn < 38 || memcmp(ftp, "FTPATCH2", 8)) { printf("not a FTPATCH2 patch\n"); return 2; }
    ULONGLONG off, dir; WORD nl;
    memcpy(&off, ftp + 8, 8); memcpy(&nl, ftp + 36, 2); memcpy(&dir, ftp + 38 + nl, 8);

    HANDLE f = CreateFileA(argv[2], GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    DWORD r; DeviceIoControl(f, FSCTL_SET_SPARSE, NULL, 0, NULL, 0, &r, NULL);
    ULONGLONG lo = off - (1 << 20), hi = off + on + (1 << 20);
    BYTE *chunk = malloc(1 << 20);
    for (ULONGLONG a = lo; a < hi; a += (1 << 20)) {
        for (DWORD i = 0; i < (1u << 20); i++) { ULONGLONG x = a + i; chunk[i] = (x >= off && x < off + on) ? orig[x - off] : pat(x); }
        LARGE_INTEGER p; p.QuadPart = (LONGLONG)a; SetFilePointerEx(f, p, NULL, FILE_BEGIN);
        DWORD w; WriteFile(f, chunk, 1 << 20, &w, NULL);
    }
    LARGE_INTEGER fsz; GetFileSizeEx(f, &fsz);
    CloseHandle(f);

    /* the record between two neighbours in a 128 MiB block (like the game's), and a copy in a small block */
    ULONGLONG rec[3] = { 0x0000ff0000000000ull | ((off - dir) >> 4), (on + 15) >> 4, on };
    ULONGLONG nb[3] = { 0x0000ff0000000000ull | ((off - dir - 0x1000) >> 4), 0x100, 0xff8 };
    volatile ULONGLONG *big = VirtualAlloc(NULL, 128 << 20, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE), *small = malloc(9 * 8);
    for (int i = 0; i < 3; i++) { big[97 + i] = nb[i]; big[100 + i] = rec[i]; big[103 + i] = nb[i]; small[i] = nb[i]; small[3 + i] = rec[i]; small[6 + i] = nb[i]; }
    SecureZeroMemory(rec, sizeof rec);

    SIZE_T m0 = private_bytes();
    if (!LoadLibraryA(argv[1])) { printf("LoadLibrary failed (%lu)\n", GetLastError()); return 1; }
    HANDLE h = CreateFileA(argv[2], GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    BYTE *buf = malloc(1 << 20); DWORD got;
    read_at(h, off - 65536, buf, 4096, &got);        /* first read of the archive: the DLL verifies the patch */
    read_at(h, dir, buf, 4096, &got);                /* the game reads the index: the DLL looks for the record */
    DWORD t0 = GetTickCount();
    while (GetTickCount() - t0 < 30000 && ((big[100] & 0xFFFFFFFFFFull) == ((off - dir) >> 4) || small[3] != big[100])) Sleep(100);
    SIZE_T m1 = private_bytes();
    ULONGLONG v = dir + ((big[100] & 0xFFFFFFFFFFull) << 4), vlen = big[102] & 0xFFFFFFFFFFFull;
    printf("  record moved after %.1f s: 0x%llx, %llu bytes (stored %llu)\n", (GetTickCount() - t0) / 1000.0, v, vlen, (big[101] & 0xFFFFFFFFFFull) << 4);
    ok(vlen == nn && v >= (ULONGLONG)fsz.QuadPart && ((big[101] & 0xFFFFFFFFFFull) << 4) >= nn, "record points past the end of the archive, with the new size");
    if (fails) return 1;
    ok(big[97] == nb[0] && big[99] == nb[2] && big[103] == nb[0] && big[105] == nb[2] && (big[100] >> 40) == 0xff, "neighbours and high bits unchanged");
    ok(small[3] == big[100] && small[5] == big[102] && small[0] == nb[0] && small[6] == nb[0], "copy in a small block moved by the same scan");
    printf("  (private memory: +%llu KB with the DLL loaded and the record moved)\n", (ULONGLONG)(m1 - m0) >> 10);

    {   /* the archive is reported big enough, whatever way its size is asked */
        HANDLE hq = CreateFileA(argv[2], GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
        LARGE_INTEGER s1; GetFileSizeEx(hq, &s1);
        BY_HANDLE_FILE_INFORMATION bi; GetFileInformationByHandle(hq, &bi);
        ULONGLONG s2 = ((ULONGLONG)bi.nFileSizeHigh << 32) | bi.nFileSizeLow;
        FILE_STANDARD_INFO si; GetFileInformationByHandleEx(hq, FileStandardInfo, &si, sizeof si);
        CloseHandle(hq);
        ok((ULONGLONG)s1.QuadPart >= v + vlen && s2 >= v + vlen && (ULONGLONG)si.EndOfFile.QuadPart >= v + vlen,
           "archive size reported past the moved entry (GetFileSizeEx, GetFileInformationByHandle, FileStandardInfo)");
        WIN32_FIND_DATAA fd[2];
        for (int lv = 0; lv < 2; lv++) {
            HANDLE ff = FindFirstFileExA(argv[2], lv ? FindExInfoBasic : FindExInfoStandard, &fd[lv], FindExSearchNameMatch, NULL, 0);
            if (ff != INVALID_HANDLE_VALUE) FindClose(ff);
        }
        ok((((ULONGLONG)fd[0].nFileSizeHigh << 32) | fd[0].nFileSizeLow) >= v + vlen &&
           (((ULONGLONG)fd[1].nFileSizeHigh << 32) | fd[1].nFileSizeLow) >= v + vlen, "and in directory listings (FindFirstFileEx)");
    }

    /* 1. sync positional: the whole entry and a bit more, then a stream region */
    read_at(h, v, buf, nn + 5000, &got); check("sync, whole entry + 5000", buf, v, got, v, exp, nn);
    read_at(h, v + 0x3000, buf, 0x2345, &got); check("sync, inside", buf, v + 0x3000, got, v, exp, nn);
    /* 2. the index read again: the copy it makes is moved */
    /* written field by field: a copy on this stack would be moved by the scan too */
    volatile ULONGLONG *late = malloc(3 * 8), *used = malloc(3 * 8);
    late[0] = 0x0000ff0000000000ull | ((off - dir) >> 4); late[1] = (on + 15) >> 4; late[2] = on;
    read_at(h, dir, buf, 4096, &got);
    t0 = GetTickCount();
    while (GetTickCount() - t0 < 15000 && late[0] != big[100]) Sleep(100);
    ok(late[0] == big[100] && late[2] == big[102], "copy made after the index is read again moved");
    /* 3. a copy the game used before it was moved: the original stays served, and that copy is never moved */
    used[0] = 0x0000ff0000000000ull | ((off - dir) >> 4); used[1] = (on + 15) >> 4; used[2] = on;
    read_at(h, off, buf, 8192, &got);
    ok(got == 8192 && memcmp(buf, orig, 8192) == 0, "original place unchanged");
    read_at(h, dir, buf, 4096, &got);                /* even when a scan runs after it */
    Sleep(5000);
    ok((used[0] & 0xFFFFFFFFFFull) == ((off - dir) >> 4) && (used[2] & 0xFFFFFFFFFFFull) == on,
       "copy used at the original place left as it is");
    CloseHandle(h);

    /* 3. async, no buffering, auto-reset event; then without an event, across the end of the entry */
    h = CreateFileA(argv[2], GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_FLAG_OVERLAPPED | FILE_FLAG_NO_BUFFERING, NULL);
    BYTE *al = VirtualAlloc(NULL, 1 << 20, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    OVERLAPPED ao = {0}; ao.hEvent = CreateEventA(NULL, FALSE, FALSE, NULL);
    ULONGLONG a = v + 0x10000; ao.Offset = (DWORD)a; ao.OffsetHigh = (DWORD)(a >> 32);
    ReadFile(h, al, 0x10000, NULL, &ao); GetOverlappedResult(h, &ao, &got, TRUE);
    check("async + auto-reset event", al, a, got, v, exp, nn);
    OVERLAPPED bo = {0}; a = v + 0x18000; bo.Offset = (DWORD)a; bo.OffsetHigh = (DWORD)(a >> 32);
    ReadFile(h, al, 0x10000, NULL, &bo); GetOverlappedResult(h, &bo, &got, TRUE);
    check("async without an event, past the end of the entry", al, a, got, v, exp, nn);
    CloseHandle(h);

    printf(fails ? "\nRESULT: %d failure(s)\n" : "\nRESULT: all good\n", fails);
    return fails != 0;
}
