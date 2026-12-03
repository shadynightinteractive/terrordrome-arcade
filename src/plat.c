/*
 * plat.c - TERRORDROME ARCADE: the modern platform layer (not part of the original program).
 *
 *   - display: a borderless full-screen window (or a 1280x720 window) presented with Direct3D 11;
 *     the 640x480 game frame goes through the CRT shader (rsrc/crt.hlsl, or crt.hlsl next to the
 *     exe) into the native-resolution back buffer.  Replaces DirectDraw and the GDI blit.
 *   - controllers: SDL3 gamepads and joysticks (Xbox / PlayStation pads, arcade encoders), with
 *     hot-plug; replaces the winmm joystick API.
 * If Direct3D or the shader cannot be set up the frame is drawn with GDI instead (4:3, scaled).
 */
#define COBJMACROS
#include "kgt.h"
#include <d3d11.h>
#include <dxgi.h>
#include <d3dcompiler.h>
#include <math.h>
#include <SDL3/SDL.h>

#define gpFrameBits BSS(void *, gpFrameBits)
#define gszCurrentDirectory BSS(char[256], gszCurrentDirectory)

/* ---- settings (set by arcade.c) -------------------------------------------------------------- */
typedef struct PlatDisplay {
    int iMode;          /* 0 sharp, 1 flat CRT, 2 curved CRT */
    int iScan;          /* 0-100 */
    int iMask;          /* 0-100 */
    int iGlow;          /* 0-100 */
    int iBright;        /* 50-150 */
    int iCurve;         /* 0-100 */
    int iTilt;          /* 0-100 */
    int iShape;         /* 0 16:9 screen (4:3 picture centred), 1 4:3 TV (the picture fills the output) */
    int iRes43;         /* 4:3 full screen: 0 keep the desktop mode, else an entry of gaRes43 */
    int iSize;          /* picture size in percent of the screen (60-100) */
    int iRoyFit;        /* CRT Royale: 0 pixel perfect (whole multiple), 1 full screen */
} PlatDisplay;

static int giShakeX, giShakeY;          /* screen shake, frame pixels (arcade.c) */
void vPlatSetShake(int dx, int dy)
{
    giShakeX = dx;
    giShakeY = dy;
}

/* ---- widescreen (ARCADE): the frame buffer is giFbW x 480; the 640-wide game screen is in its middle.
   In a fight the stage is seen through the whole width: the view slides over the 1280-wide stage as
   the game's own 640-wide camera does, so the fighters (kept inside that camera) are always in it. ---- */
int giFbW = 640, giWideOff, giDrawDX, giWideAdj, giClipL, giClipR = 640, giWideFight;
static int gbWideSidesClean;

void vPlatWideInit(int iWidth)
{
    if (iWidth < 640) iWidth = 640;
    if (iWidth > 1200) iWidth = 1200;
    giFbW = iWidth & ~1;
    giWideOff = (giFbW - 640) / 2;
    giDrawDX = giWideOff;
    giClipL = giWideOff;
    giClipR = giWideOff + 640;
    gbWideSidesClean = 0;
}

/* the operator menu changed the picture shape: taken over at the start of the next frame (main.c
   vHandleDrawing makes the new frame buffer and calls vPlatWideApply) */
int giWideWanted;
void vPlatWideRequest(int iWidth)
{
    if (iWidth < 640) iWidth = 640;
    if (iWidth > 1200) iWidth = 1200;
    giWideWanted = iWidth & ~1;
}

static int bMakeSrcTex(void);
static int gbD3D;               /* (defined with the presenter below) */
void vPlatWideApply(void)       /* (the frame buffer is giWideWanted wide now) */
{
    vPlatWideInit(giWideWanted);
    if (gbD3D && !bMakeSrcTex()) {
        vPlatLog("the picture texture could not be made again: drawing with GDI");
        gbD3D = 0;
    }
}

/* once per frame, before anything is drawn: bFight = a stage is on screen */
void vPlatWideFrame(int bFight, int iCameraX)
{
    WORD *p = (WORD *)gpFrameBits;
    int y, s;
    giDrawDX = giWideOff;
    giWideFight = bFight && giFbW > 640;
    if (giWideFight) {
        s = (giFbW - 640) * iCameraX / 640;     /* where the game's 640 columns are in the wide view */
        if (s < 0) s = 0;
        if (s > giFbW - 640) s = giFbW - 640;
        giWideAdj = s - giWideOff;
        giClipL = 0;
        giClipR = giFbW;
    } else {
        giWideAdj = 0;
        giClipL = giWideOff;
        giClipR = giWideOff + 640;
    }
    if (p && giWideOff > 0) {                   /* the sides: black unless something is drawn there */
        if (giWideFight || !gbWideSidesClean) {
            for (y = 0; y < 480; y++, p += giFbW) {
                memset(p, 0, giWideOff * 2);
                memset(p + giWideOff + 640, 0, (giFbW - 640 - giWideOff) * 2);
            }
            gbWideSidesClean = !giWideFight;
        }
    }
}

static PlatDisplay gDisp = { 2, 70, 60, 50, 100, 50, 30, 0, 0, 100, 1 };
static const int gaRes43[][2] = { { 0, 0 }, { 640, 480 }, { 800, 600 }, { 1024, 768 }, { 1280, 960 }, { 1600, 1200 } };

#define CLAMP100(v) ((v) < 0 ? 0 : ((v) > 100 ? 100 : (v)))
void vPlatSetDisplay(int iMode, int iScan, int iMask, int iGlow, int iBright, int iCurve, int iTilt,
                     int iShape, int iRes43, int iSize, int iRoyaleFit)
{
    iMode = iMode < 0 ? 0 : (iMode > 5 ? 5 : iMode);     /* 3, 4, 5: CRT Royale (flat, curved, arcade) */
    iScan = CLAMP100(iScan);
    iMask = CLAMP100(iMask);
    iGlow = CLAMP100(iGlow);
    iCurve = CLAMP100(iCurve);
    iTilt = CLAMP100(iTilt);
    iBright = iBright < 50 ? 50 : (iBright > 150 ? 150 : iBright);
    gDisp.iMode = iMode;
    gDisp.iScan = iScan;
    gDisp.iMask = iMask;
    gDisp.iGlow = iGlow;
    gDisp.iBright = iBright;
    gDisp.iCurve = iCurve;
    gDisp.iTilt = iTilt;
    gDisp.iShape = iShape ? 1 : 0;
    gDisp.iRes43 = (iRes43 < 0 || iRes43 >= (int)(sizeof(gaRes43) / sizeof(gaRes43[0]))) ? 0 : iRes43;
    gDisp.iSize = iSize < 50 ? 50 : (iSize > 100 ? 100 : iSize);
    gDisp.iRoyFit = iRoyaleFit ? 1 : 0;
}

/* ---- logging ---------------------------------------------------------------------------------- */
void vCrashCrumb(const char *sz);
void vPlatLog(const char *szFmt, ...)
{
    char szFile[300];
    FILE *f;
    va_list ap;
    static int bRotated;
    sprintf(szFile, "%s\\arcade_log.txt", gszCurrentDirectory);
    /* ARCADE: a fresh log each run (the last run's is kept as arcade_log_previous.txt), and never
       more than about 4 MB on a cabinet that is left running */
    {
        WIN32_FILE_ATTRIBUTE_DATA fa;
        int bBig = GetFileAttributesExA(szFile, GetFileExInfoStandard, &fa) && (fa.nFileSizeHigh || fa.nFileSizeLow > 4u * 1024 * 1024);
        if ((!bRotated && !getenv("TD_TEST")) || bBig) {
            char szPrev[300];
            sprintf(szPrev, "%s\\arcade_log_previous.txt", gszCurrentDirectory);
            MoveFileExA(szFile, szPrev, MOVEFILE_REPLACE_EXISTING);
        }
        bRotated = 1;
    }
    if (!(f = fopen(szFile, "a")))
        return;
    va_start(ap, szFmt);
    vfprintf(f, szFmt, ap);
    va_end(ap);
    fputc('\n', f);
    fclose(f);
    {
        char sz[160];
        va_start(ap, szFmt);
        vsnprintf(sz, sizeof(sz), szFmt, ap);
        va_end(ap);
        vCrashCrumb(sz);
    }
}

/* ================================================================================================
   Window
   ================================================================================================ */
static HWND ghPlatWnd;
static int gbFullscreen = 1;
static char gszModeDevice[32];  /* monitor whose display mode we changed ("" = none) */
static int giModeSet;           /* gaRes43 entry in effect */

/* back to the desktop's own display mode */
static void vRestoreDisplayMode(void)
{
    if (!gszModeDevice[0])
        return;
    ChangeDisplaySettingsExA(gszModeDevice, NULL, NULL, 0, NULL);
    gszModeDevice[0] = 0;
    giModeSet = 0;
}

