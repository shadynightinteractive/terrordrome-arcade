// crt.hlsl - TERRORDROME ARCADE CRT presenter (Direct3D 11, shader model 5).
//
// The 640x480 game frame is shown as a 4:3 arcade CRT (centred on a 16:9 screen, or filling a 4:3 TV):
//   * geometry: a curved (spherical) tube seen in perspective, after crt-geom by cgwg (the sphere /
//     tilt projection: intersect, bkwtrans, fwtrans, transform, corner);
//   * beam: Timothy Lottes' public-domain CRT shader (Gaussian beam over 3 scanlines with
//     unnormalised weights for the dark gaps, Gaussian horizontal filter, output-pixel phosphor mask);
//   * halation / glow from a blurred copy of the frame (separable blur passes);
//   * no bezel: outside the glass is black.
// Placed next to the exe as crt.hlsl this file replaces the built-in copy (for tuning).

Texture2D    gSrc   : register(t0);     // the game, 640x480, sRGB-ish 8 bit
Texture2D    gGlow  : register(t1);     // blurred, linear, 1/2 size
Texture2D    gWide  : register(t2);     // very blurred, linear, 1/8 size
SamplerState gPoint : register(s0);     // point, border black
SamplerState gLin   : register(s1);     // linear, clamp

cbuffer Params : register(b0)
{
    float2 gOutSize;        // backbuffer pixels
    float2 gSrcSize;        // 640, 480
    float4 gTube;           // tube rect in pixels: x, y, w, h
    float  gMode;           // 0 sharp, 1 flat CRT, 2 curved CRT
    float  gScan;           // scanline strength 0..1
    float  gMask;           // mask strength 0..1
    float  gGlowAmt;        // glow 0..1
    float  gBright;         // brightness multiplier
    float  gR;              // sphere radius (crt-geom R), large = flatter
    float  gD;              // view distance (crt-geom d)
    float  gBezel;          // (unused, kept for the layout)
    float2 gSin;            // sin(tilt) + 0.001
    float2 gCos;            // cos(tilt) + 0.001
    float3 gStretch;        // crt-geom maxscale(), computed on the CPU
    float  gCorner;         // corner size
    float4 gBlurDir;        // blur passes: texel step (xy), scale of the source uv (zw unused)
};

struct VSOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; };

VSOut VSMain(uint id : SV_VertexID)
{
    VSOut o;
    float2 t = float2((id << 1) & 2, id & 2);
    o.uv = t;
    o.pos = float4(t * float2(2, -2) + float2(-1, 1), 0, 1);
    return o;
}

float3 ToLinear(float3 c) { return pow(saturate(c), 2.2); }

// ---------------------------------------------------------------------------------------------
// blur passes: 9-tap Gaussian along gBlurDir.xy (texels of the input), input linearised when
// gBlurDir.z > 0.5 (the first pass reads the 8-bit game frame)
float4 PSBlur(VSOut i) : SV_Target
{
    static const float w[5] = { 0.2270270, 0.1945946, 0.1216216, 0.0540540, 0.0162162 };
    float3 c = 0;
    [unroll] for (int k = -4; k <= 4; k++) {
        float3 s = gSrc.SampleLevel(gLin, i.uv + gBlurDir.xy * k, 0).rgb;
        if (gBlurDir.z > 0.5) s = ToLinear(s);
        c += s * w[abs(k)];
    }
    return float4(c, 1);
}

// ---------------------------------------------------------------------------------------------
// crt-geom geometry
#define FIX(c) max(abs(c), 1e-5)
#define ASPECT float2(1.0, gSrcSize.y / gSrcSize.x)    // (0.75 for the 4:3 picture; less for a wide one)

float intersectSphere(float2 xy)
{
    float A = dot(xy, xy) + gD * gD;
    float B = 2.0 * (gR * (dot(xy, gSin) - gD * gCos.x * gCos.y) - gD * gD);
    float C = gD * gD + 2.0 * gR * gD * gCos.x * gCos.y;
    return (-B - sqrt(max(B * B - 4.0 * A * C, 0.0))) / (2.0 * A);
}

