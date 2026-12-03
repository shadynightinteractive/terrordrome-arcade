/*
 * TERRORDROME ARCADE - Install.exe
 *
 * The download holds this program, a readme and an empty folder "original".  Nothing of Terrordrome is
 * shipped: the player puts their own copy of the original installer, Terrordrome_2_10_3.exe
 * (TerrordromeTheGame 2.10.3, Huracan Studio), into "original", and Install.exe builds the game folder:
 *
 *   Terrordrome_Arcade.exe, SDL3.dll      our program (carried inside Install.exe, see below)
 *   game\                                 everything the game opens (it makes this its directory):
 *     Terrordrome_Final.KGT, text.bmp, 1.bmp, 2.bmp, 3.bmp, terrordrome.ico      from the original
 *     fighters\*.player  stages\*.stage  screens\*.demo                          from the original
 *     arcade_art\, shaders\, presets\, licences\, gamecontrollerdb.txt            ours
 *     (and what the game writes: game.ini, hiscore.ini, logs ...)
 *
 * Our own files are the resource PAYLOAD (tools/make_payload.py: "TDAP", count, then per file a 16-bit
 * path length, the path relative to the folder of Install.exe, a 32-bit size, the bytes).
 *
 * The original is read without running it:
 *   - it is an Advanced Installer package: a table at its end lists the files appended to the program
 *     (the .msi, disk1.cab, ...); the first 0x200 bytes of each are stored inverted;
 *   - disk1.cab is an ordinary Microsoft cabinet: Windows' own cabinet.dll (FDI) unpacks it, reading
 *     through our callbacks straight from the installer;
 *   - every file written is checked against the SHA-256 in install_files.h; a file that is already
 *     there and right is left alone (one found next to Install.exe, the old layout, is moved to its
 *     place), so running Install.exe again repairs the game folder;
 *   - the original game program is unpacked to a temporary file only to copy four pictures out of it:
 *     text.bmp (numbers, shadows) and the start-up pictures 1.bmp, 2.bmp, 3.bmp;
 *   - last, the game is started once with TD_MAKEICON set: it draws terrordrome.ico from its title logo
 *     and quits, and that icon replaces the plain one in Terrordrome_Arcade.exe.
 *
 * Usage: Install.exe [path of Terrordrome_2_10_3.exe] [-quiet]
 *   The work starts at once.  The original is looked for in "original", then next to Install.exe;
 *   otherwise the window says where to put it.
 *   -quiet: no window, the result is the exit code (0 = the game folder is complete) and install_log.txt.
 */
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shlobj.h>
#include <shellapi.h>
#include <bcrypt.h>
#include <fdi.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include "install_files.h"

#define NFILES ((int)(sizeof(gaFiles) / sizeof(gaFiles[0])))
#define WM_APP_STATUS (WM_APP + 1)
#define WM_APP_DONE   (WM_APP + 2)
#define WM_APP_STEP   (WM_APP + 3)

enum { ST_FIND, ST_OURS, ST_CHECK, ST_ORIGINAL, ST_ICON, ST_COUNT };
static const char *const gaszStep[ST_COUNT] = {
    "Find your Terrordrome installer",
    "Unpack Terrordrome Arcade",
    "Check the game folder",
    "Copy the game's files from your Terrordrome installer",
    "Make the icon from the game's logo",
};
/* share of the progress bar per step (per mille) */
static const int gaiStepShare[ST_COUNT] = { 10, 60, 130, 770, 30 };

static char gszDir[MAX_PATH];           /* the folder of Install.exe, with a backslash */
static char gszSource[MAX_PATH];        /* the original installer */
static HWND ghWnd, ghTitle, ghText, ghBar, ghButton, ghButton2, ghDetail, ghList;
static HFONT ghFont, ghFontBig, ghFontBold;
static int gbQuiet, gbBusy, gbOk, giResult = -1;
static FILE *gpLog;
static char gszStatus[400], gszDetail[400];
static volatile LONG giPermille;
static int giDpi = 96;                 /* the screen's dots per inch: the window is laid out for 96 and scaled */
#define PX(v) MulDiv((v), giDpi, 96)
static int giStep = -1, gaiStepState[ST_COUNT];     /* 0 waiting, 1 working, 2 done, 3 failed, 4 not needed */

static void vLog(const char *szFmt, ...)
{
    va_list ap;
    if (!gpLog)
        return;
    va_start(ap, szFmt);
    vfprintf(gpLog, szFmt, ap);
    va_end(ap);
    fputc('\n', gpLog);
    fflush(gpLog);
}

static void vStatus(const char *szStatus, const char *szDetail)
{
    if (szStatus) { strncpy(gszStatus, szStatus, sizeof(gszStatus) - 1); vLog("%s", szStatus); }
    strncpy(gszDetail, szDetail ? szDetail : "", sizeof(gszDetail) - 1);
    if (ghWnd)
        PostMessageA(ghWnd, WM_APP_STATUS, 0, 0);
}

/* progress inside the current step, 0..1000 */
static void vProgress(int iPartPermille)
{
    int i, iBase = 0;
    for (i = 0; i < giStep && i < ST_COUNT; i++)
        iBase += gaiStepShare[i];
    if (giStep >= 0 && giStep < ST_COUNT)
        iBase += gaiStepShare[giStep] * (iPartPermille < 0 ? 0 : (iPartPermille > 1000 ? 1000 : iPartPermille)) / 1000;
    InterlockedExchange(&giPermille, iBase);
}

static void vStep(int iStep, int iState)
{
    if (iStep >= 0 && iStep < ST_COUNT) {
        gaiStepState[iStep] = iState;
        if (iState == 1) {
            giStep = iStep;
            vProgress(0);
            vStatus(gaszStep[iStep], "");
        } else if (iState == 2 || iState == 4) {
            giStep = iStep;
            vProgress(1000);
        }
    }
    if (ghWnd)
        PostMessageA(ghWnd, WM_APP_STEP, 0, 0);
}

