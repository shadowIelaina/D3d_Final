#include "BuildingMeshes.h"
#include "../../Common/MeshGen.h"
#include <DirectXMath.h>
#include <cmath>

using namespace DirectX;
using Microsoft::WRL::ComPtr;

namespace IslandAssets
{
    static MeshGen& Gen()
    {
        static MeshGen gen;
        return gen;
    }

    // 把 part 经过 M 变换后追加到 dst（位置用 M，法线/切线用 (M^-1)^T）
    static void AddPart(MeshGenData& dst, const MeshGenData& part, CXMMATRIX M)
    {
        const XMMATRIX normalM = XMMatrixTranspose(XMMatrixInverse(nullptr, M));
        const uint32_t base = static_cast<uint32_t>(dst.Vertices.size());
        dst.Vertices.reserve(dst.Vertices.size() + part.Vertices.size());
        dst.Indices32.reserve(dst.Indices32.size() + part.Indices32.size());

        for (const auto& src : part.Vertices)
        {
            MeshGenVertex v = src;
            XMStoreFloat3(&v.Position, XMVector3Transform(XMLoadFloat3(&src.Position), M));
            XMStoreFloat3(&v.Normal, XMVector3Normalize(XMVector3TransformNormal(XMLoadFloat3(&src.Normal), normalM)));
            XMStoreFloat3(&v.TangentU, XMVector3Normalize(XMVector3TransformNormal(XMLoadFloat3(&src.TangentU), normalM)));
            dst.Vertices.push_back(v);
        }
        for (uint32_t i : part.Indices32)
            dst.Indices32.push_back(base + i);
    }

    static XMMATRIX T(float x, float y, float z)
    {
        return XMMatrixTranslation(x, y, z);
    }

    static XMMATRIX S(float x, float y, float z)
    {
        return XMMatrixScaling(x, y, z);
    }

    // ---------- 建筑资产（底面 y=0） ----------

    static MeshGenData MakeHut()
    {
        MeshGenData m;
        AddPart(m, Gen().CreateBox(3.4f, 2.4f, 3.0f, 0), T(0, 1.2f, 0));
        AddPart(m, Gen().CreateCylinder(2.9f, 0.0f, 1.8f, 4, 1),
            XMMatrixRotationY(XM_PIDIV4) * T(0, 3.3f, 0));
        AddPart(m, Gen().CreateBox(0.9f, 1.6f, 0.16f, 0), T(0, 0.8f, 1.55f));
        AddPart(m, Gen().CreateBox(0.5f, 1.4f, 0.5f, 0), T(1.0f, 3.9f, -0.6f));
        return m;
    }

    static MeshGenData MakeLumberCamp()
    {
        MeshGenData m;
        AddPart(m, Gen().CreateBox(4.2f, 0.3f, 3.6f, 0), T(0, 0.15f, 0));
        AddPart(m, Gen().CreateBox(2.0f, 1.8f, 2.2f, 0), T(-0.9f, 1.2f, -0.4f));
        AddPart(m, Gen().CreateCylinder(1.7f, 0.0f, 1.0f, 4, 1),
            XMMatrixRotationY(XM_PIDIV4) * T(-0.9f, 2.6f, -0.4f));
        for (int i = 0; i < 3; ++i)
        {
            AddPart(m, Gen().CreateCylinder(0.28f, 0.28f, 2.1f, 10, 1),
                XMMatrixRotationZ(XM_PIDIV2) * T(1.1f, 0.6f + i * 0.56f, 0.9f));
        }
        AddPart(m, Gen().CreateCylinder(0.65f, 0.65f, 0.08f, 16, 1),
            XMMatrixRotationZ(XM_PIDIV2) * T(1.3f, 1.25f, -0.9f));
        return m;
    }

    static MeshGenData MakeQuarry()
    {
        MeshGenData m;
        AddPart(m, Gen().CreateBox(4.2f, 0.3f, 4.0f, 0), T(0, 0.15f, 0));
        AddPart(m, Gen().CreateGeosphere(0.85f, 1), S(1.25f, 0.8f, 1.0f) * T(0.8f, 0.8f, 0.7f));
        AddPart(m, Gen().CreateGeosphere(0.7f, 1), S(1.1f, 0.75f, 1.1f) * T(-0.9f, 0.65f, 0.9f));
        AddPart(m, Gen().CreateGeosphere(0.55f, 1), S(1.0f, 1.1f, 0.9f) * T(0.1f, 0.7f, -0.7f));
        AddPart(m, Gen().CreateBox(0.25f, 3.2f, 0.25f, 0), T(-1.5f, 1.75f, -1.5f));
        AddPart(m, Gen().CreateBox(0.25f, 3.2f, 0.25f, 0), T(1.5f, 1.75f, -1.5f));
        AddPart(m, Gen().CreateBox(3.4f, 0.25f, 0.25f, 0), T(0, 3.35f, -1.5f));
        AddPart(m, Gen().CreateBox(0.08f, 1.4f, 0.08f, 0), T(0.5f, 2.6f, -1.5f));
        return m;
    }

