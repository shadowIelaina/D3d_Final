#include "ui/NavOverlay.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "core/DescriptorHeap.h"
#include "core/FrameResources.h"
#include "core/Input.h"
#include "core/Log.h"
#include "core/RootSignatureBuilder.h"
#include "core/ShaderCompiler.h"
#include "core/Uploader.h"
#include "ui/BitmapFont.h"
#include "ui/UiText.h"

namespace si {
namespace {

constexpr float kDeg = 57.29577951308232f;

// ── 配色（0xAARRGGBB）：暖金描边 + 深蓝底板，与调试 HUD / 原神式 UI 一致 ──
constexpr uint32_t kColPanel      = 0xF20D1524u;
constexpr uint32_t kColBackdrop   = 0x99070C16u;
constexpr uint32_t kColEdge       = 0xFFD9A441u;
constexpr uint32_t kColEdgeSoft   = 0x73D9A441u;
constexpr uint32_t kColGold       = 0xFFFFD98Au;
constexpr uint32_t kColGoldBright = 0xFFFFC24Du;
constexpr uint32_t kColCream      = 0xFFFFF2C4u;
constexpr uint32_t kColText       = 0xFFE8F4FFu;
constexpr uint32_t kColTextDim    = 0xFF8FA8C0u;
constexpr uint32_t kColHudCyan    = 0xFFBFF0FFu;
constexpr uint32_t kColMint       = 0xFF9AE6B4u;
constexpr uint32_t kColCyan       = 0xFF7FE3FFu;
constexpr uint32_t kColRed        = 0xFFFF6A4Du;
constexpr uint32_t kColPink       = 0xFFFF6FB5u;
constexpr uint32_t kColWood       = 0xFFFFC24Du;

// ── --demo-ui 假数据源常量 ──
constexpr float kDemoIslandRadius = 192.0f;   // 与现状首岛同尺度（Terrain kWorldSize = 384）
constexpr float kDemoMapMargin    = 60.0f;
constexpr float kDemoSpan         = 2.0f * (kDemoIslandRadius + kDemoMapMargin);   // 504 m
constexpr float kDemoWalkRadius   = 68.0f;    // 假玩家绕岛心的圆环半径
constexpr float kDemoRevealRadius = 104.0f;   // 演示用探索揭示半径（绕环行走最远揭示到 68+104=172 m，岛岸外圈与远海留迷雾；正式规则由 B 的 RevealFog 负责）
constexpr float kDemoCycle        = 48.0f;    // 假事件 / 假提示周期（秒）
constexpr float kDemoEventLife    = 2.6f;     // 横幅时长：0.22 s 滑入 + 2.0 s 停留 + 0.38 s 淡出
constexpr uint32_t kCollectedTotal = 8;       // 每岛收集总数（与横幅「收集 n / 8」一致；收集进度按 Collected 事件自计）

// 文案全部来自 UiText.h（中文 UTF-8；新增字自动进字体图集）
const char* kLandmarkTags[8] = {UiText::TagSummit, UiText::TagDock, UiText::TagLantern, UiText::TagBridge,
                                UiText::TagSpring, UiText::TagLookout, UiText::TagCave,    UiText::TagShrine};
const char* kCardinal8[8] = {UiText::DirN, UiText::DirNE, UiText::DirE,  UiText::DirSE,
                             UiText::DirS, UiText::DirSW, UiText::DirW,  UiText::DirNW};

inline float Sat(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }

inline float WrapPi(float a) {
    while (a > 3.14159265358979f) a -= 6.28318530717959f;
    while (a < -3.14159265358979f) a += 6.28318530717959f;
    return a;
}

inline uint32_t WithAlpha(uint32_t col, float a) {
    const float base = static_cast<float>((col >> 24) & 0xFFu) * Sat(a);
    return (col & 0x00FFFFFFu) | (static_cast<uint32_t>(base + 0.5f) << 24);
}

// 文字阴影：同透明度的深色（保证亮背景上可读）
inline uint32_t ShadowOf(uint32_t col) {
    const uint32_t a = ((col >> 24) & 0xFFu) * 200u / 255u;
    return (a << 24) | 0x000A0E18u;
}

inline void Unpack(uint32_t argb, float* out) {
    out[0] = static_cast<float>((argb >> 16) & 0xFFu) / 255.0f;
    out[1] = static_cast<float>((argb >> 8) & 0xFFu) / 255.0f;
    out[2] = static_cast<float>(argb & 0xFFu) / 255.0f;
    out[3] = static_cast<float>((argb >> 24) & 0xFFu) / 255.0f;
}

inline const char* IslandName(uint32_t id) {
    switch (id) {
        case 1: return UiText::Isle1;
        case 2: return UiText::Isle2;
        case 3: return UiText::Isle3;
        default: return UiText::IsleUnknown;
    }
}

// 交互键（契约值 BOARD / LAND / LIGHT / BREAK / PUSH，英文大写）→ 上屏中文；未知键原样显示
inline const char* PromptLabel(const char* key) {
    if (!key) return UiText::PromptUse;
    if (std::strcmp(key, "BOARD") == 0) return UiText::PromptBoard;
    if (std::strcmp(key, "LAND") == 0) return UiText::PromptLand;
    if (std::strcmp(key, "LIGHT") == 0) return UiText::PromptLight;
    if (std::strcmp(key, "BREAK") == 0) return UiText::PromptBreak;
    if (std::strcmp(key, "PUSH") == 0) return UiText::PromptPush;
    if (std::strcmp(key, "ALTAR") == 0) return UiText::PromptAltar;   // 批次33：山顶神祠装置
    return key;
}

inline const char* CardinalLabel(int deg) {   // deg 为 45 的倍数（0 = 北）
    return kCardinal8[((deg % 360 + 360) % 360) / 45];
}

// ── 海图面板布局（以 1920×1080 为基准等比缩放） ──
struct MapLayout {
    float W = 1920.0f, H = 1080.0f, s = 1.0f;
    float px = 0, py = 0, pw = 0, ph = 0;     // 面板
    float header = 0, footer = 0;
    float vx = 0, vy = 0, side = 0;           // 海图视口（正方形）
    float sx = 0, sw = 0;                     // 侧栏
};

MapLayout ComputeMapLayout(float W, float H) {
    MapLayout L;
    L.W = W;
    L.H = H;
    L.s = std::min(W / 1920.0f, H / 1080.0f);
    const float s = L.s;
    L.px = 80.0f * s;
    L.py = 54.0f * s;
    L.pw = W - 160.0f * s;
    L.ph = H - 108.0f * s;
    L.header = 56.0f * s;
    L.footer = 36.0f * s;
    L.vx = L.px + 24.0f * s;
    L.vy = L.py + L.header + 14.0f * s;
    L.side = std::min(L.ph - L.header - L.footer - 28.0f * s, L.pw * 0.60f);
    L.sx = L.vx + L.side + 26.0f * s;
    L.sw = (L.px + L.pw - 24.0f * s) - L.sx;
    return L;
}

struct MapView {
    float originX = -252.0f, originZ = -252.0f, spanX = 504.0f, spanZ = 504.0f;
    float mapPx = 0, mx0 = 0, my0 = 0;   // 当前缩放下底图的屏幕矩形（左上角 mx0,my0，边长 mapPx）
};

MapView MakeMapView(const MapLayout& L, const NavState& st, float zoom, float panX, float panZ) {
    MapView v;
    const IslandMapData* m = st.map;
    if (m && m->spanX > 1.0f && m->spanZ > 1.0f) {
        v.originX = m->originX;
        v.originZ = m->originZ;
        v.spanX = m->spanX;
        v.spanZ = m->spanZ;
    }
    v.mapPx = L.side * zoom;
    // panX / panZ = 视野中心相对底图中心的世界偏移（米）；拖拽向右 → panX 增大 → 底图右移
    v.mx0 = L.vx + L.side * 0.5f - v.mapPx * 0.5f + panX * (v.mapPx / v.spanX);
    v.my0 = L.vy + L.side * 0.5f - v.mapPx * 0.5f + panZ * (v.mapPx / v.spanZ);
    return v;
}

inline void WorldToMapScreen(const MapView& v, float wx, float wz, float& sx, float& sy) {
    sx = v.mx0 + (wx - v.originX) / v.spanX * v.mapPx;
    sy = v.my0 + (wz - v.originZ) / v.spanZ * v.mapPx;
}

inline void MapScreenToWorld(const MapView& v, float sx, float sy, float& wx, float& wz) {
    wx = v.originX + (sx - v.mx0) / v.mapPx * v.spanX;
    wz = v.originZ + (sy - v.my0) / v.mapPx * v.spanZ;
}

inline bool InsideViewport(const MapLayout& L, float x, float y, float margin = 0.0f) {
    return x >= L.vx + margin && x <= L.vx + L.side - margin && y >= L.vy + margin && y <= L.vy + L.side - margin;
}

uint64_t FogChecksum(const uint8_t* fog, uint32_t bytes) {
    uint64_t h = 1469598103934665603ull;
    for (uint32_t i = 0; i < bytes; ++i) {
        h ^= fog[i];
        h *= 1099511628211ull;
    }
    return h;
}

}  // namespace

// ─────────────────────────────────────────────────────────────
// 资源接入
// ─────────────────────────────────────────────────────────────
void NavOverlay::CreateGpu(ID3D12Device* device, ShaderCompiler& compiler, DescriptorHeap& srvHeap,
                           Uploader& uploader, uint32_t fontSrvIndex, DXGI_FORMAT rtvFormat) {
    m_device = device;
    m_srvHeap = &srvHeap;
    m_uploader = &uploader;
    m_fontSrvIndex = fontSrvIndex;

    // 2 张连续 SRV：海图底图 512² RGBA8 + 迷雾 256² R8（直接 srvHeap.Allocate(2)，参照 PostPass）
    m_mapSrvIndex = srvHeap.Allocate(2);
    m_fogSrvIndex = m_mapSrvIndex + 1;

    auto makeTexture = [&](uint32_t size, DXGI_FORMAT fmt, uint32_t srvIndex, ComPtr<ID3D12Resource>& out,
                           const wchar_t* name, const char* what) {
        const D3D12_HEAP_PROPERTIES heap = HeapProps(D3D12_HEAP_TYPE_DEFAULT);
        const D3D12_RESOURCE_DESC desc = Texture2DDesc(size, size, fmt);
        SI_CHECK(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                                                 D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&out)),
                 what);
        out->SetName(name);
        D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
        srv.Format = fmt;
        srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srv.Texture2D.MostDetailedMip = 0;
        srv.Texture2D.MipLevels = 1;
        device->CreateShaderResourceView(out.Get(), &srv, srvHeap.Cpu(srvIndex));
    };
    makeTexture(IslandMapData::kMapRes, DXGI_FORMAT_R8G8B8A8_UNORM, m_mapSrvIndex, m_mapTex, L"NavChartBase",
                "CreateCommittedResource(NavChartBase)");
    makeTexture(IslandMapData::kFogRes, DXGI_FORMAT_R8_UNORM, m_fogSrvIndex, m_fogTex, L"NavChartFog",
                "CreateCommittedResource(NavChartFog)");

    // 根签名：一张 SRV 表（t0）+ 线性 CLAMP 静态采样器（与 Hud 同布局；三个 PSO 共用）
    RootSignatureBuilder builder;
    builder.AddSrvTable(0, 1, D3D12_SHADER_VISIBILITY_PIXEL);
    builder.AddStaticSampler(0, D3D12_FILTER_MIN_MAG_MIP_LINEAR, D3D12_TEXTURE_ADDRESS_MODE_CLAMP,
                             D3D12_SHADER_VISIBILITY_PIXEL);
    m_rootSignature = builder.Build(device, L"NavOverlayRootSignature");

    ComPtr<IDxcBlob> vsBlob = compiler.Compile(L"NavMap.hlsl", L"VSMain", compiler.VsProfile());
    D3D12_INPUT_ELEMENT_DESC layout[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 8, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 16, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
    };
    auto makePso = [&](const wchar_t* entry, ComPtr<ID3D12PipelineState>& out, const char* what) {
        ComPtr<IDxcBlob> psBlob = compiler.Compile(L"NavMap.hlsl", entry, compiler.PsProfile());
        D3D12_GRAPHICS_PIPELINE_STATE_DESC pso{};
        pso.pRootSignature = m_rootSignature.Get();
        pso.VS = {vsBlob->GetBufferPointer(), vsBlob->GetBufferSize()};
        pso.PS = {psBlob->GetBufferPointer(), psBlob->GetBufferSize()};
        auto& rt = pso.BlendState.RenderTarget[0];
        rt.BlendEnable = TRUE;
        rt.SrcBlend = D3D12_BLEND_SRC_ALPHA;
        rt.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
        rt.BlendOp = D3D12_BLEND_OP_ADD;
        rt.SrcBlendAlpha = D3D12_BLEND_ONE;
        rt.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
        rt.BlendOpAlpha = D3D12_BLEND_OP_ADD;
        rt.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
        pso.SampleMask = UINT_MAX;
        pso.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        pso.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        pso.RasterizerState.FrontCounterClockwise = FALSE;
        pso.RasterizerState.DepthClipEnable = TRUE;
        pso.DepthStencilState.DepthEnable = FALSE;
        pso.DepthStencilState.StencilEnable = FALSE;
        pso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
        pso.InputLayout = {layout, _countof(layout)};
        pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        pso.NumRenderTargets = 1;
        pso.RTVFormats[0] = rtvFormat;
        pso.SampleDesc.Count = 1;
        SI_CHECK(device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&out)), what);
    };
    makePso(L"PSMask", m_psoMask, "CreateGraphicsPipelineState(Nav.Mask)");
    makePso(L"PSChart", m_psoChart, "CreateGraphicsPipelineState(Nav.Chart)");
    makePso(L"PSFog", m_psoFog, "CreateGraphicsPipelineState(Nav.Fog)");

    // 顶点批次预留容量（避免每帧重分配）
    m_bg.reserve(256);
    m_chart.reserve(6);
    m_fog.reserve(6);
    m_fg.reserve(8192);
    m_ndcScratch.reserve(8192);

    // 设备重建后：强制重新上传当前岛的底图 / 迷雾（CPU 侧数据保留：演示海图 / 假数据时钟 / 横幅队列）
    m_loadedMap = nullptr;
    m_loadedIsland = 0xFFFFFFFFu;
    m_texUploaded = false;
    m_fogChecksum = 0;
    m_lastFogUploadTime = -1e9f;
    m_mapWasOpenForFog = false;

    LogInfo("导航叠层就绪（罗盘 / 提示 / 海图 / 迷雾；2 张 SRV，3 个 PSO）");
}

