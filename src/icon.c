/*
 * icon.c - ARCADE: the game's icon, made on the player's PC from the game's own title logo.
 *
 * No Terrordrome artwork is shipped, the icon included: the exe carries a plain icon of our own.
 * iIconMake() cuts the first letter (the "T") out of the TERRORDROME title logo - a picture of
 * Terrordrome_Final.KGT - and draws it in white on a blood-red glow, in 256, 48, 32 and 16 pixels, into
 * terrordrome.ico in the game folder.  The game window uses that file (vIconUse), and Install.exe puts it
 * into Terrordrome_Arcade.exe.
 */
#include "kgt.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

void vPlatLog(const char *szFmt, ...);
int iKgtDecompress(BYTE *pDst, BYTE *pSrc, int iSrcLen);

#define BIG 256

/* the letter: coverage 0..255 per pixel of a w x h picture */
static BYTE *gpLetter;
static int giLw, giLh;

static double dLetter(double x, double y)      /* bilinear */
{
    int x0 = (int)floor(x), y0 = (int)floor(y), i, j;
    double fx = x - x0, fy = y - y0, v = 0;
    for (j = 0; j < 2; j++)
        for (i = 0; i < 2; i++) {
            int xx = x0 + i, yy = y0 + j;
            double w = (i ? fx : 1 - fx) * (j ? fy : 1 - fy);
            if (xx >= 0 && yy >= 0 && xx < giLw && yy < giLh)
                v += w * gpLetter[yy * giLw + xx];
        }
    return v / 255.0;
}

/* the 256x256 master: premultiplied nothing, plain B, G, R, A */
static void vDrawMaster(BYTE *pOut)
{
    /* the letter fills a box 72 wide and 212 high in the middle (its own shape kept) */
    double dBoxH = 212, dScale = dBoxH / giLh, dW = giLw * dScale, dX0, dY0 = (BIG - dBoxH) / 2;
    int x, y, sx, sy;
    if (dW > 150) { dScale = 150.0 / giLw; dW = 150; dBoxH = giLh * dScale; dY0 = (BIG - dBoxH) / 2; }
    dX0 = (BIG - dW) / 2;
    for (y = 0; y < BIG; y++)
        for (x = 0; x < BIG; x++) {
            double r, g, b, a = 0, cov = 0, sh = 0, d, t;
            /* rounded square, corner radius 44 (4x4 samples) */
            for (sy = 0; sy < 4; sy++)
                for (sx = 0; sx < 4; sx++) {
                    double px = x + (sx + 0.5) / 4, py = y + (sy + 0.5) / 4, cx, cy;
                    cx = px < 44 ? 44 - px : (px > BIG - 44 ? px - (BIG - 44) : 0);
                    cy = py < 44 ? 44 - py : (py > BIG - 44 ? py - (BIG - 44) : 0);
                    if (cx * cx + cy * cy <= 44.0 * 44.0)
                        a += 1.0 / 16;
                    cov += dLetter((px - dX0) / dScale - 0.5, (py - dY0) / dScale - 0.5) / 16;
                    sh += dLetter((px - 6 - dX0) / dScale - 0.5, (py - 6 - dY0) / dScale - 0.5) / 16;
                }
            /* blood-red glow: bright in the middle, almost black at the corners */
            d = sqrt((x - 128.0) * (x - 128.0) + (y - 128.0) * (y - 128.0)) / 208.0;
            t = d > 1 ? 1 : d;
            r = 170 + (20 - 170) * t; g = 8 * (1 - t); b = 8 * (1 - t);
            /* the letter's shadow, then the letter */
            r *= 1 - 0.7 * sh; g *= 1 - 0.7 * sh; b *= 1 - 0.7 * sh;
            r += (245 - r) * cov; g += (245 - g) * cov; b += (240 - b) * cov;
            pOut[(y * BIG + x) * 4] = (BYTE)(b + 0.5);
            pOut[(y * BIG + x) * 4 + 1] = (BYTE)(g + 0.5);
            pOut[(y * BIG + x) * 4 + 2] = (BYTE)(r + 0.5);
            pOut[(y * BIG + x) * 4 + 3] = (BYTE)(a * 255 + 0.5);
        }
}

