#include "core/PsoCache.h"

#include "core/Log.h"

namespace si {

ID3D12PipelineState* PsoCache::GetOrCreate(const std::string& key,
                                           const std::function<ComPtr<ID3D12PipelineState>()>& factory) {
    auto it = m_map.find(key);
    if (it != m_map.end()) return it->second.Get();

    ComPtr<ID3D12PipelineState> pso = factory();
    if (!pso) throw std::runtime_error("PSO 创建失败: " + key);
    LogInfo("创建 PSO: %s", key.c_str());
    auto inserted = m_map.emplace(key, pso);
    return inserted.first->second.Get();
}

}  // namespace si
