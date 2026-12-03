/*
 * crash.c - TERRORDROME ARCADE: a crash report.  When the game dies on an unhandled exception it
 * writes crash_log.txt next to the exe: what failed and where (exe offset, resolvable with the build's
 * .map file), the registers, the code addresses found on the stack, the game state (arcade_crash_state)
 * and the last lines of the log.  Then it closes.
 */
#include <windows.h>
#include <stdio.h>
#include <time.h>
#include <string.h>

void vArcadeCrashState(FILE *f);
extern char gszCrashDir[];

/* the log's last lines (vPlatLog feeds them) */
#define CRUMBS 48
static char gaszCrumb[CRUMBS][160];
static int giCrumb;

void vCrashCrumb(const char *sz)
{
    snprintf(gaszCrumb[giCrumb % CRUMBS], sizeof(gaszCrumb[0]), "%s", sz);
    giCrumb++;
}

static void vModuleOf(DWORD dwAddr, char *szName, int iLen, DWORD *pdwBase)
{
    HMODULE h = NULL;
    char sz[MAX_PATH] = "?";
    *pdwBase = 0;
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            (LPCSTR)(UINT_PTR)dwAddr, &h) && h) {
        GetModuleFileNameA(h, sz, sizeof(sz));
        *pdwBase = (DWORD)(UINT_PTR)h;
    }
    {
        const char *p = strrchr(sz, '\\');
        snprintf(szName, iLen, "%s", p ? p + 1 : sz);
    }
}

static LONG WINAPI lCrashFilter(EXCEPTION_POINTERS *pEx)
{
    static int bIn;
    char szFile[MAX_PATH + 32], szMod[MAX_PATH];
    FILE *f;
    DWORD dwBase, dwExeBase = (DWORD)(UINT_PTR)GetModuleHandleA(NULL);
    CONTEXT *c = pEx->ContextRecord;
    time_t t = time(NULL);
    int i, n;
    if (bIn++)
        return EXCEPTION_EXECUTE_HANDLER;
    snprintf(szFile, sizeof(szFile), "%s\\crash_log.txt", gszCrashDir[0] ? gszCrashDir : ".");
    f = fopen(szFile, "a");
    if (!f)
        return EXCEPTION_EXECUTE_HANDLER;
    fprintf(f, "==================================================================\n");
    fprintf(f, "CRASH %s", ctime(&t));
    fprintf(f, "build %s %s\n", __DATE__, __TIME__);
    vModuleOf((DWORD)(UINT_PTR)pEx->ExceptionRecord->ExceptionAddress, szMod, sizeof(szMod), &dwBase);
    fprintf(f, "exception %08lX at %08lX (%s +%lX)", pEx->ExceptionRecord->ExceptionCode,
        (DWORD)(UINT_PTR)pEx->ExceptionRecord->ExceptionAddress, szMod,
        (DWORD)(UINT_PTR)pEx->ExceptionRecord->ExceptionAddress - dwBase);
    if (pEx->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && pEx->ExceptionRecord->NumberParameters >= 2)
        fprintf(f, ", %s %08lX", pEx->ExceptionRecord->ExceptionInformation[0] ? "writing" : "reading",
            (DWORD)pEx->ExceptionRecord->ExceptionInformation[1]);
    fprintf(f, "\n");
#ifdef _X86_
    fprintf(f, "eax %08lX ebx %08lX ecx %08lX edx %08lX esi %08lX edi %08lX ebp %08lX esp %08lX\n",
        c->Eax, c->Ebx, c->Ecx, c->Edx, c->Esi, c->Edi, c->Ebp, c->Esp);
    /* code addresses of the exe on the stack (the call chain, roughly) */
    fprintf(f, "stack (exe offsets):");
    for (i = 0, n = 0; i < 1024 && n < 40; i++) {
        DWORD v;
        DWORD *p = (DWORD *)(UINT_PTR)(c->Esp + i * 4);
        if (IsBadReadPtr(p, 4))
            break;
        v = *p;
        if (v > dwExeBase + 0x1000 && v < dwExeBase + 0x200000) {
            fprintf(f, " %lX", v - dwExeBase);
            n++;
        }
    }
    fprintf(f, "\n");
#else
    (void)c;
#endif
    fprintf(f, "--- game state\n");
    vArcadeCrashState(f);
    fprintf(f, "--- last log lines\n");
    for (i = giCrumb > CRUMBS ? giCrumb - CRUMBS : 0; i < giCrumb; i++)
        fprintf(f, "  %s\n", gaszCrumb[i % CRUMBS]);
    fclose(f);
    return EXCEPTION_EXECUTE_HANDLER;
}

void vCrashInstall(void)
{
    SetUnhandledExceptionFilter(lCrashFilter);
}
