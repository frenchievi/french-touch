/*
 * Text override: subtitles (and any other text) served from memory, with no size limit.
 * Included by mod.c; tests/test_text.c includes it alone.
 *
 * Reads <dll dir>\<name>\*.ftt: UTF-8 lines "<8 hex digit key> = <text>", '#' starts a comment.
 * Once the game image is mapped, hooks its text lookup (image+0x37580d0, (ctx, key, flag, out) -> text
 * object {vtable, char *words}, found by the Deezer Radio mod). The original always runs; for one of our
 * keys its answer is swapped for an object of ours with the same vtable and our words, and only for plain
 * objects (vtable[1] is "mov rax, [rcx+8]", the words getter). The table in the archive is not touched.
 *
 * With a file <dll dir>\<name>\textlog.on, every key the game looks up is logged once with its text:
 * that tells which key a line on screen has, in the order they show.
 */
#include <psapi.h>

#define TEXT_RVA 0x37580d0u
static const BYTE text_prologue[6] = { 0x41, 0x57, 0x41, 0x56, 0x41, 0x55 };   /* push r15; push r14; push r13 */
static const BYTE words_getter[4] = { 0x48, 0x8B, 0x41, 0x08 };                  /* mov rax, [rcx+8] */

typedef void *(*resolve_t)(void *ctx, unsigned key, void *flag, void *out);
typedef struct { void *vt; const char *words; } tobj_t;
typedef struct { unsigned key; volatile LONG state; tobj_t obj; } text_t;   /* state: 0 unseen, 1 ours, 2 refused */

static text_t *texts;
static int ntexts;
static volatile resolve_t text_orig;
static BYTE *text_site, *text_page;
static BYTE text_jmp[8];          /* what the site holds once hooked */
static volatile LONG texts_used;
static int textlog;
#define SEEN_MAX 8192
static unsigned seen[SEEN_MAX];
static volatile LONG nseen;
static SRWLOCK seen_lock = SRWLOCK_INIT;

static void log_key(unsigned key, void *r) {
    AcquireSRWLockExclusive(&seen_lock);
    int i, n = nseen;
    for (i = 0; i < n && seen[i] != key; i++) {}
    int fresh = i == n && n < SEEN_MAX;
    if (fresh) seen[nseen++] = key;
    ReleaseSRWLockExclusive(&seen_lock);
    if (!fresh) return;
    void **vt = r ? *(void ***)r : NULL;
    if (vt && memcmp(vt[1], words_getter, sizeof words_getter) == 0)
        logf_("textlog %08x: %.300s", key, ((tobj_t *)r)->words);
    else
        logf_("textlog %08x: %s", key, r ? "(not a plain text object)" : "(no text)");
}

static int text_cmp(const void *a, const void *b) {
    unsigned x = ((const text_t *)a)->key, y = ((const text_t *)b)->key;
    return x < y ? -1 : x > y;
}

static void load_text_file(const WCHAR *path, const WCHAR *name) {
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) { logf_("text %ls: cannot open", name); return; }
    LARGE_INTEGER sz; GetFileSizeEx(h, &sz);
    char *buf = sz.QuadPart < (1 << 24) ? HeapAlloc(GetProcessHeap(), 0, (SIZE_T)sz.QuadPart + 1) : NULL;
    DWORD got = 0;
    if (!buf || !ReadFile(h, buf, (DWORD)sz.QuadPart, &got, NULL)) { CloseHandle(h); logf_("text %ls: cannot read", name); return; }
    CloseHandle(h);
    buf[got] = 0;
    int n = 0, bad = 0;
    for (char *line = buf, *next; *line; line = next) {
        char *eol = strchr(line, '\n');
        next = eol ? eol + 1 : line + strlen(line);
        if (eol) *eol = 0;
        size_t len = strlen(line);
        while (len && (line[len - 1] == '\r' || line[len - 1] == ' ' || line[len - 1] == '\t')) line[--len] = 0;
        if (line == buf && (BYTE)line[0] == 0xEF && (BYTE)line[1] == 0xBB && (BYTE)line[2] == 0xBF) line += 3;   /* BOM */
        while (*line == ' ' || *line == '\t') line++;
        if (!*line || *line == '#') continue;
        char *end;
        unsigned long key = strtoul(line, &end, 16);
        char *eq = end;
        while (*eq == ' ' || *eq == '\t') eq++;
        if (end - line != 8 || *eq != '=') { bad++; continue; }
        eq++;
        while (*eq == ' ' || *eq == '\t') eq++;
        texts = grow(texts, ntexts, sizeof *texts);
        texts[ntexts].key = (unsigned)key;
        texts[ntexts].obj.words = eq;      /* points into buf, which is never freed */
        ntexts++, n++;
    }
    logf_("text %ls: %d lines%s", name, n, bad ? " (some lines not understood, skipped)" : "");
}

