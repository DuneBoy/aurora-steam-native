/* SPDX-License-Identifier: MIT
 *
 * Windows programs release memory in 4K pages. Checks that it comes back
 * zeroed, and that nothing around it changes, on hosts with larger pages.
 * Exits with 0 if everything is right.
 */
#include <windows.h>
#include <stdio.h>

#define P 4096
static int bad;

static int differs(const unsigned char *p, int v)
{
    for (int i = 0; i < P; i++) if (p[i] != v) return 1;
    return 0;
}

static void report(const char *what, int n)
{
    printf("%-62s %d\n", what, n);
    bad += n;
}

/* code that another thread runs while its neighbours are released */
static volatile LONG stop, calls;
static DWORD WINAPI run(void *code)
{
    while (!stop) { if (((int (*)(void))code)() != 42) return 1; InterlockedIncrement(&calls); }
    return 0;
}

static volatile LONG faults;
static LONG CALLBACK handler(EXCEPTION_POINTERS *e)
{
    DWORD old, code = e->ExceptionRecord->ExceptionCode;
    if (code == STATUS_GUARD_PAGE_VIOLATION) { faults++; return EXCEPTION_CONTINUE_EXECUTION; }
    if (code != EXCEPTION_ACCESS_VIOLATION) return EXCEPTION_CONTINUE_SEARCH;
    faults++;
    VirtualProtect((void *)e->ExceptionRecord->ExceptionInformation[1], 1, PAGE_READWRITE, &old);
    return EXCEPTION_CONTINUE_EXECUTION;
}

