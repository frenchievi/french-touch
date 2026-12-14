/* Offline test of iospy.dll. Usage: test_iospy <dll> <some .rpf file> <some other file> */
#include <windows.h>
#include <stdio.h>
int main(int argc, char **argv) {
    HMODULE m = LoadLibraryA(argv[1]); if (!m) { printf("LoadLibrary failed %lu\n", GetLastError()); return 1; }
    char buf[65536]; DWORD n;
    HANDLE h = CreateFileA(argv[2], GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    ReadFile(h, buf, 4096, &n, NULL);                                   /* 0 / 4096 */
    SetFilePointer(h, 0x10000, NULL, FILE_BEGIN); ReadFile(h, buf, 8192, &n, NULL);  /* 0x10000 / 8192 */
    OVERLAPPED ov = {0}; ov.Offset = 0x20000; ReadFile(h, buf, 2048, &n, &ov);      /* 0x20000 / 2048 */
    HANDLE h2 = ReOpenFile(h, GENERIC_READ, FILE_SHARE_READ, 0);
    OVERLAPPED ov2 = {0}; ov2.Offset = 0x30000; ReadFile(h2, buf, 1024, &n, &ov2);   /* 0x30000 / 1024 */
    CloseHandle(h2); CloseHandle(h);
    HANDLE o = CreateFileA(argv[3], GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    ReadFile(o, buf, 100, &n, NULL); CloseHandle(o);                    /* must not be logged */
    Sleep(300);
    printf("ok\n"); return 0;
}
