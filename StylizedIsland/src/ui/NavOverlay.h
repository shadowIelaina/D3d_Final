#pragma once
// ─────────────────────────────────────────────────────────────
// NavOverlay — 路线 C：导航与海上一体化界面（M12 / M13 界面侧）
//   C-01 框架与资源接入：自持根签名 + 3 个 PSO（蒙版 / 海图 / 迷雾）+ 4 个顶点批次 + 2 张 SRV
//        （海图底图 512² RGBA8、迷雾 256² R8；直接 srvHeap.Allocate(2)）；--demo-ui 假数据源
//   C-02 顶部罗盘带：刻度 + N/E/S/W/NE… + 当前朝向（viewYaw）+ 目标标记与距离
//   C-03 屏中下交互提示 [E] XXX、屏外目标边缘箭头、事件横幅队列（2.6 s 渐隐，不遮挡调试面板）
//   C-04 M 键实时海图：底图 / 玩家·船位朝向 / 地标 / 目标 / 指北 / 图例；滚轮缩放 0.5~3×、
//        左键拖动或方向键平移、M/Esc 关闭；开图即冻结操控（由调用方读 mapOpen）
//   C-05 迷雾叠加、左键放钉 / 右键删钉（上限 8）、发现状态（地标已发现标记 + 侧栏「收集 / 地标」进度）、
//        YOU ARE HERE / OBJECTIVE 标注。收集数由 Collected 事件自计（契约暂无 collected 字段），按岛重置、单调不回退。
//
// 边界：只依赖 core / GameContract.h / shaders/NavMap.hlsl（新增）；不 include scene/world/gameplay 实现。
// 每帧调用顺序（见 docs/WORKSTREAMS.md §4.4）：
//   UpdateInput(input, navState, dt) → Build(navState, events, n) → Render(list, arena, srvHeap, w, h)
// 绘制批次顺序：m_bg（蒙版：压暗 / 面板）→ m_chart（海图）→ m_fog（迷雾）→ m_fg（蒙版：文字 / 标记 / 罗盘 / 提示 / 横幅）
// 分辨率：以 1920×1080 为基准，按 min(w/1920, h/1080) 等比缩放。
// F1 只开关左上角调试面板；本叠层始终渲染，面板展开时由 Renderer::SetTopInsetPx 让出顶部空间（罗盘/横幅/箭头下移）。
// ─────────────────────────────────────────────────────────────

#include <string>
#include <vector>

#include "core/D3D12Common.h"
#include "gameplay/GameContract.h"

namespace si {

class DescriptorHeap;
class ShaderCompiler;
class Uploader;
struct UploadArena;
class Input;

// P2 V-14/V-15：流程演出叠层数据（由 Renderer 按流程状态填，本层不认识 gameplay，只负责排版）
//   · 开场：introActive + 淡入黑场 + 进度（字幕淡入）；期间隐藏罗盘 / 提示 / 横幅 / 海图
//   · 登顶结算：resultActive 时画金色横幅「第一关通关」+ 结算面板（用时 / 收集 x/8 / 石灯）
struct FlowUi {
    bool introActive = false;
    float introProgress = 0.0f;      // 0→1（开场运镜进度；字幕淡入用）
    float introFade = 0.0f;          // 全屏黑场 alpha（1 = 全黑，开场淡入用）
    bool resultActive = false;
    float resultAlpha = 0.0f;        // 金色横幅 / 结算面板的淡入
    float elapsedSeconds = 0.0f;     // 通关用时（GameFlow::Elapsed）
    uint32_t collected = 0;          // 已收集数量
    uint32_t collectedTotal = 8;     // 收集总数（结算显示 x / 8）
    uint32_t slimePearls = 0;        // 批次33：支线灵珠已达成的颗数（结算显示 支线灵珠 x / 4）
    uint32_t slimePearlTotal = 4;    // 批次33：支线灵珠总数
    bool lanternLit = false;         // 石灯是否已点亮（存档点）
};

class NavOverlay {
public:
    // 资源接入（A 在 Renderer::CreateSwapChainSide / CreateSceneResources 中调用；设备丢失重建时再调一次）
    // fontSrvIndex = Hud::FontSrvIndex()（复用同一张字体图集，不再另建）
    void CreateGpu(ID3D12Device* device, ShaderCompiler& compiler, DescriptorHeap& srvHeap, Uploader& uploader,
                   uint32_t fontSrvIndex, DXGI_FORMAT rtvFormat);
    void Destroy();

    // UI 输入：M 开关海图；开图时消费滚轮（缩放）、左键（放钉 / 拖动平移）、右键（删钉）、方向键（平移）、Esc（关图）
    // 其余时间不消费鼠标（归 A 的相机）；C 的地图 UI 状态（mapZoom / mapPanX / mapPanY / pins / pinCount）回写 NavState
    // P0 V-01/V-02：handleMapKeys = true 仅 --demo-ui 假数据源；真实模式由 GameSession 管 M/Esc（单一状态机），
    //                本函数只处理图内交互，不再改 mapOpen
    void UpdateInput(const Input& input, NavState& state, float dt, bool handleMapKeys = true);