int main(void)
{
    int stale = 0, lost = 0, wiped = 0;
    DWORD old;
    MEMORY_BASIC_INFORMATION m;
    unsigned char *b;

    for (int first = 0; first < 4; first++) for (int n = 1; n <= 9; n++)
    {
        b = VirtualAlloc(0, 16 * P, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        memset(b, 0xaa, 16 * P);
        VirtualFree(b + first * P, n * P, MEM_DECOMMIT);
        for (int i = 0; i < 16; i++) if (i < first || i >= first + n) lost += differs(b + i * P, 0xaa);
        VirtualAlloc(b + first * P, n * P, MEM_COMMIT, PAGE_READWRITE);
        for (int i = first; i < first + n; i++) stale += differs(b + i * P, 0);
        memset(b, 0xbb, 16 * P);
        VirtualAlloc(b + first * P, n * P, MEM_RESET, PAGE_READWRITE);
        for (int i = 0; i < 16; i++) if (i < first || i >= first + n) wiped += differs(b + i * P, 0xbb);
        VirtualFree(b, 0, MEM_RELEASE);
    }
    report("decommit, commit: pages with old data", stale);
    report("decommit: other pages changed", lost);
    report("MEM_RESET: other pages changed", wiped);

    stale = 0;
    b = VirtualAlloc(0, 8 * P, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    memset(b, 0xcc, 8 * P);
    for (int i = 0; i < 8; i++) VirtualFree(b + i * P, P, MEM_DECOMMIT);
    for (int i = 0; i < 8; i++) { VirtualAlloc(b + i * P, P, MEM_COMMIT, PAGE_READWRITE); stale += differs(b + i * P, 0); }
    b = VirtualAlloc(0, 5 * P, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    memset(b, 0xdd, 5 * P);
    VirtualFree(b, 0, MEM_DECOMMIT);
    VirtualAlloc(b, 5 * P, MEM_COMMIT, PAGE_READWRITE);
    for (int i = 0; i < 5; i++) stale += differs(b + i * P, 0);
    report("page by page, whole view: pages with old data", stale);

    /* Both ends of the range share a host page with read-only data; the pages at
     * the end are dirty, still zero, or not committed. */
    int ends = 0;
    for (int k = 0; k < 3; k++)
    {
        b = VirtualAlloc(0, 16 * P, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        memset(b, 0x55, (k ? 8 : 16) * P);
        memset(b + 10 * P, 0x55, 2 * P);
        VirtualProtect(b, 16 * P, PAGE_READONLY, &old);
        if (k == 2) VirtualFree(b + 8 * P, 2 * P, MEM_DECOMMIT);
        ends += !VirtualFree(b + 2 * P, 8 * P, MEM_DECOMMIT);
        for (int i = 0; i < 2; i++) ends += differs(b + i * P, 0x55) + differs(b + (10 + i) * P, 0x55);
        VirtualAlloc(b + 2 * P, 8 * P, MEM_COMMIT, PAGE_READWRITE);
        for (int i = 2; i < 10; i++) ends += differs(b + i * P, 0);
    }
    report("both ends next to read-only data: problems", ends);

    /* No page in the host page is writable while the last one is released. */
    static const DWORD prots[] = {PAGE_READONLY, PAGE_NOACCESS, PAGE_EXECUTE_READ, PAGE_EXECUTE_READWRITE};
    int wrong = 0;
    for (int k = 0; k < 4; k++)
    {
        b = VirtualAlloc(0, 4 * P, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        memset(b, 0xee, 4 * P);
        VirtualProtect(b, 4 * P, prots[k], &old);
        VirtualFree(b + 3 * P, P, MEM_DECOMMIT);
        VirtualQuery(b, &m, sizeof(m));
        wrong += m.Protect != prots[k] || m.RegionSize != 3 * P;
        VirtualQuery(b + 3 * P, &m, sizeof(m));
        wrong += m.State != MEM_RESERVE;
        VirtualAlloc(b + 3 * P, P, MEM_COMMIT, PAGE_READWRITE);
        wrong += differs(b + 3 * P, 0);
        VirtualProtect(b, 3 * P, PAGE_READONLY, &old);
        for (int i = 0; i < 3; i++) wrong += differs(b + i * P, 0xee);
    }
    report("read-only, no-access, executable neighbours: problems", wrong);

    /* Protected neighbours in the same 16K keep their protection, with (k & 2)
     * and without a writable page among them. Only without one do they have to
     * fault: hosts with larger pages can't protect them separately. */
    void *veh = AddVectoredExceptionHandler(1, handler);
    wrong = 0;
    for (int k = 0; k < 4; k++)
    {
        volatile unsigned char *p = b = VirtualAlloc(0, 4 * P, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        memset(b, 0x77, 4 * P);
        VirtualProtect(b, 4 * P, (k & 1) ? PAGE_READWRITE | PAGE_GUARD : PAGE_READONLY, &old);
        if (k & 2) VirtualProtect(b + 2 * P, P, PAGE_READWRITE, &old);
        VirtualFree(b + 3 * P, P, MEM_DECOMMIT);
        VirtualQuery(b, &m, sizeof(m));
        wrong += m.Protect != ((k & 1) ? PAGE_READWRITE | PAGE_GUARD : PAGE_READONLY);
        wrong += m.RegionSize != ((k & 2) ? 2 : 3) * P;
        faults = 0;
        p[P] = 1;
        if (!(k & 2)) wrong += faults != 1;
        wrong += p[P] != 1 || p[P + 1] != 0x77;
        VirtualAlloc(b + 3 * P, P, MEM_COMMIT, PAGE_READWRITE);
        wrong += differs(b + 3 * P, 0);
    }
    RemoveVectoredExceptionHandler(veh);
    report("guard and read-only neighbours: problems", wrong);

    static const unsigned char ret42[] = {0xb8, 42, 0, 0, 0, 0xc3};
    b = VirtualAlloc(0, 4 * P, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    memcpy(b, ret42, sizeof(ret42));
    VirtualProtect(b, P, PAGE_EXECUTE_READ, &old);
    FlushInstructionCache(GetCurrentProcess(), b, P);
    HANDLE t = CreateThread(0, 0, run, b, 0, 0);
    while (!calls) Sleep(1);
    stale = 0;
    for (int i = 0; i < 20000; i++)
    {
        VirtualProtect(b + 3 * P, P, PAGE_READWRITE, &old);
        b[3 * P + 100] = 1;
        VirtualProtect(b + P, 3 * P, PAGE_READONLY, &old);
        VirtualFree(b + 3 * P, P, MEM_DECOMMIT);
        VirtualAlloc(b + 3 * P, P, MEM_COMMIT, PAGE_READWRITE);
        stale += b[3 * P + 100];
    }
    stop = 1;
    WaitForSingleObject(t, INFINITE);
    GetExitCodeThread(t, &old);
    report("next to running code: problems", stale + old);

    /* A write next to the released page is still reported. */
    void *addrs[16];
    ULONG_PTR count = 16;
    DWORD gran;
    b = VirtualAlloc(0, 16 * P, MEM_RESERVE | MEM_COMMIT | MEM_WRITE_WATCH, PAGE_READWRITE);
    memset(b, 1, 16 * P);
    ResetWriteWatch(b, 16 * P);
    b[2 * P] = 2;
    VirtualFree(b + 3 * P, P, MEM_DECOMMIT);
    GetWriteWatch(0, b, 3 * P, addrs, &count, &gran);
    for (wrong = 1; count; count--) if (addrs[count - 1] == b + 2 * P) wrong = 0;
    report("write watch: written page not reported", wrong);

    printf("%s\n", bad ? "FAILED" : "ok");
    return bad != 0;
}