void NavOverlay::Destroy() {
    m_bg.clear();
    m_chart.clear();
    m_fog.clear();
    m_fg.clear();
    m_ndcScratch.clear();
    m_psoFog.Reset();
    m_psoChart.Reset();
    m_psoMask.Reset();
    m_rootSignature.Reset();
    m_mapTex.Reset();
    m_fogTex.Reset();
    m_device = nullptr;
    m_srvHeap = nullptr;
    m_uploader = nullptr;
    m_loadedMap = nullptr;
    m_loadedIsland = 0xFFFFFFFFu;
    m_texUploaded = false;
    m_fogChecksum = 0;
    m_lastDrawCalls = 0;
    m_lastTriangles = 0;
}

// ─────────────────────────────────────────────────────────────
// 顶点工具
// ─────────────────────────────────────────────────────────────
void NavOverlay::PushQuad(std::vector<Vertex>& b, float x0, float y0, float x1, float y1, float u0, float v0,
                          float u1, float v1, uint32_t c00, uint32_t c10, uint32_t c11, uint32_t c01) {
    float a[4], c[4], d[4], e[4];
    Unpack(c00, a);
    Unpack(c10, c);
    Unpack(c11, d);
    Unpack(c01, e);
    const Vertex v00{{x0, y0}, {u0, v0}, {a[0], a[1], a[2], a[3]}};
    const Vertex v10{{x1, y0}, {u1, v0}, {c[0], c[1], c[2], c[3]}};
    const Vertex v11{{x1, y1}, {u1, v1}, {d[0], d[1], d[2], d[3]}};
    const Vertex v01{{x0, y1}, {u0, v1}, {e[0], e[1], e[2], e[3]}};
    b.push_back(v00);
    b.push_back(v10);
    b.push_back(v11);
    b.push_back(v00);
    b.push_back(v11);
    b.push_back(v01);
}

void NavOverlay::AddRect(std::vector<Vertex>& b, float x, float y, float w, float h, uint32_t col) {
    if (w <= 0.0f || h <= 0.0f) return;
    float uv[4];
    BitmapFont::SolidUV(uv);
    PushQuad(b, x, y, x + w, y + h, uv[0], uv[1], uv[2], uv[3], col, col, col, col);
}

void NavOverlay::AddRectGradX(std::vector<Vertex>& b, float x, float y, float w, float h, uint32_t leftCol,
                              uint32_t rightCol) {
    if (w <= 0.0f || h <= 0.0f) return;
    float uv[4];
    BitmapFont::SolidUV(uv);
    PushQuad(b, x, y, x + w, y + h, uv[0], uv[1], uv[2], uv[3], leftCol, rightCol, rightCol, leftCol);
}

void NavOverlay::AddTexQuad(std::vector<Vertex>& b, float x0, float y0, float x1, float y1, float u0, float v0,
                            float u1, float v1, uint32_t col) {
    PushQuad(b, x0, y0, x1, y1, u0, v0, u1, v1, col, col, col, col);
}

void NavOverlay::AddTri(std::vector<Vertex>& b, float x0, float y0, float x1, float y1, float x2, float y2,
                        uint32_t col) {
    float uv[4];
    BitmapFont::SolidUV(uv);
    const float u = (uv[0] + uv[2]) * 0.5f;
    const float v = (uv[1] + uv[3]) * 0.5f;
    float c[4];
    Unpack(col, c);
    const Vertex a{{x0, y0}, {u, v}, {c[0], c[1], c[2], c[3]}};
    const Vertex bb{{x1, y1}, {u, v}, {c[0], c[1], c[2], c[3]}};
    const Vertex cc{{x2, y2}, {u, v}, {c[0], c[1], c[2], c[3]}};
    b.push_back(a);
    b.push_back(bb);
    b.push_back(cc);
}

void NavOverlay::AddDiamond(std::vector<Vertex>& b, float cx, float cy, float r, uint32_t fill, bool outline) {
    if (outline) {
        const float R = r + 2.0f * std::max(1.0f, m_uiScale);
        AddTri(b, cx, cy - R, cx - R, cy, cx + R, cy, 0xD0080C14u);
        AddTri(b, cx, cy + R, cx + R, cy, cx - R, cy, 0xD0080C14u);
    }
    AddTri(b, cx, cy - r, cx - r, cy, cx + r, cy, fill);
    AddTri(b, cx, cy + r, cx + r, cy, cx - r, cy, fill);
}

float NavOverlay::TextWidth(float scale, const char* text) const {
    if (!text || !*text) return 0.0f;
    const float rs = m_uiScale > 0.0f ? m_uiScale : 1.0f;
    return BitmapFont::TextWidth(text, scale, rs);
}

void NavOverlay::AddTextRaw(std::vector<Vertex>& b, float x, float y, float scale, uint32_t col, const char* text) {
    // UTF-8 混排：ASCII 走 5×7 点阵，汉字走中文点阵（12/16/24 px 自动选档，按 ASCII 字高居中）
    const float rs = m_uiScale > 0.0f ? m_uiScale : 1.0f;
    float cursor = x;
    const char* p = text;
    BitmapFont::GlyphQuad g;
    while (BitmapFont::NextGlyph(p, scale, rs, g)) {
        if (!g.space) {
            PushQuad(b, cursor, y + g.yOff, cursor + g.w, y + g.yOff + g.h, g.uv[0], g.uv[1], g.uv[2], g.uv[3], col,
                    col, col, col);
        }
        cursor += g.advance;
    }
}

void NavOverlay::AddText(std::vector<Vertex>& b, float x, float y, float scale, uint32_t col, const char* text) {
    if (!text || !*text) return;
    const float off = std::max(1.0f, 1.2f * m_uiScale);
    AddTextRaw(b, x + off, y + off, scale, ShadowOf(col), text);
    AddTextRaw(b, x, y, scale, col, text);
}

void NavOverlay::AddTextCentered(std::vector<Vertex>& b, float cx, float y, float scale, uint32_t col,
                                 const char* text) {
    AddText(b, cx - TextWidth(scale, text) * 0.5f, y, scale, col, text);
}

void NavOverlay::AddTextRight(std::vector<Vertex>& b, float xRight, float y, float scale, uint32_t col,
                              const char* text) {
    AddText(b, xRight - TextWidth(scale, text), y, scale, col, text);
}

void NavOverlay::AddLabel(std::vector<Vertex>& b, float cx, float y, float scale, uint32_t col, const char* text) {
    const float k = std::max(1.0f, m_uiScale);
    const float w = TextWidth(scale, text);
    const float h = BitmapFont::kGlyphH * scale;
    AddRect(b, cx - w * 0.5f - 5.0f * k, y - 2.5f * k, w + 10.0f * k, h + 5.0f * k, 0xB00B1220u);
    AddTextCentered(b, cx, y, scale, col, text);
}

