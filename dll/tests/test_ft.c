/* Offline test of the mod DLL: builds a fake sparse story000.rpf holding an original range (a bank, a
   subtitle block...) at its offset, reads it the way the game does (sync, positional, async) and compares
   with the expected range. Put the patches to test in <dll dir>\<dll name>\.
   Usage: test_ft <dll> <fake .rpf to create> <original range> <expected range> <offset> */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winioctl.h>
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
static void check(const char *what, const BYTE *got, ULONGLONG abs, DWORD n, ULONGLONG off, const BYTE *exp, DWORD explen) {
    for (DWORD i = 0; i < n; i++) {
        ULONGLONG a = abs + i; BYTE e;
        if (a >= off && a < off + explen) e = exp[a - off]; else e = pat(a);
        if (got[i] != e) { printf("  FAIL %s: byte %lu (abs 0x%llx) = %02x, expected %02x\n", what, i, a, got[i], e); fails++; return; }
    }
    printf("  ok   %s (%lu bytes)\n", what, n);
}
/* check() that also wants every byte asked for; what = NULL prints only a failure */
static void full(const char *what, const BYTE *got, ULONGLONG abs, DWORD n, DWORD want, ULONGLONG off, const BYTE *exp, DWORD explen) {
    if (n != want) { printf("  FAIL %s: %lu bytes read, %lu asked\n", what ? what : "read", n, want); fails++; return; }
    if (what) { check(what, got, abs, n, off, exp, explen); return; }
    for (DWORD i = 0; i < n; i++) {
        ULONGLONG a = abs + i;
        BYTE e = (a >= off && a < off + explen) ? exp[a - off] : pat(a);
        if (got[i] != e) { printf("  FAIL read at 0x%llx: byte %lu = %02x, expected %02x\n", abs, i, got[i], e); fails++; return; }
    }
}

