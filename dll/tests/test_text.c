/*
 * Offline test of the text override (text.c), on a fake game image: a lookup function with the game's
 * prologue at TEXT_RVA that returns a plain text object {vtable, words}, whose vtable[1] is a words getter.
 *   gcc -O2 -Wall -o test_text.exe dll/tests/test_text.c && test_text.exe
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <stdlib.h>
#include <wchar.h>

static WCHAR mod_name[MAX_PATH] = L"french-touch";
static void logf_(const char *fmt, ...) {
    va_list ap; va_start(ap, fmt); printf("  log: "); vprintf(fmt, ap); printf("\n"); va_end(ap);
}
static void *grow(void *p, int n, size_t sz) {                 /* the same as mod.c's */
    if (n & (n - 1)) return p;
    return HeapReAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, p, (SIZE_T)(n ? 2 * n : 1) * sz);
}
#include "../text.c"

typedef const char *(*getter_t)(void *obj);
static int fails;
static void check(int ok, const char *what) { printf("  %s  %s\n", ok ? "ok  " : "FAIL", what); if (!ok) fails++; }

static const char *words(void *obj) {
    if (!obj) return "(null)";
    void **vt = *(void ***)obj;
    return ((getter_t)vt[1])(obj);
}

/* lookup: push r15/r14/r13; rax = key == 0x22222222 ? odd : key == 0 ? NULL : plain; pop; ret */
static void make_lookup(BYTE *c, tobj_t *plain, tobj_t *odd) {
    memcpy(c, text_prologue, 6); c += 6;
    *c++ = 0x48; *c++ = 0xB8; memcpy(c, &plain, 8); c += 8;                    /* mov rax, plain */
    *c++ = 0x49; *c++ = 0xB8; memcpy(c, &odd, 8); c += 8;                      /* mov r8, odd */
    *c++ = 0x81; *c++ = 0xFA; *(DWORD *)c = 0x22222222; c += 4;                /* cmp edx, 0x22222222 */
    *c++ = 0x49; *c++ = 0x0F; *c++ = 0x44; *c++ = 0xC0;                        /* cmove rax, r8 */
    *c++ = 0x31; *c++ = 0xC9;                                                  /* xor ecx, ecx */
    *c++ = 0x85; *c++ = 0xD2;                                                  /* test edx, edx */
    *c++ = 0x48; *c++ = 0x0F; *c++ = 0x44; *c++ = 0xC1;                        /* cmove rax, rcx */
    *c++ = 0x41; *c++ = 0x5D; *c++ = 0x41; *c++ = 0x5E; *c++ = 0x41; *c++ = 0x5F; *c++ = 0xC3;
}

