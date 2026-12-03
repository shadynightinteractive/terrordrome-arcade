/*
 * video.c - TERRORDROME ARCADE: looping MP4 (or any format Windows can decode: MP4/H.264, HEVC with
 * the extension, WMV, AVI ...) for the title / attract screens, decoded with Windows Media
 * Foundation.  Frames are scaled into the game's 640x480 frame buffer (so they go through the CRT
 * like everything else).  Sound of the video is not played (the game's music keeps playing).
 */
#define COBJMACROS
#include "kgt.h"
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>

#define gpFrameBits BSS(void *, gpFrameBits)

void vPlatLog(const char *szFmt, ...);

static IMFSourceReader *gpReader;
static int gbMF;
static int giVidW, giVidH, giVidStride, giVidShowH;
static int giVidFmt;                /* 0 RGB32, 1 NV12, 2 I420, 3 YUY2 (what the decoder really gives) */
static BYTE *gpVidFrame;            /* frame shown, BGRA, top-down */
static BYTE *gpVidPend;             /* next frame, decoded ahead */
static int gbPending;
static LONGLONG gllPendTs;          /* its time stamp (100 ns) */
static int gbLooped;                /* the pending frame is the first after a rewind */
static LONGLONG gllClock;           /* playback clock (100 ns) */
static DWORD gdwLastMs;
static int gbHaveFrame;
static char gszOpen[MAX_PATH];

static void vVideoCloseReader(void)
{
    if (gpReader)
        IMFSourceReader_Release(gpReader);
    gpReader = NULL;
    gbHaveFrame = 0;
    gszOpen[0] = 0;
}

