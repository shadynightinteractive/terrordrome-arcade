// ARCADE: CRT Royale, the same way Friday the 13th runs it - the crt-royale.fx ReShade effect
// (shaders\crt-royale.fx + shaders\crt-royale\..., ReShade.fxh) compiled at run time with ReShade's
// own effect compiler (reshadefx, BSD-3-Clause, src\..\fx) to HLSL, then D3DCompile, and run here as
// a small ReShade-style runtime on the game's Direct3D 11 device: its textures, samplers, uniforms
// and passes.  Settings come from presets\CRT-Royale.ini / CRT-Royale Curved.ini (ReShade preset
// format).  Compiled shaders are cached in shadercache\ (the first start is slower).
//
// The game's 640x480 frame is drawn sharp into a 4:3 "back buffer" the size of the box that fits the
// window; the effect runs on that, and the result goes into the middle of the window.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <string>
#include <vector>
#include <map>
#include "../fx/effect_parser.hpp"
#include "../fx/effect_preprocessor.hpp"
#include "../fx/effect_codegen.hpp"

typedef HRESULT(WINAPI *PFN_COMPILE)(LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO *, ID3DInclude *, LPCSTR, LPCSTR, UINT,
                                     UINT, ID3DBlob **, ID3DBlob **);
extern "C" void vPlatLog(const char *szFmt, ...);

namespace {
template <class T> void rel(T *&p) { if (p) { p->Release(); p = nullptr; } }

struct Tex {
    std::string name, semantic;
    ID3D11Texture2D *tex = nullptr;
    ID3D11ShaderResourceView *srv = nullptr, *srvSrgb = nullptr;
    ID3D11RenderTargetView *rtv = nullptr, *rtvSrgb = nullptr;
    int w = 0, h = 0, levels = 1;
};
struct Pass {
    ID3D11VertexShader *vs = nullptr;
    ID3D11PixelShader *ps = nullptr;
    ID3D11BlendState *blend = nullptr;
    reshadefx::pass info;
};

ID3D11Device *g_dev;
ID3D11DeviceContext *g_ctx;
PFN_COMPILE g_compile;
std::string g_dir;
bool g_failed;                      // (gave up: the built-in CRT is used)
int g_bw, g_bh, g_curvedBuilt = -1;
std::vector<Tex> g_tex;
std::vector<Pass> g_pass;
std::vector<ID3D11SamplerState *> g_samp;    // per module sampler
reshadefx::effect_module g_mod;
ID3D11Buffer *g_cb;
std::vector<BYTE> g_cbData;
std::map<std::string, std::vector<std::string>> g_preset;   // [crt-royale.fx] values
std::string g_presetDefs;
int g_colorIdx = -1;                // the COLOR texture (our back buffer)
Tex g_out;                          // passes without a render target draw here, then it is copied to COLOR
ID3D11Texture2D *g_dummy;
ID3D11ShaderResourceView *g_dummySrv;
ID3D11VertexShader *g_blitVs;
ID3D11PixelShader *g_blitPs;
ID3D11SamplerState *g_point;
ID3D11PixelShader *g_fitPs;
ID3D11Buffer *g_fitCb;   // sharp (Catmull-Rom) scaling of the finished picture to the screen
ID3D11RasterizerState *g_rast;
ID3D11DepthStencilState *g_ds;
DWORD g_t0;
unsigned g_frame;

std::string readFile(const std::string &f)
{
    FILE *fp = fopen(f.c_str(), "rb");
    if (!fp) return std::string();
    std::string s;
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, fp)) > 0) s.append(buf, n);
    fclose(fp);
    return s;
}

std::string trim(std::string s)
{
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n')) s.pop_back();
    size_t i = 0;
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) i++;
    return s.substr(i);
}

std::vector<std::string> split(const std::string &s, char c)
{
    std::vector<std::string> v;
    size_t a = 0, b;
    while ((b = s.find(c, a)) != std::string::npos) { v.push_back(trim(s.substr(a, b - a))); a = b + 1; }
    v.push_back(trim(s.substr(a)));
    return v;
}

static const char *const kPresetFile[3] = { "CRT-Royale.ini", "CRT-Royale Curved.ini", "CRT-Royale Arcade.ini" };
void readPreset(int preset)
{
    g_preset.clear();
    g_presetDefs.clear();
    std::string txt = readFile(g_dir + "\\presets\\" + kPresetFile[preset]);
    std::string section;
    for (const std::string &line0 : split(txt, '\n')) {
        std::string line = trim(line0);
        if (line.empty() || line[0] == ';' || line[0] == '#') continue;
        if (line[0] == '[') { section = line.substr(1, line.find(']') - 1); continue; }
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = trim(line.substr(0, eq)), v = trim(line.substr(eq + 1));
        if (section.empty() && k == "PreprocessorDefinitions") g_presetDefs = v;
        else if (!section.empty()) g_preset[k] = split(v, ',');
    }
}

