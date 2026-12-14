/* Offline check of natspy: a fake 64 MB image with the VM call site, hooked, then called.
   Usage: test_natspy.exe <natspy.dll>   (the logs go next to the DLL) */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <string.h>

#define SITE_RVA 0x3de7503u
typedef unsigned long long u64;
typedef void (*vm_t)(void (*)(u64 *), u64 *args, u64 *ret);

static const char label[] = "TEST_LINE_12";
static void native(u64 *ctx) { u64 *a = (u64 *)ctx[0]; *(u64 *)ctx[1] = a[0] + a[2]; }

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    HMODULE m = LoadLibraryA(argv[1]);
    if (!m) { printf("cannot load %s\n", argv[1]); return 1; }
    int (*hook)(BYTE *, SIZE_T) = (void *)GetProcAddress(m, "natspy_test");
    void (*rec)(int) = (void *)GetProcAddress(m, "natspy_record");
    SIZE_T size = 0x4000000;
    BYTE *base = VirtualAlloc(NULL, size, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    BYTE *e = base + SITE_RVA - 0x30, *p = e;
    const BYTE pro[] = { 0x41, 0x57,                                         /* push r15 */
                         0x48, 0x81, 0xec, 0xc0, 0, 0, 0,                    /* sub rsp, 0xc0 */
                         0x49, 0x89, 0xcf,                                   /* mov r15, rcx */
                         0x48, 0x89, 0x94, 0x24, 0xa8, 0, 0, 0,              /* mov [rsp+0xa8], rdx */
                         0x4c, 0x89, 0x84, 0x24, 0xb0, 0, 0, 0 };            /* mov [rsp+0xb0], r8 */
    memcpy(p, pro, sizeof pro); p += sizeof pro;
    while (p < base + SITE_RVA) *p++ = 0x90;
    const BYTE site[] = { 0x48, 0x8d, 0x8c, 0x24, 0xa8, 0, 0, 0, 0xc5, 0xf8, 0x77, 0x41, 0xff, 0xd7 };
    memcpy(p, site, sizeof site); p += sizeof site;
    const BYTE epi[] = { 0x48, 0x81, 0xc4, 0xc0, 0, 0, 0, 0x41, 0x5f, 0xc3 };
    memcpy(p, epi, sizeof epi);
    vm_t vm = (vm_t)e;
    int bad = 0;
    u64 args[5] = { 40, (u64)label, 2, 0, 0 }, ret = 0;
    vm(native, args, &ret);
    if (ret != 42) { printf("FAIL before the hook: %llu\n", ret); bad++; }
    if (!hook(base, size)) { printf("FAIL: not hooked\n"); return 1; }
    if (base[SITE_RVA] != 0xE9) { printf("FAIL: site not patched\n"); bad++; }
    rec(1);
    for (int i = 0; i < 100000; i++) {
        args[0] = i; ret = 0;
        vm(native, args, &ret);
        if (ret != (u64)i + 2) { printf("FAIL: call %d returned %llu\n", i, ret); bad++; break; }
    }
    printf("%s 100000 hooked calls return the native's value\n", bad ? "FAIL" : "ok  ");
    Sleep(500);
    rec(0);
    Sleep(100);
    /* the logs */
    char dir[MAX_PATH]; strcpy(dir, argv[1]); char *sl = strrchr(dir, '\\'), *fs = strrchr(dir, '/'); if (fs > sl) sl = fs; if (sl) *sl = 0; else strcpy(dir, ".");
    char pat[MAX_PATH + 32]; WIN32_FIND_DATAA fd; HANDLE fh;
    long long csv_hits = 0, nrec = 0, good = 0;
    snprintf(pat, sizeof pat, "%s\\natspy-*.csv", dir);
    if ((fh = FindFirstFileA(pat, &fd)) != INVALID_HANDLE_VALUE) {
        char path[MAX_PATH * 2]; snprintf(path, sizeof path, "%s\\%s", dir, fd.cFileName);
        FILE *f = fopen(path, "r"); char line[512];
        while (f && fgets(line, sizeof line, f)) if (strstr(line, ",1,TEST_LINE_12")) csv_hits++;
        if (f) fclose(f);
        FindClose(fh);
    }
    snprintf(pat, sizeof pat, "%s\\natspy-*.bin", dir);
    if ((fh = FindFirstFileA(pat, &fd)) != INVALID_HANDLE_VALUE) {
        char path[MAX_PATH * 2]; snprintf(path, sizeof path, "%s\\%s", dir, fd.cFileName);
        FILE *f = fopen(path, "rb"); struct { long long q; unsigned rva, tid; u64 a[5]; u64 ret; } r;
        while (f && fread(&r, sizeof r, 1, f) == 1) { nrec++; if (r.a[1] == (u64)label && r.ret == r.a[0] + 2) good++; }
        if (f) fclose(f);
        FindClose(fh);
    }
    printf("%s the label string is logged once (%lld)\n", csv_hits == 1 ? "ok  " : "FAIL", csv_hits); bad += csv_hits != 1;
    printf("%s %lld records, %lld with the right arguments and return value\n", nrec == 100000 && good == nrec ? "ok  " : "FAIL", nrec, good);
    bad += !(nrec == 100000 && good == nrec);
    printf("\nRESULT: %s\n", bad ? "FAILED" : "all good");
    return bad != 0;
}
