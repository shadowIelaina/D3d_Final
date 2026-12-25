#pragma once
// ─────────────────────────────────────────────────────────────
// Audio.h — 路线 C-06：音效占位（事件驱动，不依赖任何外部资源文件）
//
//   · 后端优先级：XAudio2（xaudio2.lib，Windows SDK 自带）→ winmm PlaySound(SND_MEMORY|SND_ASYNC) 回退 → 静默。
//   · 占位音色由代码合成（22.05 kHz 单声道 PCM16，几十毫秒的提示音），启动时一次性合成，运行期只提交缓冲。
//   · 无声卡 / 后端创建失败 / 合成失败：一律静默降级（Init 返回 false），不抛异常、不阻塞主循环。
//   · 事件映射见 PlayEvent（WorldEvent.EventType / InteractableChanged 的 param）与 OnMapOpenChanged / OnOnBoatChanged。
//   · 归属：路线 C（导航与界面）；只读使用 gameplay/GameContract.h。
// ─────────────────────────────────────────────────────────────

#include <cstdint>
#include <vector>

#include "gameplay/GameContract.h"

namespace si {

// 占位音效清单（与工作路线 C-06 的事件映射一一对应）
enum class Sfx : uint8_t {
    UiOpen = 0,      // M 打开海图
    UiClose,         // M / Esc 关闭海图
    Interact,        // 通用交互成功
    Lantern,         // 石灯点燃（InteractableChanged param 0）
    RockBroken,      // 岩石击碎（param 1）
    BlockPushed,     // 石块推动（param 2）
    BoardBoat,       // 上船
    LandBoat,        // 下船
    DiscoverIsland,  // 发现新岛
    Summit,          // 登顶
    Collected,       // 收集物
    SavePoint,       // 存档点
    Objective,       // 目标更新
    Count
};

class Audio {
public:
    Audio() = default;
    ~Audio();
    Audio(const Audio&) = delete;
    Audio& operator=(const Audio&) = delete;

    // 幂等。创建后端并合成占位音色；任何失败都静默降级（不抛异常），返回是否拿到可用后端。
    bool Init();
    void Shutdown();

    // 触发一个音效（未知 id / 未初始化 / 音量为 0 时为空操作）。volume ∈ [0,1]，内部再乘主音量。
    void Play(Sfx id, float volume = 1.0f);

    // 世界事件 → 音效（C-06 约定）：发现 / 登顶 / 收集 / 存档 / 目标 / 交互物状态变化
    void PlayEvent(const WorldEvent& e);

    // 状态跳变 → 音效（内部记住上一次状态，同值不重复触发）
    void OnMapOpenChanged(bool open);
    void OnOnBoatChanged(bool onBoat);

    bool Available() const { return m_backend != Backend::None; }
    const char* BackendName() const;

private:
    enum class Backend : uint8_t { None, XAudio2, WinMM };
    struct Clip {
        std::vector<int16_t> pcm;   // 合成好的 PCM16（XAudio2 直接把这块内存交给声部）
        std::vector<uint8_t> wav;   // 套上 RIFF 头的整段 WAV（winmm PlaySound 用）
    };

    bool InitXAudio2();
    void DestroyXAudio2();

    Backend m_backend = Backend::None;
    bool m_comInitialized = false;
    float m_masterVolume = 0.45f;
    Clip m_clips[static_cast<size_t>(Sfx::Count)];
    void* m_xaudio2 = nullptr;                                  // IXAudio2*
    void* m_master = nullptr;                                   // IXAudio2MasteringVoice*
    void* m_voices[static_cast<size_t>(Sfx::Count)] = {};       // IXAudio2SourceVoice*
    bool m_mapOpen = false;
    bool m_onBoat = false;
};

}  // namespace si
