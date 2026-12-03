/*
 * fonts.c - ARCADE: the arcade layer's titles and the game's own digits.
 *
 * Titles (FINISH HIM!, FATALITY, GAME OVER ...): Creepster from arcade_art\fonts (SIL Open Font
 * License 1.1, licence next to it), rasterized with stb_truetype (public domain,
 * include/stb_truetype.h) and cached per size; plain colour with a black drop shadow.  Everything else
 * stays the 8x8 arcade font.
 * Digits (vTextNum in arcade.c): the game's own digit pictures (Terrordrome_Final.KGT: the combo
 * counter's 0-9 for big text, the round timer's 0-9 for small text), exported to
 * arcade_art\sprites\digits\big_N.png / small_N.png.
 * Alpha blended into the 16-bit frame buffer (RGB565 full screen, RGB555 in a window).
 * Without the font file iFontReady() is 0 and arcade.c draws the titles in its pixel font.
 */
#include "kgt.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "stb_truetype.h"
#include "stb_image.h"

#define gszCurrentDirectory BSS(char[256], gszCurrentDirectory)
#define gpFrameBits BSS(void *, gpFrameBits)
#define giScreenMode BSS(int, giScreenMode)

void vPlatLog(const char *szFmt, ...);

typedef struct {
    unsigned char *pData;
    stbtt_fontinfo info;
    int iCapUnits;              /* the height of 'H' in font units */
} Font;
static Font gaFont[2];          /* 0 small, 1 big */
static int giReady = -1;

typedef struct {
    int w, h, xoff, yoff, adv;  /* the bitmap with the outline margin; yoff from the baseline */
    unsigned char *pFill, *pLine;
} Glyph;
#define SIZE_MAX_S 12
typedef struct {
    int bDone, iCap, iLine;
    float fScale;
    Glyph g[95];
} SizeCache;
static SizeCache gaSize[SIZE_MAX_S + 1];

typedef struct {
    int w, h;
    unsigned char *p;           /* RGBA */
} Digit;
static Digit gaDig[2][10];      /* 0 small (timer), 1 big (combo counter) */
static int gbDigits;

static unsigned char *pReadFile(const char *szPath)
{
    FILE *f = fopen(szPath, "rb");
    long n;
    unsigned char *p;
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    p = n > 0 ? malloc(n) : NULL;
    if (p && fread(p, 1, n, f) != (size_t)n) {
        free(p);
        p = NULL;
    }
    fclose(f);
    return p;
}

static int bLoadFont(Font *f, const char *szName)
{
    char szPath[400];
    int x0, y0, x1, y1;
    snprintf(szPath, sizeof(szPath), "%s\\arcade_art\\fonts\\%s", gszCurrentDirectory, szName);
    f->pData = pReadFile(szPath);
    if (!f->pData) {
        vPlatLog("arcade font: can't read %s", szPath);
        return 0;
    }
    if (!stbtt_InitFont(&f->info, f->pData, stbtt_GetFontOffsetForIndex(f->pData, 0))) {
        vPlatLog("arcade font: %s is not a usable TrueType font", szPath);
        return 0;
    }
    if (!stbtt_GetCodepointBox(&f->info, 'H', &x0, &y0, &x1, &y1) || y1 <= 0) {
        vPlatLog("arcade font: %s has no capital H (box %d)", szPath, y1);
        return 0;
    }
    f->iCapUnits = y1;
    return 1;
}

int iFontReady(void)
{
    int k, d;
    if (giReady >= 0)
        return giReady;
    giReady = bLoadFont(&gaFont[1], "Creepster-Regular.ttf");
    gaFont[0] = gaFont[1];
    gbDigits = 1;
    for (k = 0; k < 2; k++)
        for (d = 0; d < 10; d++) {
            char szPath[400];
            int c;
            snprintf(szPath, sizeof(szPath), "%s\\arcade_art\\sprites\\digits\\%s_%d.png", gszCurrentDirectory, k ? "big" : "small", d);
            gaDig[k][d].p = stbi_load(szPath, &gaDig[k][d].w, &gaDig[k][d].h, &c, 4);
            if (!gaDig[k][d].p)
                gbDigits = 0;
        }
    vPlatLog("arcade fonts: %s, original digits: %s", giReady ? "ready" : "missing (pixel font)", gbDigits ? "ready" : "missing");
    return giReady;
}

