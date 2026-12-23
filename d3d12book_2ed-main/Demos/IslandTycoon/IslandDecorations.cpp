#include "IslandDecorations.h"
#include <DirectXMath.h>
#include <cmath>
#include <random>

using namespace DirectX;

namespace IslandDecorations
{
    static bool TooClose(const std::vector<InstanceData>& list, float x, float z, float minDist)
    {
        const float minDist2 = minDist * minDist;
        for (const auto& inst : list)
        {
            const float dx = x - inst.World._41;
            const float dz = z - inst.World._43;
            if (dx * dx + dz * dz < minDist2)
                return true;
        }
        return false;
    }

    PlacementResult Generate(const Terrain& terrain,
                             uint32_t palmMatIndex,
                             uint32_t rockMatIndex,
                             uint32_t seed)
    {
        PlacementResult result;
        std::mt19937 rng(seed);
        std::uniform_real_distribution<float> posDist(-112.0f, 112.0f);
        std::uniform_real_distribution<float> angleDist(0.0f, 2.0f * XM_PI);
        std::uniform_real_distribution<float> scaleDist(0.8f, 1.3f);
        std::uniform_real_distribution<float> palmRockDist(0.0f, 1.0f);

        constexpr uint32_t kMaxPalms = 90;
        constexpr uint32_t kMaxRocks = 60;
        constexpr uint32_t kAttempts = 4000;

        for (uint32_t i = 0; i < kAttempts &&
             (result.palms.size() < kMaxPalms || result.rocks.size() < kMaxRocks); ++i)
        {
            const float x = posDist(rng);
            const float z = posDist(rng);
            const float r2 = x * x + z * z;

            // 中心留出半径 18 的平缓建造区
            if (r2 < 18.0f * 18.0f || r2 > 115.0f * 115.0f)
                continue;

            const float h = terrain.GetHeight(x, z);
            if (h < 2.0f || h > 34.0f)
                continue;

            const float hx = terrain.GetHeight(x + 1.0f, z) - terrain.GetHeight(x - 1.0f, z);
            const float hz = terrain.GetHeight(x, z + 1.0f) - terrain.GetHeight(x, z - 1.0f);
            const float slope = 0.5f * sqrtf(hx * hx + hz * hz);
            if (slope > 0.7f)
                continue;

            const bool wantPalm = palmRockDist(rng) < 0.6f;
            if (wantPalm)
            {
                if (result.palms.size() >= kMaxPalms || TooClose(result.palms, x, z, 7.0f))
                    continue;
                if (TooClose(result.rocks, x, z, 4.0f))
                    continue;

                const float s = scaleDist(rng);
                const float yaw = angleDist(rng);
                InstanceData inst = {};
                // 着色器按行向量 mul(v, world) 取矩阵，上传前必须转置（同 C16）。
                XMStoreFloat4x4(&inst.World, XMMatrixTranspose(
                    XMMatrixScaling(s, s, s) * XMMatrixRotationY(yaw) * XMMatrixTranslation(x, h - 0.2f, z)));
                XMStoreFloat4x4(&inst.TexTransform, XMMatrixIdentity());
                inst.MaterialIndex = palmMatIndex;
                inst.CubeMapIndex = 0;
                result.palms.push_back(inst);
            }
            else
            {
                if (result.rocks.size() >= kMaxRocks || TooClose(result.rocks, x, z, 5.0f))
                    continue;
                if (TooClose(result.palms, x, z, 4.0f))
                    continue;

                const float s = scaleDist(rng) * 1.1f;
                const float yaw = angleDist(rng);
                InstanceData inst = {};
                XMStoreFloat4x4(&inst.World, XMMatrixTranspose(
                    XMMatrixScaling(s, s, s) * XMMatrixRotationY(yaw) * XMMatrixTranslation(x, h - 0.25f, z)));
                XMStoreFloat4x4(&inst.TexTransform, XMMatrixIdentity());
                inst.MaterialIndex = rockMatIndex;
                inst.CubeMapIndex = 0;
                result.rocks.push_back(inst);
            }
        }

        return result;
    }
}