/* 4:3 TV in full screen: switch the monitor to a 4:3 mode (temporary: Windows restores it when the
   game quits) */
static void vApplyDisplayMode(HMONITOR hMon, int bFull)
{
    MONITORINFOEXA mi;
    DEVMODEA dm;
    int iWant = (bFull && gDisp.iShape == 1) ? gDisp.iRes43 : 0;
    if (iWant == giModeSet)
        return;
    vRestoreDisplayMode();
    if (!iWant)
        return;
    memset(&mi, 0, sizeof(mi));
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoA(hMon, (MONITORINFO *)&mi))
        return;
    memset(&dm, 0, sizeof(dm));
    dm.dmSize = sizeof(dm);
    dm.dmPelsWidth = gaRes43[iWant][0];
    dm.dmPelsHeight = gaRes43[iWant][1];
    dm.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT;
    if (ChangeDisplaySettingsExA(mi.szDevice, &dm, NULL, CDS_FULLSCREEN, NULL) == DISP_CHANGE_SUCCESSFUL) {
        strncpy(gszModeDevice, mi.szDevice, sizeof(gszModeDevice) - 1);
        giModeSet = iWant;
    } else {
        vPlatLog("the monitor does not take %dx%d: keeping the desktop mode", gaRes43[iWant][0], gaRes43[iWant][1]);
        giModeSet = iWant;      /* (don't try again every time) */
    }
}

/* the game lost / got back the focus: a changed display mode is given back while away */
void vPlatActivate(int bActive)
{
    if (!ghPlatWnd || !gbFullscreen || gDisp.iShape != 1 || !gDisp.iRes43)
        return;
    if (!bActive) {
        vRestoreDisplayMode();
        ShowWindow(ghPlatWnd, SW_MINIMIZE);
    } else {
        ShowWindow(ghPlatWnd, SW_RESTORE);
        vPlatWindowStyle(ghPlatWnd, 1);
    }
}

void vPlatWindowStyle(HWND hWnd, int bFull)
{
    gbFullscreen = bFull;
    vApplyDisplayMode(MonitorFromWindow(hWnd, MONITOR_DEFAULTTOPRIMARY), bFull);
    if (bFull) {
        HMONITOR hMon = MonitorFromWindow(hWnd, MONITOR_DEFAULTTOPRIMARY);
        MONITORINFO mi = { sizeof(mi) };
        GetMonitorInfoA(hMon, &mi);
        SetWindowLongA(hWnd, GWL_STYLE, WS_POPUP | WS_VISIBLE);
        SetWindowPos(hWnd, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left,
                     mi.rcMonitor.bottom - mi.rcMonitor.top, SWP_FRAMECHANGED | SWP_SHOWWINDOW);
    } else {
        RECT rc = { 0, 0, gDisp.iShape == 1 ? 960 : 1280, 720 };
        AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW, FALSE);
        SetWindowLongA(hWnd, GWL_STYLE, WS_OVERLAPPEDWINDOW | WS_VISIBLE);
        SetWindowPos(hWnd, HWND_NOTOPMOST, 80, 80, rc.right - rc.left, rc.bottom - rc.top, SWP_FRAMECHANGED | SWP_SHOWWINDOW);
    }
}

void vPlatToggleFullscreen(void)
{
    if (ghPlatWnd)
        vPlatWindowStyle(ghPlatWnd, !gbFullscreen);
}

int iPlatIsFullscreen(void)
{
    return gbFullscreen;
}

/* ================================================================================================
   Direct3D 11 presenter
   ================================================================================================ */
typedef HRESULT (WINAPI *PFN_D3DCOMPILE)(LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO *, ID3DInclude *,
                                         LPCSTR, LPCSTR, UINT, UINT, ID3DBlob **, ID3DBlob **);

typedef struct RT {
    ID3D11Texture2D *pTex;
    ID3D11RenderTargetView *pRtv;
    ID3D11ShaderResourceView *pSrv;
    int w, h;
} RT;

typedef struct CB {             /* must match cbuffer Params in crt.hlsl */
    float fOutSize[2], fSrcSize[2];
    float fTube[4];
    float fMode, fScan, fMask, fGlow;
    float fBright, fR, fD, fBezel;
    float fSin[2], fCos[2];
    float fStretch[3], fCorner;
    float fBlurDir[4];
} CB;

static ID3D11Device *gpDev;
static ID3D11DeviceContext *gpCtx;
static IDXGISwapChain *gpSwap;
static ID3D11RenderTargetView *gpBackRtv;
static ID3D11Texture2D *gpSrcTex;
static ID3D11ShaderResourceView *gpSrcSrv;
static RT gGlowA, gGlowB, gWideA, gWideB;
static ID3D11VertexShader *gpVS;
static ID3D11PixelShader *gpPSMain, *gpPSBlur;
static ID3D11SamplerState *gpSampPoint, *gpSampLin;
static ID3D11Buffer *gpCB;
static int gbD3D;               /* presenter ready */
static int giBackW, giBackH;
static DWORD *gpConv;           /* 640x480 BGRA conversion buffer */
static PFN_D3DCOMPILE gpfnCompile;
static int gbRoyaleInit, gbRoyaleBad;
int iRoyaleInit(void *pDev, void *pCtx, void *pfnCompile, const char *szDir);
int iRoyaleRender(void *pGameSrv, void *pBackRtv, int iBackW, int iBackH, int iPreset, int iShakeX, int iShakeY, int iFit, int iSize);
void vRoyaleRelease(void);

static const char gszCrtHlslBuiltin[] = {
#embed "../rsrc/crt.hlsl"
    , 0
};

static void vRelease(void **pp)
{
    IUnknown *p = (IUnknown *)*pp;
    if (p)
        IUnknown_Release(p);
    *pp = NULL;
}

static int bMakeRT(RT *rt, int w, int h)
{
    D3D11_TEXTURE2D_DESC td = { 0 };
    td.Width = w;
    td.Height = h;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    rt->w = w;
    rt->h = h;
    if (FAILED(ID3D11Device_CreateTexture2D(gpDev, &td, NULL, &rt->pTex)))
        return 0;
    if (FAILED(ID3D11Device_CreateRenderTargetView(gpDev, (ID3D11Resource *)rt->pTex, NULL, &rt->pRtv)))
        return 0;
    if (FAILED(ID3D11Device_CreateShaderResourceView(gpDev, (ID3D11Resource *)rt->pTex, NULL, &rt->pSrv)))
        return 0;
    return 1;
}

static int bMakeBackRtv(void)
{
    ID3D11Texture2D *pBack = NULL;
    D3D11_TEXTURE2D_DESC td;
    if (FAILED(IDXGISwapChain_GetBuffer(gpSwap, 0, &IID_ID3D11Texture2D, (void **)&pBack)))
        return 0;
    ID3D11Texture2D_GetDesc(pBack, &td);
    giBackW = td.Width;
    giBackH = td.Height;
    if (FAILED(ID3D11Device_CreateRenderTargetView(gpDev, (ID3D11Resource *)pBack, NULL, &gpBackRtv))) {
        ID3D11Texture2D_Release(pBack);
        return 0;
    }
    ID3D11Texture2D_Release(pBack);
    return 1;
}

static char *pszReadFile(const char *szFile)
{
    FILE *f = fopen(szFile, "rb");
    long n;
    char *p;
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    p = (char *)malloc(n + 1);
    if (p) {
        fread(p, 1, n, f);
        p[n] = 0;
    }
    fclose(f);
    return p;
}

static ID3DBlob *pCompile(PFN_D3DCOMPILE pfn, const char *szSrc, const char *szEntry, const char *szTarget)
{
    ID3DBlob *pCode = NULL, *pErr = NULL;
    HRESULT hr = pfn(szSrc, strlen(szSrc), "crt.hlsl", NULL, NULL, szEntry, szTarget,
                     D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &pCode, &pErr);
    if (FAILED(hr)) {
        vPlatLog("shader %s failed: %s", szEntry, pErr ? (const char *)ID3D10Blob_GetBufferPointer(pErr) : "?");
        if (pErr)
            ID3D10Blob_Release(pErr);
        return NULL;
    }
    if (pErr)
        ID3D10Blob_Release(pErr);
    return pCode;
}