    // 把 NavState（+ 本帧世界事件）排版成顶点；需要时把海图 / 迷雾数据上传到 GPU 纹理
    // P0.5：roam = true（漫游镜头）时隐藏罗盘 / 提示 / 目标箭头 / 横幅 / 海图，只画顶部「漫游镜头」徽标 + 操作行
    // P2 V-13：objectiveText = 当前阶段目标文案（中文，来自 UiText；nullptr / 空串 = 不画目标引导行）
    // P2 V-14/V-15：flowUi = 流程演出（开场字幕 + 淡入 / 登顶结算面板）；nullptr 或都未激活时不影响原有排版
    void Build(const NavState& state, const WorldEvent* events, uint32_t eventCount, bool roam = false,
               const char* objectiveText = nullptr, const FlowUi* flowUi = nullptr);

    // 绘制到当前绑定的 RTV（HUD Pass 末尾，色调映射之后）
    void Render(ID3D12GraphicsCommandList* list, UploadArena& arena, DescriptorHeap& srvHeap, uint32_t screenW,
                uint32_t screenH);

    // --demo-ui 顶部留白（像素）：调试面板展开时把罗盘 / 横幅让到面板下方，避免互相遮挡；
    // 0（或未调用）= 置顶默认 20*s（调试面板默认收起 → 罗盘贴着屏幕顶部居中）
    void SetTopInsetPx(float topInsetPx) { m_topInsetPx = topInsetPx; }

    // 上一帧实际提交的绘制统计（给 HUD 的 TRI / DC 行用；无内容时为 0）
    uint32_t LastFrameDrawCalls() const { return m_lastDrawCalls; }
    uint32_t LastFrameTriangles() const { return m_lastTriangles; }

    // ── --demo-ui 假数据源（A 接通真实位姿 / 事件之前，C 独立演示与验收用） ──
    // 假玩家绕岛心 68 m 圆环行走、假船停在码头、假目标（岛心北侧）、按演示时钟轮换假提示与假事件（48 s 一轮）、
    // 逐步揭示迷雾并标记地标发现；st.mapOpen 为真时冻结假时钟（模拟「开图即冻结操控」）。
    void AdvanceDemo(NavState& state, std::vector<WorldEvent>& events, float dt, float totalSeconds);
    bool DemoActive() const { return m_demoInit; }

private:
    struct Vertex {
        float pos[2];
        float uv[2];
        float col[4];
    };

    struct Banner {
        std::string text;
        uint32_t color = 0xFFFFF2C4u;
        float start = 0.0f;      // 世界/UI 时间（state.timeSeconds 基准）
        float duration = 2.6f;
    };

    // ── 顶点工具（像素坐标） ──
    // 通用四边形：左上/右上/右下/左下 四角颜色（0xAARRGGBB），配合任意 uv 区间
    void PushQuad(std::vector<Vertex>& b, float x0, float y0, float x1, float y1, float u0, float v0, float u1,
                  float v1, uint32_t c00, uint32_t c10, uint32_t c11, uint32_t c01);
    void AddRect(std::vector<Vertex>& b, float x, float y, float w, float h, uint32_t col);
    void AddRectGradX(std::vector<Vertex>& b, float x, float y, float w, float h, uint32_t leftCol,
                      uint32_t rightCol);
    void AddTexQuad(std::vector<Vertex>& b, float x0, float y0, float x1, float y1, float u0, float v0, float u1,
                    float v1, uint32_t col);
    void AddTri(std::vector<Vertex>& b, float x0, float y0, float x1, float y1, float x2, float y2, uint32_t col);
    void AddDiamond(std::vector<Vertex>& b, float cx, float cy, float r, uint32_t fill, bool outline);
    void AddTextRaw(std::vector<Vertex>& b, float x, float y, float scale, uint32_t col, const char* text);
    void AddText(std::vector<Vertex>& b, float x, float y, float scale, uint32_t col, const char* text);
    void AddTextCentered(std::vector<Vertex>& b, float cx, float y, float scale, uint32_t col, const char* text);
    void AddTextRight(std::vector<Vertex>& b, float xRight, float y, float scale, uint32_t col, const char* text);
    void AddLabel(std::vector<Vertex>& b, float cx, float y, float scale, uint32_t col, const char* text);
    float TextWidth(float scale, const char* text) const;   // UTF-8 混排宽度（ASCII 5×7 + 中文点阵）