// ─────────────────────────────────────────────────────────────
// UI 输入：M 开关海图 / 图内缩放平移放钉删钉 / Esc 关图
// ─────────────────────────────────────────────────────────────
void NavOverlay::UpdateInput(const Input& input, NavState& st, float dt, bool handleMapKeys) {
    if (dt <= 0.0f) dt = 1.0f / 60.0f;
    if (dt > 0.05f) dt = 0.05f;   // 契约：时间步上限 0.05 s

    // 罗盘朝向平滑（沿最短角，约 70 ms 收敛）：viewYaw → 方位角（0=北=-Z）
    const float targetHeading = BearingFromDir(std::sin(st.viewYaw), std::cos(st.viewYaw));
    if (!m_headingInit) {
        m_smoothHeading = targetHeading;
        m_headingInit = true;
    } else {
        const float d = WrapPi(targetHeading - m_smoothHeading);
        m_smoothHeading += d * (1.0f - std::exp(-dt * 14.0f));
    }

    // 交互提示淡入淡出（避免出现/消失瞬间硬切，也避免距离门控抖动造成闪烁）
    const float targetPrompt = (st.hasPrompt && !st.mapOpen) ? 1.0f : 0.0f;
    m_promptAlpha += (targetPrompt - m_promptAlpha) * (1.0f - std::exp(-dt * 14.0f));
    if (m_promptAlpha < 0.004f) m_promptAlpha = 0.0f;

    // 切岛：重置图钉 / 缩放 / 平移（底图与地标由 Build 里 SyncMapTextures 按 islandId 自动刷新）
    if (st.map && st.map->islandId != m_pinIsland) {
        m_pinIsland = st.map->islandId;
        m_zoom = 1.0f;
        m_panX = 0.0f;
        m_panZ = 0.0f;
        st.pinCount = 0;
        // C-05：切岛同时清空本岛收集进度（新岛的 Collected 事件从 0 重新累计）
        m_collectIsland = st.map->islandId;
        m_collectedCount = 0;
        m_pressValid = false;
        m_dragging = false;
    }

    // P0 V-01：真实模式的 mapOpen 由 GameSession 独占（M 开合 / Esc 由 HandleBack 分层关闭），
    // 这里只在 --demo-ui 假数据源下直接管 M/Esc，避免两套状态机互相翻面
    if (handleMapKeys) {
        if (input.WasPressed('M')) {
            st.mapOpen = !st.mapOpen;
            m_dragging = false;
            m_pressValid = false;
        }
        if (st.mapOpen && input.WasPressed(VK_ESCAPE)) st.mapOpen = false;
    }

    if (st.mapOpen) {
        const float W = st.screenW ? static_cast<float>(st.screenW) : 1920.0f;
        const float H = st.screenH ? static_cast<float>(st.screenH) : 1080.0f;
        const float s = std::min(W / 1920.0f, H / 1080.0f);
        const MapLayout L = ComputeMapLayout(W, H);
        const MapView v = MakeMapView(L, st, m_zoom, m_panX, m_panZ);

        // 滚轮缩放 0.5 ~ 3×
        const float wheel = input.Wheel();
        if (wheel != 0.0f) m_zoom = std::clamp(m_zoom * std::pow(1.15f, wheel), 0.5f, 3.0f);

        const float mx = input.MouseX();
        const float my = input.MouseY();
        const bool inside = InsideViewport(L, mx, my);
        const bool lmb = input.MouseDown(0);

        // 左键：按下记录起点；移动超过 6 px 视为拖动平移；原地抬起视为放钉
        if (input.MousePressed(0) && inside) {
            m_pressValid = true;
            m_dragging = false;
            m_pressX = mx;
            m_pressY = my;
        }
        if (m_pressValid && lmb) {
            if (!m_dragging && (std::fabs(mx - m_pressX) + std::fabs(my - m_pressY)) > 6.0f * s) m_dragging = true;
            if (m_dragging) {
                m_panX += (mx - m_lastMouseX) * (v.spanX / v.mapPx);
                m_panZ += (my - m_lastMouseY) * (v.spanZ / v.mapPx);
            }
        }
        if (m_pressValid && !lmb) {
            if (!m_dragging && st.pinCount < 8) {
                float wx = 0.0f, wz = 0.0f;
                MapScreenToWorld(v, m_pressX, m_pressY, wx, wz);
                st.pins[st.pinCount].x = wx;
                st.pins[st.pinCount].z = wz;
                st.pins[st.pinCount].kind = 0;
                ++st.pinCount;
            }
            m_pressValid = false;
            m_dragging = false;
        }

        // 右键：删除最近的图钉（命中半径 26 px）
        if (input.MousePressed(1) && inside && st.pinCount > 0) {
            int best = -1;
            float bestD = 26.0f * s;
            for (uint8_t i = 0; i < st.pinCount && i < 8; ++i) {
                float px = 0.0f, py = 0.0f;
                WorldToMapScreen(v, st.pins[i].x, st.pins[i].z, px, py);
                const float d = std::hypot(px - mx, py - my);
                if (d < bestD) {
                    bestD = d;
                    best = static_cast<int>(i);
                }
            }
            if (best >= 0) {
                for (uint8_t i = static_cast<uint8_t>(best); i + 1 < st.pinCount; ++i) st.pins[i] = st.pins[i + 1];
                --st.pinCount;
            }
        }

        // 方向键平移（420 px/s 基准）
        float ax = 0.0f, az = 0.0f;
        if (input.IsDown(VK_LEFT)) ax -= 1.0f;
        if (input.IsDown(VK_RIGHT)) ax += 1.0f;
        if (input.IsDown(VK_UP)) az -= 1.0f;
        if (input.IsDown(VK_DOWN)) az += 1.0f;
        if (ax != 0.0f || az != 0.0f) {
            const float speedPx = 420.0f * s;
            m_panX += ax * speedPx * (v.spanX / v.mapPx) * dt;
            m_panZ += az * speedPx * (v.spanZ / v.mapPx) * dt;
        }

        // 平移钳制：放大后视野不越出底图；≤ 1× 时固定居中
        const float limX = v.spanX * std::max(0.0f, 1.0f - 1.0f / std::max(m_zoom, 1.0f)) * 0.5f;
        const float limZ = v.spanZ * std::max(0.0f, 1.0f - 1.0f / std::max(m_zoom, 1.0f)) * 0.5f;
        m_panX = std::clamp(m_panX, -limX, limX);
        m_panZ = std::clamp(m_panZ, -limZ, limZ);
    } else {
        m_pressValid = false;
        m_dragging = false;
    }

    // 回写 NavState（A 可读：mapOpen 为真时冻结角色/船/相机输入）
    st.mapZoom = m_zoom;
    st.mapPanX = m_panX;
    st.mapPanY = m_panZ;
    m_lastMouseX = input.MouseX();
    m_lastMouseY = input.MouseY();
}

// ─────────────────────────────────────────────────────────────
// 每帧排版
// ─────────────────────────────────────────────────────────────
void NavOverlay::Build(const NavState& state, const WorldEvent* events, uint32_t eventCount, bool roam,
                       const char* objectiveText, const FlowUi* flowUi) {
    m_bg.clear();
    m_chart.clear();
    m_fog.clear();
    m_fg.clear();
    m_objectiveText = objectiveText;   // P2 V-13：横幅让位判断也读它

    const float W = state.screenW ? static_cast<float>(state.screenW) : 1920.0f;
    const float H = state.screenH ? static_cast<float>(state.screenH) : 1080.0f;
    const float s = std::min(W / 1920.0f, H / 1080.0f);
    m_uiScale = s;

    // P2 V-14：开场运镜——只画字幕 + 全屏淡入黑场；罗盘 / 提示 / 箭头 / 横幅 / 海图全部隐藏
    //          （未过期横幅一并清空，避免开场结束瞬间一次性刷出旧事件）
    if (flowUi && flowUi->introActive) {
        m_banners.clear();
        m_promptAlpha = 0.0f;
        m_pressValid = false;
        m_dragging = false;
        BuildIntro(*flowUi, W, H, s);
        BuildFade(flowUi->introFade, W, H);
        return;
    }

    // P2 V-15：登顶结算——只画金色横幅 + 结算面板（导航件全部让位，面板是这一刻唯一焦点）
    if (flowUi && flowUi->resultActive) {
        m_banners.clear();
        m_promptAlpha = 0.0f;
        m_pressValid = false;
        m_dragging = false;
        BuildResult(*flowUi, W, H, s);
        BuildFade(flowUi->introFade, W, H);
        return;
    }

    // P0.5：漫游镜头下一律不画罗盘 / 目标箭头 / [E] 提示 / 事件横幅 / 海图（不干扰取景），
    //       清空未过期横幅与提示淡入避免退出漫游瞬间出现残影；只画「漫游镜头」徽标 + 操作行
    if (roam) {
        m_banners.clear();
        m_promptAlpha = 0.0f;
        m_pressValid = false;
        m_dragging = false;
        BuildRoam(W, H, s);
        BuildFade(flowUi ? flowUi->introFade : 0.0f, W, H);
        return;
    }

    QueueEvents(state, events, eventCount);
    SyncMapTextures(state);

    if (state.mapOpen) {
        BuildMap(state, W, H, s);
    } else {
        if (state.showCompass) {
            BuildCompass(state, W, H, s);
            BuildObjectiveArrow(state, W, H, s);
            BuildObjectiveLine(state, W, H, s);   // P2 V-13：目标引导行（罗盘读数之下）
        }
        BuildPrompt(state, W, H, s);
    }
    BuildBanners(state, W, H, s);
}

// ── P2 V-13：顶部目标引导行「当前目标 : xxx」 ──
// 位置：罗盘带（34）+ HDG 行（7+19）+ 目标距离行（19）+ 6 间距之后，独占一行 32 s 高的深底金线小条。
// 文案由调用方按 GameFlow 阶段从 UiText 取（本层不认识 gameplay，不 include GameFlow）。
void NavOverlay::BuildObjectiveLine(const NavState& st, float W, float H, float s) {
    (void)st;
    (void)H;
    const char* text = m_objectiveText;
    if (!text || !text[0]) return;

    const float cx = W * 0.5f;
    const float top = CompassTop(s);
    const float y = top + (34.0f + 7.0f + 19.0f + 19.0f + 6.0f) * s;   // 罗盘读数两行之下

    float sc = 1.7f * s;
    const char* prefix = UiText::ObjectivePrefix;
    float wPre = TextWidth(sc, prefix);
    float wText = TextWidth(sc, text);
    const float maxTw = W - 140.0f * s;   // 窄屏（720p）不溢出：整体等比缩小
    if (wPre + wText > maxTw && wPre + wText > 0.0f) {
        sc *= maxTw / (wPre + wText);
        wPre = TextWidth(sc, prefix);
        wText = TextWidth(sc, text);
    }

    const float tw = wPre + wText;
    const float pw = tw + 44.0f * s;
    const float ph = 32.0f * s;
    const float x = cx - pw * 0.5f;

    AddRect(m_fg, x, y, pw, ph, 0xC00B1220u);
    AddRect(m_fg, x, y + ph - 2.0f * s, pw, 2.0f * s, 0xA0D9A441u);
    AddRect(m_fg, x, y, 3.0f * s, ph, 0xB0FFC24Du);
    AddRect(m_fg, x + pw - 3.0f * s, y, 3.0f * s, ph, 0xB0FFC24Du);

    const float tx = cx - tw * 0.5f;
    const float ty = y + (ph - BitmapFont::kGlyphH * sc) * 0.5f;
    AddText(m_fg, tx, ty, sc, kColGold, prefix);
    AddText(m_fg, tx + wPre, ty, sc, kColCream, text);
}

// ── P2 V-14：开场字幕（标题 / 首操作提示 / 任意键跳过） ──
// 位置：屏幕下方偏中（面板 HUD 之上），深底 + 上下金线；进度 0→0.33 淡入，跳过时随黑场一起消失。
void NavOverlay::BuildIntro(const FlowUi& ui, float W, float H, float s) {
    const float a = Sat(ui.introProgress * 3.0f);
    if (a <= 0.01f) return;
    const float cx = W * 0.5f;

    // 三行文案（标题 / 操作提示 / 跳过提示），窄屏按屏宽缩字
    const char* lines[3] = {UiText::IntroTitle, UiText::IntroHint, UiText::IntroSkip};
    float scales[3] = {3.0f * s, 1.6f * s, 1.3f * s};
    const float maxTw = W - 200.0f * s;
    for (int i = 0; i < 3; ++i) {
        const float tw = TextWidth(scales[i], lines[i]);
        if (tw > maxTw && tw > 0.0f) scales[i] *= maxTw / tw;
    }
    float bw = 0.0f;
    for (int i = 0; i < 3; ++i) bw = std::max(bw, TextWidth(scales[i], lines[i]));
    bw += 120.0f * s;

    const float ph = 140.0f * s;
    const float x = cx - bw * 0.5f;
    const float y = H - 330.0f * s;

    AddRect(m_fg, x, y, bw, ph, WithAlpha(0x8C0B1220u, a));
    AddRect(m_fg, x, y, bw, 2.0f * s, WithAlpha(kColGoldBright, a));
    AddRect(m_fg, x, y + ph - 2.0f * s, bw, 2.0f * s, WithAlpha(kColGoldBright, a));
    AddRect(m_fg, x, y, 3.0f * s, ph, WithAlpha(kColGoldBright, a));
    AddRect(m_fg, x + bw - 3.0f * s, y, 3.0f * s, ph, WithAlpha(kColGoldBright, a));

    AddTextCentered(m_fg, cx, y + 20.0f * s, scales[0], WithAlpha(kColGold, a), lines[0]);
    AddTextCentered(m_fg, cx, y + 72.0f * s, scales[1], WithAlpha(kColCream, a), lines[1]);
    // 跳过提示轻微呼吸，避免与静止字幕混在一起
    const float pulse = 0.65f + 0.35f * std::sin(ui.introProgress * 12.0f);
    AddTextCentered(m_fg, cx, y + 106.0f * s, scales[2], WithAlpha(kColTextDim, a * pulse), lines[2]);
}