unsigned long long fnv(const std::string &s)
{
    unsigned long long h = 1469598103934665603ULL;
    for (unsigned char c : s) h = (h ^ c) * 1099511628211ULL;
    return h;
}

// compiled shader (cached by its source)
std::string compileCached(const std::string &hlsl, const std::string &entry, const char *profile, std::string &err)
{
    char name[64];
    snprintf(name, sizeof name, "%016llx.cso", fnv(hlsl + "|" + entry + "|" + profile));
    std::string path = g_dir + "\\shadercache\\" + name;
    std::string cso = readFile(path);
    if (!cso.empty()) return cso;
    ID3DBlob *code = nullptr, *errs = nullptr;
    HRESULT hr = g_compile(hlsl.data(), hlsl.size(), nullptr, nullptr, nullptr, entry.c_str(), profile,
                           D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &errs);
    if (errs) { err += std::string((const char *)errs->GetBufferPointer(), errs->GetBufferSize()); errs->Release(); }
    if (FAILED(hr) || !code) { if (code) code->Release(); return std::string(); }
    cso.assign((const char *)code->GetBufferPointer(), code->GetBufferSize());
    code->Release();
    CreateDirectoryA((g_dir + "\\shadercache").c_str(), nullptr);
    if (FILE *fp = fopen(path.c_str(), "wb")) { fwrite(cso.data(), 1, cso.size(), fp); fclose(fp); }
    return cso;
}

DXGI_FORMAT fmtOf(reshadefx::texture_format f, DXGI_FORMAT *view, DXGI_FORMAT *viewSrgb)
{
    using F = reshadefx::texture_format;
    DXGI_FORMAT t;
    switch (f) {
    case F::r8: t = DXGI_FORMAT_R8_UNORM; break;
    case F::r16: t = DXGI_FORMAT_R16_UNORM; break;
    case F::r16f: t = DXGI_FORMAT_R16_FLOAT; break;
    case F::r32f: t = DXGI_FORMAT_R32_FLOAT; break;
    case F::r32u: t = DXGI_FORMAT_R32_UINT; break;
    case F::r32i: t = DXGI_FORMAT_R32_SINT; break;
    case F::rg8: t = DXGI_FORMAT_R8G8_UNORM; break;
    case F::rg16: t = DXGI_FORMAT_R16G16_UNORM; break;
    case F::rg16f: t = DXGI_FORMAT_R16G16_FLOAT; break;
    case F::rg32f: t = DXGI_FORMAT_R32G32_FLOAT; break;
    case F::rgba16: t = DXGI_FORMAT_R16G16B16A16_UNORM; break;
    case F::rgba16f: t = DXGI_FORMAT_R16G16B16A16_FLOAT; break;
    case F::rgba32f: t = DXGI_FORMAT_R32G32B32A32_FLOAT; break;
    case F::rgba32u: t = DXGI_FORMAT_R32G32B32A32_UINT; break;
    case F::rgba32i: t = DXGI_FORMAT_R32G32B32A32_SINT; break;
    case F::rgb10a2: t = DXGI_FORMAT_R10G10B10A2_UNORM; break;
    case F::rg11b10f: t = DXGI_FORMAT_R11G11B10_FLOAT; break;
    default:
        *view = DXGI_FORMAT_R8G8B8A8_UNORM;
        *viewSrgb = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        return DXGI_FORMAT_R8G8B8A8_TYPELESS;
    }
    *view = *viewSrgb = t;
    return t;
}

bool makeTex(Tex &T, int w, int h, int levels, DXGI_FORMAT tf, DXGI_FORMAT vf, DXGI_FORMAT vfs, bool rt)
{
    D3D11_TEXTURE2D_DESC td = {};
    td.Width = w; td.Height = h; td.MipLevels = levels; td.ArraySize = 1; td.Format = tf;
    td.SampleDesc.Count = 1; td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE | (rt ? D3D11_BIND_RENDER_TARGET : 0);
    td.MiscFlags = (levels > 1 && rt) ? D3D11_RESOURCE_MISC_GENERATE_MIPS : 0;
    if (FAILED(g_dev->CreateTexture2D(&td, nullptr, &T.tex))) return false;
    D3D11_SHADER_RESOURCE_VIEW_DESC sd = {};
    sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D; sd.Texture2D.MipLevels = levels;
    sd.Format = vf;
    if (FAILED(g_dev->CreateShaderResourceView(T.tex, &sd, &T.srv))) return false;
    sd.Format = vfs;
    if (FAILED(g_dev->CreateShaderResourceView(T.tex, &sd, &T.srvSrgb))) return false;
    if (rt) {
        D3D11_RENDER_TARGET_VIEW_DESC rd = {};
        rd.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
        rd.Format = vf;
        if (FAILED(g_dev->CreateRenderTargetView(T.tex, &rd, &T.rtv))) return false;
        rd.Format = vfs;
        if (FAILED(g_dev->CreateRenderTargetView(T.tex, &rd, &T.rtvSrgb))) return false;
    }
    T.w = w; T.h = h; T.levels = levels;
    return true;
}