static int bMakeShaders(void)
{
    HMODULE hComp = LoadLibraryA("d3dcompiler_47.dll");
    PFN_D3DCOMPILE pfn;
    char szFile[300];
    char *pExternal;
    const char *szSrc;
    ID3DBlob *pVs, *pPs, *pBl;
    int bOk = 0;

    if (!hComp || !(pfn = (PFN_D3DCOMPILE)GetProcAddress(hComp, "D3DCompile"))) {
        vPlatLog("d3dcompiler_47.dll not available");
        return 0;
    }
    gpfnCompile = pfn;
    sprintf(szFile, "%s\\crt.hlsl", gszCurrentDirectory);
    pExternal = pszReadFile(szFile);
    szSrc = pExternal ? pExternal : gszCrtHlslBuiltin;
    pVs = pCompile(pfn, szSrc, "VSMain", "vs_4_0");     /* shader model 4: every feature level we ask for */
    pPs = pCompile(pfn, szSrc, "PSMain", "ps_4_0");
    pBl = pCompile(pfn, szSrc, "PSBlur", "ps_4_0");
    if ((!pVs || !pPs || !pBl) && pExternal) {
        /* a broken external shader: fall back to the built-in one */
        vPlatLog("crt.hlsl next to the exe did not compile; using the built-in shader");
        if (pVs) ID3D10Blob_Release(pVs);
        if (pPs) ID3D10Blob_Release(pPs);
        if (pBl) ID3D10Blob_Release(pBl);
        pVs = pCompile(pfn, gszCrtHlslBuiltin, "VSMain", "vs_4_0");
        pPs = pCompile(pfn, gszCrtHlslBuiltin, "PSMain", "ps_4_0");
        pBl = pCompile(pfn, gszCrtHlslBuiltin, "PSBlur", "ps_4_0");
    }
    if (pVs && pPs && pBl
        && SUCCEEDED(ID3D11Device_CreateVertexShader(gpDev, ID3D10Blob_GetBufferPointer(pVs), ID3D10Blob_GetBufferSize(pVs), NULL, &gpVS))
        && SUCCEEDED(ID3D11Device_CreatePixelShader(gpDev, ID3D10Blob_GetBufferPointer(pPs), ID3D10Blob_GetBufferSize(pPs), NULL, &gpPSMain))
        && SUCCEEDED(ID3D11Device_CreatePixelShader(gpDev, ID3D10Blob_GetBufferPointer(pBl), ID3D10Blob_GetBufferSize(pBl), NULL, &gpPSBlur)))
        bOk = 1;
    if (pVs) ID3D10Blob_Release(pVs);
    if (pPs) ID3D10Blob_Release(pPs);
    if (pBl) ID3D10Blob_Release(pBl);
    free(pExternal);
    return bOk;
}

/* everything Direct3D (also the swap chain, so that GDI can draw into the window again) */
static void vD3DRelease(void)
{
    int i;
    if (gpCtx)
        ID3D11DeviceContext_ClearState(gpCtx);
    if (gbRoyaleInit)
        vRoyaleRelease();
    gbRoyaleInit = 0;
    vRelease((void **)&gpBackRtv);
    vRelease((void **)&gpSrcSrv);
    vRelease((void **)&gpSrcTex);
    for (i = 0; i < 4; i++) {
        RT *rt = i == 0 ? &gGlowA : i == 1 ? &gGlowB : i == 2 ? &gWideA : &gWideB;
        vRelease((void **)&rt->pSrv);
        vRelease((void **)&rt->pRtv);
        vRelease((void **)&rt->pTex);
    }
    vRelease((void **)&gpVS);
    vRelease((void **)&gpPSMain);
    vRelease((void **)&gpPSBlur);
    vRelease((void **)&gpSampPoint);
    vRelease((void **)&gpSampLin);
    vRelease((void **)&gpCB);
    vRelease((void **)&gpSwap);
    vRelease((void **)&gpCtx);
    vRelease((void **)&gpDev);
    gbD3D = 0;
}

static int bD3DInit(HWND hWnd)
{
    DXGI_SWAP_CHAIN_DESC sd = { 0 };
    D3D11_TEXTURE2D_DESC td = { 0 };
    D3D11_SAMPLER_DESC smp = { 0 };
    D3D11_BUFFER_DESC bd = { 0 };
    D3D_FEATURE_LEVEL fl;
    static const D3D_FEATURE_LEVEL afl[] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0 };
    HRESULT hr;
    int k;

    sd.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    sd.SampleDesc.Count = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.BufferCount = 2;
    sd.OutputWindow = hWnd;
    sd.Windowed = TRUE;                         /* borderless full screen = a window */
    sd.SwapEffect = (DXGI_SWAP_EFFECT)4;        /* DXGI_SWAP_EFFECT_FLIP_DISCARD (Windows 10+) */
    for (k = 0; k < 4; k++) {
        D3D_DRIVER_TYPE dt = (k & 2) ? D3D_DRIVER_TYPE_WARP : D3D_DRIVER_TYPE_HARDWARE;
        if (k & 1) {                            /* older systems: the classic blit model */
            sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
            sd.BufferCount = 1;
        } else {
            sd.SwapEffect = (DXGI_SWAP_EFFECT)4;
            sd.BufferCount = 2;
        }
        hr = D3D11CreateDeviceAndSwapChain(NULL, dt, NULL, 0, afl, 3, D3D11_SDK_VERSION, &sd, &gpSwap, &gpDev, &fl, &gpCtx);
        if (SUCCEEDED(hr))
            break;
    }
    if (FAILED(hr)) {
        vPlatLog("D3D11CreateDeviceAndSwapChain failed 0x%08lx", hr);
        return 0;
    }
    {   /* Alt+Enter is ours (borderless), not DXGI's */
        IDXGIFactory *pFac = NULL;
        if (SUCCEEDED(IDXGISwapChain_GetParent(gpSwap, &IID_IDXGIFactory, (void **)&pFac))) {
            IDXGIFactory_MakeWindowAssociation(pFac, hWnd, DXGI_MWA_NO_ALT_ENTER | DXGI_MWA_NO_WINDOW_CHANGES);
            IDXGIFactory_Release(pFac);
        }
    }
    if (!bMakeBackRtv())
        return 0;
    (void)td;
    if (!bMakeSrcTex())
        return 0;
    if (!bMakeRT(&gGlowA, 320, 240) || !bMakeRT(&gGlowB, 320, 240) || !bMakeRT(&gWideA, 80, 60) || !bMakeRT(&gWideB, 80, 60))
        return 0;
    smp.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
    smp.AddressU = smp.AddressV = smp.AddressW = D3D11_TEXTURE_ADDRESS_BORDER;
    smp.MaxLOD = D3D11_FLOAT32_MAX;
    if (FAILED(ID3D11Device_CreateSamplerState(gpDev, &smp, &gpSampPoint)))
        return 0;
    smp.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    smp.AddressU = smp.AddressV = smp.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    if (FAILED(ID3D11Device_CreateSamplerState(gpDev, &smp, &gpSampLin)))
        return 0;
    bd.ByteWidth = sizeof(CB);
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(ID3D11Device_CreateBuffer(gpDev, &bd, NULL, &gpCB)))
        return 0;
    if (!bMakeShaders())
        return 0;
    return 1;
}

/* the texture the game picture is copied into (giFbW x 480) and the buffer it is converted in */
static int bMakeSrcTex(void)
{
    D3D11_TEXTURE2D_DESC td;
    DWORD *p;
    vRelease((void **)&gpSrcSrv);
    vRelease((void **)&gpSrcTex);
    memset(&td, 0, sizeof(td));
    td.Width = giFbW;
    td.Height = 480;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DYNAMIC;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(ID3D11Device_CreateTexture2D(gpDev, &td, NULL, &gpSrcTex))
        || FAILED(ID3D11Device_CreateShaderResourceView(gpDev, (ID3D11Resource *)gpSrcTex, NULL, &gpSrcSrv)))
        return 0;
    p = (DWORD *)realloc(gpConv, giFbW * 480 * 4);
    if (!p)
        return 0;
    gpConv = p;
    return 1;
}

/* ---- crt-geom's projection on the CPU (for the stretch that fits the curved tube) ---- */
static double gR_, gD_, gSin_[2], gCos_[2];

static double dIntersect(double x, double y)
{
    double A = x * x + y * y + gD_ * gD_;
    double B = 2.0 * (gR_ * (x * gSin_[0] + y * gSin_[1] - gD_ * gCos_[0] * gCos_[1]) - gD_ * gD_);
    double C = gD_ * gD_ + 2.0 * gR_ * gD_ * gCos_[0] * gCos_[1];
    double disc = B * B - 4.0 * A * C;
    return (-B - sqrt(disc > 0 ? disc : 0)) / (2.0 * A);
}

