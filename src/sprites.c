/*
 * sprites.c - ARCADE: our own sprites, drawn over the game's frame buffer.
 *
 * A sprite set is a folder of PNG frames, arcade_art\sprites\<set>\001.png, 002.png, ... (all frames the
 * same canvas size, rendered from a fixed camera - Blender renders, for instance).  vSprDraw scales a
 * frame so that the opaque height of the set's FIRST frame becomes the asked height in pixels, and
 * puts the bottom centre of that first frame's opaque box on the asked screen point; the following
 * frames move with the canvas (a collapse stays on the spot).  Alpha blended into the 16-bit frame
 * buffer (RGB565 full screen, RGB555 in a window, as giScreenMode says).
 * PNG decoding: stb_image (public domain / MIT, include/stb_image.h).
 */
#include "kgt.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_NO_STDIO_WIDE
#include "stb_image.h"

#define gszCurrentDirectory BSS(char[256], gszCurrentDirectory)
#define gpFrameBits BSS(void *, gpFrameBits)
#define giScreenMode BSS(int, giScreenMode)

void vPlatLog(const char *szFmt, ...);

#define SPR_SETS 256
#define SPR_FRAMES 64
typedef struct {
    char szName[48];
    int bTried, n, w, h;
    unsigned char *apPix[SPR_FRAMES];     /* RGBA, w * h each */
    int x0, x1, y0, y1;                   /* the first frame's opaque box */
} SprSet;
static SprSet gaSpr[SPR_SETS];

/* the set's index (loaded on first use), -1 when it has no frames */
int iSprSet(const char *szName)
{
    int i, k;
    for (i = 0; i < SPR_SETS; i++)
        if (gaSpr[i].szName[0] && strcmp(gaSpr[i].szName, szName) == 0)
            return gaSpr[i].n > 0 ? i : -1;
    for (i = 0; i < SPR_SETS && gaSpr[i].szName[0]; i++) ;
    if (i == SPR_SETS)
        return -1;
    snprintf(gaSpr[i].szName, sizeof(gaSpr[i].szName), "%s", szName);
    for (k = 0; k < SPR_FRAMES; k++) {
        char szPath[400];
        int w, h, c;
        unsigned char *p;
        snprintf(szPath, sizeof(szPath), "%s\\arcade_art\\sprites\\%s\\%03d.png", gszCurrentDirectory, szName, k + 1);
        p = stbi_load(szPath, &w, &h, &c, 4);
        if (!p)
            break;
        if (k == 0) {
            gaSpr[i].w = w;
            gaSpr[i].h = h;
        } else if (w != gaSpr[i].w || h != gaSpr[i].h) {
            stbi_image_free(p);
            break;
        }
        gaSpr[i].apPix[k] = p;
        gaSpr[i].n = k + 1;
    }
    if (gaSpr[i].n) {
        int x, y, W = gaSpr[i].w, H = gaSpr[i].h;
        unsigned char *p = gaSpr[i].apPix[0];
        gaSpr[i].x0 = W; gaSpr[i].y0 = H; gaSpr[i].x1 = gaSpr[i].y1 = 0;
        for (y = 0; y < H; y++)
            for (x = 0; x < W; x++)
                if (p[(y * W + x) * 4 + 3] > 40) {
                    if (x < gaSpr[i].x0) gaSpr[i].x0 = x;
                    if (x > gaSpr[i].x1) gaSpr[i].x1 = x;
                    if (y < gaSpr[i].y0) gaSpr[i].y0 = y;
                    if (y > gaSpr[i].y1) gaSpr[i].y1 = y;
                }
        if (gaSpr[i].x1 < gaSpr[i].x0) { gaSpr[i].x0 = 0; gaSpr[i].x1 = W - 1; gaSpr[i].y0 = 0; gaSpr[i].y1 = H - 1; }
    }
    vPlatLog("sprites '%s': %d frames %dx%d", szName, gaSpr[i].n, gaSpr[i].w, gaSpr[i].h);
    return gaSpr[i].n > 0 ? i : -1;
}