void freeTex(Tex &T) { rel(T.srv); rel(T.srvSrgb); rel(T.rtv); rel(T.rtvSrgb); rel(T.tex); }

void freeEffect()
{
    for (Tex &t : g_tex) if (t.semantic.empty()) freeTex(t);
    g_tex.clear();
    for (Pass &p : g_pass) { rel(p.vs); rel(p.ps); rel(p.blend); }
    g_pass.clear();
    for (auto *s : g_samp) if (s) s->Release();
    g_samp.clear();
    freeTex(g_out);
    rel(g_cb);
    g_colorIdx = -1;
}

D3D11_BLEND blendOf(reshadefx::blend_factor f)
{
    using B = reshadefx::blend_factor;
    switch (f) {
    case B::zero: return D3D11_BLEND_ZERO;
    case B::one: return D3D11_BLEND_ONE;
    case B::source_color: return D3D11_BLEND_SRC_COLOR;
    case B::one_minus_source_color: return D3D11_BLEND_INV_SRC_COLOR;
    case B::dest_color: return D3D11_BLEND_DEST_COLOR;
    case B::one_minus_dest_color: return D3D11_BLEND_INV_DEST_COLOR;
    case B::source_alpha: return D3D11_BLEND_SRC_ALPHA;
    case B::one_minus_source_alpha: return D3D11_BLEND_INV_SRC_ALPHA;
    case B::dest_alpha: return D3D11_BLEND_DEST_ALPHA;
    default: return D3D11_BLEND_INV_DEST_ALPHA;
    }
}

// set a uniform's value from strings (preset) or a constant (initializer)
void putUniform(const reshadefx::uniform &u, const reshadefx::constant *c, const std::vector<std::string> *vals)
{
    unsigned n = u.type.components();
    if (u.offset + n * 4 > g_cbData.size()) return;
    for (unsigned i = 0; i < n; i++) {
        BYTE *d = &g_cbData[u.offset + i * 4];
        if (u.type.is_floating_point()) {
            float f = c ? c->as_float[i] : (i < vals->size() ? (float)atof((*vals)[i].c_str()) : 0.0f);
            memcpy(d, &f, 4);
        } else {
            int v = c ? c->as_int[i] : (i < vals->size() ? atoi((*vals)[i].c_str()) : 0);
            if (u.type.is_boolean()) v = v ? 1 : 0;
            memcpy(d, &v, 4);
        }
    }
}

const reshadefx::uniform *findUniform(const char *name)
{
    for (const auto &u : g_mod.uniforms) if (u.name == name) return &u;
    return nullptr;
}

void setUniformFloat(const char *name, float f)
{
    if (const auto *u = findUniform(name)) {
        std::vector<std::string> v(1, std::to_string(u->type.is_floating_point() ? f : (float)(int)lround(f)));
        if (!u->type.is_floating_point()) v[0] = std::to_string((int)lround(f));
        putUniform(*u, nullptr, &v);
    }
}