// ── P2 V-15：登顶结算——金色横幅「第一关通关」+ 结算面板（用时 / 收集 x/8 / 石灯 / [E] 关闭） ──
void NavOverlay::BuildResult(const FlowUi& ui, float W, float H, float s) {
    const float a = Sat(ui.resultAlpha);
    if (a <= 0.01f) return;
    const float cx = W * 0.5f;
    const float maxW = W - 160.0f * s;

    // ── 金色横幅 ──
    float tsc = 3.4f * s;
    const char* title = UiText::ResultTitle;
    float tw = TextWidth(tsc, title);
    if (tw > maxW - 180.0f * s && tw > 0.0f) {
        tsc *= (maxW - 180.0f * s) / tw;
        tw = TextWidth(tsc, title);
    }
    const float bw = std::min(maxW, tw + 200.0f * s);
    const float bh = 84.0f * s;
    const float bx = cx - bw * 0.5f;
    const float by = H * 0.24f;

    AddRect(m_fg, bx, by, bw, bh, WithAlpha(0xE00B1220u, a));
    // 上下金线 + 左右金边，做出「金色横幅」的实体感
    AddRect(m_fg, bx, by, bw, 4.0f * s, WithAlpha(kColGoldBright, a));
    AddRect(m_fg, bx, by + bh - 4.0f * s, bw, 4.0f * s, WithAlpha(kColGoldBright, a));
    AddRect(m_fg, bx, by, 4.0f * s, bh, WithAlpha(kColGoldBright, a));
    AddRect(m_fg, bx + bw - 4.0f * s, by, 4.0f * s, bh, WithAlpha(kColGoldBright, a));
    AddTextCentered(m_fg, cx, by + (bh - BitmapFont::kGlyphH * tsc) * 0.5f, tsc, WithAlpha(kColGold, a), title);

    // ── 结算面板 ──
    const float pw = std::min(maxW, 520.0f * s);
    const float ph = 252.0f * s;   // 批次33：新增「支线灵珠 x / 4」一行
    const float px = cx - pw * 0.5f;
    const float py = by + bh + 24.0f * s;

    AddRect(m_fg, px, py, pw, ph, WithAlpha(0xD80B1220u, a));
    AddRect(m_fg, px, py, pw, 2.0f * s, WithAlpha(kColGoldBright, a));
    AddRect(m_fg, px, py + ph - 2.0f * s, pw, 2.0f * s, WithAlpha(kColGoldBright, a));
    AddRect(m_fg, px, py, 3.0f * s, ph, WithAlpha(kColGoldBright, a));
    AddRect(m_fg, px + pw - 3.0f * s, py, 3.0f * s, ph, WithAlpha(kColGoldBright, a));

    const float rowSc = 1.9f * s;
    const float rowH = 42.0f * s;
    char buf[128];
    const uint32_t mins = static_cast<uint32_t>(ui.elapsedSeconds / 60.0f);
    const float secs = ui.elapsedSeconds - static_cast<float>(mins) * 60.0f;
    std::snprintf(buf, sizeof(buf), UiText::ResultTime, mins, secs);
    AddTextCentered(m_fg, cx, py + 26.0f * s, rowSc, WithAlpha(kColCream, a), buf);

    std::snprintf(buf, sizeof(buf), UiText::ResultCollected, ui.collected, ui.collectedTotal);
    AddTextCentered(m_fg, cx, py + 26.0f * s + rowH, rowSc, WithAlpha(kColCream, a), buf);

    std::snprintf(buf, sizeof(buf), UiText::ResultLantern, ui.lanternLit ? UiText::ResultLit : UiText::ResultUnlit);
    AddTextCentered(m_fg, cx, py + 26.0f * s + rowH * 2.0f, rowSc,
                    WithAlpha(ui.lanternLit ? kColMint : kColTextDim, a), buf);

    // 批次33：支线灵珠达成度（收集齐 4/4 用薄荷金高亮）
    const bool pearlFull = ui.slimePearlTotal > 0 && ui.slimePearls >= ui.slimePearlTotal;
    std::snprintf(buf, sizeof(buf), UiText::ResultSlime, ui.slimePearls, ui.slimePearlTotal);
    AddTextCentered(m_fg, cx, py + 26.0f * s + rowH * 3.0f, rowSc,
                    WithAlpha(pearlFull ? kColMint : kColCream, a), buf);

    AddRect(m_fg, px + 28.0f * s, py + ph - 62.0f * s, pw - 56.0f * s, 1.5f * s, WithAlpha(kColEdgeSoft, a));
    const float hintPulse = 0.75f + 0.25f * std::sin(static_cast<float>(ui.elapsedSeconds) * 3.0f);
    AddTextCentered(m_fg, cx, py + ph - 42.0f * s, 1.4f * s, WithAlpha(kColGold, a * hintPulse), UiText::ResultClose);
}

// ── P2 V-14：全屏黑场（开场淡入）——最后画，盖住场景与叠层 ──
void NavOverlay::BuildFade(float fade, float W, float H) {
    const float a = Sat(fade);
    if (a <= 0.004f) return;
    AddRect(m_fg, 0.0f, 0.0f, W, H, WithAlpha(0xFF070B14u, a));
}

// ── P0.5 漫游镜头 HUD：顶部居中徽标 + 下方一行操作提示（按分辨率自适应缩放，不溢出屏宽） ──
void NavOverlay::BuildRoam(float W, float H, float s) {
    (void)H;
    const float cx = W * 0.5f;
    const float top = CompassTop(s);   // 默认 20*s；F1 调试面板展开时用面板下方留白（不互相遮挡）

    // 徽标
    const float badgeSc = 2.2f * s;
    const float badgeW = TextWidth(badgeSc, UiText::RoamBadge) + 56.0f * s;
    const float badgeH = 36.0f * s;
    const float bx = cx - badgeW * 0.5f;
    AddRect(m_fg, bx, top, badgeW, badgeH, 0xD80B1220u);
    AddRect(m_fg, bx, top, badgeW, 2.0f * s, kColGoldBright);
    AddRect(m_fg, bx, top + badgeH - 2.0f * s, badgeW, 2.0f * s, kColGoldBright);
    AddRect(m_fg, bx, top, 3.0f * s, badgeH, kColGoldBright);
    AddRect(m_fg, bx + badgeW - 3.0f * s, top, 3.0f * s, badgeH, kColGoldBright);
    AddTextCentered(m_fg, cx, top + (badgeH - BitmapFont::kGlyphH * badgeSc) * 0.5f, badgeSc, kColGold,
                    UiText::RoamBadge);

    // 操作行：一行放下；720p 等窄屏按屏宽等比缩小（不换行、不溢出）
    const char* ops = UiText::RoamKeys;
    float sc = 1.5f * s;
    float tw = TextWidth(sc, ops);
    const float maxTw = W - 96.0f * s;
    if (tw > maxTw && tw > 0.0f) {
        sc *= maxTw / tw;
        tw = TextWidth(sc, ops);
    }
    const float pw = tw + 44.0f * s;
    const float ph = 30.0f * s;
    const float y2 = top + badgeH + 8.0f * s;
    AddRect(m_fg, cx - pw * 0.5f, y2, pw, ph, 0xB00B1220u);
    AddTextCentered(m_fg, cx, y2 + (ph - BitmapFont::kGlyphH * sc) * 0.5f, sc, kColCream, ops);
}

void NavOverlay::QueueEvents(const NavState& st, const WorldEvent* events, uint32_t eventCount) {
    const float now = st.timeSeconds;
    // 过期出队
    m_banners.erase(std::remove_if(m_banners.begin(), m_banners.end(),
                                   [now](const Banner& b) { return now >= b.start + b.duration; }),
                    m_banners.end());
    if (!events || eventCount == 0) return;

    for (uint32_t i = 0; i < eventCount; ++i) {
        const WorldEvent& e = events[i];
        std::string text;
        char buf[128];
        uint32_t col = kColCream;
        switch (e.type) {
            case EventType::IslandDiscovered:
                std::snprintf(buf, sizeof(buf), UiText::BannerNewIsland, IslandName(e.islandId ? e.islandId : 1u));
                text = buf;
                col = kColCyan;
                break;
            case EventType::SummitReached:
                text = UiText::BannerSummit;
                col = kColGold;
                break;
            case EventType::Collected: {
                // C-05 收集进度自计（契约 NavState 暂无 collected 字段）：param = 收集后的总数（>=1），
                // 0 视为「+1」；同岛单调不回退（演示周期重放同一 param 不会把进度打回去）；事件所属岛变化则换岛清零。
                const uint32_t island = e.islandId ? e.islandId : m_collectIsland;
                if (island != 0 && island != m_collectIsland) {
                    m_collectIsland = island;
                    m_collectedCount = 0;
                }
                if (island == 0 || island == m_collectIsland) {
                    const uint32_t next = e.param >= 1.0f ? static_cast<uint32_t>(e.param + 0.5f) : m_collectedCount + 1u;
                    m_collectedCount = std::min(std::max(m_collectedCount, next), kCollectedTotal);
                }
                if (e.param >= 1.0f) {
                    std::snprintf(buf, sizeof(buf), UiText::BannerCollected, static_cast<int>(e.param + 0.5f));
                } else {
                    std::snprintf(buf, sizeof(buf), "%s", UiText::BannerCollectedOne);
                }
                text = buf;
                col = kColMint;
                break;
            }
            case EventType::SavePoint:
                text = UiText::BannerSaved;
                col = kColHudCyan;
                break;
            case EventType::ObjectiveChanged:
                text = UiText::BannerObjective;
                col = kColCream;
                break;
            case EventType::SlimeDefeated:
                // 批次32：击败蓝色史莱姆并拾取灵珠（param = 累计灵珠数）
                std::snprintf(buf, sizeof(buf), UiText::BannerSlimeReward, static_cast<int>(e.param + 0.5f));
                text = buf;
                col = kColCyan;
                break;
            case EventType::SlimeOutfitUnlocked:
                // 批次33：集齐四颗灵珠 → 解锁新外观
                text = UiText::BannerSlimeOutfit;
                col = kColGold;
                break;
            case EventType::AltarRefused:
                // 批次33：神祠装置未响应（收集物未集齐；id = 总数，param = 已收集数）
                std::snprintf(buf, sizeof(buf), UiText::BannerAltarNeed, static_cast<unsigned>(e.param + 0.5f),
                              static_cast<unsigned>(e.id));
                text = buf;
                col = kColCream;
                break;
            case EventType::InteractableChanged:
                // 演示约定：param 0 = 石灯点燃 / 1 = 岩石击碎 / 2 = 石块推动，其余给通用文案
                if (e.param < 0.5f) {
                    text = UiText::BannerLantern;
                } else if (e.param < 1.5f) {
                    text = UiText::BannerRock;
                } else if (e.param < 2.5f) {
                    text = UiText::BannerBlock;
                } else if (e.param < 3.5f) {
                    text = UiText::BannerInteract;
                } else {
                    text = UiText::BannerAltar;
                    col = kColGold;
                    break;
                }
                col = kColCream;
                break;
            default:
                break;
        }
        if (text.empty()) continue;
        // 去重①：同文案 3 s 内不重复（跨周期也不连刷）
        if (text == m_lastBannerText && now - m_lastBannerTextTime < 3.0f) continue;
        // 去重②：队列里已有同文案则不再入队（不叠加刷屏）
        bool dup = false;
        for (const Banner& b : m_banners) {
            if (b.text == text) {
                dup = true;
                break;
            }
        }
        if (dup) continue;
        // 防积压：队列最多 4 条；尾部排队超过 4 s 则丢弃新事件
        if (m_banners.size() >= 4) continue;
        const float start = std::max(now, m_bannerTail);
        if (start - now > 4.0f) continue;
        m_bannerTail = start + kDemoEventLife;
        m_banners.push_back(Banner{text, col, start, kDemoEventLife});
        m_lastBannerText = text;
        m_lastBannerTextTime = now;
    }
}