int iSprFrames(int iSet)
{
    return iSet >= 0 && iSet < SPR_SETS ? gaSpr[iSet].n : 0;
}

/* frame iFrame of the set; (iX, iY) = where the first frame's bottom centre goes on the screen;
   iHeight = its opaque height on the screen; bFlip mirrors; iAlpha 0..256; iTint 0 none, else an
   RGB 0xRRGGBB the colours are multiplied with (/255) */
void vSprDraw(int iSet, int iFrame, int iX, int iY, int iHeight, int bFlip, int iAlpha, int iTint)
{
    SprSet *s;
    WORD *pFb;
    unsigned char *pPix;
    int sx, sy, W, H, scale, ax, ay, dw, dh, dx0, dy0, tr = 255, tg = 255, tb = 255;
    if (iSet < 0 || iSet >= SPR_SETS || !(s = &gaSpr[iSet])->n || !gpFrameBits || iHeight <= 0 || iAlpha <= 0)
        return;
    if (iFrame < 0) iFrame = 0;
    if (iFrame >= s->n) iFrame = s->n - 1;
    if (iTint) { tr = (iTint >> 16) & 255; tg = (iTint >> 8) & 255; tb = iTint & 255; }
    W = s->w; H = s->h; pPix = s->apPix[iFrame];
    scale = iHeight * 65536 / (s->y1 - s->y0 + 1);       /* screen pixels per source pixel, 16.16 */
    if (scale <= 0)
        return;
    ax = (s->x0 + s->x1) / 2; ay = s->y1;                   /* the anchor in the source */
    dw = (int)((long long)W * scale >> 16); dh = (int)((long long)H * scale >> 16);
    dx0 = iX + giDrawDX - (int)((long long)(bFlip ? W - 1 - ax : ax) * scale >> 16);
    dy0 = iY - (int)((long long)ay * scale >> 16);
    pFb = (WORD *)gpFrameBits;
    for (sy = 0; sy < dh; sy++) {
        int y = dy0 + sy, srcY;
        if (y < 0 || y >= 480)
            continue;
        srcY = (int)((long long)sy * 65536 / scale);
        if (srcY >= H) srcY = H - 1;
        for (sx = 0; sx < dw; sx++) {
            int x = dx0 + sx, srcX, a, r, g, b, dr, dg, db;
            unsigned char *q;
            WORD d;
            if (x < giClipL || x >= giClipR)
                continue;
            srcX = (int)((long long)sx * 65536 / scale);
            if (srcX >= W) srcX = W - 1;
            if (bFlip) srcX = W - 1 - srcX;
            q = pPix + (srcY * W + srcX) * 4;
            a = q[3] * iAlpha >> 8;
            if (a < 8)
                continue;
            r = q[0] * tr / 255; g = q[1] * tg / 255; b = q[2] * tb / 255;
            d = pFb[y * giFbW + x];
            if (giScreenMode) { dr = (d >> 11) << 3; dg = ((d >> 5) & 63) << 2; db = (d & 31) << 3; }
            else { dr = ((d >> 10) & 31) << 3; dg = ((d >> 5) & 31) << 3; db = (d & 31) << 3; }
            r = (r * a + dr * (255 - a)) / 255;
            g = (g * a + dg * (255 - a)) / 255;
            b = (b * a + db * (255 - a)) / 255;
            pFb[y * giFbW + x] = giScreenMode ? (WORD)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3))
                                            : (WORD)(((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3));
        }
    }
}

