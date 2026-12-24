#pragma once
// PSO 缓存：按字符串键复用 ID3D12PipelineState，避免每帧/每次绘制重建
#include <functional>
#include <string>
#include <unordered_map>

#include "core/D3D12Common.h"

namespace si {

class PsoCache {
public:
    ID3D12PipelineState* GetOrCreate(const std::string& key,
                                     const std::function<ComPtr<ID3D12PipelineState>()>& factory);

    size_t Size() const { return m_map.size(); }
    void Clear() { m_map.clear(); }

private:
    std::unordered_map<std::string, ComPtr<ID3D12PipelineState>> m_map;
};

}  // namespace si