void NavOverlay::SyncMapTextures(const NavState& st) {
    const bool openedNow = st.mapOpen && !m_mapWasOpenForFog;
    m_mapWasOpenForFog = st.mapOpen;
    if (!m_device || !m_uploader || !m_mapTex || !m_fogTex) return;
    const IslandMapData* m = st.map;
    if (!m || !m->baseRGBA || !m->fog) return;

    const uint32_t fogBytes = IslandMapData::kFogRes * IslandMapData::kFogRes;
    const D3D12_RESOURCE_STATES before =
        m_texUploaded ? D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE : D3D12_RESOURCE_STATE_COPY_DEST;

    // 切岛 / 换指针 / 设备重建后 → 底图 + 迷雾一起重传
    if (m != m_loadedMap || m->islandId != m_loadedIsland) {
        m_uploader->UploadTexture2D(m_mapTex.Get(), m->baseRGBA, IslandMapData::kMapRes, IslandMapData::kMapRes,
                                    DXGI_FORMAT_R8G8B8A8_UNORM, before);
        m_uploader->UploadTexture2D(m_fogTex.Get(), m->fog, IslandMapData::kFogRes, IslandMapData::kFogRes,
                                    DXGI_FORMAT_R8_UNORM, before);
        m_texUploaded = true;
        m_loadedMap = m;
        m_loadedIsland = m->islandId;
        m_fogChecksum = FogChecksum(m->fog, fogBytes);
        m_lastFogUploadTime = st.timeSeconds;
        return;
    }

    // 迷雾随探索变化：校验和变了才传；行进中节流到 0.2 s 一次，开图瞬间立即刷新一次
    const uint64_t sum = FogChecksum(m->fog, fogBytes);
    if (sum != m_fogChecksum && (openedNow || st.timeSeconds - m_lastFogUploadTime > 0.20f)) {
        m_uploader->UploadTexture2D(m_fogTex.Get(), m->fog, IslandMapData::kFogRes, IslandMapData::kFogRes,
                                    DXGI_FORMAT_R8_UNORM, before);
        m_fogChecksum = sum;
        m_lastFogUploadTime = st.timeSeconds;
    }
}

// ── C-02 顶部罗盘带 ──
void NavOverlay::BuildCompass(const NavState& st, float W, float H, float s) {
    (void)H;
    const float heading = m_headingInit ? m_smoothHeading : BearingFromDir(std::sin(st.viewYaw), std::cos(st.viewYaw));
    const float headingDeg = heading * kDeg;

    const float bandW = 640.0f * s;
    const float bandH = 34.0f * s;
    const float cx = W * 0.5f;
    const float top = CompassTop(s);
    const float xL = cx - bandW * 0.5f;
    const float xR = cx + bandW * 0.5f;
    const float fadeW = 36.0f * s;

    // 底板与上下金线：中间实、两端淡出
    AddRectGradX(m_fg, xL, top, fadeW, bandH, 0x000B1220u, 0xB80B1220u);
    AddRect(m_fg, xL + fadeW, top, bandW - 2.0f * fadeW, bandH, 0xB80B1220u);
    AddRectGradX(m_fg, xR - fadeW, top, fadeW, bandH, 0xB80B1220u, 0x000B1220u);
    const float lineW = 1.5f * s;
    AddRectGradX(m_fg, xL, top, fadeW, lineW, 0x00FFC24Du, 0xD8FFC24Du);
    AddRect(m_fg, xL + fadeW, top, bandW - 2.0f * fadeW, lineW, 0xD8FFC24Du);
    AddRectGradX(m_fg, xR - fadeW, top, fadeW, lineW, 0xD8FFC24Du, 0x00FFC24Du);
    AddRectGradX(m_fg, xL, top + bandH - lineW, fadeW, lineW, 0x00FFC24Du, 0xD8FFC24Du);
    AddRect(m_fg, xL + fadeW, top + bandH - lineW, bandW - 2.0f * fadeW, lineW, 0xD8FFC24Du);
    AddRectGradX(m_fg, xR - fadeW, top + bandH - lineW, fadeW, lineW, 0xD8FFC24Du, 0x00FFC24Du);

    // 可见半角 ±65°：刻度在 [xL+fadeW, xR-fadeW] 内滑动
    const float inner = bandW * 0.5f - fadeW - 8.0f * s;
    const float pxPerDeg = inner / 65.0f;
    const float minX = xL + fadeW - 1.0f * s;
    const float maxX = xR - fadeW + 1.0f * s;

    for (int deg = 0; deg < 360; deg += 15) {
        const float d = WrapPi(static_cast<float>(deg) / kDeg - heading) * kDeg;
        if (std::fabs(d) > 66.0f) continue;
        const float x = cx + d * pxPerDeg;
        if (x < minX || x > maxX) continue;
        const bool major = (deg % 45) == 0;
        const bool cardinal = (deg % 90) == 0;
        if (major) {
            AddRect(m_fg, x - 1.0f * s, top + bandH - 11.0f * s, 2.0f * s, 9.0f * s,
                    cardinal ? 0xFFFFD98Au : 0xFFDDE8F2u);
            const char* label = CardinalLabel(deg);
            const float sc = cardinal ? 2.2f * s : 1.35f * s;
            const uint32_t col = cardinal ? (deg == 0 ? 0xFFFF9A7Au : kColCream) : 0xFFCFE0F0u;
            AddTextCentered(m_fg, x, top + (cardinal ? 6.0f : 9.0f) * s, sc, col, label);
        } else {
            AddRect(m_fg, x - 0.75f * s, top + bandH - 8.0f * s, 1.5f * s, 6.0f * s, 0x99CFE0F0u);
        }
    }

    // 中心指针（向下小三角，带深色描边）
    AddTri(m_fg, cx, top + 2.0f * s, cx - 9.0f * s, top - 11.0f * s, cx + 9.0f * s, top - 11.0f * s, 0xD0080C14u);
    AddTri(m_fg, cx, top + 1.0f * s, cx - 6.5f * s, top - 9.0f * s, cx + 6.5f * s, top - 9.0f * s, kColGoldBright);

    // 当前朝向读数（罗盘下方第一行）
    char buf[96];
    // headingDeg 来自 atan2，范围 [-180,180]；先归一化到 [0,360) 再算读数与八方位字，
    // 否则朝向南偏西（方位 180~360）时负数除法向零取整会让方位字偏一档（如 201° 显示成「西南」）。
    float hdgF = std::fmod(headingDeg, 360.0f);
    if (hdgF < 0.0f) hdgF += 360.0f;
    const int hdg = static_cast<int>(hdgF + 0.5f) % 360;
    const int octant = static_cast<int>((hdgF + 22.5f) / 45.0f) & 7;
    std::snprintf(buf, sizeof(buf), UiText::Hdg, hdg, CardinalLabel(octant * 45));
    const float row1 = top + bandH + 7.0f * s;
    AddTextCentered(m_fg, cx, row1, 1.5f * s, kColCream, buf);

    // 目标标记（罗盘上沿上方菱形）+ 距离（罗盘下方第二行，跟着标记走；与 HDG 行不冲突）
    const float refX = st.onBoat ? st.boat.x : st.player.x;
    const float refZ = st.onBoat ? st.boat.z : st.player.z;
    const float od = std::hypot(st.objectiveX - refX, st.objectiveZ - refZ);
    if (od > 0.5f) {
        const float ob = BearingFromDir(st.objectiveX - refX, st.objectiveZ - refZ);
        const float d = WrapPi(ob - heading) * kDeg;
        const float mx = cx + std::clamp(d, -65.0f, 65.0f) * pxPerDeg;
        AddDiamond(m_fg, mx, top - 10.0f * s, 6.0f * s, kColGoldBright, true);
        std::snprintf(buf, sizeof(buf), UiText::ObjDist, od);
        const float row2 = row1 + 19.0f * s;
        AddLabel(m_fg, mx, row2, 1.35f * s, kColGold, buf);
    }
}

// ── C-03 屏外目标：屏幕左/右边缘箭头 + 距离 ──
// 判定：目标方位与当前视向（平滑后的 m_smoothHeading）的水平夹角 |Δ| 超过水平半视场角 → 目标不在画面内。
//   水平半视场角 = atan(tan(FovY/2) * aspect)，FovY = 0.90 rad 取自 Camera.h 默认值（运行时固定；16:9 下 ≈ 40.7°）；
//   超出 0→6° 平滑淡入（避免目标在画面边界附近时箭头抖进抖出），箭头带轻微呼吸。
//   契约只有 viewYaw（无相机俯仰 / 目标屏幕坐标），所以只能判左右侧：箭头贴对应一侧的屏幕边缘、垂直居中偏上。
void NavOverlay::BuildObjectiveArrow(const NavState& st, float W, float H, float s) {
    const float refX = st.onBoat ? st.boat.x : st.player.x;
    const float refZ = st.onBoat ? st.boat.z : st.player.z;
    const float od = std::hypot(st.objectiveX - refX, st.objectiveZ - refZ);
    if (od <= 0.5f) return;

    const float heading = m_headingInit ? m_smoothHeading : BearingFromDir(std::sin(st.viewYaw), std::cos(st.viewYaw));
    const float ob = BearingFromDir(st.objectiveX - refX, st.objectiveZ - refZ);
    const float d = WrapPi(ob - heading) * kDeg;   // >0 = 目标在视向右侧，<0 = 左侧

    const float aspect = (H > 1.0f) ? (W / H) : (16.0f / 9.0f);
    const float halfFov = std::atan(std::tan(0.45f) * aspect) * kDeg;
    const float over = std::fabs(d) - halfFov;
    if (over <= 0.0f) return;
    const float alpha = Sat(over / 6.0f);
    if (alpha < 0.02f) return;

    const bool left = d < 0.0f;
    const float dir = left ? -1.0f : 1.0f;
    const float ax = left ? 74.0f * s : W - 74.0f * s;
    // 垂直位置：画面中段偏上；调试面板展开（F1）时让到面板下方，同时避开屏中下 [E] 提示（H - 150*s 起）
    float ay = H * 0.46f;
    if (m_topInsetPx > 0.0f) ay = std::max(ay, m_topInsetPx + 58.0f * s);
    ay = std::min(ay, H - 200.0f * s);
    const float pulse = 0.80f + 0.20f * std::sin(st.timeSeconds * 4.2f);

    // 箭头（箭头指向目标所在的一侧）：深色描边 + 金色主体 + 奶油高光
    AddTri(m_fg, ax + dir * 27.0f * s, ay, ax - dir * 18.0f * s, ay - 20.0f * s, ax - dir * 18.0f * s, ay + 20.0f * s,
           WithAlpha(0xE0080C14u, alpha));
    AddTri(m_fg, ax + dir * 21.5f * s, ay, ax - dir * 14.5f * s, ay - 15.5f * s, ax - dir * 14.5f * s, ay + 15.5f * s,
           WithAlpha(kColGoldBright, alpha * pulse));
    AddTri(m_fg, ax + dir * 15.0f * s, ay, ax - dir * 9.0f * s, ay - 9.0f * s, ax - dir * 9.0f * s, ay + 9.0f * s,
           WithAlpha(kColCream, alpha * (0.55f + 0.45f * pulse)));

    // 距离标签：深底小牌 + 金字，文案与罗盘上的 OBJ 行一致
    char buf[48];
    std::snprintf(buf, sizeof(buf), UiText::ObjDist, od);
    const float sc = 1.35f * s;
    const float tw = TextWidth(sc, buf);
    const float k = std::max(1.0f, s);
    const float ly = ay + 30.0f * s;
    AddRect(m_fg, ax - tw * 0.5f - 5.0f * k, ly - 2.5f * k, tw + 10.0f * k,
            BitmapFont::kGlyphH * sc + 5.0f * k, WithAlpha(0xB00B1220u, alpha));
    AddTextCentered(m_fg, ax, ly, sc, WithAlpha(kColGold, alpha), buf);
}