bool build(int bw, int bh, int preset)
{
    freeEffect();
    readPreset(preset);
    DWORD t0 = GetTickCount();
    reshadefx::preprocessor pp;
    pp.add_include_path(std::filesystem::u8path(g_dir + "\\shaders"));
    pp.add_macro_definition("__RESHADE__", "60500");
    pp.add_macro_definition("__RESHADE_PERFORMANCE_MODE__", "0");
    pp.add_macro_definition("__RENDERER__", "0xb000");
    pp.add_macro_definition("__VENDOR__", "0");
    pp.add_macro_definition("__DEVICE__", "0");
    pp.add_macro_definition("__APPLICATION__", "0");
    pp.add_macro_definition("BUFFER_WIDTH", std::to_string(bw));
    pp.add_macro_definition("BUFFER_HEIGHT", std::to_string(bh));
    pp.add_macro_definition("BUFFER_RCP_WIDTH", "(1.0 / BUFFER_WIDTH)");
    pp.add_macro_definition("BUFFER_RCP_HEIGHT", "(1.0 / BUFFER_HEIGHT)");
    pp.add_macro_definition("BUFFER_COLOR_SPACE", "1");
    pp.add_macro_definition("BUFFER_COLOR_BIT_DEPTH", "8");
    for (const std::string &d : split(g_presetDefs, ',')) {
        if (d.empty()) continue;
        size_t eq = d.find('=');
        if (eq == std::string::npos) pp.add_macro_definition(d, "1");
        else pp.add_macro_definition(trim(d.substr(0, eq)), trim(d.substr(eq + 1)));
    }
    if (!pp.append_file(std::filesystem::u8path(g_dir + "\\shaders\\crt-royale.fx"))) {
        vPlatLog("CRT Royale: preprocessing failed: %s", pp.errors().c_str());
        return false;
    }
    std::unique_ptr<reshadefx::codegen> cg(reshadefx::create_codegen_hlsl(50, false, false));
    reshadefx::parser parser;
    if (!parser.parse(pp.output(), cg.get())) {
        vPlatLog("CRT Royale: compile failed: %s", parser.errors().c_str());
        return false;
    }
    g_mod = cg->module();
    // shaders
    std::map<std::string, std::string> code;
    std::string errs;
    for (const auto &ep : g_mod.entry_points) {
        std::string hlsl, asmb;
        if (!cg->assemble_code_for_entry_point(ep.first, hlsl, asmb, errs)) { vPlatLog("CRT Royale: %s: %s", ep.first.c_str(), errs.c_str()); return false; }
        std::string cso = compileCached(hlsl, ep.first, ep.second == reshadefx::shader_type::vertex ? "vs_5_0" : "ps_5_0", errs);
        if (cso.empty()) { vPlatLog("CRT Royale: %s: %s", ep.first.c_str(), errs.c_str()); return false; }
        code[ep.first] = cso;
    }
    // textures
    for (const auto &t : g_mod.textures) {
        Tex T;
        T.name = t.unique_name;
        T.semantic = t.semantic;
        if (t.semantic == "COLOR") { g_colorIdx = (int)g_tex.size(); g_tex.push_back(T); continue; }
        if (!t.semantic.empty()) { g_tex.push_back(T); continue; }      // (DEPTH: a black dummy)
        DXGI_FORMAT vf, vfs, tf = fmtOf(t.format, &vf, &vfs);
        if (!makeTex(T, t.width, t.height, t.levels ? t.levels : 1, tf, vf, vfs, t.render_target)) {
            vPlatLog("CRT Royale: texture %s %ux%u failed", t.name.c_str(), t.width, t.height);
            return false;
        }
        g_tex.push_back(T);
    }
    if (g_colorIdx < 0) { vPlatLog("CRT Royale: no back buffer texture"); return false; }
    Tex &C = g_tex[g_colorIdx];
    if (!makeTex(C, bw, bh, 1, DXGI_FORMAT_B8G8R8A8_TYPELESS, DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_FORMAT_B8G8R8A8_UNORM_SRGB, true)
        || !makeTex(g_out, bw, bh, 1, DXGI_FORMAT_B8G8R8A8_TYPELESS, DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_FORMAT_B8G8R8A8_UNORM_SRGB, true))
        return false;
    C.semantic.clear();             // (ours to free)
    C.semantic = "";
    // samplers
    for (const auto &s : g_mod.samplers) {
        D3D11_SAMPLER_DESC d = {};
        d.Filter = (D3D11_FILTER)s.filter;
        d.AddressU = (D3D11_TEXTURE_ADDRESS_MODE)s.address_u;
        d.AddressV = (D3D11_TEXTURE_ADDRESS_MODE)s.address_v;
        d.AddressW = (D3D11_TEXTURE_ADDRESS_MODE)s.address_w;
        d.MipLODBias = s.lod_bias;
        d.MinLOD = s.min_lod;
        d.MaxLOD = s.max_lod;
        d.MaxAnisotropy = 16;
        d.ComparisonFunc = D3D11_COMPARISON_NEVER;
        ID3D11SamplerState *p = nullptr;
        g_dev->CreateSamplerState(&d, &p);
        g_samp.push_back(p);
    }
    // uniforms: initial values, then the preset's
    g_cbData.assign((g_mod.total_uniform_size + 15) & ~15u, 0);
    for (const auto &u : g_mod.uniforms)
        if (u.has_initializer_value) putUniform(u, &u.initializer_value, nullptr);
    // (one scanline for every two game lines - an arcade monitor's 240 - unless the preset says)
    if (!g_preset.count("scanline_thickness"))
        setUniformFloat("scanline_thickness", (float)(bh / 480 > 1 ? bh / 480 : 1));
    for (const auto &u : g_mod.uniforms) {
        auto it = g_preset.find(u.name);
        if (it != g_preset.end()) putUniform(u, nullptr, &it->second);
    }
    if (!g_cbData.empty()) {
        D3D11_BUFFER_DESC bd = {};
        bd.ByteWidth = (UINT)g_cbData.size(); bd.Usage = D3D11_USAGE_DYNAMIC;
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER; bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        if (FAILED(g_dev->CreateBuffer(&bd, nullptr, &g_cb))) return false;
    }
    // passes
    const reshadefx::technique *tech = nullptr;
    for (const auto &t : g_mod.techniques) if (t.name == "CRT_Royale") tech = &t;
    if (!tech && !g_mod.techniques.empty()) tech = &g_mod.techniques[0];
    if (!tech) { vPlatLog("CRT Royale: no technique"); return false; }
    for (const auto &pi : tech->passes) {
        Pass P;
        P.info = pi;
        const std::string &vs = code[pi.vs_entry_point];
        if (FAILED(g_dev->CreateVertexShader(vs.data(), vs.size(), nullptr, &P.vs))) return false;
        if (!pi.ps_entry_point.empty()) {
            const std::string &ps = code[pi.ps_entry_point];
            if (FAILED(g_dev->CreatePixelShader(ps.data(), ps.size(), nullptr, &P.ps))) return false;
        }
        D3D11_BLEND_DESC bd = {};
        for (int i = 0; i < 8; i++) {
            auto &r = bd.RenderTarget[i];
            r.BlendEnable = pi.blend_enable[i];
            r.SrcBlend = blendOf(pi.source_color_blend_factor[i]);
            r.DestBlend = blendOf(pi.dest_color_blend_factor[i]);
            r.BlendOp = (D3D11_BLEND_OP)pi.color_blend_op[i];
            r.SrcBlendAlpha = blendOf(pi.source_alpha_blend_factor[i]);
            r.DestBlendAlpha = blendOf(pi.dest_alpha_blend_factor[i]);
            r.BlendOpAlpha = (D3D11_BLEND_OP)pi.alpha_blend_op[i];
            r.RenderTargetWriteMask = pi.render_target_write_mask[i];
        }
        bd.IndependentBlendEnable = TRUE;
        g_dev->CreateBlendState(&bd, &P.blend);
        g_pass.push_back(P);
    }
    vPlatLog("CRT Royale (%s) ready: %dx%d, %d passes, %u ms", kPresetFile[preset], bw, bh, (int)g_pass.size(),
             (unsigned)(GetTickCount() - t0));
    return true;
}