/* cap height and outline width of text size s (the pixel font's size: 8*s pixel cells) */
static int iCapFor(int s)
{
    return s <= 1 ? 9 : 7 * s;
}

static int iLineFor(int s)
{
    return 0;
}

static SizeCache *pSize(int s)
{
    SizeCache *c;
    Font *f;
    int i;
    if (s < 1) s = 1;
    if (s > SIZE_MAX_S) s = SIZE_MAX_S;
    c = &gaSize[s];
    if (c->bDone)
        return c;
    c->bDone = 1;
    f = &gaFont[s >= 3];
    c->iCap = iCapFor(s);
    c->iLine = iLineFor(s);
    c->fScale = (float)c->iCap / f->iCapUnits;
    for (i = 0; i < 95; i++) {
        Glyph *g = &c->g[i];
        int adv, lsb, w, h, xo, yo, x, y, L = c->iLine, dx, dy;
        unsigned char *b;
        stbtt_GetCodepointHMetrics(&f->info, 0x20 + i, &adv, &lsb);
        g->adv = (int)(adv * c->fScale + 0.5f);
        b = stbtt_GetCodepointBitmap(&f->info, 0, c->fScale, 0x20 + i, &w, &h, &xo, &yo);
        if (!b || w <= 0 || h <= 0) {
            if (b) stbtt_FreeBitmap(b, NULL);
            continue;
        }
        g->w = w + 2 * L;
        g->h = h + 2 * L;
        g->xoff = xo - L;
        g->yoff = yo - L;
        g->pFill = calloc(g->w * g->h, 1);
        g->pLine = calloc(g->w * g->h, 1);
        for (y = 0; y < h; y++)
            memcpy(g->pFill + (y + L) * g->w + L, b + y * w, w);
        /* the outline: the glyph grown by L pixels (round brush) */
        for (y = 0; y < g->h; y++)
            for (x = 0; x < g->w; x++) {
                int m = 0;
                for (dy = -L; dy <= L && m < 255; dy++)
                    for (dx = -L; dx <= L; dx++) {
                        int sx = x + dx, sy = y + dy, v;
                        if (dx * dx + dy * dy > L * L + L || sx < 0 || sy < 0 || sx >= g->w || sy >= g->h)
                            continue;
                        v = g->pFill[sy * g->w + sx];
                        if (v > m) m = v;
                    }
                g->pLine[y * g->w + x] = (unsigned char)m;
            }
        stbtt_FreeBitmap(b, NULL);
    }
    return c;
}

static void vBlend(int x, int y, int r, int g, int b, int a)    /* r, g, b 0-255, a 0-255 */
{
    WORD *p, d;
    int dr, dg, db;
    x += giDrawDX;          /* widescreen: the game screen's place in the frame */
    if (x < giClipL || y < 0 || x >= giClipR || y >= 480 || a <= 0)
        return;
    p = (WORD *)gpFrameBits + y * giFbW + x;
    d = *p;
    if (giScreenMode) { dr = (d >> 11) << 3; dg = ((d >> 5) & 63) << 2; db = (d & 31) << 3; }
    else { dr = ((d >> 10) & 31) << 3; dg = ((d >> 5) & 31) << 3; db = (d & 31) << 3; }
    if (a < 255) {
        r = (r * a + dr * (255 - a)) / 255;
        g = (g * a + dg * (255 - a)) / 255;
        b = (b * a + db * (255 - a)) / 255;
    }
    *p = giScreenMode ? (WORD)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3))
                      : (WORD)(((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3));
}