// ── C-03 屏中下交互提示 ──
void NavOverlay::BuildPrompt(const NavState& st, float W, float H, float s) {
    if (!st.hasPrompt || !st.promptKey || !st.promptKey[0]) return;
    const float a = m_promptAlpha;
    if (a <= 0.01f) return;

    const char* label = PromptLabel(st.promptKey);   // 中文提示词（未知键原样）
    const float sc = 2.6f * s;
    const float wTag = TextWidth(sc, UiText::PromptKey) + BitmapFont::kAdvance * sc;   // "[E]" 宽 + 一个空格
    const float tw = wTag + TextWidth(sc, label);
    const float pw = tw + 64.0f * s;
    const float ph = 54.0f * s;
    const float x = W * 0.5f - pw * 0.5f;
    const float y = H - 150.0f * s;

    AddRect(m_fg, x, y, pw, ph, WithAlpha(0xC40B1220u, a));
    AddRect(m_fg, x, y, pw, 2.0f * s, WithAlpha(kColGoldBright, a));
    AddRect(m_fg, x, y + ph - 2.0f * s, pw, 2.0f * s, WithAlpha(kColGoldBright, a));
    AddRect(m_fg, x, y, 3.0f * s, ph, WithAlpha(kColGoldBright, a));
    AddRect(m_fg, x + pw - 3.0f * s, y, 3.0f * s, ph, WithAlpha(kColGoldBright, a));

    const float tx = x + (pw - tw) * 0.5f;
    const float ty = y + (ph - BitmapFont::kGlyphH * sc) * 0.5f;
    AddText(m_fg, tx, ty, sc, WithAlpha(kColGold, a), UiText::PromptKey);
    AddText(m_fg, tx + wTag, ty, sc, WithAlpha(0xFFFFFFFFu, a), label);
}

// ── C-03 事件横幅（队列渲染；开图时不画） ──
void NavOverlay::BuildBanners(const NavState& st, float W, float H, float s) {
    if (st.mapOpen || m_banners.empty()) return;
    const float now = st.timeSeconds;
    const float cx = W * 0.5f;
    // 罗盘带（bandH 34）+ HDG 行（19）+ OBJ 行（19）之后再留 12；
    // P2 V-13：有目标引导行时再让出一行（6 间距 + 32 高 + 10 间距 = 48 → 净 36）；
    // 同时不让横幅压到屏中下方的交互提示（提示顶 = H - 150*s，高 54*s，留 10*s 间距）
    const float objRows = (m_objectiveText && m_objectiveText[0]) ? 36.0f * s : 0.0f;
    const float topBase =
        std::min(CompassTop(s) + (34.0f + 7.0f + 19.0f + 19.0f + 12.0f) * s + objRows, H - 214.0f * s);

    for (const Banner& b : m_banners) {
        const float age = now - b.start;
        if (age < 0.0f || age > b.duration) continue;
        float alpha = 1.0f;
        float slide = 0.0f;
        if (age < 0.22f) {
            const float t = age / 0.22f;
            alpha = t;
            slide = (1.0f - t) * -14.0f * s;
        } else if (age > b.duration - 0.38f) {
            alpha = Sat((b.duration - age) / 0.38f);
        }
        const float sc = 2.4f * s;
        const float tw = TextWidth(sc, b.text.c_str());
        const float pw = tw + 68.0f * s;
        const float ph = 46.0f * s;
        const float x = cx - pw * 0.5f;
        const float y = topBase + slide;

        AddRect(m_fg, x, y, pw, ph, WithAlpha(0xB80B1220u, alpha));
        AddRect(m_fg, x, y, pw, 2.0f * s, WithAlpha(kColGoldBright, alpha));
        AddRect(m_fg, x, y + ph - 2.0f * s, pw, 2.0f * s, WithAlpha(kColGoldBright, alpha));
        AddRect(m_fg, x, y, 3.0f * s, ph, WithAlpha(kColGoldBright, alpha));
        AddRect(m_fg, x + pw - 3.0f * s, y, 3.0f * s, ph, WithAlpha(kColGoldBright, alpha));
        AddTextCentered(m_fg, cx, y + (ph - BitmapFont::kGlyphH * sc) * 0.5f, sc, WithAlpha(b.color, alpha),
                        b.text.c_str());
    }
}