typedef struct { HANDLE h; BYTE *buf; DWORD n; OVERLAPPED *ov; BOOL ok; DWORD err; } port_read_t;
static DWORD WINAPI port_read(LPVOID p) {
    port_read_t *r = p;
    r->ok = ReadFile(r->h, r->buf, r->n, NULL, r->ov); r->err = GetLastError();
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 6) return 2;
    setvbuf(stdout, NULL, _IONBF, 0);
    ULONGLONG off = _strtoui64(argv[5], NULL, 0);
    DWORD on, nn; BYTE *orig = slurp(argv[3], &on), *exp = slurp(argv[4], &nn);
    /* sparse fake archive, known pattern around the bank */
    HANDLE f = CreateFileA(argv[2], GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    DWORD r; DeviceIoControl(f, FSCTL_SET_SPARSE, NULL, 0, NULL, 0, &r, NULL);
    ULONGLONG lo = off - (1 << 20), hi = off + on + (1 << 20);
    BYTE *chunk = malloc(1 << 20);
    for (ULONGLONG a = lo; a < hi; a += (1 << 20)) {
        for (DWORD i = 0; i < (1u << 20); i++) {
            ULONGLONG x = a + i; chunk[i] = (x >= off && x < off + on) ? orig[x - off] : pat(x);
        }
        LARGE_INTEGER p; p.QuadPart = (LONGLONG)a; SetFilePointerEx(f, p, NULL, FILE_BEGIN);
        DWORD w; WriteFile(f, chunk, 1 << 20, &w, NULL);
    }
    CloseHandle(f);

    if (!LoadLibraryA(argv[1])) { printf("LoadLibrary failed (%lu)\n", GetLastError()); return 1; }
    BYTE *buf = malloc(1 << 20);

    /* 1. sync handle, positional read (like Rust seek_read): 24576-byte header */
    HANDLE h = CreateFileA(argv[2], GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    OVERLAPPED ov = {0}; DWORD got;
    ov.Offset = (DWORD)off; ov.OffsetHigh = (DWORD)(off >> 32);
    ReadFile(h, buf, 24576, &got, &ov); check("sync positional, header", buf, off, got, off, exp, nn);
    /* 2. read at the current position, block 0 */
    LARGE_INTEGER p; p.QuadPart = (LONGLONG)off + 0x500; SetFilePointerEx(h, p, NULL, FILE_BEGIN);
    ReadFile(h, buf, 524288, &got, NULL); check("sync current position, block 0", buf, off + 0x500, got, off, exp, nn);
    /* 3. every block, like the game */
    int okall = 1;
    for (int b = 0; b < 32; b++) {
        ULONGLONG a = off + 0x500 + (ULONGLONG)b * 0x80000;
        ov.Offset = (DWORD)a; ov.OffsetHigh = (DWORD)(a >> 32);
        ReadFile(h, buf, 524288, &got, &ov);
        int f0 = fails; check(b == 31 ? "block 31 (runs past the bank)" : "block", buf, a, got, off, exp, nn);
        if (fails != f0) okall = 0;
    }
    printf("  %s all 32 blocks\n", okall ? "ok  " : "FAIL");
    /* 4. straddling the start of the bank */
    ULONGLONG a = off - 4096; ov.Offset = (DWORD)a; ov.OffsetHigh = (DWORD)(a >> 32);
    ReadFile(h, buf, 8192, &got, &ov); check("straddling the start", buf, a, got, off, exp, nn);
    /* 5. outside the range */
    a = off - 65536; ov.Offset = (DWORD)a; ov.OffsetHigh = (DWORD)(a >> 32);
    ReadFile(h, buf, 4096, &got, &ov); check("outside the range (unchanged)", buf, a, got, off, exp, nn);
    CloseHandle(h);

    /* 6. async handle with an event */
    h = CreateFileA(argv[2], GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_FLAG_OVERLAPPED | FILE_FLAG_NO_BUFFERING, NULL);
    BYTE *al = VirtualAlloc(NULL, 1 << 20, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    OVERLAPPED ao = {0}; ao.hEvent = CreateEventA(NULL, FALSE, FALSE, NULL);   /* auto-reset: the tricky case */
    a = (off + 0x80000 * 3) & ~0xFFFull;   /* sector-aligned, required without buffering */
    ao.Offset = (DWORD)a; ao.OffsetHigh = (DWORD)(a >> 32);
    BOOL rr = ReadFile(h, al, 524288, NULL, &ao); DWORD e = GetLastError();
    GetOverlappedResult(h, &ao, &got, TRUE);
    printf("  (async: ReadFile=%d, %s)\n", rr, (!rr && e == ERROR_IO_PENDING) ? "pending" : "completed at once");
    check("async + auto-reset event", al, a, got, off, exp, nn);
    /* 7. async handle without an event (wait on the handle) */
    OVERLAPPED bo = {0}; a = off & ~0xFFFull; bo.Offset = (DWORD)a; bo.OffsetHigh = (DWORD)(a >> 32);
    rr = ReadFile(h, al, 524288, NULL, &bo); e = GetLastError();
    GetOverlappedResult(h, &bo, &got, TRUE);
    printf("  (async: ReadFile=%d, %s)\n", rr, (!rr && e == ERROR_IO_PENDING) ? "pending" : "completed at once");
    check("async without an event", al, a, got, off, exp, nn);
    CloseHandle(h);

    /* Native modes of some runners: one merged read over the whole range, sector-aligned reads on an
       unbuffered handle, a completion port, NtReadFile at the current position. */
    a = off - (1 << 20);
    DWORD whole = (on + (2u << 20)) & ~0xFFFu;
    BYTE *big = VirtualAlloc(NULL, whole, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    h = CreateFileA(argv[2], GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    ov.Offset = (DWORD)a; ov.OffsetHigh = (DWORD)(a >> 32);
    ReadFile(h, big, whole, &got, &ov); full("merged read over the whole range", big, a, got, whole, off, exp, nn);
    CloseHandle(h);

    h = CreateFileA(argv[2], GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_FLAG_NO_BUFFERING, NULL);
    a = (off - 0x3000) & ~0xFFFull;
    ov.Offset = (DWORD)a; ov.OffsetHigh = (DWORD)(a >> 32);
    ReadFile(h, al, 0x10000, &got, &ov); full("unbuffered, aligned over the start", al, a, got, 0x10000, off, exp, nn);
    a = (off + nn - 0x3000) & ~0xFFFull;
    ov.Offset = (DWORD)a; ov.OffsetHigh = (DWORD)(a >> 32);
    ReadFile(h, al, 0x10000, &got, &ov); full("unbuffered, aligned over the end", al, a, got, 0x10000, off, exp, nn);
    a = off & ~0xFFFull;
    int okre = 1;
    for (int k = 0; k < 4; k++) {   /* the same sectors read again */
        ov.Offset = (DWORD)a; ov.OffsetHigh = (DWORD)(a >> 32);
        ReadFile(h, al, 0x8000, &got, &ov);
        int f0 = fails; full(k == 3 ? "unbuffered, same sectors read 4 times" : NULL, al, a, got, 0x8000, off, exp, nn);
        if (fails != f0) okre = 0;
    }
    if (!okre) printf("  FAIL re-reads\n");
    CloseHandle(h);

    /* a handle bound to a completion port, no event: the read must return before the packet is taken */
    h = CreateFileA(argv[2], GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_FLAG_OVERLAPPED | FILE_FLAG_NO_BUFFERING, NULL);
    HANDLE port = CreateIoCompletionPort(h, NULL, 7, 1);
    a = (off - (1 << 20)) & ~0xFFFull;
    static port_read_t pr; static OVERLAPPED co;
    co.Offset = (DWORD)a; co.OffsetHigh = (DWORD)(a >> 32);
    pr.h = h; pr.buf = big; pr.n = whole; pr.ov = &co;
    HANDLE th = CreateThread(NULL, 0, port_read, &pr, 0, NULL);
    if (WaitForSingleObject(th, 10000) != WAIT_OBJECT_0) {
        printf("  FAIL completion port: the read never returns\n\nRESULT: %d failure(s)\n", fails + 1);
        ExitProcess(1);
    }
    DWORD n2 = 0; ULONG_PTR ck = 0; LPOVERLAPPED done = NULL;
    BOOL qd = (pr.ok || pr.err == ERROR_IO_PENDING) && GetQueuedCompletionStatus(port, &n2, &ck, &done, 5000);
    if (!qd || done != &co || ck != 7) { printf("  FAIL completion port: no completion packet\n"); fails++; }
    else full("completion port, merged and unbuffered", big, a, n2, whole, off, exp, nn);
    CloseHandle(th); CloseHandle(h); CloseHandle(port);

    typedef struct { LONG_PTR st; ULONG_PTR info; } iosb_t;
    typedef LONG (NTAPI *nt_read_t)(HANDLE, HANDLE, PVOID, PVOID, iosb_t *, PVOID, ULONG, PLARGE_INTEGER, PULONG);
    nt_read_t nt_read = (nt_read_t)GetProcAddress(GetModuleHandleA("ntdll.dll"), "NtReadFile");
    h = CreateFileA(argv[2], GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    a = off + 0x1234;
    p.QuadPart = (LONGLONG)a; SetFilePointerEx(h, p, NULL, FILE_BEGIN);
    LARGE_INTEGER here; here.HighPart = -1; here.LowPart = 0xFFFFFFFE;   /* FILE_USE_FILE_POINTER_POSITION */
    iosb_t io = {0};
    LONG nst = nt_read(h, NULL, NULL, NULL, &io, buf, 65536, &here, NULL);
    if (nst < 0) { printf("  FAIL NtReadFile at the file pointer: status 0x%08lx\n", (unsigned long)nst); fails++; }
    else full("NtReadFile at the file pointer", buf, a, (DWORD)io.info, 65536, off, exp, nn);
    CloseHandle(h);
    VirtualFree(big, 0, MEM_RELEASE);

    printf(fails ? "\nRESULT: %d failure(s)\n" : "\nRESULT: all good\n", fails);
    return fails != 0;
}