/* digits: the game's pictures, scaled (area-averaged, so the gold outline survives) so a digit stands
   about as tall as the capitals plus outline - a little taller in small text, to stay readable */
static int iDigitSet(int s)
{
    return s >= 3;
}

static int iDigitH(int s, int iCap)
{
    return s <= 2 ? iCap * 4 / 3 + 2 * iLineFor(s) : iCap + 2 * iLineFor(s);
}

static int iDigitAdv(int d, int s, int iCap)
{
    int k = iDigitSet(s), H = k ? 56 : 28;
    Digit *g = &gaDig[k][d];
    return (g->w * iDigitH(s, iCap) + H / 2) / H + (s >= 3 ? 0 : 1);
}

static void vDrawDigit(int d, int s, int x, int yBase, int iCap, int iAlpha)
{
    int k = iDigitSet(s), H = k ? 56 : 28, th = iDigitH(s, iCap), dw, dh, i, j;
    Digit *g = &gaDig[k][d];
    if (!g->p)
        return;
    dw = (g->w * th + H / 2) / H;
    dh = (g->h * th + H / 2) / H;
    if (dw < 1 || dh < 1)
        return;
    for (j = 0; j < dh; j++) {
        int y = yBase + iLineFor(s) - dh + j, sy0 = j * g->h / dh, sy1 = (j + 1) * g->h / dh;
        if (sy1 <= sy0) sy1 = sy0 + 1;
        for (i = 0; i < dw; i++) {
            int sx0 = i * g->w / dw, sx1 = (i + 1) * g->w / dw, u, v, n = 0, ar = 0, ag = 0, ab = 0, aa = 0;
            if (sx1 <= sx0) sx1 = sx0 + 1;
            for (v = sy0; v < sy1; v++)
                for (u = sx0; u < sx1; u++) {
                    unsigned char *q = g->p + (v * g->w + u) * 4;
                    ar += q[0] * q[3]; ag += q[1] * q[3]; ab += q[2] * q[3]; aa += q[3]; n++;
                }
            if (aa > 0)
                vBlend(x + i, y, ar / aa, ag / aa, ab / aa, aa / n * iAlpha / 255);
        }
    }
}

static void vDrawDigitH(int d, int k, int x, int yBottom, int th)
{
    int H = k ? 56 : 28, dw, dh, i, j;
    Digit *g = &gaDig[k][d];
    if (!g->p)
        return;
    dw = (g->w * th + H / 2) / H;
    dh = (g->h * th + H / 2) / H;
    if (dw < 1 || dh < 1)
        return;
    for (j = 0; j < dh; j++) {
        int y = yBottom - dh + j, sy0 = j * g->h / dh, sy1 = (j + 1) * g->h / dh;
        if (sy1 <= sy0) sy1 = sy0 + 1;
        for (i = 0; i < dw; i++) {
            int sx0 = i * g->w / dw, sx1 = (i + 1) * g->w / dw, u, v, n = 0, ar = 0, ag = 0, ab = 0, aa = 0;
            if (sx1 <= sx0) sx1 = sx0 + 1;
            for (v = sy0; v < sy1; v++)
                for (u = sx0; u < sx1; u++) {
                    unsigned char *q = g->p + (v * g->w + u) * 4;
                    ar += q[0] * q[3]; ag += q[1] * q[3]; ab += q[2] * q[3]; aa += q[3]; n++;
                }
            if (aa > 0)
                vBlend(x + i, y, ar / aa, ag / aa, ab / aa, aa / n);
        }
    }
}

static int bUseDigits(void)
{
    return gbDigits;
}