static void vBkwtrans(double x, double y, double *ou, double *ov)
{
    double c = dIntersect(x, y);
    double px = (c * x + gR_ * gSin_[0]) / gR_, py = (c * y + gR_ * gSin_[1]) / gR_;
    double tx = gSin_[0] / gCos_[0], ty = gSin_[1] / gCos_[1];
    double qx = px / gCos_[0], qy = py / gCos_[1];
    double A = tx * tx + ty * ty + 1.0, B = -2.0 * (qx * tx + qy * ty), C = qx * qx + qy * qy - 1.0;
    double disc = B * B - 4.0 * A * C;
    double a = (-B + sqrt(disc > 0 ? disc : 0)) / (2.0 * A);
    double ux = (px - a * gSin_[0]) / gCos_[0], uy = (py - a * gSin_[1]) / gCos_[1];
    double r = gR_ * acos(a < -1 ? -1 : (a > 1 ? 1 : a));
    if (fabs(r) < 1e-5)
        r = 1e-5;
    *ou = ux * r / sin(r / gR_);
    *ov = uy * r / sin(r / gR_);
}

static void vFwtrans(double ux, double uy, double *ox, double *oy)
{
    double r = sqrt(ux * ux + uy * uy), x, D;
    if (r < 1e-5)
        r = 1e-5;
    ux *= sin(r / gR_) / r;
    uy *= sin(r / gR_) / r;
    x = 1.0 - cos(r / gR_);
    D = gD_ / gR_ + x * gCos_[0] * gCos_[1] + ux * gSin_[0] + uy * gSin_[1];
    *ox = gD_ * (ux * gCos_[0] - x * gSin_[0]) / D;
    *oy = gD_ * (uy * gCos_[1] - x * gSin_[1]) / D;
}

static void vMaxscale(float *pStretch)
{
    double cx, cy, ax = 0.5, asp = 480.0 / giFbW, ay = 0.5 * asp, lox, loy, hix, hiy, t;
    double k = 1.0 + gR_ / gD_ * gCos_[0] * gCos_[1];
    vBkwtrans(-gR_ * gSin_[0] / k, -gR_ * gSin_[1] / k, &cx, &cy);
    vFwtrans(-ax, cy, &lox, &t);
    vFwtrans(cx, -ay, &t, &loy);
    vFwtrans(+ax, cy, &hix, &t);
    vFwtrans(cx, +ay, &t, &hiy);
    lox /= 1.0; loy /= asp; hix /= 1.0; hiy /= asp;
    pStretch[0] = (float)((hix + lox) * 1.0 * 0.5);
    pStretch[1] = (float)((hiy + loy) * asp * 0.5);
    pStretch[2] = (float)((hix - lox) > (hiy - loy) ? (hix - lox) : (hiy - loy));
}

static void vFillCB(CB *cb)
{
    float th, tw, tilt;
    memset(cb, 0, sizeof(*cb));
    cb->fOutSize[0] = (float)giBackW;
    cb->fOutSize[1] = (float)giBackH;
    cb->fSrcSize[0] = (float)giFbW;
    cb->fSrcSize[1] = 480;
    if (gDisp.iShape == 1) {
        /* 4:3 TV: the picture fills the whole output (the TV shows it 4:3) */
        tw = (float)giBackW;
        th = (float)giBackH;
    } else {
        th = (float)giBackH;
        tw = th * giFbW / 480.0f;
        if (tw > giBackW) {
            tw = (float)giBackW;
            th = tw * 480.0f / giFbW;
        }
    }
    tw = floorf(tw * gDisp.iSize / 100.0f);
    th = floorf(th * gDisp.iSize / 100.0f);
    cb->fTube[0] = floorf((giBackW - tw) * 0.5f + giShakeX * tw / (float)giFbW);
    cb->fTube[1] = floorf((giBackH - th) * 0.5f + giShakeY * th / 480.0f);
    cb->fTube[2] = tw;
    cb->fTube[3] = th;
    cb->fMode = (float)gDisp.iMode;
    cb->fScan = gDisp.iScan / 100.0f;
    cb->fMask = gDisp.iMask / 100.0f;
    cb->fGlow = gDisp.iGlow / 100.0f;
    cb->fBright = gDisp.iBright / 100.0f;
    /* curvature 0..100 -> sphere radius 6 (almost flat) .. 1.5 (very round) */
    gR_ = 6.0 - 4.5 * gDisp.iCurve / 100.0;
    gD_ = 1.5;
    tilt = 0.15f * gDisp.iTilt / 100.0f;     /* the tube leans back in the cabinet */
    gSin_[0] = sin(0.0) + 0.001;
    gSin_[1] = sin(-tilt) + 0.001;
    gCos_[0] = cos(0.0) + 0.001;
    gCos_[1] = cos(-tilt) + 0.001;
    cb->fR = (float)gR_;
    cb->fD = (float)gD_;
    cb->fBezel = 0;
    cb->fSin[0] = (float)gSin_[0];
    cb->fSin[1] = (float)gSin_[1];
    cb->fCos[0] = (float)gCos_[0];
    cb->fCos[1] = (float)gCos_[1];
    vMaxscale(cb->fStretch);
    cb->fCorner = 0.03f;
}