    // ── 各区块排版 ──
    void QueueEvents(const NavState& state, const WorldEvent* events, uint32_t eventCount);
    void SyncMapTextures(const NavState& state);
    void BuildCompass(const NavState& state, float W, float H, float s);
    void BuildObjectiveArrow(const NavState& state, float W, float H, float s);
    void BuildPrompt(const NavState& state, float W, float H, float s);
    void BuildBanners(const NavState& state, float W, float H, float s);
    void BuildMap(const NavState& state, float W, float H, float s);
    void BuildRoam(float W, float H, float s);   // P0.5：漫游镜头徽标 + 操作行
    // P2 V-13：顶部「当前目标 : xxx」引导行（罗盘 HDG / 目标距离两行之下；开图、漫游时不画）
    void BuildObjectiveLine(const NavState& state, float W, float H, float s);
    // P2 V-14：开场字幕（标题 / 首操作提示 / 任意键跳过）+ 全屏淡入黑场
    void BuildIntro(const FlowUi& ui, float W, float H, float s);
    // P2 V-15：登顶结算——金色横幅「第一关通关」+ 结算面板（用时 / 收集 x/8 / 石灯 / [E] 关闭）
    void BuildResult(const FlowUi& ui, float W, float H, float s);
    void BuildFade(float fade, float W, float H);

    // ── 假数据源 ──
    void DemoInit();
    void RevealFogCircle(float wx, float wz, float radius);

    float CompassTop(float s) const { return m_topInsetPx > 0.0f ? m_topInsetPx : 20.0f * s; }

    // GPU 侧
    ComPtr<ID3D12RootSignature> m_rootSignature;
    ComPtr<ID3D12PipelineState> m_psoMask;
    ComPtr<ID3D12PipelineState> m_psoChart;
    ComPtr<ID3D12PipelineState> m_psoFog;
    ComPtr<ID3D12Resource> m_mapTex;   // 512² RGBA8（R=陆 G=线稿 B=高程 A=深浅/装饰）
    ComPtr<ID3D12Resource> m_fogTex;   // 256² R8（0=未探明 255=已探明）
    ID3D12Device* m_device = nullptr;
    DescriptorHeap* m_srvHeap = nullptr;
    Uploader* m_uploader = nullptr;
    uint32_t m_fontSrvIndex = 0;
    uint32_t m_mapSrvIndex = 0;
    uint32_t m_fogSrvIndex = 0;

    // 顶点批次（每帧重排）
    std::vector<Vertex> m_bg;      // 蒙版：压暗 / 面板 / 头部
    std::vector<Vertex> m_chart;   // 海图底图（6 顶点）
    std::vector<Vertex> m_fog;     // 迷雾（6 顶点）
    std::vector<Vertex> m_fg;      // 蒙版：文字 / 标记 / 罗盘 / 提示 / 横幅
    std::vector<Vertex> m_ndcScratch;

    uint32_t m_lastDrawCalls = 0;
    uint32_t m_lastTriangles = 0;
    float m_uiScale = 1.0f;
    float m_topInsetPx = 0.0f;
    const char* m_objectiveText = nullptr;   // P2 V-13：本帧目标引导文案（Build 传入，BuildBanners 让位用）

    // 纹理同步状态
    const IslandMapData* m_loadedMap = nullptr;
    uint32_t m_loadedIsland = 0xFFFFFFFFu;
    bool m_texUploaded = false;   // 纹理当前是否已从 COPY_DEST 转成 PIXEL_SHADER_RESOURCE（设备重建后复位）
    uint64_t m_fogChecksum = 0;
    float m_lastFogUploadTime = -1e9f;
    bool m_mapWasOpenForFog = false;

    // 罗盘平滑 / 提示淡入淡出
    float m_smoothHeading = 0.0f;
    bool m_headingInit = false;
    float m_promptAlpha = 0.0f;

    // 海图 UI 状态（与 NavState.mapZoom / mapPanX / mapPanY / pins 同步）
    float m_zoom = 1.0f;
    float m_panX = 0.0f;   // 视野中心相对底图中心的世界 X 偏移（米）
    float m_panZ = 0.0f;   // 世界 Z 偏移（米；海图上 = 屏幕 Y）
    uint32_t m_pinIsland = 0;
    // C-05 收集进度（无契约字段：由 Collected 事件 param 自计；切岛清零）
    uint32_t m_collectIsland = 0;
    uint32_t m_collectedCount = 0;
    bool m_pressValid = false;
    bool m_dragging = false;
    float m_pressX = 0.0f;
    float m_pressY = 0.0f;
    float m_lastMouseX = 0.0f;
    float m_lastMouseY = 0.0f;

    // 横幅队列
    std::vector<Banner> m_banners;
    float m_bannerTail = 0.0f;
    std::string m_lastBannerText;
    float m_lastBannerTextTime = -1e9f;

    // 假数据源（--demo-ui）
    bool m_demoInit = false;
    float m_demoT = 0.0f;
    float m_demoPrevCyc = -0.001f;
    std::vector<uint8_t> m_demoBase;   // 512² RGBA8（CPU 侧保留；设备重建后重新上传）
    std::vector<uint8_t> m_demoFog;    // 256² R8
    IslandMapData m_demoMap{};
};

}  // namespace si