float2 bkwtrans(float2 xy)
{
    float c = intersectSphere(xy);
    float2 pt = c * xy;
    pt += gR * gSin;
    pt /= gR;
    float2 tang = gSin / gCos;
    float2 poc = pt / gCos;
    float A = dot(tang, tang) + 1.0;
    float B = -2.0 * dot(poc, tang);
    float C = dot(poc, poc) - 1.0;
    float a = (-B + sqrt(max(B * B - 4.0 * A * C, 0.0))) / (2.0 * A);
    float2 uv = (pt - a * gSin) / gCos;
    float r = FIX(gR * acos(clamp(a, -1.0, 1.0)));
    return uv * r / sin(r / gR);
}

float2 transformTube(float2 coord)      // 0..1 over the tube rect -> 0..1 source uv
{
    coord = (coord - 0.5) * ASPECT * gStretch.z + gStretch.xy;
    return bkwtrans(coord) / ASPECT + 0.5;
}

float cornerMask(float2 uv)
{
    float2 c = min(uv, 1.0 - uv) * ASPECT;
    float2 cd = gCorner.xx;
    c = cd - min(c, cd);
    float dist = sqrt(dot(c, c));
    return saturate((cd.x - dist) * 1000.0) * step(0.0, min(uv.x, uv.y)) * step(max(uv.x, uv.y), 1.0);
}

// ---------------------------------------------------------------------------------------------
// Lottes beam
static const float hardPix = -3.0;

float3 Fetch(float2 pos, float2 off)
{
    pos = (floor(pos * gSrcSize + off) + 0.5) / gSrcSize;
    return ToLinear(gSrc.SampleLevel(gPoint, pos, 0).rgb);
}

float2 Dist(float2 pos)
{
    pos = pos * gSrcSize;
    return -((pos - floor(pos)) - 0.5);
}

float Gaus(float pos, float scale) { return exp2(scale * pos * pos); }

float3 Horz3(float2 pos, float off)
{
    float3 b = Fetch(pos, float2(-1.0, off));
    float3 c = Fetch(pos, float2(0.0, off));
    float3 d = Fetch(pos, float2(1.0, off));
    float dst = Dist(pos).x;
    float wb = Gaus(dst - 1.0, hardPix);
    float wc = Gaus(dst, hardPix);
    float wd = Gaus(dst + 1.0, hardPix);
    return (b * wb + c * wc + d * wd) / (wb + wc + wd);
}

float3 Horz5(float2 pos, float off)
{
    float3 a = Fetch(pos, float2(-2.0, off));
    float3 b = Fetch(pos, float2(-1.0, off));
    float3 c = Fetch(pos, float2(0.0, off));
    float3 d = Fetch(pos, float2(1.0, off));
    float3 e = Fetch(pos, float2(2.0, off));
    float dst = Dist(pos).x;
    float wa = Gaus(dst - 2.0, hardPix);
    float wb = Gaus(dst - 1.0, hardPix);
    float wc = Gaus(dst, hardPix);
    float wd = Gaus(dst + 1.0, hardPix);
    float we = Gaus(dst + 2.0, hardPix);
    return (a * wa + b * wb + c * wc + d * wd + e * we) / (wa + wb + wc + wd + we);
}

float3 Tri(float2 pos, float hardScan)
{
    float3 a = Horz3(pos, -1.0);
    float3 b = Horz5(pos, 0.0);
    float3 c = Horz3(pos, 1.0);
    float dy = Dist(pos).y;
    float wa = Gaus(dy - 1.0, hardScan);
    float wb = Gaus(dy, hardScan);
    float wc = Gaus(dy + 1.0, hardScan);
    return a * wa + b * wb + c * wc;
}