static int bVideoOpen(const char *szFile)
{
    WCHAR wsz[MAX_PATH];
    IMFAttributes *pAttr = NULL;
    IMFMediaType *pType = NULL;
    HRESULT hr;
    UINT64 uSize = 0;
    UINT32 uStride = 0;

    if (!gbMF) {
        if (FAILED(CoInitializeEx(NULL, COINIT_MULTITHREADED | COINIT_DISABLE_OLE1DDE))) {
            /* already initialised in another mode: fine */
        }
        if (FAILED(MFStartup(MF_VERSION, MFSTARTUP_LITE))) {
            vPlatLog("Media Foundation not available");
            return 0;
        }
        gbMF = 1;
    }
    vVideoCloseReader();
    MultiByteToWideChar(CP_ACP, 0, szFile, -1, wsz, MAX_PATH);
    if (FAILED(MFCreateAttributes(&pAttr, 2)))
        return 0;
    IMFAttributes_SetUINT32(pAttr, &MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
    hr = MFCreateSourceReaderFromURL(wsz, pAttr, &gpReader);
    IMFAttributes_Release(pAttr);
    if (FAILED(hr)) {
        vPlatLog("video: cannot open %s (0x%08lx)", szFile, hr);
        gpReader = NULL;
        return 0;
    }
    IMFSourceReader_SetStreamSelection(gpReader, (DWORD)MF_SOURCE_READER_ALL_STREAMS, FALSE);
    IMFSourceReader_SetStreamSelection(gpReader, (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, TRUE);
    if (FAILED(MFCreateMediaType(&pType))) {
        vVideoCloseReader();
        return 0;
    }
    IMFMediaType_SetGUID(pType, &MF_MT_MAJOR_TYPE, &MFMediaType_Video);
    IMFMediaType_SetGUID(pType, &MF_MT_SUBTYPE, &MFVideoFormat_RGB32);
    hr = IMFSourceReader_SetCurrentMediaType(gpReader, (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, NULL, pType);
    IMFMediaType_Release(pType);
    if (FAILED(hr)) {
        vPlatLog("video: no RGB32 output for %s (0x%08lx)", szFile, hr);
        vVideoCloseReader();
        return 0;
    }
    if (FAILED(IMFSourceReader_GetCurrentMediaType(gpReader, (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, &pType))) {
        vVideoCloseReader();
        return 0;
    }
    IMFMediaType_GetUINT64(pType, &MF_MT_FRAME_SIZE, &uSize);
    {
        GUID sub;
        giVidFmt = 0;
        if (SUCCEEDED(IMFMediaType_GetGUID(pType, &MF_MT_SUBTYPE, &sub))) {
            if (IsEqualGUID(&sub, &MFVideoFormat_NV12)) giVidFmt = 1;
            else if (IsEqualGUID(&sub, &MFVideoFormat_I420) || IsEqualGUID(&sub, &MFVideoFormat_IYUV)) giVidFmt = 2;
            else if (IsEqualGUID(&sub, &MFVideoFormat_YUY2)) giVidFmt = 3;
            else if (!IsEqualGUID(&sub, &MFVideoFormat_RGB32) && !IsEqualGUID(&sub, &MFVideoFormat_ARGB32)) {
                vPlatLog("video: unsupported decoder output format");
                IMFMediaType_Release(pType);
                vVideoCloseReader();
                return 0;
            }
        }
    }
    giVidW = (int)(uSize >> 32);
    giVidH = (int)(uSize & 0xffffffff);
    if (SUCCEEDED(IMFMediaType_GetUINT32(pType, &MF_MT_DEFAULT_STRIDE, &uStride)))
        giVidStride = (int)uStride;
    else
        giVidStride = giVidFmt == 0 ? giVidW * 4 : (giVidFmt == 3 ? giVidW * 2 : giVidW);
    IMFMediaType_Release(pType);
    giVidShowH = giVidH;
    if (giVidH == 1088 && giVidW == 1920)
        giVidShowH = 1080;      /* H.264 decoders pad 1080p to 1088 rows */
    if (giVidW <= 0 || giVidH <= 0 || giVidW > 8192 || giVidH > 8192) {
        vVideoCloseReader();
        return 0;
    }
    free(gpVidFrame);
    free(gpVidPend);
    gpVidFrame = (BYTE *)malloc((size_t)giVidW * giVidH * 4);
    gpVidPend = (BYTE *)malloc((size_t)giVidW * giVidH * 4);
    gbPending = 0;
    if (!gpVidFrame || !gpVidPend) {
        vVideoCloseReader();
        return 0;
    }
    strncpy(gszOpen, szFile, MAX_PATH - 1);
    gllClock = 0;
    gdwLastMs = GetTickCount();
    return 1;
}

static void vRewind(void)
{
    PROPVARIANT pv;
    PropVariantInit(&pv);
    pv.vt = VT_I8;
    pv.hVal.QuadPart = 0;
    IMFSourceReader_SetCurrentPosition(gpReader, &GUID_NULL, &pv);
}

static BYTE bClamp(int v) { return (BYTE)(v < 0 ? 0 : (v > 255 ? 255 : v)); }

/* one decoded frame -> BGRA top-down in pDst (RGB32 as it is; NV12 / I420 / YUY2 converted, BT.601) */
static void vConvertFrame(const BYTE *pData, DWORD dwLen, BYTE *pDst)
{
    int x, y, w = giVidW, h = giVidH;
    int iStride = giVidStride, iAbs = iStride < 0 ? -iStride : iStride;
    if (giVidFmt == 0) {
        if (iAbs < w * 4)
            iAbs = w * 4;       /* (some decoders report the stride in pixels) */
        for (y = 0; y < h; y++) {
            /* a negative stride means bottom-up rows */
            const BYTE *pRow = iStride < 0 ? pData + (size_t)(h - 1 - y) * iAbs : pData + (size_t)y * iAbs;
            if ((size_t)(pRow - pData) + (size_t)w * 4 <= dwLen)
                memcpy(pDst + (size_t)y * w * 4, pRow, (size_t)w * 4);
        }
        return;
    }
    if (iAbs < w)
        iAbs = w;
    {
        /* the planes may be padded in height (e.g. 1088): derive it from the buffer size */
        int hp = h;
        if (giVidFmt == 1 || giVidFmt == 2) {
            int hb = (int)(dwLen * 2 / 3 / (DWORD)iAbs);
            if (hb >= h)
                hp = hb & ~1;
        }
        for (y = 0; y < h; y++) {
            BYTE *d = pDst + (size_t)y * w * 4;
            for (x = 0; x < w; x++) {
                int Y, U, V, c, r, g, b;
                if (giVidFmt == 3) {                        /* YUY2: Y0 U Y1 V */
                    const BYTE *q = pData + (size_t)y * iAbs + (x & ~1) * 2;
                    if ((size_t)(q - pData) + 4 > dwLen) return;
                    Y = q[(x & 1) * 2]; U = q[1]; V = q[3];
                } else {
                    size_t yo = (size_t)y * iAbs + x;
                    if (yo >= dwLen) return;
                    Y = pData[yo];
                    if (giVidFmt == 1) {                    /* NV12: UV interleaved, half size */
                        size_t uo = (size_t)hp * iAbs + (size_t)(y >> 1) * iAbs + (x & ~1);
                        if (uo + 1 >= dwLen) return;
                        U = pData[uo]; V = pData[uo + 1];
                    } else {                                /* I420: U plane, then V plane */
                        size_t base = (size_t)hp * iAbs, q4 = (size_t)(hp / 2) * (iAbs / 2);
                        size_t uo = base + (size_t)(y >> 1) * (iAbs / 2) + (x >> 1);
                        if (uo + q4 >= dwLen) return;
                        U = pData[uo]; V = pData[uo + q4];
                    }
                }
                c = Y - 16; U -= 128; V -= 128;
                r = (298 * c + 409 * V + 128) >> 8;
                g = (298 * c - 100 * U - 208 * V + 128) >> 8;
                b = (298 * c + 516 * U + 128) >> 8;
                d[x * 4] = bClamp(b); d[x * 4 + 1] = bClamp(g); d[x * 4 + 2] = bClamp(r); d[x * 4 + 3] = 255;
            }
        }
    }
}

/* reads the next sample into gpVidPend (gllPendTs); 0 on a hard error */

static int bReadNext(void)
{
    int iGuard = 0;
    while (iGuard++ < 4) {
        DWORD dwIdx = 0, dwFlags = 0;
        LONGLONG llTs = 0;
        IMFSample *pSample = NULL;
        HRESULT hr = IMFSourceReader_ReadSample(gpReader, (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, &dwIdx, &dwFlags, &llTs, &pSample);
        if (FAILED(hr))
            return 0;
        if (dwFlags & MF_SOURCE_READERF_ENDOFSTREAM) {
            if (pSample)
                IMFSample_Release(pSample);
            vRewind();
            gbLooped = 1;
            continue;
        }
        if (!pSample)
            continue;
        {
            IMFMediaBuffer *pBuf = NULL;
            BYTE *pData = NULL;
            DWORD dwLen = 0;
            if (SUCCEEDED(IMFSample_ConvertToContiguousBuffer(pSample, &pBuf))) {
                if (SUCCEEDED(IMFMediaBuffer_Lock(pBuf, &pData, NULL, &dwLen))) {
                    {
                        static int bLogged;
                        if (!bLogged) {
                            bLogged = 1;
                            vPlatLog("video: %dx%d stride %d format %d first buffer %lu bytes", giVidW, giVidH, giVidStride, giVidFmt, (unsigned long)dwLen);
                        }
                    }
                    vConvertFrame(pData, dwLen, gpVidPend);
                    IMFMediaBuffer_Unlock(pBuf);
                    gbPending = 1;
                    gllPendTs = llTs;
                }
                IMFMediaBuffer_Release(pBuf);
            }
            IMFSample_Release(pSample);
        }
        if (gbPending)
            return 1;
    }
    return 1;
}

/* moves the playback clock on and shows the frame that is due (decoding one ahead) */
static int bVideoAdvance(void)
{
    DWORD dwNow = GetTickCount(), dwStep = dwNow - gdwLastMs;
    int iGuard = 0;
    if (dwStep > 100)
        dwStep = 100;           /* after a pause: go on, don't race to catch up */
    gllClock += (LONGLONG)dwStep * 10000;
    gdwLastMs = dwNow;
    while (iGuard++ < 8) {
        if (!gbPending) {
            if (!bReadNext())
                return 0;
            if (!gbPending)
                break;
            if (gbLooped) {             /* looped back to the start */
                gbLooped = 0;
                gllClock = gllPendTs;
            }
        }
        if (!gbHaveFrame || gllClock >= gllPendTs) {
            BYTE *t = gpVidFrame;
            gpVidFrame = gpVidPend;
            gpVidPend = t;
            gbPending = 0;
            gbHaveFrame = 1;
            continue;
        }
        break;
    }
    return 1;
}

/* draws the current frame of szFile (opened / looped as needed) into the 640x480 frame buffer,
   letterboxed to 4:3; returns 0 if the video cannot be played */
int bVideoDraw(const char *szFile)
{
    WORD *pDst = (WORD *)gpFrameBits;
    int x, y, dw, dh, ox, oy;
    if (!pDst)
        return 0;
    if (!gpReader || strcmp(gszOpen, szFile) != 0) {
        if (!bVideoOpen(szFile))
            return 0;
    }
    if (!bVideoAdvance()) {
        vVideoCloseReader();
        return 0;
    }
    if (!gbHaveFrame)
        return 1;
    /* fit into 640x480 keeping the aspect ratio (a 16:9 video gets black bars) */
    dw = 640;
    dh = giVidShowH * 640 / giVidW;
    if (dh > 480) {
        dh = 480;
        dw = giVidW * 480 / giVidShowH;
    }
    ox = (640 - dw) / 2;
    oy = (480 - dh) / 2;
    for (y = 0; y < 480; y++) {
        WORD *d = pDst + y * giFbW + giWideOff;     /* (the 640-wide game screen in the frame) */
        if (y < oy || y >= oy + dh) {
            memset(d, 0, 640 * 2);
            continue;
        }
        {
            int sy = (y - oy) * giVidShowH / dh;
            const BYTE *s = gpVidFrame + (size_t)sy * giVidW * 4;
            for (x = 0; x < 640; x++) {
                if (x < ox || x >= ox + dw) {
                    d[x] = 0;
                } else {
                    /* box-average 2 source pixels horizontally when shrinking (cheap smoothing) */
                    int sx = (x - ox) * giVidW / dw;
                    const BYTE *px = s + sx * 4;
                    int b = px[0], g = px[1], r = px[2];
                    if (giVidW > dw && sx + 1 < giVidW) {
                        b = (b + px[4]) >> 1;
                        g = (g + px[5]) >> 1;
                        r = (r + px[6]) >> 1;
                    }
                    d[x] = (WORD)(((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3));
                }
            }
        }
    }
    return 1;
}

void vVideoStop(void)
{
    vVideoCloseReader();
}

void vVideoShutdown(void)
{
    vVideoCloseReader();
    free(gpVidFrame);
    free(gpVidPend);
    gpVidFrame = gpVidPend = NULL;
    if (gbMF)
        MFShutdown();
    gbMF = 0;
}