static void load_texts(const WCHAR *dir) {
    WCHAR pat[MAX_PATH];
    _snwprintf(pat, MAX_PATH, L"%ls\\%ls\\*.ftt", dir, mod_name);
    WIN32_FIND_DATAW fd;
    HANDLE f = FindFirstFileW(pat, &fd);
    if (f == INVALID_HANDLE_VALUE) return;
    texts = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof *texts);   /* grow() needs a first block */
    if (!texts) { FindClose(f); return; }
    do {
        WCHAR path[MAX_PATH];
        _snwprintf(path, MAX_PATH, L"%ls\\%ls\\%ls", dir, mod_name, fd.cFileName);
        load_text_file(path, fd.cFileName);
    } while (FindNextFileW(f, &fd));
    FindClose(f);
    if (!ntexts) return;
    qsort(texts, ntexts, sizeof *texts, text_cmp);
    int w = 0;                                   /* same key twice: the later file wins */
    for (int i = 0; i < ntexts; i++) {
        if (w && texts[w - 1].key == texts[i].key) { texts[w - 1] = texts[i]; continue; }
        texts[w++] = texts[i];
    }
    ntexts = w;
}

static text_t *text_find(unsigned key) {
    int lo = 0, hi = ntexts - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (texts[mid].key == key) return &texts[mid];
        if (texts[mid].key < key) lo = mid + 1; else hi = mid - 1;
    }
    return NULL;
}

static void *text_hook(void *ctx, unsigned key, void *flag, void *out) {
    void *r = text_orig(ctx, key, flag, out);     /* always: whatever it does to `out` stays as it is */
    if (textlog) log_key(key, r);
    text_t *t = r ? text_find(key) : NULL;
    if (!t || t->state == 2) return r;
    void **vt = *(void ***)r;
    if (t->state == 0) {
        if (!vt || memcmp(vt[1], words_getter, sizeof words_getter) != 0) {
            InterlockedExchange(&t->state, 2);
            logf_("text %08x: not a plain text object, the game's text stays", key);
            return r;
        }
        t->obj.vt = vt;
        if (InterlockedCompareExchange(&t->state, 1, 0) == 0) {
            InterlockedIncrement(&texts_used);
            logf_("text %08x: replaced", key);
        }
    }
    return t->obj.vt == vt ? &t->obj : r;
}