int iFontWidth(const char *sz, int s)
{
    SizeCache *c;
    Font *f;
    int w = 0, i;
    if (iFontReady() <= 0)
        return 0;
    c = pSize(s);
    f = &gaFont[s >= 3];
    for (i = 0; sz[i]; i++) {
        unsigned ch = (unsigned char)sz[i];
        if (0) {
            w += iDigitAdv(ch - '0', s, c->iCap);
            continue;
        }
        if (ch < 0x20 || ch > 0x7e)
            continue;
        w += c->g[ch - 0x20].adv;
        if (sz[i + 1])
            w += (int)(stbtt_GetCodepointKernAdvance(&f->info, ch, (unsigned char)sz[i + 1]) * c->fScale);
    }
    return w;
}

/* sz with its capitals' top at y; r, g, b 0-31 (the pixel font's colours) */
void vFontText(const char *sz, int x, int y, int s, int r, int g, int b)
{
    SizeCache *c;
    Font *f;
    int i, pass, yBase, fr, fg, fb, lr, lg, lb, sh;
    if (iFontReady() <= 0 || !gpFrameBits)
        return;
    c = pSize(s);
    f = &gaFont[s >= 3];
    yBase = y + c->iCap;
    if (r >= 26 && g <= 8 && b <= 8) {
        fr = 200; fg = 20; fb = 20;     /* (red: a deeper red than the pixel font's) */
    } else {
        fr = r * 255 / 31; fg = g * 255 / 31; fb = b * 255 / 31;
    }
    lr = lg = lb = 0;
    sh = s >= 3 ? s / 2 + 1 : 1;
    for (pass = 0; pass < 3; pass += 2) {   /* shadow, fill */
        int cx = x;
        for (i = 0; sz[i]; i++) {
            unsigned ch = (unsigned char)sz[i];
            Glyph *gl;
            int u, v;
            if (0) {
                if (pass == 2)
                    vDrawDigit(ch - '0', s, cx, yBase, c->iCap, 255);
                cx += iDigitAdv(ch - '0', s, c->iCap);
                continue;
            }
            if (ch < 0x20 || ch > 0x7e)
                continue;
            gl = &c->g[ch - 0x20];
            if (gl->pFill)
                for (v = 0; v < gl->h; v++) {
                    int yy = yBase + gl->yoff + v;
                    int k = 256;
                    for (u = 0; u < gl->w; u++) {
                        int xx = cx + gl->xoff + u;
                        if (pass == 0)
                            vBlend(xx + sh, yy + sh, 0, 0, 0, gl->pLine[v * gl->w + u] * 3 / 4);
                        else if (pass == 1)
                            vBlend(xx, yy, lr, lg, lb, gl->pLine[v * gl->w + u]);
                        else
                            vBlend(xx, yy, fr * k >> 8, fg * k >> 8, fb * k >> 8, gl->pFill[v * gl->w + u]);
                    }
                }
            cx += gl->adv;
            if (sz[i + 1])
                cx += (int)(stbtt_GetCodepointKernAdvance(&f->info, ch, (unsigned char)sz[i + 1]) * c->fScale);
        }
    }
}

/* the game's digit pictures for arcade text of size s (8*s pixel cells): drawn about 8*s tall, the big
   (hit counter) set from size 3 up, the timer set below; 0 when the pictures are missing */
static int iDigH(int s)
{
    return s * 8 + (s >= 3 ? s / 2 : 2);
}

int iFontDigitW(int d, int s)
{
    int k = s >= 3, H = k ? 56 : 28;
    iFontReady();
    if (!gbDigits || d < 0 || d > 9)
        return 0;
    return (gaDig[k][d].w * iDigH(s) + H / 2) / H + 1;
}

void vFontDigit(int d, int x, int y, int s)
{
    int k = s >= 3, H = k ? 56 : 28, th = iDigH(s);
    iFontReady();
    if (!gbDigits || d < 0 || d > 9 || !gpFrameBits)
        return;
    /* (vDrawDigit puts the bottom at yBase + outline; size 3+ uses the outline 2, else 1) */
    (void)H;
    vDrawDigitH(d, k, x, y + th, th);
}