Tex *texByName(const std::string &n)
{
    for (Tex &t : g_tex) if (t.name == n) return &t;
    return nullptr;
}

bool initCommon()
{
    static const char blit[] =
        "Texture2D t0 : register(t0); SamplerState s0 : register(s0);\n"
        "void vs(uint id : SV_VertexID, out float4 p : SV_Position, out float2 uv : TEXCOORD0)"
        "{ uv = float2((id == 2) ? 2.0 : 0.0, (id == 1) ? 2.0 : 0.0); p = float4(uv * float2(2, -2) + float2(-1, 1), 0, 1); }\n"
        "float4 ps(float4 p : SV_Position, float2 uv : TEXCOORD0) : SV_Target { return float4(t0.Sample(s0, uv).rgb, 1); }\n";
    std::string e;
    std::string v = compileCached(blit, "vs", "vs_5_0", e), p = compileCached(blit, "ps", "ps_5_0", e);
    if (v.empty() || p.empty()) { vPlatLog("CRT Royale: blit shader: %s", e.c_str()); return false; }
    static const char fit[] =
        "Texture2D t0 : register(t0); cbuffer c : register(b0) { float4 r; };\n"
        "float4 w4(float f) { float f2 = f * f, f3 = f2 * f;\n"
        "  return float4(-0.5*f3 + f2 - 0.5*f, 1.5*f3 - 2.5*f2 + 1, -1.5*f3 + 2*f2 + 0.5*f, 0.5*f3 - 0.5*f2); }\n"
        "float4 ps(float4 p : SV_Position) : SV_Target {\n"
        "  float2 s = (p.xy - r.xy) * r.zw - 0.5; float2 i = floor(s); float2 f = s - i;\n"
        "  float4 wx = w4(f.x), wy = w4(f.y); uint W, H; t0.GetDimensions(W, H); float3 c = 0;\n"
        "  [unroll] for (int y = 0; y < 4; y++) { float3 row = 0;\n"
        "    [unroll] for (int x = 0; x < 4; x++) row += wx[x] * t0.Load(int3(clamp(int2(i) + int2(x - 1, y - 1), 0, int2(W, H) - 1), 0)).rgb;\n"
        "    c += wy[y] * row; }\n"
        "  return float4(saturate(c), 1); }\n";
    std::string fp = compileCached(fit, "ps", "ps_5_0", e);
    if (fp.empty() || FAILED(g_dev->CreatePixelShader(fp.data(), fp.size(), nullptr, &g_fitPs)))
        g_fitPs = nullptr;   // (falls back to the pixel perfect picture)
    if (FAILED(g_dev->CreateVertexShader(v.data(), v.size(), nullptr, &g_blitVs))
        || FAILED(g_dev->CreatePixelShader(p.data(), p.size(), nullptr, &g_blitPs)))
        return false;
    D3D11_SAMPLER_DESC sd = {};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    g_dev->CreateSamplerState(&sd, &g_point);
    D3D11_RASTERIZER_DESC rd = {};
    rd.FillMode = D3D11_FILL_SOLID; rd.CullMode = D3D11_CULL_NONE; rd.DepthClipEnable = TRUE;
    g_dev->CreateRasterizerState(&rd, &g_rast);
    D3D11_DEPTH_STENCIL_DESC dd = {};
    dd.DepthEnable = FALSE; dd.StencilEnable = FALSE;
    g_dev->CreateDepthStencilState(&dd, &g_ds);
    D3D11_TEXTURE2D_DESC td = {};
    td.Width = td.Height = 1; td.MipLevels = td.ArraySize = 1; td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1; td.Usage = D3D11_USAGE_DEFAULT; td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    DWORD zero = 0;
    D3D11_SUBRESOURCE_DATA init = { &zero, 4, 4 };
    g_dev->CreateTexture2D(&td, &init, &g_dummy);
    if (g_dummy) g_dev->CreateShaderResourceView(g_dummy, nullptr, &g_dummySrv);
    g_t0 = GetTickCount();
    return true;
}

