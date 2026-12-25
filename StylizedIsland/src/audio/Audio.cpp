#include "audio/Audio.h"

#include <windows.h>
#include <mmsystem.h>   // winmm：PlaySoundW / SND_* （XAudio2 不可用时的回退后端）
#include <objbase.h>
#include <xaudio2.h>

#include <algorithm>
#include <cmath>
#include <cstring>

#include "core/Log.h"

#pragma comment(lib, "xaudio2.lib")
#pragma comment(lib, "winmm.lib")

namespace si {
namespace {

constexpr int kSampleRate = 22050;
constexpr float kTwoPi = 6.28318530718f;

enum WaveShape : int { kWaveSine = 0, kWaveTri = 1, kWaveSquare = 2 };

// 追加一段带起音/衰减包络的合成音：f0 → f1 线性扫频，seconds 秒，amp 为峰值（≤ 1）
void AddTone(std::vector<int16_t>& pcm, float f0, float f1, float seconds, float amp, int wave, float decay = 1.6f) {
    const int n = std::max(1, static_cast<int>(seconds * kSampleRate));
    const size_t base = pcm.size();
    pcm.resize(base + static_cast<size_t>(n));
    const int attack = std::max(1, static_cast<int>(0.004f * kSampleRate));
    double phase = 0.0;
    for (int i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(n);
        const float f = f0 + (f1 - f0) * t;
        phase += static_cast<double>(f) / kSampleRate;
        phase -= std::floor(phase);
        float v = 0.0f;
        switch (wave) {
            case kWaveSine: v = std::sin(kTwoPi * static_cast<float>(phase)); break;
            case kWaveTri:  v = 4.0f * std::fabs(static_cast<float>(phase) - 0.5f) - 1.0f; break;
            default:        v = (phase < 0.5) ? 1.0f : -1.0f; break;
        }
        float env = (i < attack) ? static_cast<float>(i) / static_cast<float>(attack) : 1.0f;
        env *= std::pow(1.0f - t, decay);
        const float s = std::clamp(v * env * amp, -1.0f, 1.0f);
        pcm[base + static_cast<size_t>(i)] = static_cast<int16_t>(s * 32000.0f);
    }
}

// 每种音效的占位音色（短促提示音；换成正式素材时替换这一段即可）
void BuildClipPcm(std::vector<int16_t>& pcm, Sfx id) {
    pcm.clear();
    switch (id) {
        case Sfx::UiOpen:  AddTone(pcm, 587.0f, 587.0f, 0.050f, 0.32f, kWaveSine); AddTone(pcm, 880.0f, 880.0f, 0.085f, 0.32f, kWaveSine); break;
        case Sfx::UiClose: AddTone(pcm, 880.0f, 880.0f, 0.050f, 0.32f, kWaveSine); AddTone(pcm, 587.0f, 587.0f, 0.085f, 0.30f, kWaveSine); break;
        case Sfx::Interact: AddTone(pcm, 523.0f, 523.0f, 0.090f, 0.34f, kWaveTri); break;
        case Sfx::Lantern:  AddTone(pcm, 523.0f, 523.0f, 0.060f, 0.30f, kWaveSine); AddTone(pcm, 659.0f, 659.0f, 0.060f, 0.30f, kWaveSine);
                            AddTone(pcm, 784.0f, 784.0f, 0.110f, 0.32f, kWaveSine); break;
        case Sfx::RockBroken: AddTone(pcm, 190.0f, 70.0f, 0.150f, 0.30f, kWaveSquare, 1.1f); break;
        case Sfx::BlockPushed: AddTone(pcm, 150.0f, 135.0f, 0.100f, 0.32f, kWaveTri, 1.2f); break;
        case Sfx::BoardBoat: AddTone(pcm, 392.0f, 392.0f, 0.070f, 0.30f, kWaveTri); AddTone(pcm, 523.0f, 523.0f, 0.110f, 0.32f, kWaveTri); break;
        case Sfx::LandBoat:  AddTone(pcm, 523.0f, 523.0f, 0.070f, 0.30f, kWaveTri); AddTone(pcm, 392.0f, 392.0f, 0.110f, 0.30f, kWaveTri); break;
        case Sfx::DiscoverIsland: AddTone(pcm, 523.0f, 523.0f, 0.070f, 0.28f, kWaveSine); AddTone(pcm, 659.0f, 659.0f, 0.070f, 0.28f, kWaveSine);
                                  AddTone(pcm, 784.0f, 784.0f, 0.070f, 0.28f, kWaveSine); AddTone(pcm, 1047.0f, 1047.0f, 0.130f, 0.30f, kWaveSine); break;
        case Sfx::Summit: AddTone(pcm, 523.0f, 523.0f, 0.080f, 0.28f, kWaveSine); AddTone(pcm, 659.0f, 659.0f, 0.080f, 0.28f, kWaveSine);
                          AddTone(pcm, 784.0f, 784.0f, 0.080f, 0.28f, kWaveSine); AddTone(pcm, 1047.0f, 1047.0f, 0.080f, 0.28f, kWaveSine);
                          AddTone(pcm, 1319.0f, 1319.0f, 0.090f, 0.28f, kWaveSine); AddTone(pcm, 1568.0f, 1568.0f, 0.220f, 0.30f, kWaveSine, 2.2f); break;
        case Sfx::Collected: AddTone(pcm, 880.0f, 880.0f, 0.055f, 0.30f, kWaveSine); AddTone(pcm, 1175.0f, 1175.0f, 0.110f, 0.30f, kWaveSine); break;
        case Sfx::SavePoint: AddTone(pcm, 659.0f, 659.0f, 0.075f, 0.28f, kWaveSine); AddTone(pcm, 880.0f, 880.0f, 0.130f, 0.30f, kWaveSine); break;
        case Sfx::Objective: AddTone(pcm, 698.0f, 698.0f, 0.065f, 0.30f, kWaveTri); AddTone(pcm, 932.0f, 932.0f, 0.100f, 0.30f, kWaveTri); break;
        default: break;
    }
}

// 套 44 字节 RIFF/WAVE 头（PCM16 单声道 22.05 kHz），供 winmm PlaySound(SND_MEMORY) 使用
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
        LogInfo("音频占位：XAudio2 就绪（%u 个占位音色，22.05 kHz 单声道；主音量 %.2f）",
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
        IXAudio2SourceVoice* voice = nullptr;
        if (SUCCEEDED(xaudio->CreateSourceVoice(&voice, &fmt)) && voice) {
            m_voices[i] = voice;
            anyVoice = true;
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
        if (auto* v = static_cast<IXAudio2SourceVoice*>(m_voices[i])) {
            v->Stop(0);
            v->FlushSourceBuffers();
            v->DestroyVoice();
        }
        m_voices[i] = nullptr;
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
        auto* v = static_cast<IXAudio2SourceVoice*>(m_voices[i]);
        if (!v) return;
        // 同音效重复触发：先停掉上一条（非阻塞）再提新缓冲，保证不排队积压
        XAUDIO2_VOICE_STATE state{};
        v->GetState(&state);
        if (state.BuffersQueued > 0) {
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