/* An executable page within rel32 reach of the image, for the jump to our hook and the trampoline. */
static BYTE *near_page(BYTE *base, SIZE_T size) {
    for (LONGLONG d = 0x10000; d < 0x70000000; d += 0x10000) {
        BYTE *a[2] = { base - d, base + size + d };
        for (int i = 0; i < 2; i++) {
            if ((ULONG_PTR)a[i] < 0x10000) continue;
            BYTE *p = VirtualAlloc((BYTE *)((ULONG_PTR)a[i] & ~(ULONG_PTR)0xFFFF), 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
            if (p) return p;
        }
    }
    return NULL;
}

static int text_hooked(void) {
    return text_site && memcmp(text_site, text_jmp, 5) == 0;
}

/* Hooks the lookup at base+TEXT_RVA. Returns 1 if hooked. Accepts the original prologue, or a runtime's
   "jmp [rip+0]" thunk (copied whole with its pointer, like Deezer Radio does). */
static int text_install(BYTE *base, SIZE_T size) {
    BYTE *site = base + TEXT_RVA;
    int n;
    if (memcmp(site, text_prologue, 6) == 0) n = 6;
    else if (site[0] == 0xFF && site[1] == 0x25 && !site[2] && !site[3] && !site[4] && !site[5]) n = 14;
    else { logf_("text: unexpected code at image+0x%x (%02x %02x %02x %02x %02x %02x), texts left as they are",
                 TEXT_RVA, site[0], site[1], site[2], site[3], site[4], site[5]); return 0; }
    if (((ULONG_PTR)site & 7) != 0) { logf_("text: lookup not 8-byte aligned, not hooked"); return 0; }
    if (!text_page && !(text_page = near_page(base, size))) { logf_("text: no free page near the image"); return 0; }
    BYTE *stub = text_page, *tramp = text_page + 32;
    void *hook = (void *)text_hook;
    BYTE jmp_abs[14] = { 0xFF, 0x25, 0, 0, 0, 0 };
    memcpy(jmp_abs + 6, &hook, 8);
    memcpy(stub, jmp_abs, 14);                    /* site -> stub -> text_hook */
    memcpy(tramp, site, n);                       /* trampoline: displaced bytes, then back to the site */
    void *back = site + n;
    memcpy(jmp_abs + 6, &back, 8);
    memcpy(tramp + n, jmp_abs, 14);
    FlushInstructionCache(GetCurrentProcess(), text_page, 64);
    text_orig = (resolve_t)(void *)tramp;

    LONGLONG old8, new8;
    memcpy(&old8, site, 8);
    BYTE nb[8];
    memcpy(nb, site, 8);
    LONG rel = (LONG)(stub - (site + 5));
    nb[0] = 0xE9; memcpy(nb + 1, &rel, 4);
    for (int i = 5; i < (n < 8 ? n : 8); i++) nb[i] = 0x90;
    memcpy(&new8, nb, 8);
    DWORD prot;
    if (!VirtualProtect(site, 8, PAGE_EXECUTE_READWRITE, &prot)) { logf_("text: cannot write the game code"); return 0; }
    int ok = InterlockedCompareExchange64((volatile LONGLONG *)site, new8, old8) == old8;
    VirtualProtect(site, 8, prot, &prot);
    FlushInstructionCache(GetCurrentProcess(), site, 8);
    if (!ok) { logf_("text: the game code changed while hooking, will retry"); return 0; }
    text_site = site;
    memcpy(text_jmp, nb, 8);
    logf_("text: hooked the text lookup at image+0x%x (%s)", TEXT_RVA, n == 6 ? "prologue" : "runtime thunk");
    return 1;
}

/* The game image: a module of 64 MB or more with the lookup's code at TEXT_RVA. */
static BYTE *find_image(SIZE_T *size) {
    HMODULE mods[1024];
    DWORD need = 0;
    if (!K32EnumProcessModules(GetCurrentProcess(), mods, sizeof mods, &need)) return NULL;
    for (DWORD i = 0; i < need / sizeof *mods && i < 1024; i++) {
        MODULEINFO mi;
        if (!K32GetModuleInformation(GetCurrentProcess(), mods[i], &mi, sizeof mi)) continue;
        if (mi.SizeOfImage < 0x4000000 || mi.SizeOfImage <= TEXT_RVA + 16) continue;
        BYTE *s = (BYTE *)mi.lpBaseOfDll + TEXT_RVA;
        MEMORY_BASIC_INFORMATION mb;
        if (!VirtualQuery(s, &mb, sizeof mb) || mb.State != MEM_COMMIT || (mb.Protect & (PAGE_NOACCESS | PAGE_GUARD))) continue;
        if (memcmp(s, text_prologue, 6) == 0 || (s[0] == 0xFF && s[1] == 0x25)) { *size = mi.SizeOfImage; return mi.lpBaseOfDll; }
    }
    return NULL;
}

/* Waits for the game image, hooks it, and puts the hook back if something rewrites the site. */
static DWORD WINAPI text_thread(LPVOID unused) {
    (void)unused;
    BYTE *base = NULL;
    SIZE_T size = 0;
    for (int i = 0; !base; i++) {
        base = find_image(&size);
        if (!base) {
            if (i == 1200) logf_("text: no game image after 10 min, still waiting");
            Sleep(500);
        }
    }
    logf_("text: game image at %p (%llu MB)", base, (ULONGLONG)size >> 20);
    for (int fails = 0;;) {
        if (!text_hooked()) {
            if (text_site) logf_("text: the hook was overwritten (%02x %02x), hooking again", text_site[0], text_site[1]);
            text_site = NULL;
            if (!text_install(base, size) && ++fails > 20) { logf_("text: giving up, texts left as they are"); return 0; }
        }
        Sleep(2000);
    }
}

static void start_texts(const WCHAR *dir) {
    load_texts(dir);
    WCHAR flag[MAX_PATH];
    _snwprintf(flag, MAX_PATH, L"%ls\\%ls\\textlog.on", dir, mod_name);
    textlog = GetFileAttributesW(flag) != INVALID_FILE_ATTRIBUTES;
    if (!ntexts && !textlog) return;
    logf_("text: %d lines to serve%s", ntexts, textlog ? ", every key logged (textlog.on)" : "");
    HANDLE t = CreateThread(NULL, 0, text_thread, NULL, 0, NULL);
    if (t) CloseHandle(t);
}