/* one PNG as a one-frame set (arcade_art\sprites\<rel path>), -1 when missing */
int iSprPng(const char *szRel)
{
    int i, w, h, c;
    char szPath[400];
    unsigned char *p;
    for (i = 0; i < SPR_SETS; i++)
        if (gaSpr[i].szName[0] && strcmp(gaSpr[i].szName, szRel) == 0)
            return gaSpr[i].n > 0 ? i : -1;
    for (i = 0; i < SPR_SETS && gaSpr[i].szName[0]; i++) ;
    if (i == SPR_SETS)
        return -1;
    snprintf(gaSpr[i].szName, sizeof(gaSpr[i].szName), "%s", szRel);
    snprintf(szPath, sizeof(szPath), "%s\\arcade_art\\sprites\\%s", gszCurrentDirectory, szRel);
    p = stbi_load(szPath, &w, &h, &c, 4);
    if (!p)
        return -1;
    gaSpr[i].apPix[0] = p; gaSpr[i].n = 1; gaSpr[i].w = w; gaSpr[i].h = h;
    gaSpr[i].x0 = 0; gaSpr[i].y0 = 0; gaSpr[i].x1 = w - 1; gaSpr[i].y1 = h - 1;
    return i;
}

/* register a 1-frame RGBA sprite generated in memory (cached by szName), -1 on error */
int iSprFromRgba(const char *szName, const unsigned char *pRgba, int w, int h)
{
    int i;
    unsigned char *p;
    if (!szName || !szName[0] || !pRgba || w <= 0 || h <= 0)
        return -1;
    for (i = 0; i < SPR_SETS; i++)
        if (gaSpr[i].szName[0] && strcmp(gaSpr[i].szName, szName) == 0)
            return gaSpr[i].n > 0 ? i : -1;
    for (i = 0; i < SPR_SETS && gaSpr[i].szName[0]; i++) ;
    if (i == SPR_SETS)
        return -1;
    p = (unsigned char *)malloc((size_t)w * (size_t)h * 4);
    if (!p)
        return -1;
    memcpy(p, pRgba, (size_t)w * (size_t)h * 4);
    snprintf(gaSpr[i].szName, sizeof(gaSpr[i].szName), "%s", szName);
    gaSpr[i].apPix[0] = p; gaSpr[i].n = 1; gaSpr[i].w = w; gaSpr[i].h = h;
    gaSpr[i].x0 = 0; gaSpr[i].y0 = 0; gaSpr[i].x1 = w - 1; gaSpr[i].y1 = h - 1;
    return i;
}

void vSprSize(int iSet, int *pW, int *pH)
{
    *pW = *pH = 0;
    if (iSet >= 0 && iSet < SPR_SETS && gaSpr[iSet].n) { *pW = gaSpr[iSet].w; *pH = gaSpr[iSet].h; }
}

/* the long axis of frame 0's opaque pixels, 1/256 turns in image coordinates (x right, y down) */
int iSprAxis(int iSet)
{
    SprSet *q;
    double sx = 0, sy = 0, n = 0, mxx = 0, myy = 0, mxy = 0, mx, my, th;
    int x, y;
    if (iSet < 0 || iSet >= SPR_SETS || !(q = &gaSpr[iSet])->n)
        return 0;
    for (y = 0; y < q->h; y++)
        for (x = 0; x < q->w; x++)
            if (q->apPix[0][(y * q->w + x) * 4 + 3] > 60) { sx += x; sy += y; n++; }
    if (n < 2)
        return 0;
    mx = sx / n; my = sy / n;
    for (y = 0; y < q->h; y++)
        for (x = 0; x < q->w; x++)
            if (q->apPix[0][(y * q->w + x) * 4 + 3] > 60) {
                mxx += (x - mx) * (x - mx); myy += (y - my) * (y - my); mxy += (x - mx) * (y - my);
            }
    th = 0.5 * __builtin_atan2(2 * mxy, mxx - myy);
    return ((int)(th * 256 / 6.283185307 + (th < 0 ? -0.5 : 0.5))) & 255;
}