static void vMakeDirsFor(const char *szFile)       /* every folder on the way to szFile */
{
    char sz[MAX_PATH];
    char *p;
    strncpy(sz, szFile, sizeof(sz) - 1);
    sz[sizeof(sz) - 1] = 0;
    for (p = sz + strlen(gszDir); *p; p++)
        if (*p == '\\') {
            *p = 0;
            CreateDirectoryA(sz, NULL);
            *p = '\\';
        }
}

/* where a file of the original goes: fighters, stages and screens have folders of their own */
static void vTargetPath(char *szOut, const char *szName)
{
    const char *pExt = strrchr(szName, '.');
    const char *szSub = "";
    if (pExt && !lstrcmpiA(pExt, ".player")) szSub = "fighters\\";
    else if (pExt && !lstrcmpiA(pExt, ".stage")) szSub = "stages\\";
    else if (pExt && !lstrcmpiA(pExt, ".demo")) szSub = "screens\\";
    sprintf(szOut, "%sgame\\%s%s", gszDir, szSub, szName);
}

/* ---- SHA-256 (bcrypt.dll) ---- */
typedef struct { BCRYPT_ALG_HANDLE hAlg; BCRYPT_HASH_HANDLE hHash; } Sha;

static int bShaStart(Sha *s)
{
    s->hAlg = NULL; s->hHash = NULL;
    if (BCryptOpenAlgorithmProvider(&s->hAlg, BCRYPT_SHA256_ALGORITHM, NULL, 0) < 0)
        return 0;
    return BCryptCreateHash(s->hAlg, &s->hHash, NULL, 0, NULL, 0, 0) >= 0;
}

static void vShaAdd(Sha *s, const void *p, DWORD n)
{
    if (s->hHash)
        BCryptHashData(s->hHash, (PUCHAR)p, n, 0);
}

static void vShaEnd(Sha *s, char *szHex)        /* 65 chars */
{
    BYTE a[32];
    int i;
    szHex[0] = 0;
    if (s->hHash && BCryptFinishHash(s->hHash, a, 32, 0) >= 0)
        for (i = 0; i < 32; i++)
            sprintf(szHex + i * 2, "%02x", a[i]);
    if (s->hHash) BCryptDestroyHash(s->hHash);
    if (s->hAlg) BCryptCloseAlgorithmProvider(s->hAlg, 0);
    s->hHash = NULL; s->hAlg = NULL;
}