/* box-filtered copy of the master in n x n (n divides... or not: area weights) */
static void vShrink(const BYTE *pMaster, BYTE *pOut, int n)
{
    int x, y, c;
    for (y = 0; y < n; y++)
        for (x = 0; x < n; x++) {
            int x0 = x * BIG / n, x1 = (x + 1) * BIG / n, y0 = y * BIG / n, y1 = (y + 1) * BIG / n, xx, yy;
            double acc[4] = { 0, 0, 0, 0 }, wsum = 0;
            for (yy = y0; yy < y1; yy++)
                for (xx = x0; xx < x1; xx++) {
                    const BYTE *p = pMaster + (yy * BIG + xx) * 4;
                    double a = p[3] / 255.0;
                    acc[0] += p[0] * a; acc[1] += p[1] * a; acc[2] += p[2] * a; acc[3] += a;
                    wsum += 1;
                }
            for (c = 0; c < 3; c++)
                pOut[(y * n + x) * 4 + c] = (BYTE)(acc[3] > 0 ? acc[c] / acc[3] + 0.5 : 0);
            pOut[(y * n + x) * 4 + 3] = (BYTE)(acc[3] / wsum * 255 + 0.5);
        }
}

/*
 * pHeader: the title logo (white letters on nothing; own palette or pPalette, 256 x B, G, R, x).
 * Writes szFile (an .ico with 256, 48, 32 and 16 pixel pictures, 32 bit).  Returns 1 when written.
 */