int main(void) {
    (void)start_texts;
    SIZE_T size = 0x4000000;
    BYTE *base = VirtualAlloc(NULL, size, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!base) { printf("no memory\n"); return 2; }
    /* words getter, vtable, a plain object, and an object of another kind */
    static const BYTE getter[] = { 0x48, 0x8B, 0x41, 0x08, 0xC3 };          /* mov rax, [rcx+8]; ret */
    static const BYTE other[] = { 0x48, 0x8D, 0x05, 0x00, 0x00, 0x00, 0x00, 0xC3 };
    memcpy(base + 0x100, getter, sizeof getter);
    memcpy(base + 0x140, other, sizeof other);
    void **vt = (void **)(base + 0x200), **vt2 = (void **)(base + 0x240);
    vt[1] = base + 0x100; vt2[1] = base + 0x140;
    tobj_t *plain = (tobj_t *)(base + 0x300), *odd = (tobj_t *)(base + 0x320);
    plain->vt = vt; plain->words = "English";
    odd->vt = vt2; odd->words = "Odd";
    BYTE *f = base + TEXT_RVA;
    make_lookup(f, plain, odd);
    resolve_t game = (resolve_t)(void *)f;

    check(strcmp(words(game(NULL, 0x11111111, NULL, NULL)), "English") == 0, "fake lookup works before the hook");

    char path[MAX_PATH], dir[MAX_PATH];
    GetTempPathA(MAX_PATH, dir);
    strcat(dir, "ft_text_test");
    CreateDirectoryA(dir, NULL);
    snprintf(path, sizeof path, "%s\\french-touch", dir);
    CreateDirectoryA(path, NULL);
    snprintf(path, sizeof path, "%s\\french-touch\\a.ftt", dir);
    FILE *o = fopen(path, "wb");
    fputs("\xEF\xBB\xBF# comment\r\n11111111 = Bonjour, \xC3\xA7" "a va ?~n~~m~Oui.\r\n\r\n22222222 = Bizarre\r\nbad line\r\n"
          "00000000 = Rien\r\n33333333=Tout coll\xC3\xA9  \r\n", o);
    fclose(o);
    WCHAR wdir[MAX_PATH];
    MultiByteToWideChar(CP_ACP, 0, dir, -1, wdir, MAX_PATH);
    load_texts(wdir);
    check(ntexts == 4, "4 lines read, the bad one skipped");

    check(text_install(base, size) == 1, "hook installed");
    check(text_hooked(), "site holds our jump");
    check(strcmp(words(game(NULL, 0x11111111, NULL, NULL)), "Bonjour, \xC3\xA7" "a va ?~n~~m~Oui.") == 0, "our text for our key");
    check(strcmp(words(game(NULL, 0x11111111, NULL, NULL)), "Bonjour, \xC3\xA7" "a va ?~n~~m~Oui.") == 0, "again (cached object)");
    check(strcmp(words(game(NULL, 0x33333333, NULL, NULL)), "Tout coll\xC3\xA9") == 0, "spaces around '=' and at the end");
    check(strcmp(words(game(NULL, 0x44444444, NULL, NULL)), "English") == 0, "game text for other keys");
    check(game(NULL, 0x22222222, NULL, NULL) == (void *)odd, "object of another kind left alone");
    check(game(NULL, 0, NULL, NULL) == NULL, "NULL answer passed through");
    check(texts_used == 2, "2 texts used");
    textlog = 1;
    game(NULL, 0x55555555, NULL, NULL); game(NULL, 0x55555555, NULL, NULL); game(NULL, 0, NULL, NULL); game(NULL, 0x22222222, NULL, NULL);
    check(nseen == 3, "textlog: each key logged once");
    textlog = 0;

    /* a runtime that put a "jmp [rip+0]" thunk at the lookup: the thunk is displaced whole */
    BYTE *base2 = VirtualAlloc(NULL, size, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    make_lookup(base2 + 0x1000, plain, odd);
    BYTE *s2 = base2 + TEXT_RVA, *target = base2 + 0x1000;
    s2[0] = 0xFF; s2[1] = 0x25; memset(s2 + 2, 0, 4); memcpy(s2 + 6, &target, 8);
    resolve_t game2 = (resolve_t)(void *)s2;
    check(strcmp(words(game2(NULL, 0x11111111, NULL, NULL)), "English") == 0, "thunked lookup works before the hook");
    text_site = NULL; text_page = NULL;
    check(text_install(base2, size) == 1, "hook installed over the thunk");
    check(strcmp(words(game2(NULL, 0x11111111, NULL, NULL)), "Bonjour, \xC3\xA7" "a va ?~n~~m~Oui.") == 0, "our text through the thunk");
    check(strcmp(words(game2(NULL, 0x44444444, NULL, NULL)), "English") == 0, "game text through the thunk");

    /* code we do not know (another mod's jump): left alone */
    BYTE *base3 = VirtualAlloc(NULL, size, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    base3[TEXT_RVA] = 0xE9;
    text_site = NULL; text_page = NULL;
    check(text_install(base3, size) == 0 && base3[TEXT_RVA + 1] == 0, "unknown code not hooked");
    printf("done: %d failure(s)\n", fails);
    return fails ? 1 : 0;
}
