#include "audio/Audio.h"

#include <windows.h>
#include <mmsystem.h>   // winmm：PlaySoundW / SND_* （XAudio2 不可用时的回退后端）
#include <objbase.h>
#include <xaudio2.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

#include "core/Log.h"

#pragma comment(lib, "xaudio2.lib")
#pragma comment(lib, "winmm.lib")

namespace si {
namespace {

constexpr int kSampleRate = 44100;   // V-33：22.05 kHz → 44.1 kHz，噪声类音色（碎石/水花）才有高频颗粒、不发闷
constexpr float kTwoPi = 6.28318530718f;
constexpr float kNormPeak = 0.72f;   // 每个音色统一归一化到 −2.8 dBFS：多条音同时播也不会累加削波（爆音）

using Mix = std::vector<float>;      // 合成期用浮点混音（可叠加），最后一次性归一化成 PCM16

size_t SamplesFor(float sec) {
    return static_cast<size_t>(std::max(1.0f, sec * static_cast<float>(kSampleRate)));
}

void EnsureMix(Mix& mix, size_t n) {
    if (mix.size() < n) mix.resize(n, 0.0f);
}

// 确定性噪声源（xorshift）：同一份代码每次合成结果一致，自检才有可比性
struct Rng {
    uint32_t s = 0x1F123BB5u;
    float Next() {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        return static_cast<float>(s & 0xFFFFFFu) / 16777216.0f;
    }
    float Bipolar() { return Next() * 2.0f - 1.0f; }
};

// 波形：0 = 正弦，1 = 三角（比方波干净，不含刺耳的直流与高频毛刺）
float Wave(int shape, float phase) {
    return (shape == 0) ? std::sin(kTwoPi * phase) : (4.0f * std::fabs(phase - 0.5f) - 1.0f);
}

// 包络：起音用 smoothstep（斜率从 0 起，不产生咔哒），之后按 (1−t)^decay 指数衰减到 0
float Envelope(size_t i, size_t n, size_t attack, float decay) {
    const float t = static_cast<float>(i) / static_cast<float>(n);
    float e = std::pow(std::max(0.0f, 1.0f - t), decay);
    if (i < attack) {
        const float a = static_cast<float>(i) / static_cast<float>(std::max<size_t>(1, attack));
        e *= a * a * (3.0f - 2.0f * a);
    }
    return e;
}

// 叠加一段单音：f0 → f1 线性扫频，shape 选波形，harm2/harm3 为二/三次谐波权重（用整数倍相位近似）
void AddTone(Mix& mix, float at, float dur, float f0, float f1, float amp, int shape = 0, float decay = 2.0f,
             float attackSec = 0.004f, float harm2 = 0.0f, float harm3 = 0.0f) {
    const size_t start = SamplesFor(at);
    const size_t n = SamplesFor(dur);
    EnsureMix(mix, start + n);
    const size_t attack = SamplesFor(attackSec);
    double phase = 0.0;
    for (size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(n);
        const float f = f0 + (f1 - f0) * t;
        phase += static_cast<double>(f) / static_cast<float>(kSampleRate);
        phase -= std::floor(phase);
        const float p = static_cast<float>(phase);
        float v = Wave(shape, p);
        if (harm2 != 0.0f) v += harm2 * Wave(shape, std::fmod(p * 2.0f, 1.0f));
        if (harm3 != 0.0f) v += harm3 * Wave(shape, std::fmod(p * 3.0f, 1.0f));
        mix[start + i] += v * amp * Envelope(i, n, attack, decay);
    }
}

// 钟声：4 个非谐分音（1 / 2 / 2.76 / 4.07 倍），高次分音衰减更快 —— 点灯 / 收集 / 发现 / 登顶共用
void AddBell(Mix& mix, float at, float baseHz, float dur, float amp, float decay = 3.0f) {
    constexpr float kRatio[4] = {1.0f, 2.0f, 2.76f, 4.07f};
    constexpr float kWeight[4] = {1.0f, 0.42f, 0.26f, 0.14f};
    for (int k = 0; k < 4; ++k) {
        AddTone(mix, at, dur, baseHz * kRatio[k], baseHz * kRatio[k], amp * kWeight[k], 0,
                decay * (1.0f + 0.18f * static_cast<float>(k)), 0.003f);
    }
}

// 低通噪声：截止频率在 f0 → f1 之间指数滑动（Hz）；按一阶低通的稳态增益补偿能量，
// 让「窄带摩擦」和「宽带水花」听起来响度接近。用于碎石 / 石块摩擦 / 水花 / 衣料。
void AddNoise(Mix& mix, Rng& rng, float at, float dur, float amp, float f0, float f1, float decay = 2.0f,
              float attackSec = 0.003f) {
    const size_t start = SamplesFor(at);
    const size_t n = SamplesFor(dur);
    EnsureMix(mix, start + n);
    const size_t attack = SamplesFor(attackSec);
    float y = 0.0f;
    for (size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(n);
        const float fc = std::clamp(f0 * std::pow(f1 / f0, t), 60.0f, 18000.0f);
        const float a = std::exp(-kTwoPi * fc / static_cast<float>(kSampleRate));
        y = (1.0f - a) * rng.Bipolar() + a * y;
        const float gain = std::sqrt((1.0f + a) / std::max(1.0e-6f, 1.0f - a)) * 0.5f;
        mix[start + i] += y * gain * amp * Envelope(i, n, attack, decay);
    }
}

// 收尾：峰值归一化 + 首尾强制淡入淡出。无论配方怎么写，端点样本必为 0、峰值必不贴满 → 不爆音。
void Finalize(const Mix& mix, std::vector<int16_t>& pcm) {
    pcm.assign(mix.size(), 0);
    if (mix.empty()) return;
    float peak = 0.0f;
    for (float v : mix) peak = std::max(peak, std::fabs(v));
    const float gain = (peak > 1.0e-5f) ? (kNormPeak / peak) : 0.0f;
    const size_t fadeIn = SamplesFor(0.0020f);
    const size_t fadeOut = SamplesFor(0.0060f);
    const size_t last = mix.size() - 1;
    for (size_t i = 0; i < mix.size(); ++i) {
        float v = mix[i] * gain;
        if (i < fadeIn) {
            const float x = static_cast<float>(i) / static_cast<float>(fadeIn);
            v *= x * x * (3.0f - 2.0f * x);
        }
        if (last - i < fadeOut) {
            const float x = static_cast<float>(last - i) / static_cast<float>(fadeOut);
            v *= x * x * (3.0f - 2.0f * x);
        }
        pcm[i] = static_cast<int16_t>(std::lrint(std::clamp(v, -1.0f, 1.0f) * 32767.0f));
    }
}

const char* SfxName(Sfx id) {
    switch (id) {
        case Sfx::UiOpen: return "UiOpen";
        case Sfx::UiClose: return "UiClose";
        case Sfx::Interact: return "Interact";
        case Sfx::Lantern: return "Lantern";
        case Sfx::RockBroken: return "RockBroken";
        case Sfx::BlockPushed: return "BlockPushed";
        case Sfx::BoardBoat: return "BoardBoat";
        case Sfx::LandBoat: return "LandBoat";
        case Sfx::DiscoverIsland: return "DiscoverIsland";
        case Sfx::Summit: return "Summit";
        case Sfx::Collected: return "Collected";
        case Sfx::SavePoint: return "SavePoint";
        case Sfx::Objective: return "Objective";
        default: return "?";
    }
}

// V-33：每个事件一套可听辨音色（不再是同一族提示音）。替换正式素材时只需改这一段的配方。
void BuildClipPcm(std::vector<int16_t>& pcm, Sfx id) {
    Mix mix;
    Rng rng;
    switch (id) {
        case Sfx::UiOpen:   // 布面轻弹 + 上行二音：打开海图
            AddNoise(mix, rng, 0.000f, 0.070f, 0.16f, 6000.0f, 9000.0f, 3.5f, 0.002f);
            AddTone(mix, 0.004f, 0.130f, 620.0f, 940.0f, 0.55f, 0, 2.6f, 0.006f, 0.18f);
            break;
        case Sfx::UiClose:  // 下行二音：合上海图
            AddNoise(mix, rng, 0.000f, 0.060f, 0.14f, 8000.0f, 4000.0f, 3.5f, 0.002f);
            AddTone(mix, 0.004f, 0.140f, 940.0f, 600.0f, 0.52f, 0, 2.8f, 0.006f, 0.16f);
            break;
        case Sfx::Interact: // 木质轻叩：通用交互失败/次要交互
            AddNoise(mix, rng, 0.000f, 0.050f, 0.55f, 9000.0f, 2600.0f, 4.0f, 0.0015f);
            AddTone(mix, 0.000f, 0.075f, 340.0f, 235.0f, 0.60f, 1, 3.6f, 0.0015f);
            break;
        case Sfx::Lantern:  // 点燃：火苗起势 + 暖钟三音（C5/G5/C6）
            AddNoise(mix, rng, 0.000f, 0.260f, 0.30f, 900.0f, 180.0f, 1.6f, 0.030f);
            AddBell(mix, 0.010f, 523.25f, 0.780f, 0.60f, 2.4f);
            AddBell(mix, 0.030f, 783.99f, 0.620f, 0.36f, 3.0f);
            AddBell(mix, 0.050f, 1046.50f, 0.460f, 0.24f, 3.4f);
            break;
        case Sfx::RockBroken:  // 击碎：低频闷响 + 宽带碎裂 + 三次碎屑迸溅
            AddTone(mix, 0.000f, 0.260f, 128.0f, 46.0f, 0.85f, 0, 2.0f, 0.002f, 0.25f);
            AddNoise(mix, rng, 0.004f, 0.520f, 0.85f, 14000.0f, 700.0f, 2.3f, 0.002f);
            AddNoise(mix, rng, 0.060f, 0.070f, 0.45f, 15000.0f, 6000.0f, 4.0f, 0.001f);
            AddNoise(mix, rng, 0.150f, 0.080f, 0.34f, 13000.0f, 5000.0f, 4.2f, 0.001f);
            AddNoise(mix, rng, 0.250f, 0.090f, 0.24f, 11000.0f, 4000.0f, 4.4f, 0.001f);
            break;
        case Sfx::BlockPushed:  // 推石块：石面摩擦（窄带，慢起音）+ 低频滚动
            AddNoise(mix, rng, 0.000f, 0.320f, 0.60f, 2200.0f, 900.0f, 1.2f, 0.040f);
            AddNoise(mix, rng, 0.000f, 0.300f, 0.30f, 480.0f, 240.0f, 1.4f, 0.050f);
            AddTone(mix, 0.000f, 0.300f, 96.0f, 74.0f, 0.45f, 1, 1.8f, 0.045f);
            break;
        case Sfx::BoardBoat:  // 上船：水花 + 船板轻响
            AddNoise(mix, rng, 0.000f, 0.480f, 0.80f, 7000.0f, 400.0f, 2.0f, 0.008f);
            AddTone(mix, 0.020f, 0.120f, 220.0f, 150.0f, 0.50f, 1, 3.8f, 0.002f, 0.2f);
            AddNoise(mix, rng, 0.240f, 0.180f, 0.30f, 3000.0f, 900.0f, 2.6f, 0.020f);
            break;
        case Sfx::LandBoat:   // 下船：船板轻响后落水
            AddTone(mix, 0.000f, 0.110f, 250.0f, 165.0f, 0.55f, 1, 3.8f, 0.002f, 0.2f);
            AddNoise(mix, rng, 0.030f, 0.380f, 0.70f, 6000.0f, 350.0f, 2.2f, 0.010f);
            break;
        case Sfx::DiscoverIsland:  // 发现新岛：四音上行钟声
            AddBell(mix, 0.000f, 523.25f, 0.520f, 0.48f, 3.0f);
            AddBell(mix, 0.090f, 659.25f, 0.520f, 0.44f, 3.0f);
            AddBell(mix, 0.180f, 783.99f, 0.560f, 0.42f, 3.0f);
            AddBell(mix, 0.280f, 1046.50f, 0.700f, 0.52f, 3.2f);
            break;
        case Sfx::Summit:  // 登顶：五音上行 + 收尾大三和弦长尾
            AddBell(mix, 0.000f, 523.25f, 0.600f, 0.42f, 2.6f);
            AddBell(mix, 0.110f, 659.25f, 0.600f, 0.40f, 2.8f);
            AddBell(mix, 0.220f, 783.99f, 0.620f, 0.40f, 2.8f);
            AddBell(mix, 0.330f, 1046.50f, 0.640f, 0.42f, 3.0f);
            AddBell(mix, 0.440f, 1318.51f, 0.660f, 0.40f, 3.0f);
            AddBell(mix, 0.600f, 1046.50f, 1.100f, 0.50f, 2.0f);
            AddBell(mix, 0.600f, 1318.51f, 1.100f, 0.40f, 2.0f);
            AddBell(mix, 0.600f, 1567.98f, 1.100f, 0.34f, 2.0f);
            AddTone(mix, 0.600f, 1.000f, 261.63f, 261.63f, 0.30f, 0, 1.6f, 0.010f, 0.3f);
            break;
        case Sfx::Collected:  // 收集：金属小叮（A6 + 高八度泛音）
            AddBell(mix, 0.000f, 1318.51f, 0.400f, 0.62f, 4.5f);
            AddBell(mix, 0.030f, 1975.53f, 0.320f, 0.34f, 5.0f);
            AddNoise(mix, rng, 0.000f, 0.030f, 0.20f, 12000.0f, 8000.0f, 5.0f, 0.001f);
            break;
        case Sfx::SavePoint:  // 存档：柔和两音钟声
            AddBell(mix, 0.000f, 659.25f, 0.560f, 0.52f, 3.2f);
            AddBell(mix, 0.080f, 880.00f, 0.560f, 0.46f, 3.4f);
            break;
        case Sfx::Objective:  // 目标更新：木琴式轻两音
            AddTone(mix, 0.000f, 0.140f, 784.0f, 784.0f, 0.55f, 1, 3.2f, 0.003f, 0.22f, 0.06f);
            AddTone(mix, 0.075f, 0.170f, 988.0f, 988.0f, 0.50f, 1, 3.4f, 0.003f, 0.20f, 0.05f);
            break;
        default: break;
    }
    Finalize(mix, pcm);
}

// 套 44 字节 RIFF/WAVE 头（PCM16 单声道 44.1 kHz），供 winmm PlaySound(SND_MEMORY) 使用
void WrapWav(const std::vector<int16_t>& pcm, std::vector<uint8_t>& out) {
    const uint32_t dataBytes = static_cast<uint32_t>(pcm.size() * sizeof(int16_t));
    out.assign(44 + static_cast<size_t>(dataBytes), 0);
    uint8_t* p = out.data();
    auto put32 = [&p](size_t off, uint32_t v) { std::memcpy(p + off, &v, 4); };
    auto put16 = [&p](size_t off, uint16_t v) { std::memcpy(p + off, &v, 2); };
    std::memcpy(p + 0, "RIFF", 4);
    put32(4, 36 + dataBytes);
    std::memcpy(p + 8, "WAVEfmt ", 8);
    put32(16, 16);                                   // fmt 块大小
    put16(20, 1);                                    // WAVE_FORMAT_PCM
    put16(22, 1);                                    // 声道数
    put32(24, static_cast<uint32_t>(kSampleRate));
    put32(28, static_cast<uint32_t>(kSampleRate * 2));
    put16(32, 2);                                    // 块对齐
    put16(34, 16);                                   // 位深
    std::memcpy(p + 36, "data", 4);
    put32(40, dataBytes);
    if (dataBytes > 0) std::memcpy(p + 44, pcm.data(), dataBytes);
}

}  // namespace

Audio::~Audio() {
    Shutdown();
}

const char* Audio::BackendName() const {
    switch (m_backend) {
        case Backend::XAudio2: return "xaudio2";
        case Backend::WinMM: return "winmm";
        default: return "silent";
    }
}

bool Audio::Init() {
    if (m_backend != Backend::None) return true;

    // 占位音色一次性合成（失败也只是空缓冲 → Play 变空操作，不崩）
    try {
        for (size_t i = 0; i < static_cast<size_t>(Sfx::Count); ++i) {
            BuildClipPcm(m_clips[i].pcm, static_cast<Sfx>(i));
            WrapWav(m_clips[i].pcm, m_clips[i].wav);
        }
    } catch (...) {
        LogWarn("音频占位：占位音色合成失败（内存不足？），本次运行保持静默");
        return false;
    }

    if (InitXAudio2()) {
        m_backend = Backend::XAudio2;
        LogInfo("音频占位：XAudio2 就绪（%u 个音色 × 2 声部轮转，44.1 kHz 单声道；主音量 %.2f）",
                static_cast<unsigned>(Sfx::Count), static_cast<double>(m_masterVolume));
        return true;
    }

    // 回退 winmm：PlaySound 用内存 WAV；没有声卡时由系统静默忽略，不会再失败
    m_backend = Backend::WinMM;
    LogInfo("音频占位：XAudio2 不可用，退回 winmm PlaySound（SND_MEMORY|SND_ASYNC）；无声卡时静默");
    return true;
}

bool Audio::InitXAudio2() {
    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (SUCCEEDED(hr)) {
        m_comInitialized = true;
    } else if (hr != RPC_E_CHANGED_MODE) {
        LogWarn("音频占位：CoInitializeEx 失败（0x%08lX），跳过 XAudio2", static_cast<unsigned long>(hr));
        return false;
    }

    IXAudio2* xaudio = nullptr;
    hr = XAudio2Create(&xaudio, 0, XAUDIO2_DEFAULT_PROCESSOR);
    if (FAILED(hr) || !xaudio) {
        LogWarn("音频占位：XAudio2Create 失败（0x%08lX）", static_cast<unsigned long>(hr));
        if (m_comInitialized) {
            CoUninitialize();
            m_comInitialized = false;
        }
        return false;
    }

    IXAudio2MasteringVoice* master = nullptr;
    hr = xaudio->CreateMasteringVoice(&master);
    if (FAILED(hr) || !master) {
        LogWarn("音频占位：CreateMasteringVoice 失败（0x%08lX，通常是无音频输出设备）", static_cast<unsigned long>(hr));
        xaudio->Release();
        if (m_comInitialized) {
            CoUninitialize();
            m_comInitialized = false;
        }
        return false;
    }

    WAVEFORMATEX fmt{};
    fmt.wFormatTag = WAVE_FORMAT_PCM;
    fmt.nChannels = 1;
    fmt.nSamplesPerSec = kSampleRate;
    fmt.wBitsPerSample = 16;
    fmt.nBlockAlign = 2;
    fmt.nAvgBytesPerSec = static_cast<DWORD>(kSampleRate * 2);
    fmt.cbSize = 0;

    bool anyVoice = false;
    for (size_t i = 0; i < static_cast<size_t>(Sfx::Count); ++i) {
        for (size_t k = 0; k < 2; ++k) {
            IXAudio2SourceVoice* voice = nullptr;
            if (SUCCEEDED(xaudio->CreateSourceVoice(&voice, &fmt)) && voice) {
                m_voices[i][k] = voice;
                anyVoice = true;
            }
        }
    }
    if (!anyVoice) {
        LogWarn("音频占位：CreateSourceVoice 全部失败，跳过 XAudio2");
        master->DestroyVoice();
        xaudio->Release();
        if (m_comInitialized) {
            CoUninitialize();
            m_comInitialized = false;
        }
        return false;
    }

    m_xaudio2 = xaudio;
    m_master = master;
    return true;
}

void Audio::DestroyXAudio2() {
    for (size_t i = 0; i < static_cast<size_t>(Sfx::Count); ++i) {
        for (size_t k = 0; k < 2; ++k) {
            if (auto* v = static_cast<IXAudio2SourceVoice*>(m_voices[i][k])) {
                v->Stop(0);
                v->FlushSourceBuffers();
                v->DestroyVoice();
            }
            m_voices[i][k] = nullptr;
        }
        m_nextVoice[i] = 0;
    }
    if (auto* master = static_cast<IXAudio2MasteringVoice*>(m_master)) {
        master->DestroyVoice();
    }
    m_master = nullptr;
    if (auto* xaudio = static_cast<IXAudio2*>(m_xaudio2)) {
        xaudio->Release();
    }
    m_xaudio2 = nullptr;
}

void Audio::Shutdown() {
    if (m_backend == Backend::XAudio2) DestroyXAudio2();
    if (m_backend == Backend::WinMM) PlaySoundW(nullptr, nullptr, 0);
    if (m_comInitialized) {
        CoUninitialize();
        m_comInitialized = false;
    }
    m_backend = Backend::None;
    m_mapOpen = false;
    m_onBoat = false;
}

void Audio::Play(Sfx id, float volume) {
    const size_t i = static_cast<size_t>(id);
    if (m_backend == Backend::None || i >= static_cast<size_t>(Sfx::Count)) return;
    const float vol = std::clamp(volume, 0.0f, 1.0f) * m_masterVolume;
    if (vol <= 0.001f) return;
    const Clip& c = m_clips[i];
    if (c.pcm.empty()) return;

    if (m_backend == Backend::XAudio2) {
        // V-33 双声部轮转：上一条还在响时改用另一条，让旧波形自然收尾到 0，而不是在半途被 Stop 切断（爆音）。
        // 两条都在响（极短时间连点）时才退化为停掉即将复用的那条。
        auto* preferred = static_cast<IXAudio2SourceVoice*>(m_voices[i][m_nextVoice[i]]);
        auto* fallback = static_cast<IXAudio2SourceVoice*>(m_voices[i][m_nextVoice[i] ^ 1u]);
        m_nextVoice[i] ^= 1u;
        auto busy = [](IXAudio2SourceVoice* v) {
            if (!v) return true;
            XAUDIO2_VOICE_STATE state{};
            v->GetState(&state);
            return state.BuffersQueued > 0;
        };
        IXAudio2SourceVoice* v = !busy(preferred) ? preferred : (busy(fallback) ? preferred : fallback);
        if (!v) return;
        if (busy(v)) {
            v->Stop(0);
            v->FlushSourceBuffers();
        }
        v->SetVolume(vol);
        XAUDIO2_BUFFER buf{};
        buf.Flags = XAUDIO2_END_OF_STREAM;
        buf.AudioBytes = static_cast<UINT32>(c.pcm.size() * sizeof(int16_t));
        buf.pAudioData = reinterpret_cast<const BYTE*>(c.pcm.data());
        if (SUCCEEDED(v->SubmitSourceBuffer(&buf))) v->Start(0);
    } else if (m_backend == Backend::WinMM) {
        // SND_ASYNC：立即返回不阻塞；同刻多条只会播最后一条，占位足够
        PlaySoundW(reinterpret_cast<LPCWSTR>(c.wav.data()), nullptr, SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
    }
}

// V-33：离线自检——不初始化声卡，只把每个音色合成一遍并核对「可听辨 & 不爆音」的客观指标。
bool Audio::SelfCheck() {
    LogInfo("音频自检（V-33）：%d Hz 单声道 PCM16，目标峰值 %.2f（−2.8 dBFS），首尾各 2/6 ms 淡入淡出",
            kSampleRate, static_cast<double>(kNormPeak));
    bool ok = true;
    const float peakTarget = kNormPeak * 32767.0f;
    for (size_t i = 0; i < static_cast<size_t>(Sfx::Count); ++i) {
        const Sfx id = static_cast<Sfx>(i);
        std::vector<int16_t> pcm;
        BuildClipPcm(pcm, id);
        if (pcm.empty()) {
            LogError("  音色 %s：空缓冲", SfxName(id));
            ok = false;
            continue;
        }
        int peak = 0;
        int64_t dcSum = 0;   // 有符号累加：均值即直流偏置（直流重会让音色发闷、并吃掉峰值余量）
        int maxJump = 0;
        for (size_t s = 0; s < pcm.size(); ++s) {
            const int v = std::abs(static_cast<int>(pcm[s]));
            peak = std::max(peak, v);
            dcSum += static_cast<int>(pcm[s]);
            if (s > 0) maxJump = std::max(maxJump, std::abs(static_cast<int>(pcm[s]) - static_cast<int>(pcm[s - 1])));
        }
        const float seconds = static_cast<float>(pcm.size()) / static_cast<float>(kSampleRate);
        const float peakN = static_cast<float>(peak) / 32767.0f;
        const float jumpN = static_cast<float>(maxJump) / 32767.0f;
        const float dcN = std::fabs(static_cast<float>(dcSum) / static_cast<float>(pcm.size())) / 32767.0f;
        const bool endsZero = (pcm.front() == 0) && (pcm.back() == 0);
        // 判据：时长像音效（50 ms~2 s）｜归一化生效（峰值 ≈ 0.72）｜首尾必为 0（起止不咔哒）
        //       ｜没有满幅样本（不削波）｜相邻样本不出现满幅级跳变（无爆音）｜直流不超标（不发闷）
        const bool pass = seconds >= 0.05f && seconds <= 2.0f && peakN > 0.60f && peakN < 0.95f && endsZero &&
                          peakN < 0.999f && jumpN < 1.0f && dcN < 0.03f;
        LogInfo("  %-15s %5.0f ms  峰值 %.2f  最大跳变 %.2f  直流 %.3f  首尾=%d  %s", SfxName(id),
                static_cast<double>(seconds * 1000.0f), static_cast<double>(peakN), static_cast<double>(jumpN),
                static_cast<double>(dcN), endsZero ? 1 : 0, pass ? "OK" : "FAIL");
        if (!pass) ok = false;
    }
    LogInfo("音频自检结束：%s", ok ? "全部通过" : "存在失败项");
    return ok;
}

void Audio::PlayEvent(const WorldEvent& e) {
    switch (e.type) {
        case EventType::InteractableChanged:
            if (e.param < 0.5f) {
                Play(Sfx::Lantern);
            } else if (e.param < 1.5f) {
                Play(Sfx::RockBroken);
            } else if (e.param < 2.5f) {
                Play(Sfx::BlockPushed);
            } else {
                Play(Sfx::Interact);
            }
            break;
        case EventType::IslandDiscovered: Play(Sfx::DiscoverIsland); break;
        case EventType::SummitReached: Play(Sfx::Summit); break;
        case EventType::Collected: Play(Sfx::Collected); break;
        case EventType::SavePoint: Play(Sfx::SavePoint); break;
        case EventType::ObjectiveChanged: Play(Sfx::Objective); break;
        case EventType::SlimeDefeated: Play(Sfx::Collected); break;   // 批次32：灵珠奖励音
        case EventType::SlimeOutfitUnlocked: Play(Sfx::Collected); break;   // 批次33：新外观解锁
        case EventType::AltarRefused: Play(Sfx::Interact); break;           // 批次33：神祠装置未响应
        default: break;
    }
}

void Audio::OnMapOpenChanged(bool open) {
    if (open == m_mapOpen) return;
    m_mapOpen = open;
    Play(open ? Sfx::UiOpen : Sfx::UiClose);
}

void Audio::OnOnBoatChanged(bool onBoat) {
    if (onBoat == m_onBoat) return;
    m_onBoat = onBoat;
    Play(onBoat ? Sfx::BoardBoat : Sfx::LandBoat);
}

}  // namespace si
