/* test_ft with NtClose and NtReadFile already hooked before the DLL loads, the way a security product does:
   E9 rel32 at the function start, to a handler near ntdll that counts the call, redoes the first two
   instructions (mov r10,rcx; mov eax,SSN) and resumes the function at +8. The DLL must chain on top:
   rewrite only bytes 0..4, serve the patched bank, and keep calling the other hook.
   Same arguments as test_ft. */
#include <stdint.h>
#define main ft_main
#include "test_ft.c"
#undef main

static volatile LONG *calls;
static BYTE before[2][16];

static BYTE *near_alloc(BYTE *base) {
    SYSTEM_INFO si; GetSystemInfo(&si);
    for (ULONGLONG d = 0x10000; d < 0x70000000ULL; d += si.dwAllocationGranularity) {
        BYTE *p = (BYTE *)VirtualAlloc(base - d, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        if (p) return p;
    }
    return NULL;
}

static int prehook(const char *name, int k, BYTE *page) {
    BYTE *p = (BYTE *)GetProcAddress(GetModuleHandleA("ntdll.dll"), name);
    if (!(p[0] == 0x4C && p[1] == 0x8B && p[2] == 0xD1 && p[3] == 0xB8)) { printf("%s is not a clean stub\n", name); return 0; }
    DWORD ssn; memcpy(&ssn, p + 4, 4);
    BYTE *h = page + 64 + k * 64, *ctr = (BYTE *)&calls[k];
    int i = 0;
    int32_t d;
    h[i++] = 0xF0; h[i++] = 0xFF; h[i++] = 0x05;                 /* lock inc dword [rip+d] */
    d = (int32_t)(ctr - (h + i + 4)); memcpy(h + i, &d, 4); i += 4;
    h[i++] = 0x4C; h[i++] = 0x8B; h[i++] = 0xD1;                 /* mov r10, rcx */
    h[i++] = 0xB8; memcpy(h + i, &ssn, 4); i += 4;               /* mov eax, ssn */
    h[i++] = 0xE9; d = (int32_t)((p + 8) - (h + i + 4)); memcpy(h + i, &d, 4);   /* jmp function+8 */
    DWORD old;
    VirtualProtect(p, 5, PAGE_EXECUTE_READWRITE, &old);
    p[0] = 0xE9; d = (int32_t)(h - (p + 5)); memcpy(p + 1, &d, 4);
    VirtualProtect(p, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), p, 5);
    memcpy(before[k], p, 16);
    return 1;
}

int main(int argc, char **argv) {
    BYTE *page = near_alloc((BYTE *)GetModuleHandleA("ntdll.dll"));
    if (!page) { printf("no page near ntdll\n"); return 1; }
    calls = (volatile LONG *)page;
    if (!prehook("NtClose", 0, page) || !prehook("NtReadFile", 1, page)) return 1;
    CloseHandle(CreateEventA(NULL, FALSE, FALSE, NULL));
    if (!calls[0]) { printf("the pre-hook itself does not run\n"); return 1; }
    LONG c0 = calls[0], c1 = calls[1];
    int fail = ft_main(argc, argv) != 0;
    const char *names[2] = { "NtClose", "NtReadFile" };
    for (int k = 0; k < 2; k++) {
        BYTE *p = (BYTE *)GetProcAddress(GetModuleHandleA("ntdll.dll"), names[k]);
        int head = memcmp(p, before[k], 5) != 0, tail = memcmp(p + 5, before[k] + 5, 11) == 0;
        printf("  %s %s: bytes 0-4 rewritten by the DLL, 5-15 untouched\n", head && tail ? "ok  " : "FAIL", names[k]);
        fail |= !(head && tail);
    }
    int chained = calls[0] > c0 && calls[1] > c1;
    printf("  %s other hook still called (NtClose +%ld, NtReadFile +%ld)\n", chained ? "ok  " : "FAIL",
           calls[0] - c0, calls[1] - c1);
    fail |= !chained;
    printf("\nCHAIN RESULT: %s\n", fail ? "FAILED" : "all good");
    return fail;
}