// aperture grille (3 px RGB stripes) blended with a light slot pattern, in output pixels
float3 Mask(float2 p, float strength)
{
    float dark = 1.0 - 0.5 * strength;
    float light = 1.0 + 0.5 * strength;
    float3 m = dark.xxx;
    float x = frac(p.x / 3.0);
    if (x < 0.333) m.r = light; else if (x < 0.666) m.g = light; else m.b = light;
    // slot: every 3rd column group, the pattern shifts by half a slot height
    float slot = frac((p.y + (fmod(floor(p.x / 3.0), 2.0) * 2.0)) / 4.0) < 0.25 ? 1.0 - 0.35 * strength : 1.0;
    return m * slot;
}

// average brightness of the three-line beam over a scanline (to normalise it away)
float ScanNorm(float hardScan)
{
    float n = 0.0;
    [unroll] for (int k = 0; k < 4; k++) {
        float d = -0.375 + 0.25 * k;
        n += Gaus(d - 1.0, hardScan) + Gaus(d, hardScan) + Gaus(d + 1.0, hardScan);
    }
    return n * 0.25;
}

// average of the mask pattern below
float MaskMean(float strength)
{
    float dark = 1.0 - 0.5 * strength, light = 1.0 + 0.5 * strength;
    return (2.0 * dark + light) / 3.0 * (1.0 - 0.35 * strength * 0.25);
}

// mirror-wrap a tube coordinate (0..1 inside) for the bezel reflection
float2 MirrorCoord(float2 c)
{
    float2 m = c;
    m = (m < 0.0) ? -m : m;
    m = (m > 1.0) ? 2.0 - m : m;
    return saturate(m);
}

float RoundRect(float2 p, float2 halfSize, float r)  // signed distance, <0 inside
{
    float2 q = abs(p) - halfSize + r;
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
}

float Hash(float2 p) { return frac(sin(dot(p, float2(12.9898, 78.233))) * 43758.5453); }

float4 PSMain(VSOut i) : SV_Target
{
    float2 p = i.pos.xy;
    float2 c = (p - gTube.xy) / gTube.zw;           // 0..1 over the 4:3 tube rect

    // ---- sharp: plain 4:3 picture, black bars
    if (gMode < 0.5) {
        if (any(c < 0.0) || any(c > 1.0)) return float4(0, 0, 0, 1);
        return float4(gSrc.SampleLevel(gLin, c, 0).rgb, 1);
    }

    bool curved = gMode > 1.5;
    float2 uv = curved ? transformTube(c) : c;
    float cv = cornerMask(uv);

    float3 col = 0;
    if (cv > 0.0) {
        // beam: Lottes' scanlines, brightness kept (the gaps are paid for by brighter lines, as on a
        // real tube driven harder), so the picture stays as bright and contrasty as the game
        float hardScan = lerp(-1.5, -10.0, gScan);
        col = Tri(uv, hardScan) / ScanNorm(hardScan);
        // glow: only what is bright blooms (no grey wash over the blacks)
        float3 g = gGlow.SampleLevel(gLin, uv, 0).rgb;
        float3 w = gWide.SampleLevel(gLin, uv, 0).rgb;
        float3 bloom = max(g - 0.18, 0.0) * 0.55 + max(w - 0.12, 0.0) * 0.35;
        col += bloom * gGlowAmt;
        // phosphor mask, normalised so it adds texture, not darkness
        col *= Mask(p, gMask) / MaskMean(gMask);
        col *= gBright;
        // a touch of extra colour, like a tube's saturated phosphors
        float l = dot(col, float3(0.299, 0.587, 0.114));
        col = max(lerp(l.xxx, col, 1.12), 0.0);
        // soft rolloff of overdriven highlights instead of hard clipping
        col = col / (1.0 + max(col - 0.85, 0.0) * 0.6);
        col *= cv;
    }

    // ---- outside the picture: black (no bezel)
    return float4(pow(saturate(col), 1.0 / 2.2), 1);
}