void unbindAll()
{
    ID3D11ShaderResourceView *nul[16] = {};
    g_ctx->PSSetShaderResources(0, 16, nul);
    g_ctx->VSSetShaderResources(0, 16, nul);
    g_ctx->OMSetRenderTargets(0, nullptr, nullptr);
}
}  // namespace

extern "C" int iRoyaleInit(void *pDev, void *pCtx, void *pfnCompile, const char *szDir)
{
    g_dev = (ID3D11Device *)pDev;
    g_ctx = (ID3D11DeviceContext *)pCtx;
    g_compile = (PFN_COMPILE)pfnCompile;
    g_dir = szDir;
    g_failed = false;
    g_bw = g_bh = 0;
    g_curvedBuilt = -1;
    if (GetFileAttributesA((g_dir + "\\shaders\\crt-royale.fx").c_str()) == INVALID_FILE_ATTRIBUTES) {
        vPlatLog("CRT Royale: shaders\\crt-royale.fx missing");
        g_failed = true;
        return 0;
    }
    if (!g_compile || !initCommon()) { g_failed = true; return 0; }
    return 1;
}

extern "C" void vRoyaleRelease(void)
{
    freeEffect();
    rel(g_blitVs); rel(g_blitPs); rel(g_fitPs); rel(g_fitCb); rel(g_point); rel(g_rast); rel(g_ds); rel(g_dummySrv); rel(g_dummy);
    g_dev = nullptr;
    g_ctx = nullptr;
}