static int bFileIsRight(const char *szPath, unsigned uSize, const char *szSha)
{
    static BYTE aBuf[1 << 20];
    HANDLE h = CreateFileA(szPath, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    Sha s;
    char szHex[65];
    DWORD n;
    if (h == INVALID_HANDLE_VALUE)
        return 0;
    if (GetFileSize(h, NULL) != uSize || !bShaStart(&s)) {
        CloseHandle(h);
        return 0;
    }
    while (ReadFile(h, aBuf, sizeof(aBuf), &n, NULL) && n)
        vShaAdd(&s, aBuf, n);
    CloseHandle(h);
    vShaEnd(&s, szHex);
    return strcmp(szHex, szSha) == 0;
}

/* ---- our own files: the resource PAYLOAD ---- */
static int iUnpackOurs(void)        /* files that could not be written */
{
    HRSRC hRes = FindResourceA(NULL, "PAYLOAD", RT_RCDATA);
    const BYTE *p = hRes ? (const BYTE *)LockResource(LoadResource(NULL, hRes)) : NULL, *pEnd;
    DWORD dwSize = hRes ? SizeofResource(NULL, hRes) : 0, dwCount, i, n;
    int iBad = 0;
    if (!p || dwSize < 8 || memcmp(p, "TDAP", 4) != 0) {
        vLog("Install.exe carries no files of its own (a test build): nothing unpacked");
        return 0;
    }
    pEnd = p + dwSize;
    dwCount = *(const DWORD *)(p + 4);
    p += 8;
    for (i = 0; i < dwCount && p + 2 <= pEnd; i++) {
        char szRel[MAX_PATH], szPath[MAX_PATH * 2];
        WORD wLen = *(const WORD *)p;
        DWORD dwLen;
        HANDLE h;
        if (wLen >= MAX_PATH || p + 2 + wLen + 4 > pEnd)
            break;
        memcpy(szRel, p + 2, wLen);
        szRel[wLen] = 0;
        dwLen = *(const DWORD *)(p + 2 + wLen);
        p += 2 + wLen + 4;
        if (p + dwLen > pEnd)
            break;
        sprintf(szPath, "%s%s", gszDir, szRel);
        vMakeDirsFor(szPath);
        if ((i & 7) == 0) {
            vStatus(NULL, szRel);
            vProgress((int)((unsigned long long)i * 1000 / dwCount));
        }
        h = CreateFileA(szPath, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (h == INVALID_HANDLE_VALUE || !WriteFile(h, p, dwLen, &n, NULL) || n != dwLen) {
            vLog("cannot write %s (error %lu)", szRel, GetLastError());
            iBad++;
        }
        if (h != INVALID_HANDLE_VALUE)
            CloseHandle(h);
        p += dwLen;
    }
    vLog("%lu of our own files unpacked, %d failed", i, iBad);
    return iBad + (int)(dwCount - i);
}

/* ---- the Advanced Installer package: where is disk1.cab? ---- */
static DWORD gdwCabOfs, gdwCabSize;

static int bFindCab(const char *szFile, char *szWhy)
{
    HANDLE h = CreateFileA(szFile, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    BYTE aTail[70], *pTab = NULL;
    DWORD dwSize, dwHigh = 0, n, dwTab, dwCount, i, o;
    int bFound = 0;
    if (h == INVALID_HANDLE_VALUE) { strcpy(szWhy, "the file cannot be opened"); return 0; }
    dwSize = GetFileSize(h, &dwHigh);
    if (dwHigh || dwSize < 1000000) { strcpy(szWhy, "this is not the Terrordrome installer (wrong size)"); goto done; }
    SetFilePointer(h, dwSize - 70, NULL, FILE_BEGIN);
    if (!ReadFile(h, aTail, 70, &n, NULL) || n != 70 || memcmp(aTail + 60, "ADVINSTSFX", 10) != 0) {
        strcpy(szWhy, "this is not the Terrordrome installer (no Advanced Installer package in it)");
        goto done;
    }
    /* from the end: "ADVINSTSFX", a dword, a 32-character id, the offsets of the first file and of the
       file table, ..., the number of files */
    dwTab = *(DWORD *)(aTail + 70 - 54);
    dwCount = *(DWORD *)(aTail + 70 - 66);
    if (dwTab >= dwSize - 70 || dwSize - dwTab > 65536 || dwCount == 0 || dwCount > 64) {
        strcpy(szWhy, "the installer's file table is not as expected");
        goto done;
    }
    n = dwSize - 70 - dwTab;
    pTab = (BYTE *)malloc(n + 16);
    SetFilePointer(h, dwTab, NULL, FILE_BEGIN);
    if (!pTab || !ReadFile(h, pTab, n, &i, NULL) || i != n) { strcpy(szWhy, "the installer cannot be read"); goto done; }
    /* entries: three dwords, size, offset, name length (characters), the name in UTF-16 */
    for (i = 0, o = 0; i < dwCount && o + 24 <= n; i++) {
        DWORD dwFSize = *(DWORD *)(pTab + o + 12), dwFOfs = *(DWORD *)(pTab + o + 16), dwLen = *(DWORD *)(pTab + o + 20);
        const WCHAR *pw = (const WCHAR *)(pTab + o + 24);
        if (dwLen > 260 || o + 24 + dwLen * 2 > n)
            break;
        if (dwLen >= 4 && pw[dwLen - 4] == '.' && (pw[dwLen - 3] | 32) == 'c' && (pw[dwLen - 2] | 32) == 'a' && (pw[dwLen - 1] | 32) == 'b'
            && dwFOfs < dwSize && dwFSize <= dwSize - dwFOfs) {
            gdwCabOfs = dwFOfs;
            gdwCabSize = dwFSize;
            bFound = 1;
        }
        o += 24 + dwLen * 2;
    }
    if (!bFound)
        strcpy(szWhy, "no cabinet found in the installer");
done:
    free(pTab);
    CloseHandle(h);
    return bFound;
}

/* ---- FDI callbacks: the cabinet is a window into the installer; the files written are hashed ---- */
typedef struct {
    int bCab;               /* 1: the cabinet inside the installer; 0: a file being written */
    HANDLE h;
    DWORD dwPos;            /* cabinet: position in it */
    BYTE *pBuf;             /* cabinet: the stretch read ahead; output: what is not written yet */
    DWORD dwBufPos, dwBufLen;
    Sha sha;
    int iFile;              /* output: index in gaFiles */
    char szPart[MAX_PATH];
} Stream;

static unsigned long long guCabRead;    /* (progress) */
static int gaiState[NFILES];            /* 0 to do, 1 right already, 2 written and right, 3 failed */
static char gszTmpExe[MAX_PATH];

static FNALLOC(fnAlloc) { return malloc(cb); }
static FNFREE(fnFree) { free(pv); }

static FNOPEN(fnOpen)
{
    Stream *s = (Stream *)calloc(1, sizeof(Stream));
    (void)pszFile; (void)oflag; (void)pmode;
    if (!s)
        return -1;
    s->bCab = 1;
    s->h = CreateFileA(gszSource, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if (s->h == INVALID_HANDLE_VALUE) {
        free(s);
        return -1;
    }
    return (INT_PTR)s;
}

#define BUFSIZE (8u << 20)      /* big reads and writes: the installer and the game folder are often on the same (slow) disk */

static FNREAD(fnRead)
{
    Stream *s = (Stream *)hf;
    UINT uDone = 0;
    DWORD i;
    if (!s->bCab)
        return (UINT)-1;
    while (uDone < cb && s->dwPos < gdwCabSize) {
        DWORD n;
        if (!s->pBuf || s->dwPos < s->dwBufPos || s->dwPos >= s->dwBufPos + s->dwBufLen) {
            DWORD dwWant = gdwCabSize - s->dwPos < BUFSIZE ? gdwCabSize - s->dwPos : BUFSIZE;
            if (!s->pBuf && !(s->pBuf = (BYTE *)malloc(BUFSIZE)))
                return (UINT)-1;
            SetFilePointer(s->h, gdwCabOfs + s->dwPos, NULL, FILE_BEGIN);
            if (!ReadFile(s->h, s->pBuf, dwWant, &n, NULL) || n == 0)
                return (UINT)-1;
            for (i = 0; i < n && s->dwPos + i < 0x200; i++)     /* (the package stores the first 0x200 bytes inverted) */
                s->pBuf[i] ^= 0xff;
            s->dwBufPos = s->dwPos;
            s->dwBufLen = n;
            guCabRead += n;
            vProgress((int)(guCabRead * 1000 / (gdwCabSize ? gdwCabSize : 1)));
        }
        n = s->dwBufPos + s->dwBufLen - s->dwPos;
        if (n > cb - uDone)
            n = cb - uDone;
        memcpy((BYTE *)pv + uDone, s->pBuf + (s->dwPos - s->dwBufPos), n);
        s->dwPos += n;
        uDone += n;
    }
    return uDone;
}

static int bFlush(Stream *s)
{
    DWORD n = 0;
    if (s->dwBufLen && (!WriteFile(s->h, s->pBuf, s->dwBufLen, &n, NULL) || n != s->dwBufLen))
        return 0;
    s->dwBufLen = 0;
    return 1;
}

static FNWRITE(fnWrite)
{
    Stream *s = (Stream *)hf;
    UINT uDone = 0;
    if (s->bCab)
        return (UINT)-1;
    if (!s->pBuf && !(s->pBuf = (BYTE *)malloc(BUFSIZE)))
        return (UINT)-1;
    vShaAdd(&s->sha, pv, cb);
    while (uDone < cb) {
        DWORD n = BUFSIZE - s->dwBufLen;
        if (n > cb - uDone)
            n = cb - uDone;
        memcpy(s->pBuf + s->dwBufLen, (BYTE *)pv + uDone, n);
        s->dwBufLen += n;
        uDone += n;
        if (s->dwBufLen == BUFSIZE && !bFlush(s))
            return (UINT)-1;
    }
    return cb;
}

static FNSEEK(fnSeek)
{
    Stream *s = (Stream *)hf;
    if (!s->bCab)
        return bFlush(s) ? (long)SetFilePointer(s->h, dist, NULL, seektype == SEEK_SET ? FILE_BEGIN : (seektype == SEEK_CUR ? FILE_CURRENT : FILE_END)) : -1;
    if (seektype == SEEK_SET) s->dwPos = (DWORD)dist;
    else if (seektype == SEEK_CUR) s->dwPos += dist;
    else s->dwPos = gdwCabSize + dist;
    return (long)s->dwPos;
}

static FNCLOSE(fnClose)
{
    Stream *s = (Stream *)hf;
    CloseHandle(s->h);
    free(s->pBuf);
    free(s);
    return 0;
}

static FNFDINOTIFY(fnNotify)
{
    int i;
    switch (fdint) {
    case fdintCOPY_FILE:
        for (i = 0; i < NFILES; i++)
            if (lstrcmpiA(gaFiles[i].szKey, pfdin->psz1) == 0)
                break;
        if (i == NFILES || gaiState[i] == 1)
            return 0;                       /* not ours, or there already: skipped */
        {
            Stream *s = (Stream *)calloc(1, sizeof(Stream));
            char szMsg[300], szFinal[MAX_PATH];
            if (!s)
                return -1;
            s->iFile = i;
            if (gaFiles[i].iKind == 2)
                strcpy(s->szPart, gszTmpExe);
            else {
                vTargetPath(szFinal, gaFiles[i].szName);
                vMakeDirsFor(szFinal);
                sprintf(s->szPart, "%s.part", szFinal);
            }
            s->h = CreateFileA(s->szPart, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
            if (s->h == INVALID_HANDLE_VALUE || !bShaStart(&s->sha)) {
                vLog("cannot write %s (error %lu)", s->szPart, GetLastError());
                if (s->h != INVALID_HANDLE_VALUE) CloseHandle(s->h);
                free(s);
                gaiState[i] = 3;
                return -1;
            }
            if (gaFiles[i].iKind == 2)
                strcpy(szMsg, "the pictures kept in the original game program");
            else
                sprintf(szMsg, "%s  (%u MB)", gaFiles[i].szName, gaFiles[i].uSize >> 20);
            vStatus(NULL, szMsg);
            return (INT_PTR)s;
        }
    case fdintCLOSE_FILE_INFO:
        {
            Stream *s = (Stream *)pfdin->hf;
            char szHex[65], szFinal[MAX_PATH];
            i = s->iFile;
            vShaEnd(&s->sha, szHex);
            if (!bFlush(s))
                szHex[0] = 0;               /* (disk full: counts as wrong) */
            CloseHandle(s->h);
            free(s->pBuf);
            if (strcmp(szHex, gaFiles[i].szSha) != 0) {
                vLog("%s: wrong contents (%s)", gaFiles[i].szName, szHex);
                DeleteFileA(s->szPart);
                gaiState[i] = 3;
            } else if (gaFiles[i].iKind == 2) {
                gaiState[i] = 2;
            } else {
                vTargetPath(szFinal, gaFiles[i].szName);
                if (MoveFileExA(s->szPart, szFinal, MOVEFILE_REPLACE_EXISTING)) {
                    gaiState[i] = 2;
                    vLog("%s: written", gaFiles[i].szName);
                } else {
                    vLog("%s: cannot replace the file (error %lu)", gaFiles[i].szName, GetLastError());
                    DeleteFileA(s->szPart);
                    gaiState[i] = 3;
                }
            }
            free(s);
            return TRUE;
        }
    default:
        return 0;
    }
}

/* ---- the pictures kept in the original game program ---- */
static const char *const gaszPic[4] = { "text.bmp", "1.bmp", "2.bmp", "3.bmp" };

static int bSaveBitmapResource(HMODULE hMod, const char *szRes, const char *szFile)
{
    HRSRC hRes = FindResourceA(hMod, szRes, RT_BITMAP);
    const BITMAPINFOHEADER *pbi;
    BITMAPFILEHEADER fh;
    DWORD dwSize, n, dwColors;
    HANDLE h;
    char szPath[MAX_PATH];
    if (!hRes || !(pbi = (const BITMAPINFOHEADER *)LockResource(LoadResource(hMod, hRes))))
        return 0;
    dwSize = SizeofResource(hMod, hRes);
    dwColors = pbi->biClrUsed ? pbi->biClrUsed : (pbi->biBitCount <= 8 ? 1u << pbi->biBitCount : 0);
    memset(&fh, 0, sizeof(fh));
    fh.bfType = 0x4d42;
    fh.bfSize = sizeof(fh) + dwSize;
    fh.bfOffBits = sizeof(fh) + pbi->biSize + dwColors * 4;
    sprintf(szPath, "%sgame\\%s", gszDir, szFile);
    vMakeDirsFor(szPath);
    h = CreateFileA(szPath, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE)
        return 0;
    WriteFile(h, &fh, sizeof(fh), &n, NULL);
    WriteFile(h, pbi, dwSize, &n, NULL);
    CloseHandle(h);
    vLog("%s: written (from the original game program)", szFile);
    return n == dwSize;
}

static int bPicturesThere(void)
{
    char szPath[MAX_PATH], szOld[MAX_PATH];
    int i, bAll = 1;
    for (i = 0; i < 4; i++) {
        sprintf(szPath, "%sgame\\%s", gszDir, gaszPic[i]);
        if (GetFileAttributesA(szPath) == INVALID_FILE_ATTRIBUTES) {
            sprintf(szOld, "%s%s", gszDir, gaszPic[i]);         /* (the old layout: next to Install.exe) */
            vMakeDirsFor(szPath);
            if (GetFileAttributesA(szOld) == INVALID_FILE_ATTRIBUTES || !MoveFileA(szOld, szPath))
                bAll = 0;
        }
    }
    return bAll;
}

/* ---- the icon: made by the game from its own title logo, then put into Terrordrome_Arcade.exe ---- */
static WORD gwIconLang;
static BOOL CALLBACK bEnumLang(HMODULE hMod, LPCSTR szType, LPCSTR szName, WORD wLang, LONG_PTR lParam)
{
    (void)hMod; (void)szType; (void)szName; (void)lParam;
    gwIconLang = wLang;
    return FALSE;
}

static int bStampIcon(void)
{
    char szExe[MAX_PATH], szIco[MAX_PATH], szCmd[MAX_PATH + 8];
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    HANDLE h, hUpd;
    HMODULE hMod;
    HRSRC hRes;
    BYTE *pIco = NULL, aGroup[6 + 14 * 4];
    const BYTE *pOld;
    DWORD dwSize, n, i;
    WORD awId[4];
    int bOk = 0;

    sprintf(szExe, "%sTerrordrome_Arcade.exe", gszDir);
    sprintf(szIco, "%sgame\\terrordrome.ico", gszDir);
    if (GetFileAttributesA(szExe) == INVALID_FILE_ATTRIBUTES)
        return 0;
    /* the game makes terrordrome.ico and quits (TD_MAKEICON) */
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    sprintf(szCmd, "\"%s\"", szExe);
    SetEnvironmentVariableA("TD_MAKEICON", "1");
    if (CreateProcessA(szExe, szCmd, NULL, NULL, FALSE, 0, NULL, gszDir, &si, &pi)) {
        DWORD dwStart = GetTickCount();
        while (WaitForSingleObject(pi.hProcess, 200) == WAIT_TIMEOUT) {
            DWORD dwGone = GetTickCount() - dwStart;
            vProgress((int)(dwGone / 30 > 900 ? 900 : dwGone / 30));
            if (dwGone > 90000) {
                TerminateProcess(pi.hProcess, 1);
                break;
            }
        }
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    } else
        vLog("icon: the game could not be started (error %lu)", GetLastError());
    SetEnvironmentVariableA("TD_MAKEICON", NULL);
    /* the .ico: ICONDIR (6 bytes), four 16-byte entries (size at +8, offset at +12), the pictures */
    h = CreateFileA(szIco, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) { vLog("icon: terrordrome.ico was not made"); return 0; }
    dwSize = GetFileSize(h, NULL);
    pIco = (BYTE *)malloc(dwSize + 1);
    if (!pIco || !ReadFile(h, pIco, dwSize, &n, NULL) || n != dwSize || dwSize < 70 || *(WORD *)(pIco + 4) != 4) {
        CloseHandle(h);
        free(pIco);
        vLog("icon: terrordrome.ico is not as expected");
        return 0;
    }
    CloseHandle(h);
    /* the exe's icon group: which picture ids, which language */
    hMod = LoadLibraryExA(szExe, NULL, LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    if (!hMod) { free(pIco); return 0; }
    hRes = FindResourceA(hMod, MAKEINTRESOURCEA(1), RT_GROUP_ICON);
    pOld = hRes ? (const BYTE *)LockResource(LoadResource(hMod, hRes)) : NULL;
    if (!pOld || *(const WORD *)(pOld + 4) != 4) {
        FreeLibrary(hMod);
        free(pIco);
        vLog("icon: the game program's icon is not as expected");
        return 0;
    }
    for (i = 0; i < 4; i++)
        awId[i] = *(const WORD *)(pOld + 6 + i * 14 + 12);
    gwIconLang = MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US);
    EnumResourceLanguagesA(hMod, RT_GROUP_ICON, MAKEINTRESOURCEA(1), bEnumLang, 0);
    FreeLibrary(hMod);
    /* the new group: as the file's directory, with the picture id in place of the file offset */
    memcpy(aGroup, pIco, 6);
    for (i = 0; i < 4; i++) {
        memcpy(aGroup + 6 + i * 14, pIco + 6 + i * 16, 12);
        memcpy(aGroup + 6 + i * 14 + 12, &awId[i], 2);
    }
    hUpd = BeginUpdateResourceA(szExe, FALSE);
    if (hUpd) {
        bOk = 1;
        for (i = 0; i < 4 && bOk; i++) {
            DWORD dwLen = *(DWORD *)(pIco + 6 + i * 16 + 8), dwOfs = *(DWORD *)(pIco + 6 + i * 16 + 12);
            bOk = dwOfs + dwLen <= dwSize && UpdateResourceA(hUpd, RT_ICON, MAKEINTRESOURCEA(awId[i]), gwIconLang, pIco + dwOfs, dwLen);
        }
        bOk = bOk && UpdateResourceA(hUpd, RT_GROUP_ICON, MAKEINTRESOURCEA(1), gwIconLang, aGroup, sizeof(aGroup));
        if (!EndUpdateResourceA(hUpd, !bOk))
            bOk = 0;
    }
    free(pIco);
    vLog(bOk ? "icon: put into Terrordrome_Arcade.exe" : "icon: Terrordrome_Arcade.exe could not be changed (error %lu); the game window still uses terrordrome.ico", GetLastError());
    if (bOk)
        SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, NULL, NULL);       /* (Explorer: draw the icons again) */
    return bOk;
}

/* ---- the work ---- */
static int iRun(void)       /* 0 = the game folder is complete */
{
    char szWhy[200] = "", szPath[MAX_PATH], szOld[MAX_PATH], szMsg[400];
    ERF erf;
    HFDI hFdi;
    int i, iToDo = 0, iBad = 0, iExe = -1, bPics, iOurs;

    vStep(ST_FIND, 1);
    if (!gszSource[0] || !bFindCab(gszSource, szWhy)) {
        vStep(ST_FIND, 3);
        vStatus(gszSource[0] ? szWhy : "Your Terrordrome installer was not found.",
                "Put Terrordrome_2_10_3.exe (version 2.10.3) into the folder \"original\", then press Try again.");
        return 2;
    }
    vLog("source: %s (cabinet at 0x%lx, %lu bytes)", gszSource, gdwCabOfs, gdwCabSize);
    vStep(ST_FIND, 2);

    /* our own program and its files */
    vStep(ST_OURS, 1);
    iOurs = iUnpackOurs();
    vStep(ST_OURS, iOurs ? 3 : 2);
    if (iOurs) {
        sprintf(szMsg, "%d of Terrordrome Arcade's own files could not be written.", iOurs);
        vStatus(szMsg, "Is the game running, or the folder write-protected? See install_log.txt.");
        return 4;
    }

    /* what is there already?  (a right file of the old layout, next to Install.exe, is moved to its place) */
    vStep(ST_CHECK, 1);
    bPics = bPicturesThere();
    for (i = 0; i < NFILES; i++) {
        if (gaFiles[i].iKind == 2) {
            iExe = i;
            gaiState[i] = bPics ? 1 : 0;        /* (only wanted for its pictures) */
            continue;
        }
        vStatus(NULL, gaFiles[i].szName);
        vProgress(i * 1000 / NFILES);
        vTargetPath(szPath, gaFiles[i].szName);
        sprintf(szOld, "%s%s", gszDir, gaFiles[i].szName);
        gaiState[i] = 0;
        if (bFileIsRight(szPath, gaFiles[i].uSize, gaFiles[i].szSha))
            gaiState[i] = 1;
        else if (bFileIsRight(szOld, gaFiles[i].uSize, gaFiles[i].szSha)) {
            vMakeDirsFor(szPath);
            if (MoveFileExA(szOld, szPath, MOVEFILE_REPLACE_EXISTING)) {
                gaiState[i] = 1;
                vLog("%s: moved to its folder", gaFiles[i].szName);
            }
        }
        if (!gaiState[i])
            iToDo++;
    }
    vLog("%d of %d game files to write%s", iToDo, NFILES - 1, bPics ? "" : ", and the pictures");
    vStep(ST_CHECK, 2);

    if (iToDo || !bPics) {
        vStep(ST_ORIGINAL, 1);
        sprintf(gszTmpExe, "%sinstall_tmp.bin", gszDir);
        guCabRead = 0;
        hFdi = FDICreate(fnAlloc, fnFree, fnOpen, fnRead, fnWrite, fnClose, fnSeek, cpuUNKNOWN, &erf);
        if (!hFdi) {
            vStep(ST_ORIGINAL, 3);
            vStatus("Windows' cabinet reader (cabinet.dll) is not available.", "");
            return 3;
        }
        if (!FDICopy(hFdi, (char *)"disk1.cab", (char *)"", 0, fnNotify, NULL, NULL))
            vLog("FDICopy stopped: error %d (%d)", erf.erfOper, erf.erfType);
        FDIDestroy(hFdi);
        /* the pictures from the original game program, then away with it */
        if (iExe >= 0 && gaiState[iExe] == 2) {
            HMODULE hMod = LoadLibraryExA(gszTmpExe, NULL, LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE);
            if (hMod) {
                bSaveBitmapResource(hMod, "RC_BMP_TEXT", "text.bmp");
                bSaveBitmapResource(hMod, "RC_BMP_01", "1.bmp");
                bSaveBitmapResource(hMod, "RC_BMP_02", "2.bmp");
                bSaveBitmapResource(hMod, "RC_BMP_03", "3.bmp");
                FreeLibrary(hMod);
            } else
                vLog("the original game program's pictures cannot be read (error %lu)", GetLastError());
        }
        DeleteFileA(gszTmpExe);
    } else
        vStep(ST_ORIGINAL, 4);
    for (i = 0; i < NFILES; i++)
        if (gaFiles[i].iKind == 1 && gaiState[i] != 1 && gaiState[i] != 2) {
            vLog("MISSING: %s", gaFiles[i].szName);
            iBad++;
        }
    if (!bPicturesThere()) {
        vLog("MISSING: text.bmp / 1.bmp / 2.bmp / 3.bmp");
        iBad++;
    }
    if (iBad) {
        vStep(ST_ORIGINAL, 3);
        sprintf(szMsg, "Not complete: %d file(s) could not be written.", iBad);
        vStatus(szMsg, "Is the disk full, or the game running? See install_log.txt, then press Try again.");
        return 1;
    }
    if (iToDo || !bPics)
        vStep(ST_ORIGINAL, 2);

    vStep(ST_ICON, 1);
    vStep(ST_ICON, bStampIcon() ? 2 : 4);       /* (the game runs without it too) */
    InterlockedExchange(&giPermille, 1000);
    vStatus("Done. Terrordrome Arcade is ready.",
            "Your Terrordrome installer is no longer needed by the game; keep it or delete it as you like.");
    return 0;
}

static DWORD WINAPI dwWorker(LPVOID p)
{
    int r = iRun();
    (void)p;
    gbOk = r == 0;
    giResult = r;
    if (ghWnd)
        PostMessageA(ghWnd, WM_APP_DONE, r, 0);
    return (DWORD)r;
}

/* ---- finding the original installer ---- */
static int bLooksRight(const char *szFile)
{
    char szWhy[200];
    return GetFileAttributesA(szFile) != INVALID_FILE_ATTRIBUTES && bFindCab(szFile, szWhy);
}

static int bSearchDir(const char *szSub)
{
    WIN32_FIND_DATAA fd;
    char szPat[MAX_PATH];
    HANDLE h;
    sprintf(szPat, "%s%s*.exe", gszDir, szSub);
    h = FindFirstFileA(szPat, &fd);
    if (h == INVALID_HANDLE_VALUE)
        return 0;
    do {
        if (fd.nFileSizeLow > 500000000u && !fd.nFileSizeHigh) {    /* (the installer is over a gigabyte) */
            sprintf(gszSource, "%s%s%s", gszDir, szSub, fd.cFileName);
            if (bLooksRight(gszSource)) {
                FindClose(h);
                return 1;
            }
        }
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    gszSource[0] = 0;
    return 0;
}

static void vFindSource(void)
{
    if (gszSource[0] && bLooksRight(gszSource))
        return;
    gszSource[0] = 0;
    if (!bSearchDir("original\\"))
        bSearchDir("");
}

static int bAskForSource(HWND hOwner)
{
    OPENFILENAMEA ofn;
    char szFile[MAX_PATH] = "";
    memset(&ofn, 0, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hOwner;
    ofn.lpstrFilter = "Terrordrome installer (Terrordrome_2_10_3.exe)\0*.exe\0";
    ofn.lpstrFile = szFile;
    ofn.nMaxFile = sizeof(szFile);
    ofn.lpstrTitle = "Where is the original Terrordrome installer (Terrordrome_2_10_3.exe)?";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameA(&ofn))
        return 0;
    strcpy(gszSource, szFile);
    return 1;
}

/* ---- the window ---- */
static void vStart(void)
{
    int i;
    if (gbBusy)
        return;
    vFindSource();
    for (i = 0; i < ST_COUNT; i++)
        gaiStepState[i] = 0;
    giStep = -1;
    InterlockedExchange(&giPermille, 0);
    gbBusy = 1;
    gbOk = 0;
    giResult = -1;
    ShowWindow(ghButton, SW_HIDE);
    ShowWindow(ghButton2, SW_HIDE);
    InvalidateRect(ghList, NULL, TRUE);
    CloseHandle(CreateThread(NULL, 0, dwWorker, NULL, 0, NULL));
}

static void vDrawStep(const DRAWITEMSTRUCT *d)
{
    static const COLORREF aCol[5] = { RGB(120, 120, 120), RGB(0, 0, 0), RGB(0, 110, 30), RGB(190, 0, 0), RGB(90, 90, 90) };
    static const char *const aszMark[5] = { "", "working...", "done", "failed", "not needed" };
    int i = (int)d->itemID, st;
    RECT rc = d->rcItem;
    char sz[160];
    if (i < 0 || i >= ST_COUNT)
        return;
    st = gaiStepState[i];
    FillRect(d->hDC, &rc, (HBRUSH)(COLOR_WINDOW + 1));
    SetBkMode(d->hDC, TRANSPARENT);
    SetTextColor(d->hDC, aCol[st]);
    SelectObject(d->hDC, st == 1 ? ghFontBold : ghFont);
    sprintf(sz, "%d.  %s", i + 1, gaszStep[i]);
    rc.left += PX(10);
    DrawTextA(d->hDC, sz, -1, &rc, DT_SINGLELINE | DT_VCENTER | DT_LEFT);
    rc.right -= PX(12);
    SelectObject(d->hDC, ghFont);
    DrawTextA(d->hDC, aszMark[st], -1, &rc, DT_SINGLELINE | DT_VCENTER | DT_RIGHT);
}

static LRESULT CALLBACK iWndProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam)
{
    switch (uMsg) {
    case WM_TIMER:
        SendMessageA(ghBar, PBM_SETPOS, (WPARAM)giPermille, 0);
        return 0;
    case WM_APP_STATUS:
        SetWindowTextA(ghText, gszStatus);
        SetWindowTextA(ghDetail, gszDetail);
        return 0;
    case WM_APP_STEP:
        InvalidateRect(ghList, NULL, FALSE);
        return 0;
    case WM_APP_DONE:
        gbBusy = 0;
        SendMessageA(ghBar, PBM_SETPOS, (WPARAM)giPermille, 0);
        InvalidateRect(ghList, NULL, FALSE);
        if (gbOk) {
            SetWindowTextA(ghButton, "Play");
            SetWindowTextA(ghButton2, "Close");
        } else if (giResult == 2) {
            SetWindowTextA(ghButton, "Try again");
            SetWindowTextA(ghButton2, "Choose the file...");
        } else {
            SetWindowTextA(ghButton, "Try again");
            SetWindowTextA(ghButton2, "Close");
        }
        ShowWindow(ghButton, SW_SHOW);
        ShowWindow(ghButton2, SW_SHOW);
        SetFocus(ghButton);
        return 0;
    case WM_MEASUREITEM:
        ((MEASUREITEMSTRUCT *)lParam)->itemHeight = PX(26);
        return TRUE;
    case WM_DRAWITEM:
        vDrawStep((const DRAWITEMSTRUCT *)lParam);
        return TRUE;
    case WM_CTLCOLORSTATIC:
        SetBkMode((HDC)wParam, TRANSPARENT);
        return (LRESULT)GetSysColorBrush(COLOR_WINDOW);
    case WM_COMMAND:
        if (gbBusy)
            return 0;
        if (LOWORD(wParam) == 1) {
            if (gbOk) {
                char szExe[MAX_PATH];
                sprintf(szExe, "%sTerrordrome_Arcade.exe", gszDir);
                ShellExecuteA(NULL, "open", szExe, NULL, gszDir, SW_SHOWNORMAL);
                DestroyWindow(hWnd);
            } else
                vStart();
        } else if (LOWORD(wParam) == 2) {
            if (!gbOk && giResult == 2) {
                if (bAskForSource(hWnd))
                    vStart();
            } else
                DestroyWindow(hWnd);
        }
        return 0;
    case WM_CLOSE:
        if (gbBusy && MessageBoxA(hWnd, "The game files are still being written. Stop anyway?\n(Run Install.exe again later to finish.)",
                                  "Terrordrome Arcade", MB_YESNO | MB_ICONQUESTION) != IDYES)
            return 0;
        DestroyWindow(hWnd);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(hWnd, uMsg, wParam, lParam);
}

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR szCmd, int iShow)
{
    WNDCLASSA wc;
    MSG msg;
    NONCLIENTMETRICSA ncm;
    RECT rc = { 0, 0, 640, 384 };
    HDC hScreen;
    char *p, szLog[MAX_PATH];
    int i;
    (void)hPrev; (void)szCmd;

    GetModuleFileNameA(NULL, gszDir, sizeof(gszDir));
    if ((p = strrchr(gszDir, '\\')) != NULL)
        p[1] = 0;
    sprintf(szLog, "%sinstall_log.txt", gszDir);
    gpLog = fopen(szLog, "w");
    for (i = 1; i < __argc; i++) {
        if (lstrcmpiA(__argv[i], "/quiet") == 0 || lstrcmpiA(__argv[i], "-quiet") == 0)
            gbQuiet = 1;
        else
            strncpy(gszSource, __argv[i], sizeof(gszSource) - 1);
    }
    if (gbQuiet) {
        vFindSource();
        return iRun();
    }

    InitCommonControls();
    hScreen = GetDC(NULL);
    giDpi = GetDeviceCaps(hScreen, LOGPIXELSX);
    ReleaseDC(NULL, hScreen);
    if (giDpi < 96) giDpi = 96;
    rc.right = PX(rc.right);
    rc.bottom = PX(rc.bottom);
    memset(&ncm, 0, sizeof(ncm));
    ncm.cbSize = sizeof(ncm);
    SystemParametersInfoA(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0);
    ghFont = CreateFontIndirectA(&ncm.lfMessageFont);
    ncm.lfMessageFont.lfWeight = FW_BOLD;
    ghFontBold = CreateFontIndirectA(&ncm.lfMessageFont);
    ncm.lfMessageFont.lfHeight = ncm.lfMessageFont.lfHeight * 9 / 5;
    ghFontBig = CreateFontIndirectA(&ncm.lfMessageFont);

    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = iWndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
    wc.hIcon = LoadIconA(hInst, MAKEINTRESOURCEA(1));
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = "TerrordromeArcadeInstall";
    RegisterClassA(&wc);
    AdjustWindowRect(&rc, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, FALSE);
    ghWnd = CreateWindowExA(0, wc.lpszClassName, "Terrordrome Arcade - install", WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
                            CW_USEDEFAULT, CW_USEDEFAULT, rc.right - rc.left, rc.bottom - rc.top, NULL, NULL, hInst, NULL);
    ghTitle = CreateWindowExA(0, "STATIC", "Terrordrome Arcade", WS_CHILD | WS_VISIBLE, PX(20), PX(12), PX(600), PX(40), ghWnd, NULL, hInst, NULL);
    ghList = CreateWindowExA(WS_EX_CLIENTEDGE, "LISTBOX", "", WS_CHILD | WS_VISIBLE | LBS_OWNERDRAWFIXED | LBS_NOSEL | LBS_NOINTEGRALHEIGHT,
                             PX(20), PX(58), PX(600), PX(26) * ST_COUNT + 4, ghWnd, (HMENU)10, hInst, NULL);
    ghText = CreateWindowExA(0, "STATIC", "", WS_CHILD | WS_VISIBLE, PX(20), PX(204), PX(600), PX(22), ghWnd, NULL, hInst, NULL);
    ghDetail = CreateWindowExA(0, "STATIC", "", WS_CHILD | WS_VISIBLE, PX(20), PX(230), PX(600), PX(40), ghWnd, NULL, hInst, NULL);
    ghBar = CreateWindowExA(0, PROGRESS_CLASSA, "", WS_CHILD | WS_VISIBLE | PBS_SMOOTH, PX(20), PX(280), PX(600), PX(22), ghWnd, NULL, hInst, NULL);
    ghButton = CreateWindowExA(0, "BUTTON", "", WS_CHILD | BS_DEFPUSHBUTTON | WS_TABSTOP, PX(340), PX(326), PX(130), PX(36), ghWnd, (HMENU)1, hInst, NULL);
    ghButton2 = CreateWindowExA(0, "BUTTON", "", WS_CHILD | BS_PUSHBUTTON | WS_TABSTOP, PX(480), PX(326), PX(140), PX(36), ghWnd, (HMENU)2, hInst, NULL);
    SendMessageA(ghTitle, WM_SETFONT, (WPARAM)ghFontBig, 0);
    SendMessageA(ghText, WM_SETFONT, (WPARAM)ghFontBold, 0);
    SendMessageA(ghDetail, WM_SETFONT, (WPARAM)ghFont, 0);
    SendMessageA(ghButton, WM_SETFONT, (WPARAM)ghFont, 0);
    SendMessageA(ghButton2, WM_SETFONT, (WPARAM)ghFont, 0);
    SendMessageA(ghBar, PBM_SETRANGE32, 0, 1000);
    for (i = 0; i < ST_COUNT; i++)
        SendMessageA(ghList, LB_ADDSTRING, 0, (LPARAM)gaszStep[i]);
    SetTimer(ghWnd, 1, 100, NULL);
    ShowWindow(ghWnd, iShow);
    UpdateWindow(ghWnd);
    vStart();               /* the work starts at once */
    while (GetMessageA(&msg, NULL, 0, 0) > 0) {
        if (!IsDialogMessageA(ghWnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
    }
    if (gpLog)
        fclose(gpLog);
    return gbOk ? 0 : 1;
}