// ── C-04 / C-05 全屏海图 ──
void NavOverlay::BuildMap(const NavState& st, float W, float H, float s) {
    const MapLayout L = ComputeMapLayout(W, H);
    const IslandMapData* m = st.map;
    const bool hasMap = (m && m->baseRGBA && m->fog);
    const uint32_t islandId = m ? m->islandId : static_cast<uint32_t>(st.activeIsland);
    const MapView v = MakeMapView(L, st, m_zoom, m_panX, m_panZ);
    char buf[192];

    // ── 1) 压暗 + 面板（m_bg：在海图纹理之前画） ──
    AddRect(m_bg, 0.0f, 0.0f, W, H, kColBackdrop);
    AddRect(m_bg, L.px, L.py, L.pw, L.ph, kColPanel);
    AddRect(m_bg, L.px, L.py, L.pw, 3.0f * s, kColEdge);
    AddRect(m_bg, L.px, L.py + L.ph - 3.0f * s, L.pw, 3.0f * s, kColEdge);
    AddRect(m_bg, L.px, L.py, 3.0f * s, L.ph, kColEdge);
    AddRect(m_bg, L.px + L.pw - 3.0f * s, L.py, 3.0f * s, L.ph, kColEdge);
    AddRect(m_bg, L.px + 3.0f * s, L.py + L.header, L.pw - 6.0f * s, 2.0f * s, kColEdgeSoft);
    AddRect(m_bg, L.px + 3.0f * s, L.py + L.ph - L.footer, L.pw - 6.0f * s, 2.0f * s, kColEdgeSoft);
    AddRect(m_bg, L.vx, L.vy, L.side, L.side, 0xFF101B2Eu);

    // ── 2) 海图底图 + 迷雾（纹理批次；按视口交集裁切 uv） ──
    if (hasMap) {
        const float ix0 = std::max(L.vx, v.mx0);
        const float iy0 = std::max(L.vy, v.my0);
        const float ix1 = std::min(L.vx + L.side, v.mx0 + v.mapPx);
        const float iy1 = std::min(L.vy + L.side, v.my0 + v.mapPx);
        if (ix1 > ix0 && iy1 > iy0) {
            const float u0 = (ix0 - v.mx0) / v.mapPx;
            const float u1 = (ix1 - v.mx0) / v.mapPx;
            const float w0 = (iy0 - v.my0) / v.mapPx;
            const float w1 = (iy1 - v.my0) / v.mapPx;
            AddTexQuad(m_chart, ix0, iy0, ix1, iy1, u0, w0, u1, w1, 0xFFFFFFFFu);
            AddTexQuad(m_fog, ix0, iy0, ix1, iy1, u0, w0, u1, w1, 0xE60A1220u);
        }
    }

    // ── 3) 头部 / 页脚文字 ──
    std::snprintf(buf, sizeof(buf), UiText::ChartTitle, IslandName(islandId));
    AddText(m_fg, L.px + 24.0f * s, L.py + 17.0f * s, 2.4f * s, kColGold, buf);
    AddTextRight(m_fg, L.px + L.pw - 24.0f * s, L.py + 21.0f * s, 1.5f * s, kColTextDim, UiText::ChartClose);
    AddText(m_fg, L.px + 24.0f * s, L.py + L.ph - L.footer + 12.0f * s, 1.3f * s, kColTextDim, UiText::ChartFooter);

    // ── 4) 视口边框 ──
    const float vx = L.vx, vy = L.vy, side = L.side;
    AddRect(m_fg, vx - 3.0f * s, vy - 3.0f * s, side + 6.0f * s, 3.0f * s, kColEdge);
    AddRect(m_fg, vx - 3.0f * s, vy + side, side + 6.0f * s, 3.0f * s, kColEdge);
    AddRect(m_fg, vx - 3.0f * s, vy - 3.0f * s, 3.0f * s, side + 6.0f * s, kColEdge);
    AddRect(m_fg, vx + side, vy - 3.0f * s, 3.0f * s, side + 6.0f * s, kColEdge);

    // ── 5) 视口内标记（前景层，盖在迷雾之上） ──
    if (hasMap) {
        // 地标
        for (uint32_t i = 0; i < m->landmarkCount && i < IslandMapData::kMaxLandmarks; ++i) {
            const LandmarkPin& lm = m->landmarks[i];
            float px = 0.0f, py = 0.0f;
            WorldToMapScreen(v, lm.x, lm.z, px, py);
            if (!InsideViewport(L, px, py, 2.0f * s)) continue;
            const char* tag = (lm.kind < 8) ? kLandmarkTags[lm.kind] : UiText::TagMark;
            if (lm.discovered) {
                AddDiamond(m_fg, px, py, 6.0f * s, kColGold, true);
                AddLabel(m_fg, px, py + 10.0f * s, 1.25f * s, 0xFFF2E6C8u, tag);
            } else {
                AddDiamond(m_fg, px, py, 5.0f * s, 0x66AAB8C8u, false);
                AddTextCentered(m_fg, px, py - 4.5f * s, 1.3f * s, 0xFFB8C6D6u, "?");
            }
        }

        // 图钉（放钉 / 删钉，上限 8）
        for (uint8_t i = 0; i < st.pinCount && i < 8; ++i) {
            float px = 0.0f, py = 0.0f;
            WorldToMapScreen(v, st.pins[i].x, st.pins[i].z, px, py);
            if (!InsideViewport(L, px, py, 2.0f * s)) continue;
            const uint32_t c = static_cast<uint32_t>(i) % 2 == 0 ? kColPink : kColCyan;
            AddRect(m_fg, px - 1.2f * s, py - 14.0f * s, 2.4f * s, 14.0f * s, 0xD0000000u);
            AddDiamond(m_fg, px, py - 16.0f * s, 6.5f * s, 0xCC000000u, false);
            AddDiamond(m_fg, px, py - 16.0f * s, 5.0f * s, c, false);
        }

        // 船（未上船时单独标出）
        if (!st.onBoat) {
            float px = 0.0f, py = 0.0f;
            WorldToMapScreen(v, st.boat.x, st.boat.z, px, py);
            if (InsideViewport(L, px, py, 2.0f * s)) {
                AddDiamond(m_fg, px, py, 6.0f * s, kColWood, true);
                AddLabel(m_fg, px, py + 10.0f * s, 1.25f * s, 0xFFDCEBFFu, UiText::MapBoat);
            }
        }

        // 目标标记
        {
            float px = 0.0f, py = 0.0f;
            WorldToMapScreen(v, st.objectiveX, st.objectiveZ, px, py);
            if (InsideViewport(L, px, py, 2.0f * s)) {
                AddDiamond(m_fg, px, py, 8.5f * s, kColRed, true);
                AddDiamond(m_fg, px, py, 3.6f * s, 0xFFFFE8B0u, false);
                AddLabel(m_fg, px, py - 27.0f * s, 1.3f * s, kColGold, UiText::MapObjective);
            }
        }

        // 玩家箭头（YOU ARE HERE）：朝向 = 世界 yaw，屏幕方向 (sin yaw, cos yaw)（+Z = 向下 = 南）
        {
            const float pxw = st.onBoat ? st.boat.x : st.player.x;
            const float pzw = st.onBoat ? st.boat.z : st.player.z;
            const float yaw = st.onBoat ? st.boat.yaw : st.player.yaw;
            float px = 0.0f, py = 0.0f;
            WorldToMapScreen(v, pxw, pzw, px, py);
            if (InsideViewport(L, px, py, 4.0f * s)) {
                const float fx = std::sin(yaw), fy = std::cos(yaw);
                const float rx = -fy, ry = fx;
                auto arrow = [&](float len, float halfW, float back, uint32_t col) {
                    AddTri(m_fg, px + fx * len, py + fy * len, px - fx * back + rx * halfW, py - fy * back + ry * halfW,
                           px - fx * back - rx * halfW, py - fy * back - ry * halfW, col);
                };
                arrow(15.0f * s, 11.0f * s, 9.0f * s, 0xD0080C14u);
                arrow(12.0f * s, 8.2f * s, 7.5f * s, 0xFFFFFFFFu);
                arrow(6.5f * s, 4.2f * s, 4.0f * s, 0xFF2FB7FFu);
                AddLabel(m_fg, px, py - 44.0f * s, 1.35f * s, kColHudCyan, UiText::MapYou);
            }
        }
    } else {
        AddTextCentered(m_fg, vx + side * 0.5f, vy + side * 0.5f - 12.0f * s, 2.2f * s, kColText,
                        UiText::ChartLoading);
        AddTextCentered(m_fg, vx + side * 0.5f, vy + side * 0.5f + 16.0f * s, 1.4f * s, kColTextDim,
                        UiText::ChartPlaceholder);
    }

    // ── 6) 指北（视口右上角） + 比例尺（左下角） ──
    {
        const float nx = vx + side - 34.0f * s;
        const float ny = vy + 32.0f * s;
        AddRect(m_fg, nx - 16.0f * s, ny - 26.0f * s, 32.0f * s, 52.0f * s, 0xB00B1220u);
        AddTri(m_fg, nx, ny - 20.0f * s, nx - 8.0f * s, ny - 6.0f * s, nx + 8.0f * s, ny - 6.0f * s, kColGoldBright);
        AddTextCentered(m_fg, nx, ny, 1.8f * s, kColGold, UiText::ChartNorth);
    }
    if (hasMap) {
        const float barPx = 100.0f / v.spanX * v.mapPx;
        if (barPx > 24.0f * s && barPx < side * 0.55f) {
            const float bx = vx + 18.0f * s;
            const float by = vy + side - 28.0f * s;
            const float pw = barPx + 26.0f * s + TextWidth(1.3f * s, UiText::ChartScale);
            AddRect(m_fg, bx - 8.0f * s, by - 9.0f * s, pw, 28.0f * s, 0x990B1220u);
            AddRect(m_fg, bx, by + 8.0f * s, barPx, 2.0f * s, kColCream);
            AddRect(m_fg, bx, by + 3.0f * s, 2.0f * s, 8.0f * s, kColCream);
            AddRect(m_fg, bx + barPx - 2.0f * s, by + 3.0f * s, 2.0f * s, 8.0f * s, kColCream);
            AddText(m_fg, bx + barPx + 8.0f * s, by, 1.3f * s, kColCream, UiText::ChartScale);
        }
    }

    // ── 7) 侧栏 ──
    const float x = L.sx;
    float y = L.vy;
    AddText(m_fg, x, y, 3.0f * s, kColGold, IslandName(islandId));
    y += 36.0f * s;
    std::snprintf(buf, sizeof(buf), UiText::ChartIslandRow, islandId, st.onBoat ? UiText::ChartSailing : UiText::ChartOnFoot);
    AddText(m_fg, x, y, 1.4f * s, kColTextDim, buf);
    y += 22.0f * s;
    // C-05 探索进度：收集（Collected 事件自计）/ 已发现地标（读当前岛地图数据）
    {
        uint32_t lmFound = 0, lmTotal = 0;
        if (m && m->baseRGBA) {
            lmTotal = std::min(m->landmarkCount, IslandMapData::kMaxLandmarks);
            for (uint32_t i = 0; i < lmTotal; ++i) {
                if (m->landmarks[i].discovered) ++lmFound;
            }
        }
        std::snprintf(buf, sizeof(buf), UiText::ChartProgressCollect, m_collectedCount, kCollectedTotal);
        AddText(m_fg, x, y, 1.4f * s, kColMint, buf);
        const float wCollect = TextWidth(1.4f * s, buf);
        std::snprintf(buf, sizeof(buf), UiText::ChartProgressLandmark, lmFound, lmTotal);
        AddText(m_fg, x + wCollect + 28.0f * s, y, 1.4f * s, kColGold, buf);
    }
    y += 22.0f * s;
    AddRect(m_fg, x, y, L.sw, 1.5f * s, kColEdgeSoft);
    y += 16.0f * s;

    std::snprintf(buf, sizeof(buf), UiText::ChartZoomRow, m_zoom, v.spanX);
    AddText(m_fg, x, y, 1.4f * s, kColTextDim, buf);
    y += 30.0f * s;

    // 目标信息（从当前参考位姿实时算，与罗盘标记一致）
    const float refX = st.onBoat ? st.boat.x : st.player.x;
    const float refZ = st.onBoat ? st.boat.z : st.player.z;
    const float od = std::hypot(st.objectiveX - refX, st.objectiveZ - refZ);
    const float obDeg = std::fmod(BearingFromDir(st.objectiveX - refX, st.objectiveZ - refZ) * kDeg + 360.0f, 360.0f);
    const int obOct = static_cast<int>((obDeg + 22.5f) / 45.0f) & 7;
    AddText(m_fg, x, y, 1.7f * s, kColGoldBright, UiText::ChartObjective);
    y += 25.0f * s;
    std::snprintf(buf, sizeof(buf), UiText::ChartDistance, od);
    AddText(m_fg, x, y, 1.8f * s, kColText, buf);
    y += 23.0f * s;
    std::snprintf(buf, sizeof(buf), UiText::ChartBearing, static_cast<int>(obDeg + 0.5f) % 360,
                  CardinalLabel(obOct * 45));
    AddText(m_fg, x, y, 1.8f * s, kColText, buf);
    y += 23.0f * s;
    std::snprintf(buf, sizeof(buf), UiText::ChartTargetIsland, st.objectiveIsland);
    AddText(m_fg, x, y, 1.8f * s, kColText, buf);
    y += 28.0f * s;

    // 当前位置
    AddRect(m_fg, x, y, L.sw, 1.5f * s, kColEdgeSoft);
    y += 14.0f * s;
    AddText(m_fg, x, y, 1.7f * s, kColGoldBright, UiText::ChartYourPos);
    y += 25.0f * s;
    std::snprintf(buf, sizeof(buf), UiText::ChartPosRow, refX, refZ);
    AddText(m_fg, x, y, 1.8f * s, kColText, buf);
    y += 28.0f * s;

    // 图例
    AddRect(m_fg, x, y, L.sw, 1.5f * s, kColEdgeSoft);
    y += 14.0f * s;
    AddText(m_fg, x, y, 1.7f * s, kColGoldBright, UiText::ChartLegend);
    y += 25.0f * s;
    const float rowH = 24.0f * s;
    auto legendLabel = [&](uint32_t col, const char* text) {
        AddText(m_fg, x + 26.0f * s, y + 1.0f * s, 1.5f * s, col, text);
    };
    // 陆地
    AddRect(m_fg, x, y + 2.0f * s, 16.0f * s, 12.0f * s, 0xFFD3E4B4u);
    legendLabel(kColText, UiText::LegendLand);
    y += rowH;
    // 等高线
    AddRect(m_fg, x, y + 2.0f * s, 16.0f * s, 12.0f * s, 0xFF9FBE86u);
    AddRect(m_fg, x, y + 6.0f * s, 16.0f * s, 2.0f * s, 0xFF2A3A34u);
    AddRect(m_fg, x, y + 11.0f * s, 16.0f * s, 2.0f * s, 0xFF2A3A34u);
    legendLabel(kColText, UiText::LegendContour);
    y += rowH;
    // 迷雾
    AddRect(m_fg, x, y + 2.0f * s, 16.0f * s, 12.0f * s, 0xFF0A1220u);
    AddRect(m_fg, x, y + 2.0f * s, 16.0f * s, 1.5f * s, 0x80AAB8C8u);
    legendLabel(kColText, UiText::LegendFog);
    y += rowH;
    // 玩家
    AddTri(m_fg, x + 8.0f * s, y + 1.0f * s, x + 1.0f * s, y + 14.0f * s, x + 15.0f * s, y + 14.0f * s, 0xFFFFFFFFu);
    AddTri(m_fg, x + 8.0f * s, y + 5.0f * s, x + 4.5f * s, y + 12.0f * s, x + 11.5f * s, y + 12.0f * s, 0xFF2FB7FFu);
    legendLabel(kColHudCyan, UiText::LegendYou);
    y += rowH;
    // 船
    AddDiamond(m_fg, x + 8.0f * s, y + 8.0f * s, 6.0f * s, kColWood, true);
    legendLabel(kColText, UiText::LegendBoat);
    y += rowH;
    // 目标
    AddDiamond(m_fg, x + 8.0f * s, y + 8.0f * s, 7.0f * s, kColRed, true);
    legendLabel(kColText, UiText::LegendObjective);
    y += rowH;
    // 图钉
    AddRect(m_fg, x + 6.8f * s, y + 6.0f * s, 2.4f * s, 10.0f * s, 0xD0000000u);
    AddDiamond(m_fg, x + 8.0f * s, y + 4.5f * s, 5.2f * s, kColPink, true);
    legendLabel(kColText, UiText::LegendPin);
    y += 30.0f * s;

    // 图钉与操作提示
    AddRect(m_fg, x, y, L.sw, 1.5f * s, kColEdgeSoft);
    y += 14.0f * s;
    std::snprintf(buf, sizeof(buf), UiText::ChartPins, static_cast<uint32_t>(st.pinCount));
    AddText(m_fg, x, y, 1.7f * s, kColGoldBright, buf);
    y += 25.0f * s;
    AddText(m_fg, x, y, 1.4f * s, kColTextDim, UiText::ChartHint1);
    y += 21.0f * s;
    AddText(m_fg, x, y, 1.4f * s, kColTextDim, UiText::ChartHint2);
}

// ─────────────────────────────────────────────────────────────
// 绘制（HUD Pass 末尾）
// ─────────────────────────────────────────────────────────────
void NavOverlay::Render(ID3D12GraphicsCommandList* list, UploadArena& arena, DescriptorHeap& srvHeap,
                        uint32_t screenW, uint32_t screenH) {
    m_lastDrawCalls = 0;
    m_lastTriangles = 0;
    if (!m_rootSignature || !list || screenW == 0 || screenH == 0) return;
    if (m_bg.empty() && m_chart.empty() && m_fog.empty() && m_fg.empty()) return;

    ID3D12DescriptorHeap* heaps[] = {srvHeap.Get()};
    list->SetDescriptorHeaps(1, heaps);
    list->SetGraphicsRootSignature(m_rootSignature.Get());
    list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    const float sx = 2.0f / static_cast<float>(screenW);
    const float sy = 2.0f / static_cast<float>(screenH);
    auto drawBatch = [&](const std::vector<Vertex>& verts, ID3D12PipelineState* pso, uint32_t srvIndex) {
        if (verts.empty() || !pso) return;
        m_ndcScratch.resize(verts.size());
        for (size_t i = 0; i < verts.size(); ++i) {
            m_ndcScratch[i] = verts[i];
            m_ndcScratch[i].pos[0] = verts[i].pos[0] * sx - 1.0f;
            m_ndcScratch[i].pos[1] = 1.0f - verts[i].pos[1] * sy;
        }
        const uint64_t bytes = m_ndcScratch.size() * sizeof(Vertex);
        const D3D12_GPU_VIRTUAL_ADDRESS vb = arena.Write(m_ndcScratch.data(), bytes, 16);
        list->SetPipelineState(pso);
        list->SetGraphicsRootDescriptorTable(0, srvHeap.Gpu(srvIndex));
        D3D12_VERTEX_BUFFER_VIEW view{};
        view.BufferLocation = vb;
        view.SizeInBytes = static_cast<UINT>(bytes);
        view.StrideInBytes = sizeof(Vertex);
        list->IASetVertexBuffers(0, 1, &view);
        list->DrawInstanced(static_cast<UINT>(m_ndcScratch.size()), 1, 0, 0);
        ++m_lastDrawCalls;
        m_lastTriangles += static_cast<uint32_t>(m_ndcScratch.size() / 3);
    };
    drawBatch(m_bg, m_psoMask.Get(), m_fontSrvIndex);
    drawBatch(m_chart, m_psoChart.Get(), m_mapSrvIndex);
    drawBatch(m_fog, m_psoFog.Get(), m_fogSrvIndex);
    drawBatch(m_fg, m_psoMask.Get(), m_fontSrvIndex);
}