int iIconMake(const kgtImageHeader *pHeader, const BYTE *pPalette, const char *szFile)
{
    static const int aiSize[4] = { 256, 48, 32, 16 };
    BYTE *pBuf = NULL, *pPix, *pMaster = NULL, *pSmall = NULL;
    const BYTE *pPal = pPalette;
    int w, h, x, y, x0 = -1, x1 = -1, y0, y1, i, iRet = 0;
    BYTE aLum[256];
    FILE *f;
    DWORD dwOfs;

    if (!pHeader || !pHeader->pAlloc || pHeader->iWidth < 200 || pHeader->iWidth > 2000 || pHeader->iHeight < 40 || pHeader->iHeight > 600)
        return 0;
    w = pHeader->iWidth; h = pHeader->iHeight;
    if (pHeader->iSize) {
        pBuf = (BYTE *)malloc(w * h + 0x400 + 4096);
        if (!pBuf)
            return 0;
        iKgtDecompress(pBuf, (BYTE *)pHeader->pAlloc, pHeader->iSize);
        pPix = pBuf;
    } else
        pPix = (BYTE *)pHeader->pAlloc;
    if (pHeader->iFlags & 1) {
        pPal = pPix;
        pPix += 0x400;
    }
    if (!pPal)
        goto done;
    aLum[0] = 0;        /* (colour 0 is see-through) */
    for (i = 1; i < 256; i++) {
        int l = (pPal[i * 4] + pPal[i * 4 + 1] + pPal[i * 4 + 2]) / 3, a = (l - 120) * 255 / 100;
        aLum[i] = (BYTE)(a < 0 ? 0 : (a > 255 ? 255 : a));
    }
    if (getenv("TD_ICONDUMP")) {    /* (test: the logo as the game holds it, grey, rows as stored) */
        FILE *fd = fopen("icon_logo_dump.pgm", "wb");
        if (fd) {
            fprintf(fd, "P5 %d %d 255 ", w, h);
            for (y = 0; y < h; y++)
                for (x = 0; x < w; x++)
                    fputc(aLum[pPix[y * w + x]], fd);
            fclose(fd);
        }
    }
    /* the first letter: the first run of columns with bright pixels, at least 12 wide, ended by a gap */
    for (x = 0; x <= w; x++) {
        int n = 0;
        if (x < w)
            for (y = 0; y < h; y++)
                if (aLum[pPix[y * w + x]] > 128) n++;
        if (n > 0) {
            if (x0 < 0) x0 = x;
        } else if (x0 >= 0) {
            if (x - x0 >= 12) { x1 = x; break; }
            x0 = -1;
        }
    }
    if (x0 < 0 || x1 < 0 || x1 - x0 > w / 3)
        goto done;
    for (y0 = 0; y0 < h; y0++) {
        for (x = x0; x < x1; x++) if (aLum[pPix[y0 * w + x]] > 128) break;
        if (x < x1) break;
    }
    for (y1 = h; y1 > y0; y1--) {
        for (x = x0; x < x1; x++) if (aLum[pPix[(y1 - 1) * w + x]] > 128) break;
        if (x < x1) break;
    }
    if (y1 - y0 < h * 6 / 10 || x1 - x0 > y1 - y0)   /* (a logo letter is nearly as tall as the picture, and taller than wide) */
        goto done;
    giLw = x1 - x0; giLh = y1 - y0;
    vPlatLog("icon: logo %dx%d, first letter columns %d-%d rows %d-%d", w, h, x0, x1, y0, y1);
    gpLetter = (BYTE *)malloc(giLw * giLh);
    pMaster = (BYTE *)malloc(BIG * BIG * 4);
    pSmall = (BYTE *)malloc(BIG * BIG * 4);
    if (!gpLetter || !pMaster || !pSmall)
        goto done;
    for (y = 0; y < giLh; y++)
        for (x = 0; x < giLw; x++)
            gpLetter[y * giLw + x] = aLum[pPix[(y0 + y) * w + x0 + x]];
    vDrawMaster(pMaster);

    if (!(f = fopen(szFile, "wb")))
        goto done;
    {   /* ICONDIR, four ICONDIRENTRYs, then per picture: BITMAPINFOHEADER (double height), the pixels
           bottom-up, the 1-bit mask (all 0: the alpha channel says what is seen) */
        WORD aDir[3] = { 0, 1, 4 };
        fwrite(aDir, 2, 3, f);
        dwOfs = 6 + 4 * 16;
        for (i = 0; i < 4; i++) {
            int n = aiSize[i];
            DWORD dwSize = 40 + n * n * 4 + ((n + 31) / 32 * 4) * n;
            BYTE e[16] = { (BYTE)(n == 256 ? 0 : n), (BYTE)(n == 256 ? 0 : n), 0, 0, 1, 0, 32, 0 };
            memcpy(e + 8, &dwSize, 4);
            memcpy(e + 12, &dwOfs, 4);
            fwrite(e, 1, 16, f);
            dwOfs += dwSize;
        }
        for (i = 0; i < 4; i++) {
            int n = aiSize[i], iMaskRow = (n + 31) / 32 * 4;
            BITMAPINFOHEADER bi;
            BYTE aZero[40] = { 0 };
            const BYTE *p = pMaster;
            if (n != BIG) { vShrink(pMaster, pSmall, n); p = pSmall; }
            memset(&bi, 0, sizeof(bi));
            bi.biSize = 40; bi.biWidth = n; bi.biHeight = n * 2; bi.biPlanes = 1; bi.biBitCount = 32;
            bi.biSizeImage = n * n * 4 + iMaskRow * n;
            fwrite(&bi, 1, 40, f);
            for (y = n - 1; y >= 0; y--)
                fwrite(p + y * n * 4, 1, n * 4, f);
            for (y = 0; y < n; y++)
                fwrite(aZero, 1, iMaskRow, f);
        }
        iRet = !ferror(f);
        fclose(f);
        if (!iRet)
            DeleteFileA(szFile);
    }
done:
    free(pBuf); free(gpLetter); free(pMaster); free(pSmall);
    gpLetter = NULL;
    return iRet;
}

/* the window (title bar, taskbar, Alt+Tab) shows the icon file */
void vIconUse(HWND hWnd, const char *szFile)
{
    HICON hBig = (HICON)LoadImageA(NULL, szFile, IMAGE_ICON, GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_LOADFROMFILE);
    HICON hSmall = (HICON)LoadImageA(NULL, szFile, IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_LOADFROMFILE);
    if (hWnd && hBig) SendMessageA(hWnd, WM_SETICON, ICON_BIG, (LPARAM)hBig);
    if (hWnd && hSmall) SendMessageA(hWnd, WM_SETICON, ICON_SMALL, (LPARAM)hSmall);
}