/* how far below the centre the lowest opaque pixel lies when drawn by vSprDrawRot like this */
int iSprBottom(int iSet, int iPct, int iAngle, int bFlip)
{
    SprSet *q;
    int x, y, best = 0;
    double si, co;
    if (iSet < 0 || iSet >= SPR_SETS || !(q = &gaSpr[iSet])->n)
        return 0;
    si = __builtin_sin(iAngle * 6.283185307 / 256); co = __builtin_cos(iAngle * 6.283185307 / 256);
    for (y = 0; y < q->h; y++)
        for (x = 0; x < q->w; x++)
            if (q->apPix[0][(y * q->w + x) * 4 + 3] > 60) {
                double u = (bFlip ? q->w - 1 - x : x) - q->w / 2, v = y - q->h / 2;
                int sy = (int)((u * si + v * co) * iPct / 100);
                if (sy > best) best = sy;
            }
    return best;
}

void vSprDrawRotXY(int iSet, int cx, int cy, int iPctX, int iPctY, int iAngle, int bFlip, int iAlpha);
void vSprDrawRot(int iSet, int cx, int cy, int iPct, int iAngle, int bFlip, int iAlpha)
{
    vSprDrawRotXY(iSet, cx, cy, iPct, iPct, iAngle, bFlip, iAlpha);
}

/* frame 0 of the set centred on (cx, cy), turned iAngle (1/256 turns), mirrored, then scaled
   iPctX / iPctY percent across / down the screen (a splat: wide and flat) */
void vSprDrawRotXY(int iSet, int cx, int cy, int iPctX, int iPctY, int iAngle, int bFlip, int iAlpha)
{
    static int aiSin[256];
    static int bInit;
    SprSet *s;
    WORD *pFb;
    int W, H, R, x, y, si, co, iPct = iPctX > iPctY ? iPctX : iPctY;
    if (!bInit) {
        for (x = 0; x < 256; x++) aiSin[x] = (int)(65536.0 * __builtin_sin(x * 6.283185307 / 256));
        bInit = 1;
    }
    if (iSet < 0 || iSet >= SPR_SETS || !(s = &gaSpr[iSet])->n || !gpFrameBits || iPctX <= 0 || iPctY <= 0 || iAlpha <= 0)
        return;
    W = s->w; H = s->h;
    R = (int)(__builtin_sqrt((double)W * W + (double)H * H) * iPct / 200) + 2;
    si = aiSin[iAngle & 255]; co = aiSin[(iAngle + 64) & 255];
    pFb = (WORD *)gpFrameBits;
    for (y = -R; y <= R; y++) {
        int sy = cy + y, yy = y * 100 / iPctY;
        if (sy < 0 || sy >= 480) continue;
        for (x = -R; x <= R; x++) {
            int sx = cx + giDrawDX + x, xx = x * 100 / iPctX, u, v, a, r, g, b, dr, dg, db;
            unsigned char *q;
            WORD d;
            if (sx < giClipL || sx >= giClipR) continue;
            /* screen -> source: unsquash, rotate back */
            u = (int)(((long long)xx * co + (long long)yy * si) / 65536);
            v = (int)(((long long)-xx * si + (long long)yy * co) / 65536);
            u += W / 2; v += H / 2;
            if (u < 0 || u >= W || v < 0 || v >= H) continue;
            if (bFlip) u = W - 1 - u;
            q = s->apPix[0] + (v * W + u) * 4;
            a = q[3] * iAlpha >> 8;
            if (a < 60) continue;
            d = pFb[sy * giFbW + sx];
            if (giScreenMode) { dr = (d >> 11) << 3; dg = ((d >> 5) & 63) << 2; db = (d & 31) << 3; }
            else { dr = ((d >> 10) & 31) << 3; dg = ((d >> 5) & 31) << 3; db = (d & 31) << 3; }
            r = (q[0] * a + dr * (255 - a)) / 255; g = (q[1] * a + dg * (255 - a)) / 255; b = (q[2] * a + db * (255 - a)) / 255;
            pFb[sy * giFbW + sx] = giScreenMode ? (WORD)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3))
                                              : (WORD)(((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3));
        }
    }
}
