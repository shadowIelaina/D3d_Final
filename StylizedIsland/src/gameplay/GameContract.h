#pragma once
// ─────────────────────────────────────────────────────────────
// CP0 契约头（所有者：路线 A；本文件由路线 B 在 CP0 阶段按
// docs/WORKSTREAMS.md §4.3 草案 1:1 落地，仅为让路线 B 能编译与自检，
// 待路线 A 评审冻结后由其接管维护）。
//   · 只放 POD / 常量 / 纯函数；字段顺序与名字冻结后只允许按 RFC 追加
//   · 只允许 include <cstdint> <cmath> <DirectXMath.h>
//   · 坐标系：LH，Y 向上，单位米；海平面 y=0；世界北 = -Z，东 = +X
// ─────────────────────────────────────────────────────────────
#include <cmath>
#include <cstdint>

#include <DirectXMath.h>

namespace si {

// ── 单位与坐标系 ──
// LH（左手系），Y 向上，单位米；海平面 y = 0；世界北 = -Z，东 = +X。
// 航向 yaw：绕 +Y 轴，forward = (sin yaw, 0, cos yaw)，与 XMMatrixRotationY(yaw) 作用于 (0,0,1) 一致。
// 罗盘方位：bearing = atan2(dir.x, -dir.z)，0 = 北，+π/2 = 东。
inline float YawFromDir(float dx, float dz) { return std::atan2(dx, dz); }
inline float BearingFromDir(float dx, float dz) { return std::atan2(dx, -dz); }

// ── 共享数值（三方不得各写一套魔数） ──
inline constexpr float kSeaLevel          = 0.0f;
inline constexpr float kPlayerRadius      = 0.35f;
inline constexpr float kPlayerHeight      = 1.60f;
inline constexpr float kPlayerWalkSpeed   = 4.2f;    // m/s
inline constexpr float kPlayerRunSpeed    = 6.4f;
inline constexpr float kMaxWalkSlopeDeg   = 38.0f;
inline constexpr float kStepHeight        = 0.45f;   // 自动上台阶高度
inline constexpr float kPlayerWadeDepth   = 0.80f;   // 超过则不可涉水
inline constexpr float kBoatMinDepth      = 0.90f;   // 吃水：船只能在 depth >= 0.9 m 航行
inline constexpr float kBoatMaxSpeed      = 9.0f;    // m/s
inline constexpr float kInteractRadius    = 2.5f;
inline constexpr float kBoardRadius       = 2.6f;    // 离船多近可上船

// ── 位姿（A 产出） ──
struct PlayerPose {
    float x, y, z, yaw;
    float speed;
    bool onGround;
    bool inWater;
};
struct BoatPose {
    float x, z, yaw;
    float speed;
    float rudder;
    float depth;
    bool grounded;
};

// ── 表面查询（B 产出，A 消费） ──
enum class SurfaceKind : uint8_t { Terrain = 0, Stair = 1, Bridge = 2, Boardwalk = 3, Blocked = 4 };
struct SurfaceInfo {
    float height;       // 脚下表面高度（米）：地形 + 覆盖层取高
    float depth;        // 水深 = kSeaLevel - 地形高度（负 = 在水上）
    SurfaceKind kind;
    bool walkable;      // 是否可站立（坡度/挡墙已判定）
    bool landing;       // 是否允许靠岸下船
};
struct InteractInfo {
    bool valid;
    float x, y, z;
    float dist;
    const char* promptKey;  // 英文大写 ASCII："LIGHT" / "BREAK" / "PUSH" / ... 由 C 上屏
    bool canUse;
};

// ── 世界事件（B 产出；A 分发，C 显示） ──
enum class EventType : uint8_t {
    InteractableChanged = 1,
    IslandDiscovered,
    SummitReached,
    Collected,
    SavePoint,
    ObjectiveChanged
};
struct WorldEvent {
    EventType type;
    uint8_t islandId;
    uint16_t id;
    float x, y, z;
    float param;
};

// ── 海图数据视图（B 产出，A 转交，C 只读） ──
struct LandmarkPin {
    float x, z;
    uint8_t kind;
    uint8_t discovered;
    uint16_t id;
};
struct IslandMapData {
    static constexpr uint32_t kMapRes = 512;   // 底图 RGBA8：R=陆掩码, G=线稿(等深/等高), B=高程, A=深浅/装饰
    static constexpr uint32_t kFogRes = 256;   // 迷雾 R8：0=未探明 255=已探明
    static constexpr uint32_t kMaxLandmarks = 32;
    const uint8_t* baseRGBA;   // 512*512*4，由 WorldRuntime 持有，帧内有效
    const uint8_t* fog;        // 256*256
    float originX, originZ;    // 底图左上角（像素 (0,0)）对应的世界 XZ
    float spanX, spanZ;        // 底图覆盖的世界宽度（米）：= 2*(radius + 60)
    uint32_t islandId;
    uint32_t landmarkCount;
    LandmarkPin landmarks[kMaxLandmarks];
};
// 像素↔世界：worldX = originX + (px + 0.5)/512 * spanX；worldZ = originZ + (py + 0.5)/512 * spanZ
// （py 向下 = +Z 增大 → 地图上方是北 = -Z）

// ── 导航状态（A 每帧填写，C 消费；C 的地图 UI 状态回写其中） ──
struct MapPin {
    float x, z;
    uint8_t kind;
};
struct NavState {
    float timeSeconds;
    uint32_t screenW, screenH;
    PlayerPose player;
    BoatPose boat;
    bool onBoat;
    bool canBoard;
    bool canLand;
    int activeIsland, objectiveIsland;
    float objectiveX, objectiveZ, objectiveDist, objectiveBearing;
    float viewYaw;                           // 罗盘对齐：步行=相机 yaw，航行=船 yaw
    bool hasPrompt;
    const char* promptKey;                   // "BOARD"/"LAND"/"LIGHT"/"BREAK"/"PUSH"/nullptr
    bool mapOpen;
    float mapZoom;
    float mapPanX, mapPanY;
    MapPin pins[8];
    uint8_t pinCount;
    const IslandMapData* map;                // 当前岛海图（nullptr = 未加载完，C 画占位）
    bool showCompass;
};

}  // namespace si
