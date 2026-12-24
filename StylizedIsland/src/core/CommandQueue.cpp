#include "core/CommandQueue.h"

#include "core/Log.h"

namespace si {

void CommandQueue::Create(ID3D12Device* device, D3D12_COMMAND_LIST_TYPE type) {
    m_type = type;

    D3D12_COMMAND_QUEUE_DESC desc{};
    desc.Type = type;
    desc.Priority = D3D12_COMMAND_QUEUE_PRIORITY_NORMAL;
    desc.Flags = D3D12_COMMAND_QUEUE_FLAG_NONE;
    desc.NodeMask = 0;
    SI_CHECK(device->CreateCommandQueue(&desc, IID_PPV_ARGS(&m_queue)), "CreateCommandQueue");

    SI_CHECK(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&m_fence)), "CreateFence(队列)");
    m_nextFenceValue = 1;

    m_event = CreateEventExW(nullptr, nullptr, 0, EVENT_ALL_ACCESS);
    if (!m_event) throw std::runtime_error("CreateEventExW 失败");
}

void CommandQueue::Destroy() {
    if (m_event) {
        CloseHandle(m_event);
        m_event = nullptr;
    }
    m_fence.Reset();
    m_queue.Reset();
}

void CommandQueue::Execute(ID3D12GraphicsCommandList* list) {
    ID3D12CommandList* lists[] = {list};
    m_queue->ExecuteCommandLists(1, lists);
}

uint64_t CommandQueue::Signal() {
    const uint64_t value = m_nextFenceValue++;
    SI_CHECK(m_queue->Signal(m_fence.Get(), value), "CommandQueue::Signal");
    return value;
}

void CommandQueue::WaitForFenceValue(uint64_t value) {
    if (m_fence->GetCompletedValue() >= value) return;
    SI_CHECK(m_fence->SetEventOnCompletion(value, m_event), "SetEventOnCompletion");
    WaitForSingleObjectEx(m_event, INFINITE, FALSE);
}

uint64_t CommandQueue::CompletedValue() const {
    return m_fence ? m_fence->GetCompletedValue() : 0;
}

void CommandQueue::Flush() {
    const uint64_t value = Signal();
    WaitForFenceValue(value);
}

uint64_t CommandQueue::TimestampFrequency() const {
    uint64_t freq = 0;
    SI_CHECK(m_queue->GetTimestampFrequency(&freq), "GetTimestampFrequency");
    return freq ? freq : 1;
}

}  // namespace si