static void vSetCB(const CB *cb)
{
    D3D11_MAPPED_SUBRESOURCE m;
    if (SUCCEEDED(ID3D11DeviceContext_Map(gpCtx, (ID3D11Resource *)gpCB, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
        memcpy(m.pData, cb, sizeof(*cb));
        ID3D11DeviceContext_Unmap(gpCtx, (ID3D11Resource *)gpCB, 0);
    }
}

static void vPass(ID3D11RenderTargetView *pRtv, int w, int h, ID3D11PixelShader *pPs,
                  ID3D11ShaderResourceView *pIn0, ID3D11ShaderResourceView *pIn1, ID3D11ShaderResourceView *pIn2)
{
    D3D11_VIEWPORT vp = { 0, 0, (float)w, (float)h, 0, 1 };
    ID3D11ShaderResourceView *apSrv[3] = { pIn0, pIn1, pIn2 };
    ID3D11ShaderResourceView *apNull[3] = { NULL, NULL, NULL };
    ID3D11DeviceContext_PSSetShaderResources(gpCtx, 0, 3, apNull);
    ID3D11DeviceContext_OMSetRenderTargets(gpCtx, 1, &pRtv, NULL);
    ID3D11DeviceContext_RSSetViewports(gpCtx, 1, &vp);
    ID3D11DeviceContext_PSSetShader(gpCtx, pPs, NULL, 0);
    ID3D11DeviceContext_PSSetShaderResources(gpCtx, 0, 3, apSrv);
    ID3D11DeviceContext_Draw(gpCtx, 3, 0);
}

static void vD3DResizeIfNeeded(void)
{
    RECT rc;
    int w, h;
    GetClientRect(ghPlatWnd, &rc);
    w = rc.right - rc.left;
    h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0 || (w == giBackW && h == giBackH))
        return;
    ID3D11DeviceContext_OMSetRenderTargets(gpCtx, 0, NULL, NULL);
    vRelease((void **)&gpBackRtv);
    if (FAILED(IDXGISwapChain_ResizeBuffers(gpSwap, 0, w, h, DXGI_FORMAT_UNKNOWN, 0)) || !bMakeBackRtv()) {
        vPlatLog("ResizeBuffers failed: drawing with GDI");
        vD3DRelease();
    }
}

/* draws the 640x480 frame buffer (RGB555) through the CRT; returns 0 when not available */
int bPlatPresent(void)
{
    D3D11_MAPPED_SUBRESOURCE m;
    CB cb;
    const WORD *pSrc = (const WORD *)gpFrameBits;
    int x, y;
    UINT uStride = 0, uOfs = 0;

    if (!gbD3D || !pSrc)
        return 0;
    if (IsIconic(ghPlatWnd))
        return 1;
    vD3DResizeIfNeeded();
    if (!gbD3D)
        return 0;
    /* RGB555 -> BGRA8 directly into the mapped D3D11 staging texture via 32K LUT */
    {
        static DWORD gdwRgb555Lut[32768];
        static int gbLutInit;
        if (!gbLutInit) {
            int c;
            for (c = 0; c < 32768; c++) {
                DWORD r = (c >> 10) & 31, g = (c >> 5) & 31, b = c & 31;
                gdwRgb555Lut[c] = 0xff000000u | ((r << 3 | r >> 2) << 16) | ((g << 3 | g >> 2) << 8) | (b << 3 | b >> 2);
            }
            gbLutInit = 1;
        }
        if (FAILED(ID3D11DeviceContext_Map(gpCtx, (ID3D11Resource *)gpSrcTex, 0, D3D11_MAP_WRITE_DISCARD, 0, &m)))
            return 0;
        for (y = 0; y < 480; y++) {
            const WORD *s = pSrc + y * giFbW;
            DWORD *d = (DWORD *)((BYTE *)m.pData + y * m.RowPitch);
            for (x = 0; x < giFbW; x++)
                d[x] = gdwRgb555Lut[s[x] & 0x7fff];
        }
        ID3D11DeviceContext_Unmap(gpCtx, (ID3D11Resource *)gpSrcTex, 0);
    }

    /* CRT Royale (the operator menu's ROYALE settings) */
    if (gDisp.iMode >= 3 && !gbRoyaleBad) {
        if (!gbRoyaleInit) {
            gbRoyaleInit = 1;
            if (!iRoyaleInit(gpDev, gpCtx, (void *)gpfnCompile, gszCurrentDirectory))
                gbRoyaleBad = 1;
        }
        if (!gbRoyaleBad && iRoyaleRender(gpSrcSrv, gpBackRtv, giBackW, giBackH, gDisp.iMode - 3, giShakeX, giShakeY, gDisp.iRoyFit, gDisp.iSize))
            goto present;
        gbRoyaleBad = 1;
    }
    {
    int iModeWas = gDisp.iMode;
    if (gDisp.iMode >= 3)
        gDisp.iMode = gDisp.iMode == 3 ? 1 : 2;    /* (Royale not available: the built-in CRT, flat / curved) */
    vFillCB(&cb);
    ID3D11DeviceContext_IASetInputLayout(gpCtx, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(gpCtx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_IASetVertexBuffers(gpCtx, 0, 0, NULL, &uStride, &uOfs);
    ID3D11DeviceContext_VSSetShader(gpCtx, gpVS, NULL, 0);
    {
        ID3D11SamplerState *aS[2] = { gpSampPoint, gpSampLin };
        ID3D11DeviceContext_PSSetSamplers(gpCtx, 0, 2, aS);
    }
    ID3D11DeviceContext_PSSetConstantBuffers(gpCtx, 0, 1, &gpCB);

    if (gDisp.iMode > 0) {
        /* glow: game -> 320x240 (horizontal, linearised) -> vertical -> 80x60 -> vertical */
        cb.fBlurDir[0] = 1.0f / giFbW; cb.fBlurDir[1] = 0; cb.fBlurDir[2] = 1;
        vSetCB(&cb);
        vPass(gGlowA.pRtv, 320, 240, gpPSBlur, gpSrcSrv, NULL, NULL);
        cb.fBlurDir[0] = 0; cb.fBlurDir[1] = 1.0f / 240; cb.fBlurDir[2] = 0;
        vSetCB(&cb);
        vPass(gGlowB.pRtv, 320, 240, gpPSBlur, gGlowA.pSrv, NULL, NULL);
        cb.fBlurDir[0] = 4.0f / 320; cb.fBlurDir[1] = 0;
        vSetCB(&cb);
        vPass(gWideA.pRtv, 80, 60, gpPSBlur, gGlowB.pSrv, NULL, NULL);
        cb.fBlurDir[0] = 0; cb.fBlurDir[1] = 1.0f / 60;
        vSetCB(&cb);
        vPass(gWideB.pRtv, 80, 60, gpPSBlur, gWideA.pSrv, NULL, NULL);
    }
    cb.fBlurDir[0] = cb.fBlurDir[1] = cb.fBlurDir[2] = 0;
    vSetCB(&cb);
    vPass(gpBackRtv, giBackW, giBackH, gpPSMain, gpSrcSrv, gGlowB.pSrv, gWideB.pSrv);
    {
        ID3D11ShaderResourceView *apNull[3] = { NULL, NULL, NULL };
        ID3D11DeviceContext_PSSetShaderResources(gpCtx, 0, 3, apNull);
    }
    gDisp.iMode = iModeWas;
    }
present:
    {
        HRESULT hr = IDXGISwapChain_Present(gpSwap, 1, 0);
        if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) {
            /* (driver update / GPU reset): build it all again, GDI meanwhile */
            vPlatLog("device lost (0x%08lx): recreating", hr);
            vD3DRelease();
            gbD3D = bD3DInit(ghPlatWnd);
            if (!gbD3D)
                vD3DRelease();
        }
    }
    return 1;
}

/* GDI fallback: the frame scaled 4:3 into the window, black bars */
void vPlatGdiPresent(HDC hFrameDc)
{
    RECT rc;
    HDC hDc;
    int w, h, tw, th;
    if (!ghPlatWnd || !hFrameDc)
        return;                 /* (start-up: no window / frame buffer yet) */
    GetClientRect(ghPlatWnd, &rc);
    w = rc.right;
    h = rc.bottom;
    th = h;
    tw = th * giFbW / 480;
    if (tw > w) {
        tw = w;
        th = tw * 480 / giFbW;
    }
    if (gDisp.iShape == 1) {    /* 4:3 TV: fill the output */
        tw = w;
        th = h;
    }
    hDc = GetDC(ghPlatWnd);
    PatBlt(hDc, 0, 0, (w - tw) / 2, h, BLACKNESS);
    PatBlt(hDc, (w + tw) / 2, 0, w, h, BLACKNESS);
    PatBlt(hDc, 0, 0, w, (h - th) / 2, BLACKNESS);
    PatBlt(hDc, 0, (h + th) / 2, w, h, BLACKNESS);
    SetStretchBltMode(hDc, HALFTONE);
    StretchBlt(hDc, (w - tw) / 2, (h - th) / 2, tw, th, hFrameDc, 0, 0, giFbW, 480, SRCCOPY);
    ReleaseDC(ghPlatWnd, hDc);
}

/* ================================================================================================
   Controllers (SDL3)
   ================================================================================================ */
#define PAD_MAX 8
#define PADB_LT 100             /* triggers as buttons */
#define PADB_RT 101

typedef struct Pad {
    SDL_JoystickID id;
    SDL_Gamepad *pGamepad;      /* a known pad layout */
    SDL_Joystick *pJoy;         /* else a raw joystick (arcade encoders) */
    int iPolls;                 /* polls since it was opened */
    int iTrigStuck;             /* bit 0 LT, 1 RT: "pressed" since it was opened (an axis resting at full
                                   tilt that the layout calls a trigger): ignored until it lets go */
} Pad;

static Pad gPads[PAD_MAX];
static int giPads;
static int gbSdlPads;
static int gbSwapPads;
static void vLoadPadMappings(void);
static SDL_JoystickID giVJoy;

/* mapping per player: A-F, start, coin; gamepad button enum or raw button, -1 none */
int giPadMap[2][8] = {
    { SDL_GAMEPAD_BUTTON_WEST, SDL_GAMEPAD_BUTTON_NORTH, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER,
      SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST, PADB_RT, SDL_GAMEPAD_BUTTON_START, SDL_GAMEPAD_BUTTON_BACK },
    { SDL_GAMEPAD_BUTTON_WEST, SDL_GAMEPAD_BUTTON_NORTH, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER,
      SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST, PADB_RT, SDL_GAMEPAD_BUTTON_START, SDL_GAMEPAD_BUTTON_BACK },
};

void vPlatSetPadSwap(int bSwap)
{
    gbSwapPads = bSwap;
}

/* controllers keep their slot (player 1 / 2 ...) while connected; a new one takes the first free
   slot.  giPads = number of slots in use (highest used + 1). */
static void vRescanPads(void)
{
    int n = 0, i, k;
    SDL_JoystickID *ids = SDL_GetJoysticks(&n);
    if (!ids)
        return;
    for (i = 0; i < PAD_MAX; i++) {
        if (!gPads[i].pGamepad && !gPads[i].pJoy)
            continue;
        for (k = 0; k < n; k++)
            if (ids[k] == gPads[i].id)
                break;
        if (k == n) {           /* unplugged */
            if (gPads[i].pGamepad)
                SDL_CloseGamepad(gPads[i].pGamepad);
            else
                SDL_CloseJoystick(gPads[i].pJoy);
            memset(&gPads[i], 0, sizeof(Pad));
        }
    }
    for (k = 0; k < n; k++) {
        int iFree = -1;
        for (i = 0; i < PAD_MAX; i++) {
            if ((gPads[i].pGamepad || gPads[i].pJoy) && gPads[i].id == ids[k])
                break;
            if (iFree < 0 && !gPads[i].pGamepad && !gPads[i].pJoy)
                iFree = i;
        }
        if (i < PAD_MAX || iFree < 0)
            continue;
        gPads[iFree].id = ids[k];
        if (SDL_IsGamepad(ids[k]))
            gPads[iFree].pGamepad = SDL_OpenGamepad(ids[k]);
        else
            gPads[iFree].pJoy = SDL_OpenJoystick(ids[k]);
        {
            /* (what was plugged in, for the log: name, GUID, known layout or raw) */
            char szGuid[40];
            SDL_Joystick *j = gPads[iFree].pGamepad ? SDL_GetGamepadJoystick(gPads[iFree].pGamepad) : gPads[iFree].pJoy;
            SDL_GUIDToString(SDL_GetJoystickGUIDForID(ids[k]), szGuid, sizeof(szGuid));
            vPlatLog("controller %d: '%s' guid %s %s, %d axes %d buttons %d hats", iFree + 1,
                SDL_GetJoystickNameForID(ids[k]) ? SDL_GetJoystickNameForID(ids[k]) : "?", szGuid,
                gPads[iFree].pGamepad ? "KNOWN LAYOUT" : "RAW (no layout known)",
                j ? SDL_GetNumJoystickAxes(j) : -1, j ? SDL_GetNumJoystickButtons(j) : -1, j ? SDL_GetNumJoystickHats(j) : -1);
            if (gPads[iFree].pGamepad) {
                char *m = SDL_GetGamepadMapping(gPads[iFree].pGamepad);
                vPlatLog("controller %d layout: %s", iFree + 1, m ? m : "?");
                SDL_free(m);
            }
        }
    }
    SDL_free(ids);
    giPads = 0;
    for (i = 0; i < PAD_MAX; i++)
        if (gPads[i].pGamepad || gPads[i].pJoy)
            giPads = i + 1;
}

/* once per tick: poll the controllers (no SDL window, so no event pump: update and rescan) */
void vPlatPollPads(void)
{
    static DWORD dwLastScan;
    if (!gbSdlPads)
        return;
    if (giVJoy) {
        /* arrows: axes (left/right X reversed on purpose: up/down on axis 0); Z..P: buttons */
        static SDL_Joystick *v;
        static const int aiK[10] = { 'Z', 'X', 'C', 'V', 'B', 'N', 'M', 'K', 'L', 'P' };
        int k;
        if (!v) v = SDL_OpenJoystick(giVJoy);
        if (v) {
            SDL_SetJoystickVirtualAxis(v, 0, (GetAsyncKeyState(VK_UP) & 0x8000) ? -32768 : (GetAsyncKeyState(VK_DOWN) & 0x8000) ? 32767 : 0);
            SDL_SetJoystickVirtualAxis(v, 1, (GetAsyncKeyState(VK_LEFT) & 0x8000) ? -32768 : (GetAsyncKeyState(VK_RIGHT) & 0x8000) ? 32767 : 0);
            for (k = 0; k < 10; k++)
                SDL_SetJoystickVirtualButton(v, k, (GetAsyncKeyState(aiK[k]) & 0x8000) != 0);
        }
    }
    SDL_UpdateJoysticks();
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);  /* (nobody reads SDL's event queue) */
    {
        /* the first second after a controller is opened: a trigger already "pressed" is an axis resting
           at full tilt (some arcade sticks / encoders) - ignored until it is seen released, else it
           holds a button down forever (the menu could not take a button, setup never started) */
        int i, t;
        for (i = 0; i < PAD_MAX; i++) {
            Pad *p = &gPads[i];
            SDL_Joystick *j;
            if (!p->pGamepad && !p->pJoy)
                continue;
            if (p->pGamepad)
                for (t = 0; t < 2; t++) {
                    int v = SDL_GetGamepadAxis(p->pGamepad, t ? SDL_GAMEPAD_AXIS_RIGHT_TRIGGER : SDL_GAMEPAD_AXIS_LEFT_TRIGGER);
                    if (p->iPolls < 30 && v > 16000)
                        p->iTrigStuck |= 1 << t;
                    else if (v < 8000)
                        p->iTrigStuck &= ~(1 << t);
                }
            j = p->pGamepad ? SDL_GetGamepadJoystick(p->pGamepad) : p->pJoy;
            if (j && i < 2) {
                /* what the controller sends: each button / hat / big axis change, for the log */
                static Uint32 adwLastB[2];
                static Uint8 acLastH[2];
                static signed char acLastA[2][8];
                static int iLogged;
                Uint32 bits = 0;
                int b, a;
                Uint8 h = SDL_GetNumJoystickHats(j) > 0 ? SDL_GetJoystickHat(j, 0) : 0;
                for (b = 0; b < SDL_GetNumJoystickButtons(j) && b < 32; b++)
                    if (SDL_GetJoystickButton(j, b))
                        bits |= 1u << b;
                for (a = 0; a < SDL_GetNumJoystickAxes(j) && a < 8; a++) {
                    int v = SDL_GetJoystickAxis(j, a);
                    signed char z = v < -16000 ? -1 : v > 16000 ? 1 : 0;
                    if (z != acLastA[i][a] && iLogged < 300 && p->iPolls > 0) {
                        iLogged++;
                        vPlatLog("controller %d: axis %d %s (%d)", i + 1, a, z < 0 ? "-" : z > 0 ? "+" : "back to middle", v);
                    }
                    acLastA[i][a] = z;
                }
                if ((bits != adwLastB[i] || h != acLastH[i]) && iLogged < 300 && p->iPolls > 0) {
                    char sz[160];
                    int n = snprintf(sz, sizeof(sz), "controller %d: buttons held", i + 1);
                    iLogged++;
                    for (b = 0; b < 32 && n < 140; b++)
                        if (bits & (1u << b))
                            n += snprintf(sz + n, sizeof(sz) - n, " %d", b);
                    if (h)
                        n += snprintf(sz + n, sizeof(sz) - n, ", hat %d", h);
                    vPlatLog("%s", sz);
                }
                adwLastB[i] = bits;
                acLastH[i] = h;
            }
            if (++p->iPolls == 60 && j) {
                char sz[256];
                int a, n = 0;
                n += snprintf(sz + n, sizeof(sz) - n, "controller %d at rest: axes", i + 1);
                for (a = 0; a < SDL_GetNumJoystickAxes(j) && a < 8 && n < 200; a++)
                    n += snprintf(sz + n, sizeof(sz) - n, " %d", SDL_GetJoystickAxis(j, a));
                n += snprintf(sz + n, sizeof(sz) - n, ", buttons held");
                for (a = 0; a < SDL_GetNumJoystickButtons(j) && a < 32 && n < 240; a++)
                    if (SDL_GetJoystickButton(j, a))
                        n += snprintf(sz + n, sizeof(sz) - n, " %d", a);
                if (p->iTrigStuck)
                    n += snprintf(sz + n, sizeof(sz) - n, ", trigger axis at full tilt ignored (%s%s)",
                                  (p->iTrigStuck & 1) ? "LT" : "", (p->iTrigStuck & 2) ? " RT" : "");
                vPlatLog("%s", sz);
            }
        }
    }
    if (GetTickCount() - dwLastScan > 1000) {
        dwLastScan = GetTickCount();
        vRescanPads();
    }
}

static Pad *pPadFor(int iPlayer);
static void vRescanPads(void);

/* button layouts: the community database of ~2000 controllers (gamecontrollerdb.txt) and the ones
   set up in the operator menu (controller_map.txt), both next to the exe */
static void vLoadPadMappings(void)
{
    char sz[MAX_PATH + 40];
    int n;
    sprintf(sz, "%s\\gamecontrollerdb.txt", gszCurrentDirectory);
    n = SDL_AddGamepadMappingsFromFile(sz);
    vPlatLog("controller layouts: %d from gamecontrollerdb.txt", n);
    sprintf(sz, "%s\\controller_map.txt", gszCurrentDirectory);
    n = SDL_AddGamepadMappingsFromFile(sz);
    if (n > 0)
        vPlatLog("controller layouts: %d set up in the operator menu", n);
}

/* ---- controller setup (operator menu): learn a controller by pressing each control once ---- */
static SDL_Joystick *pRawJoy(Pad *p)
{
    return p->pGamepad ? SDL_GetGamepadJoystick(p->pGamepad) : p->pJoy;
}

static Sint16 gashRest[2][16];
static int giLearnSettle[2];    /* polls left to take the axes' resting values */

/* the controls at rest (axes' resting values: triggers rest at one end) */
void vPlatPadLearnStart(int iPlayer)
{
    Pad *p = pPadFor(iPlayer);
    SDL_Joystick *j;
    int a;
    memset(gashRest[iPlayer & 1], 0, sizeof(gashRest[0]));
    giLearnSettle[iPlayer & 1] = 15;    /* (the resting values are taken over the next ticks too) */
    if (!p || !(j = pRawJoy(p)))
        return;
    for (a = 0; a < 16 && a < SDL_GetNumJoystickAxes(j); a++)
        gashRest[iPlayer & 1][a] = SDL_GetJoystickAxis(j, a);
}

/* the control held right now, as an SDL mapping element ("b3", "h0.4", "-a1", "a5"); 0 = none */
int iPlatPadLearnRead(int iPlayer, char *szOut, int iLen)
{
    Pad *p = pPadFor(iPlayer);
    SDL_Joystick *j;
    int b, h, a;
    if (!p || !(j = pRawJoy(p)))
        return 0;
    if (giLearnSettle[iPlayer & 1] > 0) {
        giLearnSettle[iPlayer & 1]--;
        for (a = 0; a < 16 && a < SDL_GetNumJoystickAxes(j); a++)
            gashRest[iPlayer & 1][a] = SDL_GetJoystickAxis(j, a);
        return 1;               /* (counts as held: the first control is taken after this) */
    }
    for (b = 0; b < SDL_GetNumJoystickButtons(j) && b < 64; b++)
        if (SDL_GetJoystickButton(j, b)) {
            snprintf(szOut, iLen, "b%d", b);
            return 1;
        }
    for (h = 0; h < SDL_GetNumJoystickHats(j) && h < 4; h++) {
        Uint8 v = SDL_GetJoystickHat(j, h);
        if (v == SDL_HAT_UP || v == SDL_HAT_DOWN || v == SDL_HAT_LEFT || v == SDL_HAT_RIGHT) {
            snprintf(szOut, iLen, "h%d.%d", h, v);
            return 1;
        }
    }
    for (a = 0; a < SDL_GetNumJoystickAxes(j) && a < 16; a++) {
        int v = SDL_GetJoystickAxis(j, a), r = gashRest[iPlayer & 1][a];
        if (abs(v - r) < 20000)
            continue;
        if (r < -16000)
            snprintf(szOut, iLen, "a%d", a);            /* (a trigger resting at one end) */
        else if (r > 16000)
            snprintf(szOut, iLen, "a%d~", a);
        else
            snprintf(szOut, iLen, "%ca%d", v > r ? '+' : '-', a);
        return 1;
    }
    return 0;
}

/* the learnt controls (up, down, left, right, A-F, start, coin; "" = not set) become this
   controller's layout: SDL mapping (game buttons on the default pad buttons), saved to
   controller_map.txt, the controller reopened with it */
void vPlatPadLearnApply(int iPlayer, char aszEl[12][16])
{
    static const char *aszTarget[12] = { "dpup", "dpdown", "dpleft", "dpright", "x", "y", "rightshoulder",
        "a", "b", "righttrigger", "start", "back" };
    Pad *p = pPadFor(iPlayer);
    SDL_Joystick *j;
    char szMap[1024], szGuid[40], szFile[MAX_PATH + 40], szName[64];
    const char *n;
    int k, i;
    FILE *f;
    if (!p || !(j = pRawJoy(p)))
        return;
    for (k = 0; k < 12 && !aszEl[k][0]; k++)
        ;
    if (k == 12) {
        vPlatLog("controller setup: nothing was pressed - layout left as it was");
        return;                 /* (all skipped: an empty layout would leave the controller with no controls) */
    }
    SDL_GUIDToString(SDL_GetJoystickGUID(j), szGuid, sizeof(szGuid));
    n = SDL_GetJoystickName(j);
    for (i = 0; n && n[i] && i < 60; i++)
        szName[i] = n[i] == ',' ? ' ' : n[i];
    szName[i] = 0;
    snprintf(szMap, sizeof(szMap), "%s,%s,", szGuid, szName[0] ? szName : "Arcade controller");
    for (k = 0; k < 12; k++)
        if (aszEl[k][0])
            snprintf(szMap + strlen(szMap), sizeof(szMap) - strlen(szMap), "%s:%s,", aszTarget[k], aszEl[k]);
    strcat(szMap, "platform:Windows,");
    if (SDL_AddGamepadMapping(szMap) < 0)
        vPlatLog("controller setup: mapping refused: %s", SDL_GetError());
    vPlatLog("controller setup: %s", szMap);
    /* controller_map.txt: this GUID's line replaced */
    sprintf(szFile, "%s\\controller_map.txt", gszCurrentDirectory);
    {
        char *pOld = NULL, line[1100];
        size_t len = 0;
        FILE *in = fopen(szFile, "r");
        if (in) {
            while (fgets(line, sizeof(line), in))
                if (strncmp(line, szGuid, strlen(szGuid)) != 0) {
                    size_t l = strlen(line);
                    pOld = realloc(pOld, len + l + 1);
                    memcpy(pOld + len, line, l + 1);
                    len += l;
                }
            fclose(in);
        }
        if ((f = fopen(szFile, "w"))) {
            if (pOld)
                fputs(pOld, f);
            fprintf(f, "%s\n", szMap);
            fclose(f);
        }
        free(pOld);
    }
    /* reopen every controller (this one now with its layout) */
    for (i = 0; i < PAD_MAX; i++) {
        if (gPads[i].pGamepad)
            SDL_CloseGamepad(gPads[i].pGamepad);
        else if (gPads[i].pJoy)
            SDL_CloseJoystick(gPads[i].pJoy);
        memset(&gPads[i], 0, sizeof(Pad));
    }
    vRescanPads();
    /* the game buttons on the pad buttons the layout used */
    {
        static const int aiDef[8] = { SDL_GAMEPAD_BUTTON_WEST, SDL_GAMEPAD_BUTTON_NORTH, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER,
            SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST, PADB_RT, SDL_GAMEPAD_BUTTON_START, SDL_GAMEPAD_BUTTON_BACK };
        for (k = 0; k < 8; k++)
            giPadMap[iPlayer & 1][k] = aiDef[k];
    }
}

static Pad *pPadFor(int iPlayer)
{
    int i = (iPlayer & 1) ^ (gbSwapPads ? 1 : 0);
    return (gPads[i].pGamepad || gPads[i].pJoy) ? &gPads[i] : NULL;
}

#define PADB_RAW 200          /* 200 + n: the controller's own button n, whatever its layout says */

static int bPadButton(Pad *p, int b)
{
    if (b < 0)
        return 0;
    if (b >= PADB_RAW) {
        SDL_Joystick *j = p->pGamepad ? SDL_GetGamepadJoystick(p->pGamepad) : p->pJoy;
        return j && SDL_GetJoystickButton(j, b - PADB_RAW);
    }
    if (p->pGamepad) {
        if (b == PADB_LT)
            return !(p->iTrigStuck & 1) && SDL_GetGamepadAxis(p->pGamepad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > 16000;
        if (b == PADB_RT)
            return !(p->iTrigStuck & 2) && SDL_GetGamepadAxis(p->pGamepad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > 16000;
        return SDL_GetGamepadButton(p->pGamepad, (SDL_GamepadButton)b);
    }
    return b < 100 && SDL_GetJoystickButton(p->pJoy, b);
}

/* directions of player iPlayer's controller: bit 0 left, 1 right, 2 up, 3 down */
static int iPadDirs(Pad *p)
{
    int d = 0;
    if (p->pGamepad) {
        Sint16 x = SDL_GetGamepadAxis(p->pGamepad, SDL_GAMEPAD_AXIS_LEFTX);
        Sint16 y = SDL_GetGamepadAxis(p->pGamepad, SDL_GAMEPAD_AXIS_LEFTY);
        if (SDL_GetGamepadButton(p->pGamepad, SDL_GAMEPAD_BUTTON_DPAD_LEFT) || x < -16000) d |= 1;
        if (SDL_GetGamepadButton(p->pGamepad, SDL_GAMEPAD_BUTTON_DPAD_RIGHT) || x > 16000) d |= 2;
        if (SDL_GetGamepadButton(p->pGamepad, SDL_GAMEPAD_BUTTON_DPAD_UP) || y < -16000) d |= 4;
        if (SDL_GetGamepadButton(p->pGamepad, SDL_GAMEPAD_BUTTON_DPAD_DOWN) || y > 16000) d |= 8;
        {
            /* (a hat the layout left out) */
            SDL_Joystick *j = SDL_GetGamepadJoystick(p->pGamepad);
            Uint8 hat = (j && SDL_GetNumJoystickHats(j) > 0) ? SDL_GetJoystickHat(j, 0) : 0;
            if (hat & SDL_HAT_LEFT) d |= 1;
            if (hat & SDL_HAT_RIGHT) d |= 2;
            if (hat & SDL_HAT_UP) d |= 4;
            if (hat & SDL_HAT_DOWN) d |= 8;
        }
    } else {
        Sint16 x = SDL_GetNumJoystickAxes(p->pJoy) > 0 ? SDL_GetJoystickAxis(p->pJoy, 0) : 0;
        Sint16 y = SDL_GetNumJoystickAxes(p->pJoy) > 1 ? SDL_GetJoystickAxis(p->pJoy, 1) : 0;
        Uint8 hat = SDL_GetNumJoystickHats(p->pJoy) > 0 ? SDL_GetJoystickHat(p->pJoy, 0) : 0;
        if ((hat & SDL_HAT_LEFT) || x < -16000) d |= 1;
        if ((hat & SDL_HAT_RIGHT) || x > 16000) d |= 2;
        if ((hat & SDL_HAT_UP) || y < -16000) d |= 4;
        if ((hat & SDL_HAT_DOWN) || y > 16000) d |= 8;
    }
    return d;
}

/* the engine input word of player iPlayer's controller (input.c); bUnflipped as in
   iTranslateKeyPress: left = back */
int iPlatPadInput(int iPlayer, int bUnflipped)
{
    Pad *p = pPadFor(iPlayer);
    int iIn = 0, d, k;
    if (!p)
        return 0;
    d = iPadDirs(p);
    if (d & 1) iIn |= bUnflipped ? 0x001 : 0x002;
    if (d & 2) iIn |= bUnflipped ? 0x002 : 0x001;
    if (d & 4) iIn |= 0x004;
    if (d & 8) iIn |= 0x008;
    for (k = 0; k < 6; k++)
        if (bPadButton(p, giPadMap[iPlayer & 1][k]))
            iIn |= 0x010 << k;
    if (bPadButton(p, giPadMap[iPlayer & 1][6]))
        iIn |= 0x400;
    return iIn;
}

/* raw state for the arcade layer: start / coin / directions (menu) of player iPlayer */
int bPlatPadStart(int iPlayer)
{
    Pad *p = pPadFor(iPlayer);
    return p && bPadButton(p, giPadMap[iPlayer & 1][6]);
}

int bPlatPadCoin(int iPlayer)
{
    Pad *p = pPadFor(iPlayer);
    return p && bPadButton(p, giPadMap[iPlayer & 1][7]);
}

int iPlatPadCount(void)
{
    int i, n = 0;
    for (i = 0; i < PAD_MAX; i++)
        if (gPads[i].pGamepad || gPads[i].pJoy)
            n++;
    return n;
}

const char *szPlatPadName(int iPlayer)
{
    Pad *p = pPadFor(iPlayer);
    if (!p)
        return "NONE";
    return p->pGamepad ? SDL_GetGamepadName(p->pGamepad) : SDL_GetJoystickName(p->pJoy);
}

/* operator menu input test: what player iPlayer's controller sends right now */
void vPlatPadDebug(int iPlayer, char *sz, int iLen)
{
    Pad *p = pPadFor(iPlayer);
    SDL_Joystick *j;
    int n = 0, a, b;
    sz[0] = 0;
    if (!p || !(j = p->pGamepad ? SDL_GetGamepadJoystick(p->pGamepad) : p->pJoy))
        return;
    n += snprintf(sz + n, iLen - n, "%s  AXES", p->pGamepad ? "LAYOUT" : "RAW");
    for (a = 0; a < SDL_GetNumJoystickAxes(j) && a < 6 && n < iLen - 8; a++)
        n += snprintf(sz + n, iLen - n, " %d", SDL_GetJoystickAxis(j, a) / 328);
    if (SDL_GetNumJoystickHats(j) > 0 && n < iLen - 8)
        n += snprintf(sz + n, iLen - n, "  HAT %d", SDL_GetJoystickHat(j, 0));
    n += snprintf(sz + n, iLen - n, "  BUTTONS");
    for (b = 0; b < SDL_GetNumJoystickButtons(j) && b < 32 && n < iLen - 4; b++)
        if (SDL_GetJoystickButton(j, b))
            n += snprintf(sz + n, iLen - n, " %d", b + 1);
}

/* button configuration: the first button held on player iPlayer's controller, -1 none */
int iPlatPadAnyButton(int iPlayer)
{
    Pad *p = pPadFor(iPlayer);
    int b, n;
    if (!p)
        return -1;
    if (p->pGamepad) {
        for (b = 0; b < SDL_GAMEPAD_BUTTON_COUNT; b++) {
            if (b >= SDL_GAMEPAD_BUTTON_DPAD_UP && b <= SDL_GAMEPAD_BUTTON_DPAD_RIGHT)
                continue;
            if (SDL_GetGamepadButton(p->pGamepad, (SDL_GamepadButton)b))
                return b;
        }
        if (bPadButton(p, PADB_LT)) return PADB_LT;
        if (bPadButton(p, PADB_RT)) return PADB_RT;
        {
            /* a button the layout doesn't know (arcade sticks: SDL's guess at a layout may leave
               buttons out): taken as the controller's own button number */
            SDL_Joystick *j = SDL_GetGamepadJoystick(p->pGamepad);
            n = j ? SDL_GetNumJoystickButtons(j) : 0;
            for (b = 0; b < n && b < 50; b++)
                if (SDL_GetJoystickButton(j, b))
                    return PADB_RAW + b;
        }
        return -1;
    }
    n = SDL_GetNumJoystickButtons(p->pJoy);
    for (b = 0; b < n && b < 100; b++)
        if (SDL_GetJoystickButton(p->pJoy, b))
            return b;
    return -1;
}

const char *szPlatPadButtonName(int iPlayer, int b)
{
    static char sz[32];
    Pad *p = pPadFor(iPlayer);
    if (b < 0)
        return "-";
    if (b == PADB_LT) return "LT";
    if (b == PADB_RT) return "RT";
    if (b >= PADB_RAW) {
        sprintf(sz, "BUTTON %d", b - PADB_RAW + 1);
        return sz;
    }
    if (p && p->pJoy) {
        sprintf(sz, "BUTTON %d", b + 1);
        return sz;
    }
    switch (b) {
    case SDL_GAMEPAD_BUTTON_SOUTH: return "A / CROSS";
    case SDL_GAMEPAD_BUTTON_EAST: return "B / CIRCLE";
    case SDL_GAMEPAD_BUTTON_WEST: return "X / SQUARE";
    case SDL_GAMEPAD_BUTTON_NORTH: return "Y / TRIANGLE";
    case SDL_GAMEPAD_BUTTON_BACK: return "BACK / SELECT";
    case SDL_GAMEPAD_BUTTON_GUIDE: return "GUIDE";
    case SDL_GAMEPAD_BUTTON_START: return "START";
    case SDL_GAMEPAD_BUTTON_LEFT_STICK: return "L3";
    case SDL_GAMEPAD_BUTTON_RIGHT_STICK: return "R3";
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: return "LB / L1";
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: return "RB / R1";
    default:
        sprintf(sz, "BUTTON %d", b);
        return sz;
    }
}

/* ================================================================================================
   Start-up / shutdown
   ================================================================================================ */
int iSndInit(void);
void vSndShutdown(void);
static int gbSdl;

/* before the window exists: SDL (audio, controllers) */
void vPlatInitSdl(void)
{
    if (gbSdl)
        return;
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    /* no SDL event loop here (the engine owns the window): use the polled drivers (XInput,
       Windows.Gaming.Input, DirectInput) and SDL's own joystick thread for hot-plug */
    SDL_SetHint(SDL_HINT_JOYSTICK_RAWINPUT, "0");
    SDL_SetHint(SDL_HINT_JOYSTICK_THREAD, "1");
    if (!SDL_Init(0)) {
        vPlatLog("SDL_Init failed: %s", SDL_GetError());
        return;
    }
    gbSdl = 1;
    if (SDL_InitSubSystem(SDL_INIT_GAMEPAD)) {
        gbSdlPads = 1;
        vLoadPadMappings();
        if (getenv("TD_VJOY")) {
            /* (test: a raw "arcade encoder" with no known layout, driven from the keyboard) */
            SDL_VirtualJoystickDesc d;
            SDL_INIT_INTERFACE(&d);
            d.type = SDL_JOYSTICK_TYPE_UNKNOWN;
            d.naxes = 2;
            d.nbuttons = 10;
            d.nhats = 1;
            d.vendor_id = 0x1234;
            d.product_id = 0x5678;
            d.name = "Test Encoder";
            giVJoy = SDL_AttachVirtualJoystick(&d);
            vPlatLog("test: virtual joystick %u", (unsigned)giVJoy);
        }
        vRescanPads();
    } else {
        vPlatLog("SDL gamepads unavailable: %s", SDL_GetError());
    }
}

/* after the window exists: the presenter */
void vPlatInitDisplay(HWND hWnd, int bFull)
{
    ghPlatWnd = hWnd;
    vPlatWindowStyle(hWnd, bFull);
    gbD3D = bD3DInit(hWnd);
    if (!gbD3D) {
        vD3DRelease();
        vPlatLog("Direct3D 11 presenter unavailable: drawing with GDI");
    }
}

void vPlatShutdown(void)
{
    int i;
    vD3DRelease();
    vRestoreDisplayMode();
    for (i = 0; i < PAD_MAX; i++) {
        if (gPads[i].pGamepad)
            SDL_CloseGamepad(gPads[i].pGamepad);
        else if (gPads[i].pJoy)
            SDL_CloseJoystick(gPads[i].pJoy);
        memset(&gPads[i], 0, sizeof(Pad));
    }
    giPads = 0;
    vSndShutdown();
    if (gbSdl)
        SDL_Quit();
    gbSdl = 0;
}