    static MeshGenData MakeFarm()
    {
        MeshGenData m;
        AddPart(m, Gen().CreateBox(4.4f, 0.25f, 4.4f, 0), T(0, 0.125f, 0));
        for (int i = 0; i < 5; ++i)
        {
            AddPart(m, Gen().CreateBox(3.7f, 0.55f, 0.38f, 0), T(0, 0.52f, -1.6f + i * 0.8f));
        }
        AddPart(m, Gen().CreateBox(0.15f, 0.9f, 0.15f, 0), T(-2.1f, 0.45f, -2.1f));
        AddPart(m, Gen().CreateBox(0.15f, 0.9f, 0.15f, 0), T(2.1f, 0.45f, -2.1f));
        AddPart(m, Gen().CreateBox(0.15f, 0.9f, 0.15f, 0), T(-2.1f, 0.45f, 2.1f));
        AddPart(m, Gen().CreateBox(0.15f, 0.9f, 0.15f, 0), T(2.1f, 0.45f, 2.1f));
        return m;
    }

    static MeshGenData MakeDock()
    {
        MeshGenData m;
        AddPart(m, Gen().CreateBox(5.0f, 0.25f, 2.6f, 0), T(0, 0.85f, 0));
        for (float x : { -2.2f, 2.2f })
            for (float z : { -1.0f, 1.0f })
                AddPart(m, Gen().CreateCylinder(0.16f, 0.16f, 2.0f, 8, 1), T(x, 1.0f, z));
        AddPart(m, Gen().CreateBox(0.9f, 0.9f, 0.9f, 0), T(1.4f, 1.42f, 0));
        AddPart(m, Gen().CreateBox(1.8f, 0.2f, 2.0f, 0), XMMatrixRotationZ(-0.22f) * T(-3.1f, 0.5f, 0));
        return m;
    }

    static MeshGenData MakeLighthouse()
    {
        MeshGenData m;
        AddPart(m, Gen().CreateCylinder(2.0f, 1.9f, 0.6f, 16, 1), T(0, 0.3f, 0));
        AddPart(m, Gen().CreateCylinder(1.5f, 0.9f, 7.5f, 16, 4), T(0, 4.35f, 0));
        AddPart(m, Gen().CreateCylinder(1.35f, 1.35f, 0.4f, 16, 1), T(0, 8.3f, 0));
        AddPart(m, Gen().CreateCylinder(0.9f, 0.9f, 1.4f, 12, 1), T(0, 9.2f, 0));
        AddPart(m, Gen().CreateCylinder(1.1f, 0.0f, 1.2f, 12, 1), T(0, 10.5f, 0));
        AddPart(m, Gen().CreateBox(0.7f, 1.4f, 0.14f, 0), T(0, 1.3f, 1.42f));
        return m;
    }

    // ---------- 装饰资产 ----------

    static MeshGenData MakePalm()
    {
        MeshGenData m;
        AddPart(m, Gen().CreateCylinder(0.28f, 0.22f, 1.6f, 8, 1), T(0, 0.8f, 0));
        AddPart(m, Gen().CreateCylinder(0.22f, 0.18f, 1.6f, 8, 1), XMMatrixRotationZ(0.12f) * T(0.1f, 2.3f, 0));
        AddPart(m, Gen().CreateCylinder(0.18f, 0.14f, 1.4f, 8, 1), XMMatrixRotationZ(0.22f) * T(0.32f, 3.7f, 0));

        const XMMATRIX crown = T(0.48f, 4.35f, 0);
        for (int i = 0; i < 6; ++i)
        {
            const float angle = i * (2.0f * XM_PI / 6.0f);
            AddPart(m, Gen().CreateBox(0.45f, 0.06f, 2.0f, 0),
                XMMatrixRotationX(0.32f) * T(0, 0, 1.05f) * XMMatrixRotationY(angle) * crown);
        }
        AddPart(m, Gen().CreateSphere(0.22f, 8, 8), T(0.35f, 4.05f, 0.25f));
        AddPart(m, Gen().CreateSphere(0.22f, 8, 8), T(0.65f, 4.05f, -0.2f));
        return m;
    }