// the game frame (640x480) through CRT Royale into the window's back buffer; 0 = not possible (the
// caller uses the built-in CRT)
extern "C" int giFbW;
extern "C" int iRoyaleRender(void *pGameSrv, void *pBackRtv, int iBackW, int iBackH, int iPreset, int iShakeX, int iShakeY, int iFit, int iSize)
{
    if (g_failed || !g_dev)
        return 0;
    // a whole multiple of 640x480 (like Friday the 13th): every game line lands on the same number
    // of screen lines, so each one gets its own clean scanline instead of beating against them
    int k = iBackW / giFbW < iBackH / 480 ? iBackW / giFbW : iBackH / 480;     // (giFbW: 640, or more for the widescreen picture)
    int bw, bh;
    if (k >= 1) { bw = giFbW * k; bh = 480 * k; }
    else {
        bw = iBackW; bh = iBackW * 480 / giFbW;
        if (bh > iBackH) { bh = iBackH; bw = iBackH * giFbW / 480; }
        bw &= ~1; bh &= ~1;
    }
    if (bw < 64 || bh < 48)
        return 0;
    if (bw != g_bw || bh != g_bh || iPreset != g_curvedBuilt) {
        if (!build(bw, bh, iPreset < 0 || iPreset > 2 ? 0 : iPreset)) {
            freeEffect();
            g_failed = true;
            vPlatLog("CRT Royale unavailable: using the built-in CRT");
            return 0;
        }
        g_bw = bw; g_bh = bh; g_curvedBuilt = iPreset;
    }
    Tex &C = g_tex[g_colorIdx];
    // per frame uniforms
    for (const auto &u : g_mod.uniforms)
        for (const auto &a : u.annotations)
            if (a.name == "source") {
                const std::string &s = a.value.string_data;
                float f;
                unsigned n;
                if (s == "timer") { f = (float)(GetTickCount() - g_t0); memcpy(&g_cbData[u.offset], &f, 4); }
                else if (s == "frametime") { f = 16.7f; memcpy(&g_cbData[u.offset], &f, 4); }
                else if (s == "framecount") { n = g_frame; memcpy(&g_cbData[u.offset], &n, 4); }
                else if (s == "overlay_active" || s == "overlay_open") { n = 0; memcpy(&g_cbData[u.offset], &n, 4); }
            }
    if (g_cb) {
        D3D11_MAPPED_SUBRESOURCE m;
        if (SUCCEEDED(g_ctx->Map(g_cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
            memcpy(m.pData, g_cbData.data(), g_cbData.size());
            g_ctx->Unmap(g_cb, 0);
        }
    }
    unbindAll();
    g_ctx->IASetInputLayout(nullptr);
    g_ctx->RSSetState(g_rast);
    g_ctx->OMSetDepthStencilState(g_ds, 0);
    g_ctx->GSSetShader(nullptr, nullptr, 0);
    // 1: the game, sharp, into the back buffer texture (shaken like the game's own screen)
    {
        float k = (float)bw / (float)giFbW;
        D3D11_VIEWPORT vp = { iShakeX * k, iShakeY * k, (float)bw, (float)bh, 0, 1 };
        float black[4] = { 0, 0, 0, 1 };
        g_ctx->ClearRenderTargetView(C.rtv, black);
        g_ctx->OMSetRenderTargets(1, &C.rtv, nullptr);
        g_ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff);
        g_ctx->RSSetViewports(1, &vp);
        g_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        g_ctx->VSSetShader(g_blitVs, nullptr, 0);
        g_ctx->PSSetShader(g_blitPs, nullptr, 0);
        ID3D11ShaderResourceView *srv = (ID3D11ShaderResourceView *)pGameSrv;
        g_ctx->PSSetShaderResources(0, 1, &srv);
        g_ctx->PSSetSamplers(0, 1, &g_point);
        g_ctx->Draw(3, 0);
        unbindAll();
    }
    // 2: the passes
    if (g_cb) { g_ctx->VSSetConstantBuffers(0, 1, &g_cb); g_ctx->PSSetConstantBuffers(0, 1, &g_cb); }
    for (Pass &P : g_pass) {
        const reshadefx::pass &pi = P.info;
        ID3D11RenderTargetView *rtv[8] = {};
        int n = 0, vw = bw, vh = bh;
        bool toBack = pi.render_target_names[0].empty();
        Tex *rts[8] = {};
        if (toBack) {
            rtv[0] = pi.srgb_write_enable ? g_out.rtvSrgb : g_out.rtv;
            n = 1;
            // (ReShade keeps what was there: start from the current picture)
            g_ctx->CopyResource(g_out.tex, C.tex);
        } else {
            for (int i = 0; i < 8 && !pi.render_target_names[i].empty(); i++) {
                Tex *t = texByName(pi.render_target_names[i]);
                if (!t || !t->rtv) continue;
                rts[n] = t;
                rtv[n++] = pi.srgb_write_enable ? t->rtvSrgb : t->rtv;
            }
            if (n) { vw = rts[0]->w; vh = rts[0]->h; }
        }
        if (pi.viewport_width) vw = pi.viewport_width;
        if (pi.viewport_height) vh = pi.viewport_height;
        unbindAll();
        if (pi.clear_render_targets) {
            float z[4] = { 0, 0, 0, 0 };
            for (int i = 0; i < n; i++) g_ctx->ClearRenderTargetView(rtv[i], z);
        }
        g_ctx->OMSetRenderTargets(n, rtv, nullptr);
        g_ctx->OMSetBlendState(P.blend, nullptr, 0xffffffff);
        D3D11_VIEWPORT vp = { 0, 0, (float)vw, (float)vh, 0, 1 };
        g_ctx->RSSetViewports(1, &vp);
        D3D11_PRIMITIVE_TOPOLOGY topo = D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
        switch (pi.topology) {
        case reshadefx::primitive_topology::point_list: topo = D3D11_PRIMITIVE_TOPOLOGY_POINTLIST; break;
        case reshadefx::primitive_topology::line_list: topo = D3D11_PRIMITIVE_TOPOLOGY_LINELIST; break;
        case reshadefx::primitive_topology::line_strip: topo = D3D11_PRIMITIVE_TOPOLOGY_LINESTRIP; break;
        case reshadefx::primitive_topology::triangle_strip: topo = D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP; break;
        default: break;
        }
        g_ctx->IASetPrimitiveTopology(topo);
        g_ctx->VSSetShader(P.vs, nullptr, 0);
        g_ctx->PSSetShader(P.ps, nullptr, 0);
        for (const auto &b : pi.texture_bindings) {
            const std::string &tn = g_mod.samplers[b.index].texture_name;
            Tex *t = texByName(tn);
            ID3D11ShaderResourceView *srv = (t && t->srv) ? (b.srgb ? t->srvSrgb : t->srv) : g_dummySrv;
            g_ctx->VSSetShaderResources(b.entry_point_binding, 1, &srv);
            g_ctx->PSSetShaderResources(b.entry_point_binding, 1, &srv);
        }
        for (const auto &b : pi.sampler_bindings) {
            ID3D11SamplerState *s = g_samp[b.index];
            g_ctx->VSSetSamplers(b.entry_point_binding, 1, &s);
            g_ctx->PSSetSamplers(b.entry_point_binding, 1, &s);
        }
        g_ctx->Draw(pi.num_vertices, 0);
        unbindAll();
        if (toBack)
            g_ctx->CopyResource(C.tex, g_out.tex);
        else if (pi.generate_mipmaps)
            for (int i = 0; i < n; i++) if (rts[i]->levels > 1) g_ctx->GenerateMips(rts[i]->srv);
    }
    // 3: into the middle of the window
    {
        ID3D11RenderTargetView *back = (ID3D11RenderTargetView *)pBackRtv;
        ID3D11Resource *res = nullptr;
        float black[4] = { 0, 0, 0, 1 };
        g_ctx->ClearRenderTargetView(back, black);
        // full screen: the 4:3 picture as big as the screen allows (times PICTURE SIZE), scaled up
        // sharply from the whole-multiple picture; otherwise the picture 1:1 in the middle
        if (iSize < 50) iSize = 50;
        if (iSize > 100) iSize = 100;
        int fh = iBackH, fw = iBackH * giFbW / 480;
        if (fw > iBackW) { fw = iBackW; fh = iBackW * 480 / giFbW; }
        fw = fw * iSize / 100; fh = fh * iSize / 100;
        if (iFit && g_fitPs && fh > bh + 2) {
            if (!g_fitCb) {
                D3D11_BUFFER_DESC d = {};
                d.ByteWidth = 16; d.Usage = D3D11_USAGE_DYNAMIC;
                d.BindFlags = D3D11_BIND_CONSTANT_BUFFER; d.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
                g_dev->CreateBuffer(&d, nullptr, &g_fitCb);
            }
            float fx = (float)((iBackW - fw) / 2), fy = (float)((iBackH - fh) / 2);
            D3D11_MAPPED_SUBRESOURCE m;
            if (g_fitCb && SUCCEEDED(g_ctx->Map(g_fitCb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
                float r[4] = { fx, fy, (float)bw / fw, (float)bh / fh };
                memcpy(m.pData, r, 16);
                g_ctx->Unmap(g_fitCb, 0);
            }
            D3D11_VIEWPORT vp = { fx, fy, (float)fw, (float)fh, 0, 1 };
            g_ctx->OMSetRenderTargets(1, &back, nullptr);
            g_ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff);
            g_ctx->RSSetViewports(1, &vp);
            g_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            g_ctx->VSSetShader(g_blitVs, nullptr, 0);
            g_ctx->PSSetShader(g_fitPs, nullptr, 0);
            g_ctx->PSSetConstantBuffers(0, 1, &g_fitCb);
            g_ctx->PSSetShaderResources(0, 1, &C.srv);
            g_ctx->Draw(3, 0);
            unbindAll();
        } else {
            back->GetResource(&res);
            if (res) {
                g_ctx->CopySubresourceRegion(res, 0, (iBackW - bw) / 2, (iBackH - bh) / 2, 0, C.tex, 0, nullptr);
                res->Release();
            }
        }
    }
    g_ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff);
    g_ctx->RSSetState(nullptr);
    g_ctx->OMSetDepthStencilState(nullptr, 0);
    g_frame++;
    return 1;
}
