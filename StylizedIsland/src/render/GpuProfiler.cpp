#include "render/GpuProfiler.h"

#include "core/Log.h"

namespace si {

void GpuProfiler::Create(ID3D12Device* device, ID3D12CommandQueue* queue, uint32_t frames, uint32_t maxPasses) {
    m_frames = frames < 8 ? frames : 8;
    m_maxPasses = maxPasses < kMaxPasses ? maxPasses : kMaxPasses;

    SI_CHECK(queue->GetTimestampFrequency(&m_frequency), "GetTimestampFrequency");
    if (m_frequency == 0) m_frequency = 1;

    const uint32_t queryCount = m_maxPasses * 2;  // 每 Pass 起始/结束各一个时间戳
    for (uint32_t f = 0; f < m_frames; ++f) {
        FrameData& d = m_data[f];

        D3D12_QUERY_HEAP_DESC qdesc{};
        qdesc.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
        qdesc.Count = queryCount;
        qdesc.NodeMask = 0;
        SI_CHECK(device->CreateQueryHeap(&qdesc, IID_PPV_ARGS(&d.queryHeap)), "CreateQueryHeap(Timestamp)");

        const uint64_t bytes = sizeof(uint64_t) * queryCount;

        // Resolve 目标：DEFAULT 堆 + COPY_DEST（D3D12 规范要求）
        {
            const D3D12_HEAP_PROPERTIES heap = HeapProps(D3D12_HEAP_TYPE_DEFAULT);
            const D3D12_RESOURCE_DESC desc = BufferDesc(bytes);
            SI_CHECK(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                                                     D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                     IID_PPV_ARGS(&d.resolveBuffer)),
                     "CreateCommittedResource(ProfilerResolve)");
        }

        // CPU 读回：UPLOAD 堆（常驻映射）
        {
            const D3D12_HEAP_PROPERTIES heap = HeapProps(D3D12_HEAP_TYPE_UPLOAD);
            const D3D12_RESOURCE_DESC desc = BufferDesc(bytes);
            SI_CHECK(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                                                     D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                     IID_PPV_ARGS(&d.readback)),
                     "CreateCommittedResource(ProfilerReadback)");
        }

        D3D12_RANGE readRange{0, 0};
        void* mapped = nullptr;
        SI_CHECK(d.readback->Map(0, &readRange, &mapped), "Map(ProfilerReadback)");
        d.timestamps = static_cast<uint64_t*>(mapped);
        std::memset(d.timestamps, 0, static_cast<size_t>(bytes));
        d.count = 0;
        d.resolved = false;
    }
    LogInfo("GPU 计时器就绪：%u 帧 × %u Pass，时间戳频率 %llu Hz", m_frames, m_maxPasses,
            static_cast<unsigned long long>(m_frequency));
}

void GpuProfiler::Destroy() {
    for (uint32_t f = 0; f < m_frames; ++f) {
        FrameData& d = m_data[f];
        if (d.readback && d.timestamps) {
            d.readback->Unmap(0, nullptr);
            d.timestamps = nullptr;
        }
        d.readback.Reset();
        d.resolveBuffer.Reset();
        d.queryHeap.Reset();
        d.count = 0;
    }
    m_frames = 0;
}

void GpuProfiler::BeginFrame(ID3D12GraphicsCommandList* list, uint32_t frame) {
    // 注意：不清空 ms —— Collect() 刚把上一轮结果写进去，HUD 还要读
    m_data[frame].count = 0;
    (void)list;
}

void GpuProfiler::BeginPass(ID3D12GraphicsCommandList* list, uint32_t frame, uint32_t slot, const char* name) {
    if (slot >= m_maxPasses) return;
    FrameData& d = m_data[frame];
    list->EndQuery(d.queryHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, slot * 2);
    d.names[slot] = name ? name : "";
    if (slot + 1 > d.count) d.count = slot + 1;
}

void GpuProfiler::EndPass(ID3D12GraphicsCommandList* list, uint32_t frame, uint32_t slot) {
    if (slot >= m_maxPasses) return;
    FrameData& d = m_data[frame];
    list->EndQuery(d.queryHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, slot * 2 + 1);
}

void GpuProfiler::Resolve(ID3D12GraphicsCommandList* list, uint32_t frame) {
    FrameData& d = m_data[frame];
    if (d.count == 0) return;
    const uint64_t bytes = sizeof(uint64_t) * d.count * 2;
    list->ResolveQueryData(d.queryHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, 0, d.count * 2, d.resolveBuffer.Get(), 0);
    // Resolve 目标常驻 COPY_DEST；再拷到常驻映射的上传缓冲供 CPU 读取
    list->CopyBufferRegion(d.readback.Get(), 0, d.resolveBuffer.Get(), 0, bytes);
    d.resolved = true;
}

void GpuProfiler::Collect(uint32_t frame) {
    FrameData& d = m_data[frame];
    if (!d.resolved || !d.timestamps) return;
    for (uint32_t i = 0; i < d.count; ++i) {
        const uint64_t begin = d.timestamps[i * 2];
        const uint64_t end = d.timestamps[i * 2 + 1];
        d.ms[i] = (end > begin) ? (static_cast<float>(end - begin) * 1000.0f / static_cast<float>(m_frequency)) : 0.0f;
    }
    d.resolved = false;
}

uint32_t GpuProfiler::PassCount(uint32_t frame) const {
    return frame < m_frames ? m_data[frame].count : 0;
}

const char* GpuProfiler::PassName(uint32_t frame, uint32_t slot) const {
    if (frame >= m_frames || slot >= m_maxPasses) return "";
    return m_data[frame].names[slot].c_str();
}

float GpuProfiler::PassMs(uint32_t frame, uint32_t slot) const {
    if (frame >= m_frames || slot >= m_maxPasses) return 0.0f;
    return m_data[frame].ms[slot];
}

float GpuProfiler::TotalMs(uint32_t frame) const {
    if (frame >= m_frames) return 0.0f;
    const FrameData& d = m_data[frame];
    float total = 0.0f;
    for (uint32_t i = 0; i < d.count; ++i) total += d.ms[i];
    return total;
}

}  // namespace si