    static MeshGenData MakeRock()
    {
        MeshGenData m;
        AddPart(m, Gen().CreateGeosphere(0.9f, 1), S(1.2f, 0.75f, 1.0f) * T(0, 0.55f, 0));
        AddPart(m, Gen().CreateGeosphere(0.55f, 1), S(1.0f, 0.75f, 1.1f) * T(0.7f, 0.35f, 0.4f));
        return m;
    }

    static MeshGenData MakeWaterSurface()
    {
        return Gen().CreateGrid(600.0f, 600.0f, 4, 4);
    }

    static const std::unordered_map<std::string, std::string> kSubmeshMaterialMap =
    {
        { "hut", "islandHut" },
        { "lumberCamp", "islandWood" },
        { "quarry", "islandStone" },
        { "farm", "islandFarm" },
        { "dock", "islandWood" },
        { "lighthouse", "islandLighthouse" },
        { "palm", "islandPalm" },
        { "rock", "islandStone" },
        { "waterSurface", "islandWater" }
    };

    const std::unordered_map<std::string, std::string>& GetSubmeshMaterialMap()
    {
        return kSubmeshMaterialMap;
    }

    const char* MaterialForSubmesh(const std::string& submeshKey)
    {
        const auto it = kSubmeshMaterialMap.find(submeshKey);
        return it != kSubmeshMaterialMap.end() ? it->second.c_str() : "whiteMat";
    }

    std::unique_ptr<MeshGeometry> BuildIslandAssetGeometry(
        ID3D12Device* device,
        DirectX::ResourceUploadBatch& uploadBatch)
    {
        MeshGenData composite;
        std::unordered_map<std::string, SubmeshGeometry> drawArgs;

        auto addAsset = [&composite, &drawArgs](const std::string& key, MeshGenData&& asset)
        {
            const SubmeshGeometry submesh = composite.AppendSubmesh(asset);
            drawArgs[key] = submesh;
        };

        addAsset("hut", MakeHut());
        addAsset("lumberCamp", MakeLumberCamp());
        addAsset("quarry", MakeQuarry());
        addAsset("farm", MakeFarm());
        addAsset("dock", MakeDock());
        addAsset("lighthouse", MakeLighthouse());
        addAsset("palm", MakePalm());
        addAsset("rock", MakeRock());
        addAsset("waterSurface", MakeWaterSurface());

        std::vector<ModelVertex> vertices(composite.Vertices.size());
        for (size_t i = 0; i < composite.Vertices.size(); ++i)
        {
            vertices[i].Pos = composite.Vertices[i].Position;
            vertices[i].Normal = composite.Vertices[i].Normal;
            vertices[i].TexC = composite.Vertices[i].TexC;
            vertices[i].TangentU = composite.Vertices[i].TangentU;
        }

        const UINT indexCount = static_cast<UINT>(composite.Indices32.size());
        const UINT vbByteSize = static_cast<UINT>(vertices.size() * sizeof(ModelVertex));
        const UINT ibByteSize = indexCount * sizeof(uint32_t);

        auto geo = std::make_unique<MeshGeometry>();
        geo->Name = "islandAssetGeo";

        geo->VertexBufferCPU.resize(vbByteSize);
        CopyMemory(geo->VertexBufferCPU.data(), vertices.data(), vbByteSize);
        geo->IndexBufferCPU.resize(ibByteSize);
        CopyMemory(geo->IndexBufferCPU.data(), composite.Indices32.data(), ibByteSize);

        ThrowIfFailed(DirectX::CreateStaticBuffer(device, uploadBatch,
            vertices.data(), vertices.size(), sizeof(ModelVertex),
            D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER, &geo->VertexBufferGPU));
        ThrowIfFailed(DirectX::CreateStaticBuffer(device, uploadBatch,
            composite.Indices32.data(), indexCount, sizeof(uint32_t),
            D3D12_RESOURCE_STATE_INDEX_BUFFER, &geo->IndexBufferGPU));

        geo->VertexByteStride = sizeof(ModelVertex);
        geo->VertexBufferByteSize = vbByteSize;
        geo->IndexFormat = DXGI_FORMAT_R32_UINT;
        geo->IndexBufferByteSize = ibByteSize;
        geo->DrawArgs = std::move(drawArgs);

        return geo;
    }
}