// ─────────────────────────────────────────────────────────────
// --demo-ui 假数据源
// ─────────────────────────────────────────────────────────────
void NavOverlay::DemoInit() {
    if (m_demoInit) return;
    const uint32_t N = IslandMapData::kMapRes;
    const float span = kDemoSpan;
    m_demoBase.assign(static_cast<size_t>(N) * N * 4, 0);
    m_demoFog.assign(static_cast<size_t>(IslandMapData::kFogRes) * IslandMapData::kFogRes, 0);

    for (uint32_t iy = 0; iy < N; ++iy) {
        const float z = -span * 0.5f + (static_cast<float>(iy) + 0.5f) / static_cast<float>(N) * span;
        for (uint32_t ix = 0; ix < N; ++ix) {
            const float x = -span * 0.5f + (static_cast<float>(ix) + 0.5f) / static_cast<float>(N) * span;
            const float ang = std::atan2(z, x);
            const float rr = std::sqrt(x * x + z * z);
            const float edge = kDemoIslandRadius *
                               (0.86f + 0.10f * std::sin(3.0f * ang + 0.7f) + 0.06f * std::sin(5.0f * ang + 2.1f) +
                                0.04f * std::sin(9.0f * ang + 0.3f));
            const float q = rr / edge;
            uint8_t R = 0, G = 0, B = 0, A = 0;
            if (q < 1.0f) {
                const float e = std::pow(1.0f - q, 0.9f);
                R = 255;
                B = static_cast<uint8_t>(std::min(255.0f, e * 255.0f));
                A = 40;
                bool line = (q > 0.955f);   // 海岸线
                if (!line) {
                    const float f = e / 0.12f;
                    if (std::fabs(f - std::floor(f) - 0.5f) < 0.075f) line = true;   // 等高线
                }
                G = line ? 235 : 0;
            } else {
                const float deep = std::min(1.0f, (rr - edge) / 110.0f);
                A = static_cast<uint8_t>(deep * 255.0f);
                const float dd = (rr - edge) / 18.0f;
                G = (std::fabs(dd - std::floor(dd) - 0.5f) < 0.07f) ? 150 : 0;   // 等深线
            }
            const size_t o = (static_cast<size_t>(iy) * N + ix) * 4;
            m_demoBase[o + 0] = R;
            m_demoBase[o + 1] = G;
            m_demoBase[o + 2] = B;
            m_demoBase[o + 3] = A;
        }
    }

    m_demoMap = IslandMapData{};
    m_demoMap.baseRGBA = m_demoBase.data();
    m_demoMap.fog = m_demoFog.data();
    m_demoMap.originX = -span * 0.5f;
    m_demoMap.originZ = -span * 0.5f;
    m_demoMap.spanX = span;
    m_demoMap.spanZ = span;
    m_demoMap.islandId = 1;
    m_demoMap.landmarkCount = 6;
    struct DemoLandmark { uint8_t kind; float x, z; uint8_t discovered; };
    const DemoLandmark lms[6] = {
        {0, 0.0f, 0.0f, 0},      // SUMMIT
        {1, 0.0f, 152.0f, 1},    // DOCK（岛南岸，出海就能看见）
        {2, 60.0f, 50.0f, 0},    // LANTERN
        {3, -52.0f, -52.0f, 0},  // BRIDGE
        {4, -78.0f, 0.0f, 0},    // SPRING
        {5, 52.0f, -52.0f, 0},   // LOOKOUT
    };
    for (int i = 0; i < 6; ++i) {
        LandmarkPin& lm = m_demoMap.landmarks[i];
        lm.x = lms[i].x;
        lm.z = lms[i].z;
        lm.kind = lms[i].kind;
        lm.discovered = lms[i].discovered;
        lm.id = static_cast<uint16_t>(i);
    }

    // 初始迷雾：假玩家出生点 (68, 0) 周围一小圈（首帧 AdvanceDemo 再按 kDemoRevealRadius 揭示）
    RevealFogCircle(68.0f, 0.0f, 70.0f);

    m_demoT = 0.0f;
    m_demoPrevCyc = -0.001f;
    m_demoInit = true;
    LogInfo("导航叠层：--demo-ui 假数据源就绪（512² 假海图 + 256² 迷雾 + 假位姿/假事件）");
}

void NavOverlay::RevealFogCircle(float wx, float wz, float radius) {
    if (m_demoFog.empty() || m_demoMap.spanX <= 0.0f) return;
    const int N = static_cast<int>(IslandMapData::kFogRes);
    const float perM = static_cast<float>(N) / m_demoMap.spanX;
    const float fx = (wx - m_demoMap.originX) * perM;
    const float fy = (wz - m_demoMap.originZ) * perM;
    const int r = static_cast<int>(radius * perM) + 2;
    const int cx = static_cast<int>(std::floor(fx));
    const int cy = static_cast<int>(std::floor(fy));
    const int y0 = std::max(0, cy - r), y1 = std::min(N - 1, cy + r);
    const int x0 = std::max(0, cx - r), x1 = std::min(N - 1, cx + r);
    for (int y = y0; y <= y1; ++y) {
        const float wzp = m_demoMap.originZ + (static_cast<float>(y) + 0.5f) / perM;
        for (int x = x0; x <= x1; ++x) {
            const float wxp = m_demoMap.originX + (static_cast<float>(x) + 0.5f) / perM;
            const float d = std::hypot(wxp - wx, wzp - wz);
            if (d > radius) continue;
            const float val = std::min(1.0f, (radius - d) / 5.0f) * 255.0f;
            uint8_t& f = m_demoFog[static_cast<size_t>(y) * static_cast<size_t>(N) + static_cast<size_t>(x)];
            if (val > static_cast<float>(f)) f = static_cast<uint8_t>(val);
        }
    }
}

void NavOverlay::AdvanceDemo(NavState& st, std::vector<WorldEvent>& events, float dt, float totalSeconds) {
    DemoInit();
    st.timeSeconds = totalSeconds;
    if (dt < 0.0f) dt = 0.0f;
    if (dt > 0.05f) dt = 0.05f;
    // 开图即冻结演示时钟（模拟「开图暂停操控」：玩家/船/事件都停住，世界仍继续渲染）
    if (!st.mapOpen && dt > 0.0f) m_demoT += dt;
    const float t = m_demoT;

    st.map = &m_demoMap;
    st.activeIsland = 1;
    st.objectiveIsland = 1;
    st.showCompass = true;

    // 假玩家：绕岛心半径 68 m 的圆环行走（约 4.2 m/s，与契约 kPlayerWalkSpeed 一致）
    const float a = t * 0.062f;
    st.player.x = kDemoWalkRadius * std::cos(a);
    st.player.z = kDemoWalkRadius * std::sin(a);
    st.player.y = 2.2f;
    st.player.yaw = YawFromDir(-std::sin(a), std::cos(a));
    st.player.speed = 4.2f;
    st.player.onGround = true;
    st.player.inWater = false;

    // 假船：停在码头旁（码头地标 (0,152) 东北侧约 34 m，避免海图上两个标记 / 标签完全重叠），船头朝北
    st.boat.x = 34.0f;
    st.boat.z = 150.0f;
    st.boat.yaw = 3.14159265f;
    st.boat.speed = 0.0f;
    st.boat.rudder = 0.0f;
    st.boat.depth = 1.4f;
    st.boat.grounded = false;
    st.onBoat = false;
    st.canBoard = false;
    st.canLand = false;

    // 假目标：岛心北侧（与 SUMMIT 地标 (0,0) 错开 26 m，海图上标签不重叠）
    st.objectiveX = 0.0f;
    st.objectiveZ = -26.0f;
    st.objectiveDist = std::hypot(st.objectiveX - st.player.x, st.objectiveZ - st.player.z);
    st.objectiveBearing = BearingFromDir(st.objectiveX - st.player.x, st.objectiveZ - st.player.z);

    // 罗盘对齐：步行 = 相机 yaw（演示里跟角色朝向一致）
    st.viewYaw = st.player.yaw;

    // 假交互提示：按演示时钟轮换（每段之间留空档，避免开关抖动）
    st.hasPrompt = false;
    st.promptKey = nullptr;
    const float cycPrompt = std::fmod(t, kDemoCycle);
    if (cycPrompt >= 5.0f && cycPrompt < 9.5f) {
        st.hasPrompt = true;
        st.promptKey = "BOARD";
    } else if (cycPrompt >= 13.0f && cycPrompt < 17.0f) {
        st.hasPrompt = true;
        st.promptKey = "LIGHT";
    } else if (cycPrompt >= 22.0f && cycPrompt < 25.5f) {
        st.hasPrompt = true;
        st.promptKey = "BREAK";
    } else if (cycPrompt >= 34.0f && cycPrompt < 37.5f) {
        st.hasPrompt = true;
        st.promptKey = "PUSH";
    } else if (cycPrompt >= 42.0f && cycPrompt < 46.0f) {
        st.hasPrompt = true;
        st.promptKey = "LAND";
    }

    // 迷雾揭示 + 地标发现（单调递增，同进程回访不丢）
    RevealFogCircle(st.player.x, st.player.z, kDemoRevealRadius);
    for (uint32_t i = 0; i < m_demoMap.landmarkCount; ++i) {
        LandmarkPin& lm = m_demoMap.landmarks[i];
        if (!lm.discovered && std::hypot(lm.x - st.player.x, lm.z - st.player.z) < kDemoRevealRadius) lm.discovered = 1;
    }

    // 假事件：每 48 s 一轮（覆盖 6 种 EventType 的横幅文案）
    struct DemoEvent { float time; EventType type; uint16_t id; float param; };
    const DemoEvent kEvents[] = {
        {2.0f, EventType::IslandDiscovered, 1, 0.0f},
        {9.0f, EventType::Collected, 0, 1.0f},
        {14.5f, EventType::SavePoint, 0, 0.0f},
        {20.0f, EventType::InteractableChanged, 0, 0.0f},
        {26.0f, EventType::Collected, 0, 2.0f},
        {31.0f, EventType::ObjectiveChanged, 0, 0.0f},
        {38.0f, EventType::SummitReached, 0, 0.0f},
    };
    const float cyc = std::fmod(t, kDemoCycle);
    if (cyc < m_demoPrevCyc) m_demoPrevCyc = -0.001f;   // 新周期
    for (const DemoEvent& e : kEvents) {
        if (e.time > m_demoPrevCyc && e.time <= cyc) {
            WorldEvent w{};
            w.type = e.type;
            w.islandId = 1;
            w.id = e.id;
            w.x = st.player.x;
            w.y = st.player.y;
            w.z = st.player.z;
            w.param = e.param;
            events.push_back(w);
        }
    }
    m_demoPrevCyc = cyc;
}

}  // namespace si
