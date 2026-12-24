//***************************************************************************************
// IslandTycoonApp.cpp by Frank Luna (C) 2015 All Rights Reserved.
//***************************************************************************************

#include "IslandTycoonApp.h"
#include "BuildingMeshes.h"
#include "BuildableDefs.h"
#include "IslandDecorations.h"

using Microsoft::WRL::ComPtr;
using namespace DirectX;
using namespace DirectX::PackedVector;
using namespace DirectX::SimpleMath;

const int gNumFrameResources = 3;

//
// Define named offsets into descriptor heaps for readability.
//

enum RtvOffsets
{
    // Start after swapchain buffers.
    RTV_OFFSET = D3DApp::SwapChainBufferCount,
};

enum DsvOffsets
{
    DSV_MAINVIEW = 0,
    DSV_SHADOWMAP,
};

constexpr UINT CBV_SRV_UAV_HEAP_CAPACITY = 16384;

int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE prevInstance,
    PSTR cmdLine, int showCmd)
{
    // Enable run-time memory check for debug builds.
#if defined(DEBUG) | defined(_DEBUG)
    _CrtSetDbgFlag(_CRTDBG_ALLOC_MEM_DF | _CRTDBG_LEAK_CHECK_DF);
#endif

    try
    {
        IslandTycoonApp theApp(hInstance);
        if(!theApp.Initialize())
            return 0;

        return theApp.Run();
    }
    catch(DxException& e)
    {
        MessageBox(nullptr, e.ToString().c_str(), L"HR Failed", MB_OK);
        return 0;
    }
}

IslandTycoonApp::IslandTycoonApp(HINSTANCE hInstance)
    : D3DApp(hInstance)
{
    // Estimate the scene bounding sphere manually since we know how the scene was constructed.
    // In general, you need to loop over every world space vertex position and compute the bounding sphere.
    mSceneBounds.Center = XMFLOAT3(0.0f, 0.0f, 0.0f);
    mSceneBounds.Radius = 256;
}

IslandTycoonApp::~IslandTycoonApp()
{
    if(md3dDevice != nullptr)
        FlushCommandQueue();
}

bool IslandTycoonApp::Initialize()
{
    if(!D3DApp::Initialize())
        return false;

    // B2: 小岛俯视初始机位（岛屿范围约 [-128, 128]）
    mCamera.SetPosition(0.0f, 78.0f, -145.0f);
    mCamera.LookAt(XMFLOAT3(0.0f, 78.0f, -145.0f), XMFLOAT3(0.0f, 8.0f, 0.0f), XMFLOAT3(0.0f, 1.0f, 0.0f));

    mShadowMap = std::make_unique<ShadowMap>(md3dDevice.Get(), 2048, 2048);
    

    // Create the singleton.
    // GraphicsMemory::Get(md3dDevice.Get());

    // We will upload on the direct queue for the book samples, but 
    // copy queue would be better for real game.
    mUploadBatch->Begin(D3D12_COMMAND_LIST_TYPE_DIRECT);

    // Do init work that requires mUploadBatch...
	LoadTextures();
    LoadGeometry();

    mRainParticleSystem = std::make_unique<ParticleSystem>(md3dDevice.Get(), *mUploadBatch.get(), MaxRainParticleCount, false);
    mExplosionParticleSystem = std::make_unique<ParticleSystem>(md3dDevice.Get(), *mUploadBatch.get(), MaxExplosionParticleCount, false);

    // B2: 自制 513x513 小岛高度图（海平面 y=0，最高约 42）
    Terrain::InitInfo terrainInitInfo;
    terrainInitInfo.HeightMapFilename = L"Demos/IslandTycoon/Textures/terrain/island_513.raw";
    terrainInitInfo.HeightScale = 60.0f;
    terrainInitInfo.HeightOffset = -18.0f;
    terrainInitInfo.HeightmapWidth = 513;
    terrainInitInfo.HeightmapHeight = 513;
    terrainInitInfo.CellSpacing = 0.5f;
    terrainInitInfo.NumLayers = 3;

    mTerrain = std::make_unique<Terrain>(md3dDevice.Get(), *mUploadBatch.get(), terrainInitInfo);

    // Kick off upload work asyncronously.
    std::future<void> result = mUploadBatch->End(mCommandQueue.Get());

    // Other init work.
    BuildRootSignatures();
	BuildCbvSrvUavDescriptorHeap();
    BuildMaterials();

    TextureLib& texLib = TextureLib::GetLib();
    MaterialLib& matLib = MaterialLib::GetLib();

    // B2: 三层海岛材质：基底沙滩 -> 草地(blend0.y) -> 岩石(blend0.z)
    mTerrain->SetMaterialLayers({
        matLib["terrainlayer1"],
        matLib["terrainlayer0"],
        matLib["terrainlayer2"]},
        texLib["blendMapIsland"]->BindlessIndex,
        texLib["blendMap1"]->BindlessIndex);

    BuildShaders();
    BuildDecorationInstances();
    BuildRenderItems();
    BuildFrameResources();
    BuildPSOs();
    BuildCommandSignatures();

    // Block until the upload work is complete.
    result.wait();

    return true;
}

void IslandTycoonApp::CreateRtvAndDsvDescriptorHeaps()
{
    mRtvHeap.Init(md3dDevice.Get(), D3D12_DESCRIPTOR_HEAP_TYPE_RTV, SwapChainBufferCount);
    mDsvHeap.Init(md3dDevice.Get(), D3D12_DESCRIPTOR_HEAP_TYPE_DSV, 2);
}
 
void IslandTycoonApp::OnResize()
{
    D3DApp::OnResize();

	mCamera.SetLens(0.25f*MathHelper::Pi, AspectRatio(), 1.0f, 1500.0f);
}

void IslandTycoonApp::Update(const GameTimer& gt)
{
    OnKeyboardInput(gt);

    // Cycle through the circular frame resource array.
    mCurrFrameResourceIndex = (mCurrFrameResourceIndex + 1) % gNumFrameResources;
    mCurrFrameResource = mFrameResources[mCurrFrameResourceIndex].get();

    // Has the GPU finished processing the commands of the current frame resource?
    // If not, wait until the GPU has completed commands up to this fence point.
    if(mCurrFrameResource->Fence != 0 && mFence->GetCompletedValue() < mCurrFrameResource->Fence)
    {
        HANDLE eventHandle = CreateEventEx(nullptr, nullptr, 0, EVENT_ALL_ACCESS);
        ThrowIfFailed(mFence->SetEventOnCompletion(mCurrFrameResource->Fence, eventHandle));
        WaitForSingleObject(eventHandle, INFINITE);
        CloseHandle(eventHandle);
    }

    ReadParticleCounts(gt);

    //
    // Animate the lights (and hence shadows).
    //

    //mLightRotationAngle += 0.05f*gt.DeltaTime();
    mLightRotationAngle = 0.0f;

    XMMATRIX R = XMMatrixRotationY(mLightRotationAngle);
    for(int i = 0; i < 3; ++i)
    {
        XMVECTOR lightDir = XMVector3Normalize(XMLoadFloat3(&mBaseLightDirections[i]));
        lightDir = XMVector3TransformNormal(lightDir, R);
        XMStoreFloat3(&mRotatedLightDirections[i], lightDir);
    }

	AnimateMaterials(gt);
    UpdatePerObjectCB(gt);
	UpdateMaterialBuffer(gt);
    UpdateShadowTransform(gt);
	UpdateMainPassCB(gt);
    UpdateShadowPassCB(gt);

    mExplosionParticleSystem->FrameSetup(gt);
    mRainParticleSystem->FrameSetup(gt);
    EmitExplosionParticles(gt);
    EmitRainParticles(gt);
}

void IslandTycoonApp::Draw(const GameTimer& gt)
{
    PsoLib& psoLib = PsoLib::GetLib();
    CbvSrvUavHeap& cbvSrvUavHeap = CbvSrvUavHeap::Get();
    SamplerHeap& samHeap = SamplerHeap::Get();

    UpdateImgui(gt);

    auto cmdListAlloc = mCurrFrameResource->CmdListAlloc;

    // Reuse the memory associated with command recording.
    // We can only reset when the associated command lists have finished execution on the GPU.
    ThrowIfFailed(cmdListAlloc->Reset());

    // A command list can be reset after it has been added to the command queue via ExecuteCommandList.
    // Reusing the command list reuses memory.
    ThrowIfFailed(mCommandList->Reset(cmdListAlloc.Get(), psoLib["opaque"]));

    // SetDescriptorHeaps must be called before SetGraphicsRootSignature when using HEAP_DIRECTLY_INDEXED.
    ID3D12DescriptorHeap* descriptorHeaps[] = { cbvSrvUavHeap.GetD3dHeap(), samHeap.GetD3dHeap() };
    mCommandList->SetDescriptorHeaps(_countof(descriptorHeaps), descriptorHeaps);

    mCommandList->SetGraphicsRootSignature(mGfxRootSignature.Get());
    mCommandList->SetComputeRootSignature(mComputeRootSignature.Get());

    auto passCB = mCurrFrameResource->PassCB->Resource();
    mCommandList->SetComputeRootConstantBufferView(COMPUTE_ROOT_ARG_PASS_CBV, passCB->GetGPUVirtualAddress());

    mExplosionParticleSystem->Update(
        gt,
        mAcceleration,
        mCommandList.Get(),
        mIndirectDispatch.Get(),
        psoLib["updateParticles"],
        psoLib["emitParticles"],
        psoLib["postUpdateParticles"],
        nullptr);


    mRainParticleSystem->Update(
        gt,
        mAcceleration,
        mCommandList.Get(),
        mIndirectDispatch.Get(),
        psoLib["updateParticles"],
        psoLib["emitParticles"],
        psoLib["postUpdateParticles"],
        mCurrFrameResource->RainParticleCountReadbackBuffer.Get());

    // Bind all the materials used in this scene.  For structured buffers, we can bypass the heap and 
    // set as a root descriptor.
    auto matBuffer = mCurrFrameResource->MaterialBuffer->Resource();
    mCommandList->SetGraphicsRootShaderResourceView(GFX_ROOT_ARG_MATERIAL_SRV, matBuffer->GetGPUVirtualAddress());

    DrawSceneToShadowMap();

    // TODO: Should execute command list here per pass?

    mCommandList->RSSetViewports(1, &mScreenViewport);
    mCommandList->RSSetScissorRects(1, &mScissorRect);

    // Indicate a state transition on the resource usage.
	mCommandList->ResourceBarrier(1, &CD3DX12_RESOURCE_BARRIER::Transition(CurrentBackBuffer(),
		D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET));

    // Clear the back buffer and depth buffer.
    mCommandList->ClearRenderTargetView(CurrentBackBufferView(), Colors::LightSteelBlue, 0, nullptr);
    mCommandList->ClearDepthStencilView(DepthStencilView(), D3D12_CLEAR_FLAG_DEPTH | D3D12_CLEAR_FLAG_STENCIL, 1.0f, 0, 0, nullptr);

    // Specify the buffers we are going to render to.
    mCommandList->OMSetRenderTargets(1, &CurrentBackBufferView(), true, &DepthStencilView());

	mCommandList->SetGraphicsRootConstantBufferView(GFX_ROOT_ARG_PASS_CBV, passCB->GetGPUVirtualAddress());

    // ===== A：赛璐璐 / 写实 双管线 =====
    // toon 顺序：描边 → toon 光照 → 地形色带 → 卡通海面 → 建造幽灵 → 渐变天空
    const bool toon = mToonEnabled;

    if (toon)
    {
        // 反向外壳描边：先画外扩背面壳（正面剔除），只画建筑与植被，地形不描边
        mCommandList->SetPipelineState(psoLib["outline"]);
        DrawRenderItems(mCommandList.Get(), mRitemLayer[(int)RenderLayer::Opaque]);

        mCommandList->SetPipelineState(psoLib["outline_instanced"]);
        DrawInstancedSubmesh("palm", mDecorationInstanceBuffers[(int)DecorationKind::Palm].Get(),
            mDecorationInstanceCounts[(int)DecorationKind::Palm]);
        DrawInstancedSubmesh("rock", mDecorationInstanceBuffers[(int)DecorationKind::Rock].Get(),
            mDecorationInstanceCounts[(int)DecorationKind::Rock]);
    }

    mCommandList->SetPipelineState(psoLib[toon ? "toon" : "opaque"]);
    DrawRenderItems(mCommandList.Get(), mRitemLayer[(int)RenderLayer::Opaque]);

    // B5: 实例化椰树与岩石
    mCommandList->SetPipelineState(psoLib[toon ? "toon_instanced" : "opaque_instanced"]);
    DrawInstancedSubmesh("palm", mDecorationInstanceBuffers[(int)DecorationKind::Palm].Get(),
        mDecorationInstanceCounts[(int)DecorationKind::Palm]);
    DrawInstancedSubmesh("rock", mDecorationInstanceBuffers[(int)DecorationKind::Rock].Get(),
        mDecorationInstanceCounts[(int)DecorationKind::Rock]);

    mTerrain->Draw(mCommandList.Get(), mIsWireframe ? psoLib["terrain_wireframe"] : psoLib[toon ? "terrain_toon" : "terrain"]);

    // B4: 卡通半透明海面
    mCommandList->SetPipelineState(psoLib["islandWater"]);
    DrawRenderItems(mCommandList.Get(), mRitemLayer[(int)RenderLayer::Water]);

    // A: 建造幽灵预览（成员 C 往 RenderLayer::Ghost 里加半透明预览 RenderItem）
    mCommandList->SetPipelineState(psoLib["ghost"]);
    DrawRenderItems(mCommandList.Get(), mRitemLayer[(int)RenderLayer::Ghost]);

    mCommandList->SetPipelineState(psoLib["debug"]);
    DrawRenderItems(mCommandList.Get(), mRitemLayer[(int)RenderLayer::Debug]);

    mCommandList->SetPipelineState(psoLib[toon ? "sky_toon" : "sky"]);
    DrawRenderItems(mCommandList.Get(), mRitemLayer[(int)RenderLayer::Sky]);

    mExplosionParticleSystem->Draw(mCommandList.Get(), mIndirectDrawIndexed.Get(), psoLib["drawParticlesAddBlend"]);
    mRainParticleSystem->Draw(mCommandList.Get(), mIndirectDrawIndexed.Get(), psoLib["drawParticlesTransparencyBlend"]);

    // Draw imgui UI.
    ImGui_ImplDX12_RenderDrawData(ImGui::GetDrawData(), mCommandList.Get());

    // Indicate a state transition on the resource usage.
	mCommandList->ResourceBarrier(1, &CD3DX12_RESOURCE_BARRIER::Transition(CurrentBackBuffer(),
		D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT));

    // Done recording commands.
    ThrowIfFailed(mCommandList->Close());

    mLinearAllocator->Commit(mCommandQueue.Get());

    // Add the command list to the queue for execution.
    ID3D12CommandList* cmdsLists[] = { mCommandList.Get() };
    mCommandQueue->ExecuteCommandLists(_countof(cmdsLists), cmdsLists);

    // Swap the back and front buffers
    DXGI_PRESENT_PARAMETERS presentParams = { 0 };
    ThrowIfFailed(mSwapChain->Present1(0, 0, &presentParams));
	mCurrBackBuffer = (mCurrBackBuffer + 1) % SwapChainBufferCount;

    // Advance the fence value to mark commands up to this fence point.
    mCurrFrameResource->Fence = ++mCurrentFence;

    // Add an instruction to the command queue to set a new fence point. 
    // Because we are on the GPU timeline, the new fence point won't be 
    // set until the GPU finishes processing all the commands prior to this Signal().
    mCommandQueue->Signal(mFence.Get(), mCurrentFence);
}

void IslandTycoonApp::UpdateImgui(const GameTimer& gt)
{
    D3DApp::UpdateImgui(gt);

    // Define a panel to render GUI elements.
     
    ImGui::Begin("Options");

    ImGui::Text("Application average %.3f ms/frame (%.1f FPS)", 1000.0f / ImGui::GetIO().Framerate, ImGui::GetIO().Framerate);

    if(ImGui::CollapsingHeader("Rendering (Toon)"))
    {
        ImGui::Checkbox("Toon / Cel Style", &mToonEnabled);
        ImGui::SameLine();
        ImGui::TextDisabled("(T)");
        ImGui::SliderFloat("Outline Width", &mOutlineWidth, 0.0f, 0.40f);
        ImGui::SliderFloat("Toon Band Sharpness", &mToonBandSharpness, 0.005f, 0.20f);
    }

    if(ImGui::CollapsingHeader("Features"))
    {
        ImGui::Checkbox("NormalMaps", &mNormalMapsEnabled);
        ImGui::Checkbox("Reflections", &mReflectionsEnabled);
        ImGui::Checkbox("Shadows", &mShadowsEnabled);
    }

    ImGui::Text("Rain particle count = %u", mDisplayedRainParticleCount);

    ImGui::SliderFloat("Rain emit rate", &mRainEmitRate, 0.0f, 10000.0f);
    ImGui::SliderFloat("Rain scale", &mRainScale, 0.25f, 4.0f);
    ImGui::SliderFloat3("Acceleration", &mAcceleration.x, -20.0f, 20.0f);

    ImGui::Checkbox("Wireframe", &mIsWireframe);
    ImGui::Checkbox("Use TerrainHeightMap", &mUseTerrainHeightMap);
    ImGui::Checkbox("Use MaterialHeightMaps", &mUseMaterialHeightMaps);

    ImGui::SliderFloat("Min Tess Distance", &mMinTessDistance, 0.0f, 200.0f);
    ImGui::SliderFloat("Max Tess Distance", &mMaxTessDistance, 0.0f, 1000.0f);
    ImGui::SliderFloat("Max Tess", &mMaxTess, 0.0f, 6.0f);

    mTerrain->SetMaxTess(mMaxTess);
    mTerrain->SetMinTessDist(mMinTessDistance);
    mTerrain->SetMaxTessDist(mMaxTessDistance);

    mTerrain->SetUseTerrainHeightMap(mUseTerrainHeightMap);
    mTerrain->SetUseMaterialHeightMaps(mUseMaterialHeightMaps);


    GraphicsMemoryStatistics gfxMemStats = GraphicsMemory::Get(md3dDevice.Get()).GetStatistics();
    
    if (ImGui::CollapsingHeader("VideoMemoryInfo"))
    {
        static float vidMemPollTime = 0.0f;
        vidMemPollTime += gt.DeltaTime();

        static DXGI_QUERY_VIDEO_MEMORY_INFO videoMemInfo;
        if (vidMemPollTime >= 1.0f) // poll every second
        {
            mDefaultAdapter->QueryVideoMemoryInfo(
                0, // assume single GPU
                DXGI_MEMORY_SEGMENT_GROUP_LOCAL, // interested in local GPU memory, not shared
                &videoMemInfo);

            vidMemPollTime -= 1.0f;
        }
        
        ImGui::Text("Budget (bytes): %u", videoMemInfo.Budget);
        ImGui::Text("CurrentUsage (bytes): %u", videoMemInfo.CurrentUsage);
        ImGui::Text("AvailableForReservation (bytes): %u", videoMemInfo.AvailableForReservation);
        ImGui::Text("CurrentReservation (bytes): %u", videoMemInfo.CurrentReservation);

    }

    if (ImGui::CollapsingHeader("GraphicsMemoryStatistics"))
    {
        ImGui::Text("Bytes of memory in-flight: %u", gfxMemStats.committedMemory);
        ImGui::Text("Total bytes used: %u", gfxMemStats.totalMemory);
        ImGui::Text("Total page count: %u", gfxMemStats.totalPages);
    }

    ImGui::End();

    ImGui::Render();
}

void IslandTycoonApp::OnMouseDown(WPARAM btnState, int x, int y)
{
    ImGuiIO& io = ImGui::GetIO();

    if (!io.WantCaptureMouse)
    {
        mLastMousePos.x = x;
        mLastMousePos.y = y;

        if((btnState & MK_RBUTTON) != 0)
        {
            if(mSpawnExplosion == false)
            {
                MathHelper::CalcPickingRay(
                    Vector2(static_cast<float>(x), static_cast<float>(y)),
                    Vector2(static_cast<float>(mClientWidth), static_cast<float>(mClientHeight)),
                    mCamera.GetView4x4f(), mCamera.GetProj4x4f(),
                    mWorldRayPos, mWorldRayDir);

                mSpawnExplosion = true;
            }
        }

        SetCapture(mhMainWnd);
    }
}

void IslandTycoonApp::OnMouseUp(WPARAM btnState, int x, int y)
{
    ImGuiIO& io = ImGui::GetIO();

    if (!io.WantCaptureMouse)
    {
        ReleaseCapture();
    }
}

void IslandTycoonApp::OnMouseMove(WPARAM btnState, int x, int y)
{
    ImGuiIO& io = ImGui::GetIO();

    if (!io.WantCaptureMouse)
    {
        if ((btnState & MK_LBUTTON) != 0)
        {
            // Make each pixel correspond to a quarter of a degree.
            float dx = XMConvertToRadians(0.25f * static_cast<float>(x - mLastMousePos.x));
            float dy = XMConvertToRadians(0.25f * static_cast<float>(y - mLastMousePos.y));

            mCamera.Pitch(dy);
            mCamera.RotateY(dx);
        }

        mLastMousePos.x = x;
        mLastMousePos.y = y;
    }
}
 
void IslandTycoonApp::OnKeyboardInput(const GameTimer& gt)
{
	const float dt = gt.DeltaTime();

    float cameraSpeed = 10.0f;
    if(GetAsyncKeyState(VK_SHIFT) & 0x8000)
        cameraSpeed = 100.0f;

	if(GetAsyncKeyState('W') & 0x8000)
		mCamera.Walk(cameraSpeed*dt);

	if(GetAsyncKeyState('S') & 0x8000)
		mCamera.Walk(-cameraSpeed*dt);

	if(GetAsyncKeyState('A') & 0x8000)
		mCamera.Strafe(-cameraSpeed*dt);

	if(GetAsyncKeyState('D') & 0x8000)
		mCamera.Strafe(cameraSpeed*dt);

    // A：T 键一键切换「写实 ↔ 赛璐璐」（D 接入 gState.toonEnabled 后可移除此临时按键）
    static bool toonKeyDown = false;
    const bool toonKey = (GetAsyncKeyState('T') & 0x8000) != 0;
    if(toonKey && !toonKeyDown)
        mToonEnabled = !mToonEnabled;
    toonKeyDown = toonKey;

	mCamera.UpdateViewMatrix();
}
 
void IslandTycoonApp::AnimateMaterials(const GameTimer& gt)
{
	
}

void IslandTycoonApp::UpdatePerObjectCB(const GameTimer& gt)
{
    // Update per object constants once per frame so the data can be shared across different render passes.
    for (auto& ri : mAllRitems)
    {
        XMStoreFloat4x4(&ri->ObjectConstants.gWorld, XMMatrixTranspose(XMLoadFloat4x4(&ri->World)));
        XMStoreFloat4x4(&ri->ObjectConstants.gTexTransform, XMMatrixTranspose(XMLoadFloat4x4(&ri->TexTransform)));
        ri->ObjectConstants.gMaterialIndex = ri->Mat->MatIndex;
        ri->ObjectConstants.gCubeMapIndex = mSkyBindlessIndex;

        // A：描边宽度与明暗过渡宽度通过 PerObjectCB 传给 Toon/Outline 着色器
        ri->ObjectConstants.gMiscFloat4 = XMFLOAT4(mOutlineWidth, mToonBandSharpness, 0.0f, 0.0f);

        // From documentation: 
        //   Make sure to keep the GraphicsResource handle alive as long as you need to access
        //   the memory on the CPU. For example, do not simply cache GpuAddress() and discard
        //   the GraphicsResource object, or your memory may be overwritten later.
        ri->MemHandleToObjectCB = mLinearAllocator->AllocateConstant(ri->ObjectConstants);
    }
}

void IslandTycoonApp::UpdateMaterialBuffer(const GameTimer& gt)
{
    MaterialLib& matLib = MaterialLib::GetLib();

	auto currMaterialBuffer = mCurrFrameResource->MaterialBuffer.get();
	for(auto& e : matLib.GetCollection())
	{
		// Only update the cbuffer data if the constants have changed.  If the cbuffer
		// data changes, it needs to be updated for each FrameResource.
		Material* mat = e.second.get();
		if(mat->NumFramesDirty > 0)
		{
			XMMATRIX matTransform = XMLoadFloat4x4(&mat->MatTransform);

			MaterialData matData;
			matData.DiffuseAlbedo = mat->DiffuseAlbedo;
			matData.FresnelR0 = mat->FresnelR0;
			matData.Roughness = mat->Roughness;
            matData.DisplacementScale = mat->DisplacementScale;
			XMStoreFloat4x4(&matData.MatTransform, XMMatrixTranspose(matTransform));
			matData.DiffuseMapIndex = mat->AlbedoBindlessIndex;
			matData.NormalMapIndex = mat->NormalBindlessIndex;
            matData.GlossHeightAoMapIndex = mat->GlossHeightAoBindlessIndex;

			currMaterialBuffer->CopyData(mat->MatIndex, matData);

			// Next FrameResource need to be updated too.
			mat->NumFramesDirty--;
		}
	}
}

void IslandTycoonApp::UpdateShadowTransform(const GameTimer& gt)
{
    // Only the first "main" light casts a shadow.
    XMVECTOR lightDir = XMLoadFloat3(&mRotatedLightDirections[0]);
    XMVECTOR lightPos = -2.0f*mSceneBounds.Radius*lightDir;
    XMVECTOR targetPos = XMLoadFloat3(&mSceneBounds.Center);
    XMVECTOR lightUp = XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);
    XMMATRIX lightView = XMMatrixLookAtLH(lightPos, targetPos, lightUp);

    XMStoreFloat3(&mLightPosW, lightPos);

    // Transform bounding sphere to light space.
    XMFLOAT3 sphereCenterLS;
    XMStoreFloat3(&sphereCenterLS, XMVector3TransformCoord(targetPos, lightView));

    // Ortho frustum in light space encloses scene.
    float l = sphereCenterLS.x - mSceneBounds.Radius;
    float b = sphereCenterLS.y - mSceneBounds.Radius;
    float n = sphereCenterLS.z - mSceneBounds.Radius;
    float r = sphereCenterLS.x + mSceneBounds.Radius;
    float t = sphereCenterLS.y + mSceneBounds.Radius;
    float f = sphereCenterLS.z + mSceneBounds.Radius;

    mLightNearZ = n;
    mLightFarZ = f;
    XMMATRIX lightProj = XMMatrixOrthographicOffCenterLH(l, r, b, t, n, f);

    // Transform NDC space [-1,+1]^2 to texture space [0,1]^2
    XMMATRIX T(
        0.5f, 0.0f, 0.0f, 0.0f,
        0.0f, -0.5f, 0.0f, 0.0f,
        0.0f, 0.0f, 1.0f, 0.0f,
        0.5f, 0.5f, 0.0f, 1.0f);

    XMMATRIX S = lightView*lightProj*T;
    XMStoreFloat4x4(&mLightView, lightView);
    XMStoreFloat4x4(&mLightProj, lightProj);
    XMStoreFloat4x4(&mShadowTransform, S);
}

void IslandTycoonApp::UpdateMainPassCB(const GameTimer& gt)
{
	XMMATRIX view = mCamera.GetView();
	XMMATRIX proj = mCamera.GetProj();

	XMMATRIX viewProj = XMMatrixMultiply(view, proj);
	XMMATRIX invView = XMMatrixInverse(&XMMatrixDeterminant(view), view);
	XMMATRIX invProj = XMMatrixInverse(&XMMatrixDeterminant(proj), proj);
	XMMATRIX invViewProj = XMMatrixInverse(&XMMatrixDeterminant(viewProj), viewProj);

    XMMATRIX shadowTransform = XMLoadFloat4x4(&mShadowTransform);

	XMStoreFloat4x4(&mMainPassCB.gView, XMMatrixTranspose(view));
	XMStoreFloat4x4(&mMainPassCB.gInvView, XMMatrixTranspose(invView));
	XMStoreFloat4x4(&mMainPassCB.gProj, XMMatrixTranspose(proj));
	XMStoreFloat4x4(&mMainPassCB.gInvProj, XMMatrixTranspose(invProj));
	XMStoreFloat4x4(&mMainPassCB.gViewProj, XMMatrixTranspose(viewProj));
	XMStoreFloat4x4(&mMainPassCB.gInvViewProj, XMMatrixTranspose(invViewProj));
    XMStoreFloat4x4(&mMainPassCB.gShadowTransform, XMMatrixTranspose(shadowTransform));

    MathHelper::ExtractFrustumPlanes(viewProj, mMainPassCB.gWorldFrustumPlanes);

	mMainPassCB.gEyePosW = mCamera.GetPosition3f();
	mMainPassCB.gRenderTargetSize = XMFLOAT2((float)mClientWidth, (float)mClientHeight);
	mMainPassCB.gInvRenderTargetSize = XMFLOAT2(1.0f / mClientWidth, 1.0f / mClientHeight);
	mMainPassCB.gNearZ = mCamera.GetNearZ();
	mMainPassCB.gFarZ = mCamera.GetFarZ();
	mMainPassCB.gTotalTime = gt.TotalTime();
	mMainPassCB.gDeltaTime = gt.DeltaTime();
    mMainPassCB.gAmbientLight = { 0.35f, 0.40f, 0.50f, 1.0f };
    mMainPassCB.gSkyBoxIndex = mSkyBindlessIndex;
    mMainPassCB.gRandomTexIndex = mRandomTexBindlessIndex;
    mMainPassCB.gSunShadowMapIndex = mShadowMapBindlessIndex;

    mMainPassCB.gNormalMapsEnabled = mNormalMapsEnabled;
    mMainPassCB.gReflectionsEnabled = mReflectionsEnabled;
    mMainPassCB.gShadowsEnabled = mShadowsEnabled;
    mMainPassCB.gSsaoEnabled = false;

    // A：赛璐璐模式的阶梯雾（D 做昼夜循环时联动改 gFogColor 即可）
    mMainPassCB.gFogEnabled = 1;
    mMainPassCB.gFogColor = XMFLOAT4(0.66f, 0.78f, 0.90f, 1.0f);
    mMainPassCB.gFogStart = 140.0f;
    mMainPassCB.gFogRange = 520.0f;

    mMainPassCB.gNumDirLights = 3;
    mMainPassCB.gNumPointLights = 0;
    mMainPassCB.gNumSpotLights = 0;

	mMainPassCB.gLights[0].Direction = mRotatedLightDirections[0];
	mMainPassCB.gLights[0].Strength = { 0.8f, 0.8f, 0.8f };
	mMainPassCB.gLights[1].Direction = mRotatedLightDirections[1];
	mMainPassCB.gLights[1].Strength = { 0.1f, 0.1f, 0.1f };
	mMainPassCB.gLights[2].Direction = mRotatedLightDirections[2];
	mMainPassCB.gLights[2].Strength = { 0.1f, 0.1f, 0.1f };
 
	auto currPassCB = mCurrFrameResource->PassCB.get();
	currPassCB->CopyData(0, mMainPassCB);
}

void IslandTycoonApp::UpdateShadowPassCB(const GameTimer& gt)
{
    XMMATRIX view = XMLoadFloat4x4(&mLightView);
    XMMATRIX proj = XMLoadFloat4x4(&mLightProj);

    XMMATRIX viewProj = XMMatrixMultiply(view, proj);
    XMMATRIX invView = XMMatrixInverse(&XMMatrixDeterminant(view), view);
    XMMATRIX invProj = XMMatrixInverse(&XMMatrixDeterminant(proj), proj);
    XMMATRIX invViewProj = XMMatrixInverse(&XMMatrixDeterminant(viewProj), viewProj);

    UINT w = mShadowMap->Width();
    UINT h = mShadowMap->Height();

    XMStoreFloat4x4(&mShadowPassCB.gView, XMMatrixTranspose(view));
    XMStoreFloat4x4(&mShadowPassCB.gInvView, XMMatrixTranspose(invView));
    XMStoreFloat4x4(&mShadowPassCB.gProj, XMMatrixTranspose(proj));
    XMStoreFloat4x4(&mShadowPassCB.gInvProj, XMMatrixTranspose(invProj));
    XMStoreFloat4x4(&mShadowPassCB.gViewProj, XMMatrixTranspose(viewProj));
    XMStoreFloat4x4(&mShadowPassCB.gInvViewProj, XMMatrixTranspose(invViewProj));

    MathHelper::ExtractFrustumPlanes(viewProj, mShadowPassCB.gWorldFrustumPlanes);

    mShadowPassCB.gEyePosW = mCamera.GetPosition3f();
    mShadowPassCB.gRenderTargetSize = XMFLOAT2((float)w, (float)h);
    mShadowPassCB.gInvRenderTargetSize = XMFLOAT2(1.0f / w, 1.0f / h);
    mShadowPassCB.gNearZ = mLightNearZ;
    mShadowPassCB.gFarZ = mLightFarZ;

    auto currPassCB = mCurrFrameResource->PassCB.get();
    currPassCB->CopyData(1, mShadowPassCB);
}

void IslandTycoonApp::EmitExplosionParticles(const GameTimer& gt)
{
    TextureLib& texLib = TextureLib::GetLib();

    Vector3 spawnPos = mWorldRayPos + mWorldRayDir * MathHelper::RandF(5.0f, 20.0f);

    uint32_t numParticlesEmitted = MathHelper::Rand(2000, 3000);

    if (mSpawnExplosion)
    {
        ParticleEmitCB explosionParticles;
        explosionParticles.gEmitBoxMin = spawnPos + Vector3(-0.1f, -0.1f, -0.1f);
        explosionParticles.gEmitBoxMax = spawnPos + Vector3(+0.1f, 0.1f, +0.1f);

        explosionParticles.gMinLifetime = 0.3f;
        explosionParticles.gMaxLifetime = 0.9f;

        explosionParticles.gEmitDirectionMin = Vector3(-1.0f, -1.0f, -1.0f);
        explosionParticles.gEmitDirectionMax = Vector3(+1.0f, +1.0f, +1.0f);

        explosionParticles.gEmitColorMin = Vector4(0.0f, 0.0f, 0.0f, 1.0f);
        explosionParticles.gEmitColorMax = Vector4(1.0f, 1.0f, 1.0f, 1.0f);

        explosionParticles.gMinInitialSpeed = 20.0f;
        explosionParticles.gMaxInitialSpeed = 80.0f;

        explosionParticles.gMinRotation = 0.0f;
        explosionParticles.gMaxRotation = 2.0f*MathHelper::Pi;
        explosionParticles.gMinRotationSpeed = 1.0f;
        explosionParticles.gMaxRotationSpeed = 5.0f;

        explosionParticles.gMinScale = Vector2(0.5f);
        explosionParticles.gMaxScale = Vector2(1.5f);

        explosionParticles.gDragScale = 0.75f;
        explosionParticles.gEmitCount = numParticlesEmitted;
        explosionParticles.gBindlessTextureIndex = texLib["explosionParticle"]->BindlessIndex;

        explosionParticles.gEmitRandomValues.x = MathHelper::RandF();
        explosionParticles.gEmitRandomValues.y = MathHelper::RandF();
        explosionParticles.gEmitRandomValues.z = MathHelper::RandF();
        explosionParticles.gEmitRandomValues.w = MathHelper::RandF();

        mExplosionParticleSystem->Emit(explosionParticles);

        mSpawnExplosion = false;
    }
}

void IslandTycoonApp::EmitRainParticles(const GameTimer& gt)
{
    TextureLib& texLib = TextureLib::GetLib();

    Vector3 camPos = mCamera.GetPosition();

    static float rainParticlesToEmit = 0.0f;
    rainParticlesToEmit += gt.DeltaTime() * mRainEmitRate;

    // Wait until we have enough particles to fill one thread group.
    if(rainParticlesToEmit > 128.0f)
    {
        uint32_t numParticlesEmitted = static_cast<uint32_t>(rainParticlesToEmit);

        ParticleEmitCB rainParticles;
        rainParticles.gEmitBoxMin = camPos + Vector3(-40.0f, 8.0f, -40.0f);
        rainParticles.gEmitBoxMax = camPos + Vector3(+40.0f, 10.0f, +40.0f);

        rainParticles.gMinLifetime = 2.5f;
        rainParticles.gMaxLifetime = 3.5f;

        rainParticles.gEmitDirectionMin = Vector3(-1.0f, -4.0f, -1.0f);
        rainParticles.gEmitDirectionMax = Vector3(+1.0f, -3.0f, +1.0f);

        rainParticles.gEmitColorMin = Vector4(1.0f, 1.0f, 1.0f, 1.0f);
        rainParticles.gEmitColorMax = Vector4(1.0f, 1.0f, 1.0f, 1.0f);

        rainParticles.gMinInitialSpeed = 0.0f;
        rainParticles.gMaxInitialSpeed = 0.0f;

        rainParticles.gMinRotation = 0.0f;
        rainParticles.gMaxRotation = 0.0f;
        rainParticles.gMinRotationSpeed = 0.0f;
        rainParticles.gMaxRotationSpeed = 0.0f;

        rainParticles.gMinScale = mRainScale * Vector2(0.1f, 0.2f);
        rainParticles.gMaxScale = mRainScale * Vector2(0.2f, 0.3f);

        rainParticles.gDragScale = 0.0f;
        rainParticles.gEmitCount = numParticlesEmitted;
        rainParticles.gBindlessTextureIndex = texLib["rainParticle"]->BindlessIndex;

        rainParticles.gEmitRandomValues.x = MathHelper::RandF();
        rainParticles.gEmitRandomValues.y = MathHelper::RandF();
        rainParticles.gEmitRandomValues.z = MathHelper::RandF();
        rainParticles.gEmitRandomValues.w = MathHelper::RandF();

        mRainParticleSystem->Emit(rainParticles);

        rainParticlesToEmit -= numParticlesEmitted;
    }
}

void IslandTycoonApp::ReadParticleCounts(const GameTimer& gt)
{
    uint32_t* rainParticleCount = nullptr;
    ThrowIfFailed(mCurrFrameResource->RainParticleCountReadbackBuffer->Map(0, nullptr, reinterpret_cast<void**>(&rainParticleCount)));

    // This is actually gNumFrameResources frames behind so we do not have to block GPU to read.
    mRainParticleCount = rainParticleCount[0];

    mCurrFrameResource->RainParticleCountReadbackBuffer->Unmap(0, nullptr);
    
    static float particleCountPollTime = 0.0f;
    particleCountPollTime += gt.DeltaTime();

    // For display, do not update every frame as it is hard to read text changing that fast :)
    if(particleCountPollTime >= 0.5f)
    {
        mDisplayedRainParticleCount = mRainParticleCount;
        particleCountPollTime -= 0.5f;
        // 原书此处有 if(粒子数为 0) MessageBox(0,0,0,0) 的调试弹窗，
        // 海岛默认不下雨（mRainEmitRate = 0）会每 0.5 秒弹一个空框，已移除。
    }
}

void IslandTycoonApp::LoadTextures()
{
    TextureLib& texLib = TextureLib::GetLib();
    texLib.Init(md3dDevice.Get(), *mUploadBatch.get());

    // B2: 加载与 island_513.raw 对应的三层混合贴图，随后
    // BuildCbvSrvUavDescriptorHeap() 会自动为 TextureLib 中全部纹理分配 BindlessIndex。
    auto islandBlend = std::make_unique<Texture>();
    islandBlend->Name = "blendMapIsland";
    islandBlend->Filename = L"Demos/IslandTycoon/Textures/terrain/blendmap_island.dds";
    ThrowIfFailed(DirectX::CreateDDSTextureFromFileEx(
        md3dDevice.Get(), *mUploadBatch.get(),
        islandBlend->Filename.c_str(), 0, D3D12_RESOURCE_FLAG_NONE,
        DDS_LOADER_DEFAULT,
        &islandBlend->Resource, nullptr, &islandBlend->IsCubeMap));
    texLib.AddTexture("blendMapIsland", std::move(islandBlend));
}

void IslandTycoonApp::LoadGeometry()
{
    // 天空球沿用内置形状几何体
    auto shapeGeo = d3dUtil::BuildShapeGeometry(md3dDevice.Get(), *mUploadBatch.get());
    if (shapeGeo != nullptr)
        mGeometries[shapeGeo->Name] = std::move(shapeGeo);

    // B3：6 种建筑 + 椰树/岩石 + 水面
    auto islandGeo = IslandAssets::BuildIslandAssetGeometry(md3dDevice.Get(), *mUploadBatch.get());
    mGeometries[islandGeo->Name] = std::move(islandGeo);
}

void IslandTycoonApp::BuildRootSignatures()
{
    // Root parameter can be a table, root descriptor or root constants.
    CD3DX12_ROOT_PARAMETER gfxRootParameters[GFX_ROOT_ARG_COUNT];

    // Perfomance TIP: Order from most frequent to least frequent.
    gfxRootParameters[GFX_ROOT_ARG_OBJECT_CBV].InitAsConstantBufferView(0);
    gfxRootParameters[GFX_ROOT_ARG_PASS_CBV].InitAsConstantBufferView(1);
    gfxRootParameters[GFX_ROOT_ARG_SKINNED_CBV].InitAsConstantBufferView(2);
    gfxRootParameters[GFX_ROOT_ARG_MATERIAL_SRV].InitAsShaderResourceView(0);
    gfxRootParameters[GFX_ROOT_ARG_INSTANCEDATA_SRV].InitAsShaderResourceView(1);

    CD3DX12_ROOT_SIGNATURE_DESC gfxRootSigDesc(
        GFX_ROOT_ARG_COUNT, gfxRootParameters,
        0, nullptr, // static samplers
        D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT |
        D3D12_ROOT_SIGNATURE_FLAG_CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED |
        D3D12_ROOT_SIGNATURE_FLAG_SAMPLER_HEAP_DIRECTLY_INDEXED);

    ComPtr<ID3DBlob> serializedRootSig = nullptr;
    ComPtr<ID3DBlob> errorBlob = nullptr;
    HRESULT hr = D3D12SerializeRootSignature(&gfxRootSigDesc, D3D_ROOT_SIGNATURE_VERSION_1,
        serializedRootSig.GetAddressOf(), errorBlob.GetAddressOf());

    if(errorBlob != nullptr)
    {
        ::OutputDebugStringA((char*)errorBlob->GetBufferPointer());
    }
    ThrowIfFailed(hr);

    ThrowIfFailed(md3dDevice->CreateRootSignature(0,
        serializedRootSig->GetBufferPointer(),
        serializedRootSig->GetBufferSize(),
        IID_PPV_ARGS(mGfxRootSignature.GetAddressOf())));


    // Root parameter can be a table, root descriptor or root constants.
    CD3DX12_ROOT_PARAMETER computeRootParameters[COMPUTE_ROOT_ARG_COUNT];

    // Perfomance TIP: Order from most frequent to least frequent.
    computeRootParameters[COMPUTE_ROOT_ARG_DISPATCH_CBV].InitAsConstantBufferView(0);
    computeRootParameters[COMPUTE_ROOT_ARG_PASS_CBV].InitAsConstantBufferView(1);
    computeRootParameters[COMPUTE_ROOT_ARG_PASS_EXTRA_CBV].InitAsConstantBufferView(2);

    // A root signature is an array of root parameters.
    CD3DX12_ROOT_SIGNATURE_DESC computeRootSigDesc(
        COMPUTE_ROOT_ARG_COUNT, computeRootParameters,
        0, nullptr, // static samplers
        D3D12_ROOT_SIGNATURE_FLAG_CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED |
        D3D12_ROOT_SIGNATURE_FLAG_SAMPLER_HEAP_DIRECTLY_INDEXED);

    hr = D3D12SerializeRootSignature(&computeRootSigDesc, D3D_ROOT_SIGNATURE_VERSION_1,
                                     serializedRootSig.GetAddressOf(), errorBlob.GetAddressOf());

    if(errorBlob != nullptr)
    {
        ::OutputDebugStringA((char*)errorBlob->GetBufferPointer());
    }
    ThrowIfFailed(hr);

    ThrowIfFailed(md3dDevice->CreateRootSignature(0,
                  serializedRootSig->GetBufferPointer(),
                  serializedRootSig->GetBufferSize(),
                  IID_PPV_ARGS(mComputeRootSignature.GetAddressOf())));
}

void IslandTycoonApp::BuildCommandSignatures()
{
    // Since the particle system is updated on the GPU, we do not know how many particles are 
    // alive on the CPU. Thus we do not know how many particles to draw. Reading from GPU memory to
    // CPU memory is slow. The DrawIndirect API allows us to specify the draw arguments via a GPU 
    // buffer, so we can keep everything on the GPU.

    // Describe the data of each indirect argument. The order here must match the actual data.
    // This can be more complicated to set root constants and change vertex buffer views, for example.
    D3D12_INDIRECT_ARGUMENT_DESC indirectDispatchArgs[1];
    indirectDispatchArgs[0].Type = D3D12_INDIRECT_ARGUMENT_TYPE_DISPATCH;

    D3D12_COMMAND_SIGNATURE_DESC indirectDispatchDesc;
    indirectDispatchDesc.ByteStride = sizeof(D3D12_DISPATCH_ARGUMENTS);
    indirectDispatchDesc.NumArgumentDescs = 1;
    indirectDispatchDesc.pArgumentDescs = indirectDispatchArgs;
    indirectDispatchDesc.NodeMask = 0; // used for multiple GPUs

    ThrowIfFailed(md3dDevice->CreateCommandSignature(
        &indirectDispatchDesc,
        nullptr, // root args not changing
        IID_PPV_ARGS(mIndirectDispatch.GetAddressOf())));

    D3D12_INDIRECT_ARGUMENT_DESC indirectDrawIndexedArgs[1];
    indirectDrawIndexedArgs[0].Type = D3D12_INDIRECT_ARGUMENT_TYPE_DRAW_INDEXED;

    D3D12_COMMAND_SIGNATURE_DESC indirectDrawIndexedDesc;
    indirectDrawIndexedDesc.ByteStride = sizeof(D3D12_DRAW_INDEXED_ARGUMENTS);
    indirectDrawIndexedDesc.NumArgumentDescs = 1;
    indirectDrawIndexedDesc.pArgumentDescs = indirectDrawIndexedArgs;
    indirectDrawIndexedDesc.NodeMask = 0; // used for multiple GPUs

    ThrowIfFailed(md3dDevice->CreateCommandSignature(
        &indirectDrawIndexedDesc,
        nullptr, // root args not changing
        IID_PPV_ARGS(mIndirectDrawIndexed.GetAddressOf())));
}

void IslandTycoonApp::BuildCbvSrvUavDescriptorHeap()
{
    CbvSrvUavHeap& cbvSrvUavHeap = CbvSrvUavHeap::Get();
    cbvSrvUavHeap.Init(md3dDevice.Get(), CBV_SRV_UAV_HEAP_CAPACITY);

	//
	// Fill out the heap with actual descriptors.
	//

    InitImgui(cbvSrvUavHeap);

    mShadowMapBindlessIndex = mShadowMap->BuildDescriptors(mDsvHeap.CpuHandle(DSV_SHADOWMAP));

    TextureLib& texLib = TextureLib::GetLib();
    for(auto& it : texLib.GetCollection())
    {
        Texture* tex = it.second.get();
        tex->BindlessIndex = cbvSrvUavHeap.NextFreeIndex();

        CD3DX12_CPU_DESCRIPTOR_HANDLE hDescriptor = cbvSrvUavHeap.CpuHandle(tex->BindlessIndex);
        ID3D12Resource* texResource = tex->Resource.Get();
        if(tex->IsCubeMap)
        {
            CreateSrvCube(md3dDevice.Get(), texResource, texResource->GetDesc().Format, texResource->GetDesc().MipLevels, hDescriptor);
        }
        else
        {
            CreateSrv2d(md3dDevice.Get(), texResource, texResource->GetDesc().Format, texResource->GetDesc().MipLevels, hDescriptor);
        }
    }

    mRandomTexBindlessIndex = texLib["randomTex1024"]->BindlessIndex;
    mSkyBindlessIndex = texLib["skyCubeMap"]->BindlessIndex;

    mExplosionParticleSystem->BuildDescriptors();
    mRainParticleSystem->BuildDescriptors();

    mTerrain->BuildDescriptors();
}

void IslandTycoonApp::BuildShaders()
{
    ShaderLib::GetLib().Init(md3dDevice.Get());
}

void IslandTycoonApp::BuildPSOs()
{
    PsoLib& psoLib = PsoLib::GetLib();
    psoLib.Init(
        md3dDevice.Get(),
        mBackBufferFormat,
        mDepthStencilFormat,
        SsaoAmbientMapFormat,
        SceneNormalMapFormat,
        mGfxRootSignature.Get(),
        mComputeRootSignature.Get());

    // B4：注册卡通半透明水面 PSO（不改 Common/）
    const std::vector<D3D12_INPUT_ELEMENT_DESC> modelInputLayout =
    {
        { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0,  D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
        { "NORMAL",   0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,     0, 24, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
        { "TANGENT",  0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 32, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
    };

    std::vector<LPCWSTR> vsArgs = { L"-E", L"VS", L"-T", L"vs_6_6" };
    std::vector<LPCWSTR> psArgs = { L"-E", L"PS", L"-T", L"ps_6_6" };
    auto waterVS = d3dUtil::CompileShader(L"Demos\\IslandTycoon\\Shaders\\IslandWater.hlsl", vsArgs);
    auto waterPS = d3dUtil::CompileShader(L"Demos\\IslandTycoon\\Shaders\\IslandWater.hlsl", psArgs);

    auto waterDesc = d3dUtil::InitDefaultPso(
        mBackBufferFormat, mDepthStencilFormat, modelInputLayout,
        mGfxRootSignature.Get(), waterVS.Get(), waterPS.Get());

    D3D12_RENDER_TARGET_BLEND_DESC blendDesc = {};
    blendDesc.BlendEnable = true;
    blendDesc.SrcBlend = D3D12_BLEND_SRC_ALPHA;
    blendDesc.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
    blendDesc.BlendOp = D3D12_BLEND_OP_ADD;
    blendDesc.SrcBlendAlpha = D3D12_BLEND_ONE;
    blendDesc.DestBlendAlpha = D3D12_BLEND_ZERO;
    blendDesc.BlendOpAlpha = D3D12_BLEND_OP_ADD;
    blendDesc.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    waterDesc.BlendState.RenderTarget[0] = blendDesc;
    waterDesc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;

    ComPtr<ID3D12PipelineState> waterPso;
    ThrowIfFailed(md3dDevice->CreateGraphicsPipelineState(&waterDesc, IID_PPV_ARGS(&waterPso)));
    psoLib.AddPso("islandWater", waterPso);

    // =========================================================================
    // A：赛璐璐渲染管线 PSO（toon / toon_instanced / outline / outline_instanced
    //    / terrain_toon / ghost / sky_toon）。全部用 ShaderLib::AddShader +
    //    PsoLib::AddPso 注册，未改 Common/ 与共享 Shaders/。
    // =========================================================================
    ShaderLib& shaderLib = ShaderLib::GetLib();

    std::vector<LPCWSTR> toonPsArgs = { L"-E", L"ToonPS", L"-T", L"ps_6_6" };
    std::vector<LPCWSTR> toonPsInstancedArgs = { L"-E", L"ToonPS", L"-T", L"ps_6_6", L"-D DRAW_INSTANCED=1" };
    std::vector<LPCWSTR> outlineVsArgs = { L"-E", L"OutlineVS", L"-T", L"vs_6_6" };
    std::vector<LPCWSTR> outlineVsInstancedArgs = { L"-E", L"OutlineVS", L"-T", L"vs_6_6", L"-D DRAW_INSTANCED=1" };
    std::vector<LPCWSTR> outlinePsArgs = { L"-E", L"OutlinePS", L"-T", L"ps_6_6" };
    std::vector<LPCWSTR> ghostPsArgs = { L"-E", L"GhostPS", L"-T", L"ps_6_6" };
    std::vector<LPCWSTR> terrainToonPsArgs = { L"-E", L"ToonPS", L"-T", L"ps_6_6" };
    std::vector<LPCWSTR> skyGradientVsArgs = { L"-E", L"VS", L"-T", L"vs_6_6" };
    std::vector<LPCWSTR> skyGradientPsArgs = { L"-E", L"PS", L"-T", L"ps_6_6" };

    const wchar_t* toonPath = L"Demos\\IslandTycoon\\Shaders\\Toon.hlsl";
    shaderLib.AddShader("islandToonPS", d3dUtil::CompileShader(toonPath, toonPsArgs));
    shaderLib.AddShader("islandToonPSInstanced", d3dUtil::CompileShader(toonPath, toonPsInstancedArgs));
    shaderLib.AddShader("islandOutlineVS", d3dUtil::CompileShader(toonPath, outlineVsArgs));
    shaderLib.AddShader("islandOutlineVSInstanced", d3dUtil::CompileShader(toonPath, outlineVsInstancedArgs));
    shaderLib.AddShader("islandOutlinePS", d3dUtil::CompileShader(toonPath, outlinePsArgs));
    shaderLib.AddShader("islandGhostPS", d3dUtil::CompileShader(toonPath, ghostPsArgs));
    shaderLib.AddShader("islandTerrainToonPS", d3dUtil::CompileShader(
        L"Demos\\IslandTycoon\\Shaders\\TerrainToon.hlsl", terrainToonPsArgs));
    shaderLib.AddShader("islandSkyGradientVS", d3dUtil::CompileShader(
        L"Demos\\IslandTycoon\\Shaders\\SkyGradient.hlsl", skyGradientVsArgs));
    shaderLib.AddShader("islandSkyGradientPS", d3dUtil::CompileShader(
        L"Demos\\IslandTycoon\\Shaders\\SkyGradient.hlsl", skyGradientPsArgs));

    const std::vector<D3D12_INPUT_ELEMENT_DESC> terrainInputLayout =
    {
        { "POSITION", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
    };

    auto addPso = [&](const char* name, D3D12_GRAPHICS_PIPELINE_STATE_DESC& desc)
    {
        ComPtr<ID3D12PipelineState> pso;
        ThrowIfFailed(md3dDevice->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&pso)));
        psoLib.AddPso(name, pso);
    };

    // toon：建筑/道具主着色（复用 standardVS，只换像素着色阶段）
    auto toonDesc = d3dUtil::InitDefaultPso(mBackBufferFormat, mDepthStencilFormat, modelInputLayout,
        mGfxRootSignature.Get(), shaderLib["standardVS"], shaderLib["islandToonPS"]);
    addPso("toon", toonDesc);

    // toon_instanced：椰树/岩石实例化
    auto toonInstDesc = d3dUtil::InitDefaultPso(mBackBufferFormat, mDepthStencilFormat, modelInputLayout,
        mGfxRootSignature.Get(), shaderLib["instancedStandardVS"], shaderLib["islandToonPSInstanced"]);
    addPso("toon_instanced", toonInstDesc);

    // outline：反向外壳描边（正面剔除 + 沿法线外扩）
    auto outlineDesc = d3dUtil::InitDefaultPso(mBackBufferFormat, mDepthStencilFormat, modelInputLayout,
        mGfxRootSignature.Get(), shaderLib["islandOutlineVS"], shaderLib["islandOutlinePS"]);
    outlineDesc.RasterizerState.CullMode = D3D12_CULL_MODE_FRONT;
    addPso("outline", outlineDesc);

    auto outlineInstDesc = d3dUtil::InitDefaultPso(mBackBufferFormat, mDepthStencilFormat, modelInputLayout,
        mGfxRootSignature.Get(), shaderLib["islandOutlineVSInstanced"], shaderLib["islandOutlinePS"]);
    outlineInstDesc.RasterizerState.CullMode = D3D12_CULL_MODE_FRONT;
    addPso("outline_instanced", outlineInstDesc);

    // terrain_toon：地形硬边色带（复用 terrainVS/HS/DS + ToonPS）
    auto terrainToonDesc = d3dUtil::InitDefaultPso(mBackBufferFormat, mDepthStencilFormat, terrainInputLayout,
        mGfxRootSignature.Get(), shaderLib["terrainVS"], shaderLib["islandTerrainToonPS"]);
    terrainToonDesc.HS = d3dUtil::ByteCodeFromBlob(shaderLib["terrainHS"]);
    terrainToonDesc.DS = d3dUtil::ByteCodeFromBlob(shaderLib["terrainDS"]);
    terrainToonDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_PATCH;
    addPso("terrain_toon", terrainToonDesc);

    // ghost：建造幽灵预览（半透明、不写深度、双面）
    auto ghostDesc = d3dUtil::InitDefaultPso(mBackBufferFormat, mDepthStencilFormat, modelInputLayout,
        mGfxRootSignature.Get(), shaderLib["standardVS"], shaderLib["islandGhostPS"]);
    ghostDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    ghostDesc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
    ghostDesc.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
    D3D12_RENDER_TARGET_BLEND_DESC ghostBlend = {};
    ghostBlend.BlendEnable = true;
    ghostBlend.SrcBlend = D3D12_BLEND_SRC_ALPHA;
    ghostBlend.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
    ghostBlend.BlendOp = D3D12_BLEND_OP_ADD;
    ghostBlend.SrcBlendAlpha = D3D12_BLEND_ONE;
    ghostBlend.DestBlendAlpha = D3D12_BLEND_ZERO;
    ghostBlend.BlendOpAlpha = D3D12_BLEND_OP_ADD;
    ghostBlend.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    ghostDesc.BlendState.RenderTarget[0] = ghostBlend;
    addPso("ghost", ghostDesc);

    // sky_toon：渐变天空（不裁剪、深度 LESS_EQUAL 与默认 sky 一致）
    auto skyToonDesc = d3dUtil::InitDefaultPso(mBackBufferFormat, mDepthStencilFormat, modelInputLayout,
        mGfxRootSignature.Get(), shaderLib["islandSkyGradientVS"], shaderLib["islandSkyGradientPS"]);
    skyToonDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    skyToonDesc.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
    addPso("sky_toon", skyToonDesc);
}

void IslandTycoonApp::BuildFrameResources()
{
    for(int i = 0; i < gNumFrameResources; ++i)
    {
        mFrameResources.push_back(std::make_unique<FrameResource>(md3dDevice.Get(),
            2, (UINT)mAllRitems.size(), MaterialLib::GetLib().GetMaterialCount()));
    }
}

void IslandTycoonApp::BuildMaterials()
{
    TextureLib& texLib = TextureLib::GetLib();
    MaterialLib& matLib = MaterialLib::GetLib();
    matLib.Init(md3dDevice.Get());

    // B4：为建筑、装饰与水面注册低对比度、适合赛璐璐的纯色材质
    Texture* white = texLib["defaultDiffuseMap"];
    Texture* flatN = texLib["defaultNormalMap"];
    Texture* flatG = texLib["defaultGlossHeightAoMap"];

    auto add = [&](const char* name, Texture* albedo, const XMFLOAT4& diffuse, float roughness)
    {
        matLib.AddMaterial(name, albedo, flatN, flatG, diffuse, XMFLOAT3(0.02f, 0.02f, 0.02f), roughness);
    };

    add("islandHut",         white, XMFLOAT4(0.96f, 0.86f, 0.68f, 1.0f), 0.9f);
    add("islandWood",        white, XMFLOAT4(0.62f, 0.42f, 0.26f, 1.0f), 0.9f);
    add("islandStone",       white, XMFLOAT4(0.62f, 0.65f, 0.70f, 1.0f), 0.9f);
    add("islandFarm",        white, XMFLOAT4(0.48f, 0.74f, 0.32f, 1.0f), 0.95f);
    add("islandLighthouse",  white, XMFLOAT4(0.97f, 0.95f, 0.91f, 1.0f), 0.8f);
    add("islandPalm",        white, XMFLOAT4(0.30f, 0.64f, 0.30f, 1.0f), 0.9f);
    add("islandWater",  texLib["waterDiffuseMap"], XMFLOAT4(0.78f, 0.92f, 1.0f, 0.72f), 0.3f);
}

void IslandTycoonApp::BuildDecorationInstances()
{
    MaterialLib& matLib = MaterialLib::GetLib();
    auto placement = IslandDecorations::Generate(*mTerrain,
        static_cast<uint32_t>(matLib["islandPalm"]->MatIndex),
        static_cast<uint32_t>(matLib["islandStone"]->MatIndex));

    DirectX::ResourceUploadBatch batch(md3dDevice.Get());
    batch.Begin(D3D12_COMMAND_LIST_TYPE_DIRECT);

    auto upload = [&](const std::vector<InstanceData>& data, int kind)
    {
        mDecorationInstanceCounts[kind] = static_cast<UINT>(data.size());
        if (data.empty()) return;
        ThrowIfFailed(DirectX::CreateStaticBuffer(md3dDevice.Get(), batch,
            data.data(), data.size(), sizeof(InstanceData),
            D3D12_RESOURCE_STATE_GENERIC_READ,
            &mDecorationInstanceBuffers[kind]));
    };

    upload(placement.palms, (int)DecorationKind::Palm);
    upload(placement.rocks, (int)DecorationKind::Rock);

    auto finish = batch.End(mCommandQueue.Get());
    finish.wait();
}

void IslandTycoonApp::AddRenderItem(RenderLayer layer, const XMFLOAT4X4& world, const XMFLOAT4X4& texTransform, Material* mat, MeshGeometry* geo, SubmeshGeometry& drawArgs)
{
    auto ritem = std::make_unique<RenderItem>();
    ritem->World = world;
    ritem->TexTransform = texTransform;
    ritem->Mat = mat;
    ritem->Geo = geo;
    ritem->PrimitiveType = D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
    ritem->IndexCount = drawArgs.IndexCount;
    ritem->StartIndexLocation = drawArgs.StartIndexLocation;
    ritem->BaseVertexLocation = drawArgs.BaseVertexLocation;

    mRitemLayer[(int)layer].push_back(ritem.get());
    mAllRitems.push_back(std::move(ritem));
}

void IslandTycoonApp::BuildRenderItems()
{
    MaterialLib& matLib = MaterialLib::GetLib();

    // B4: 天空球 + 卡通海面（海平面 y=0）
    XMFLOAT4X4 worldTransform;
    XMStoreFloat4x4(&worldTransform, XMMatrixScaling(5000.0f, 5000.0f, 5000.0f));
    AddRenderItem(RenderLayer::Sky, worldTransform, MathHelper::Identity4x4(),
        matLib["sky"], mGeometries["shapeGeo"].get(), mGeometries["shapeGeo"]->DrawArgs["sphere"]);

    auto& assetGeo = mGeometries["islandAssetGeo"];
    XMStoreFloat4x4(&worldTransform, XMMatrixIdentity());
    AddRenderItem(RenderLayer::Water, worldTransform,
        MathHelper::Identity4x4(), matLib["islandWater"],
        assetGeo.get(), assetGeo->DrawArgs["waterSurface"]);

    // B6: 样例建筑展示（贴地摆放），C 接入正式建造系统后可关闭或删除此调用。
    BuildSampleBuildings();
}

// B6: 临时样例摆放，仅用于 B 部分验收与画风预览。
// C 完成 IslandGameState 建造系统后，把 ISLAND_SHOW_SAMPLE_BUILDINGS 设为 0 即可。
#define ISLAND_SHOW_SAMPLE_BUILDINGS 1

void IslandTycoonApp::BuildSampleBuildings()
{
#if ISLAND_SHOW_SAMPLE_BUILDINGS
    MaterialLib& matLib = MaterialLib::GetLib();
    auto& geo = mGeometries["islandAssetGeo"];
    const XMFLOAT4X4 identity = MathHelper::Identity4x4();

    struct SampleBuilding
    {
        const char* meshKey;
        float x;
        float z;
        float yawDeg;
        float yOffset;
    };

    // 中心高原（半径约 18，海拔 42）为建造广场；码头放在北侧浅滩。
    const SampleBuilding samples[] =
    {
        { "lighthouse",   0.0f,   0.0f,   0.0f,  0.0f },
        { "hut",         -9.0f,  -7.0f,  25.0f,  0.0f },
        { "hut",         10.0f,   8.0f, -35.0f,  0.0f },
        { "lumberCamp",  -10.0f,  9.0f,  60.0f,  0.0f },
        { "quarry",       9.0f, -10.0f, -20.0f,  0.0f },
        { "farm",        -2.0f,  14.0f,   0.0f,  0.0f },
        { "farm",        15.0f,   1.0f,  90.0f,  0.0f },
        { "dock",         0.0f, -100.0f,  0.0f, -0.4f },
    };

    for (const auto& s : samples)
    {
        const float y = mTerrain->GetHeight(s.x, s.z) + s.yOffset;
        XMFLOAT4X4 world;
        XMStoreFloat4x4(&world,
            XMMatrixRotationY(XMConvertToRadians(s.yawDeg)) *
            XMMatrixTranslation(s.x, y, s.z));

        const std::string matName = IslandAssets::MaterialForSubmesh(s.meshKey);
        AddRenderItem(RenderLayer::Opaque, world, identity,
            matLib[matName], geo.get(), geo->DrawArgs.at(s.meshKey));
    }
#endif
}

void IslandTycoonApp::DrawInstancedSubmesh(
    const std::string& submeshKey, ID3D12Resource* instanceBuffer, UINT instanceCount)
{
    if (instanceBuffer == nullptr || instanceCount == 0)
        return;

    auto& geo = mGeometries["islandAssetGeo"];
    const auto& args = geo->DrawArgs.at(submeshKey);

    mCommandList->IASetVertexBuffers(0, 1, &geo->VertexBufferView());
    mCommandList->IASetIndexBuffer(&geo->IndexBufferView());
    mCommandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    mCommandList->SetGraphicsRootShaderResourceView(
        GFX_ROOT_ARG_INSTANCEDATA_SRV, instanceBuffer->GetGPUVirtualAddress());
    mCommandList->DrawIndexedInstanced(
        args.IndexCount, instanceCount, args.StartIndexLocation, args.BaseVertexLocation, 0);
}

void IslandTycoonApp::DrawRenderItems(ID3D12GraphicsCommandList* cmdList, const std::vector<RenderItem*>& ritems)
{
    for(size_t i = 0; i < ritems.size(); ++i)
    {
        auto ri = ritems[i];

        cmdList->IASetVertexBuffers(0, 1, &ri->Geo->VertexBufferView());
        cmdList->IASetIndexBuffer(&ri->Geo->IndexBufferView());
        cmdList->IASetPrimitiveTopology(ri->PrimitiveType);

		cmdList->SetGraphicsRootConstantBufferView(GFX_ROOT_ARG_OBJECT_CBV, ri->MemHandleToObjectCB.GpuAddress());

        cmdList->DrawIndexedInstanced(ri->IndexCount, 1, ri->StartIndexLocation, ri->BaseVertexLocation, 0);
    }
}

void IslandTycoonApp::DrawSceneToShadowMap()
{
    PsoLib& psoLib = PsoLib::GetLib();

    mCommandList->RSSetViewports(1, &mShadowMap->Viewport());
    mCommandList->RSSetScissorRects(1, &mShadowMap->ScissorRect());

    // Change to DEPTH_WRITE.
    mCommandList->ResourceBarrier(1, &CD3DX12_RESOURCE_BARRIER::Transition(mShadowMap->Resource(),
        D3D12_RESOURCE_STATE_GENERIC_READ, D3D12_RESOURCE_STATE_DEPTH_WRITE));

    UINT passCBByteSize = d3dUtil::CalcConstantBufferByteSize(sizeof(PerPassCB));

    // Clear the back buffer and depth buffer.
    mCommandList->ClearDepthStencilView(mShadowMap->Dsv(), 
        D3D12_CLEAR_FLAG_DEPTH | D3D12_CLEAR_FLAG_STENCIL, 1.0f, 0, 0, nullptr);

    // Set null render target because we are only going to draw to
    // depth buffer.  Setting a null render target will disable color writes.
    // Note the active PSO also must specify a render target count of 0.
    mCommandList->OMSetRenderTargets(0, nullptr, false, &mShadowMap->Dsv());

    // Bind the pass constant buffer for the shadow map pass.
    auto passCB = mCurrFrameResource->PassCB->Resource();
    D3D12_GPU_VIRTUAL_ADDRESS passCBAddress = passCB->GetGPUVirtualAddress() + 1*passCBByteSize;
    mCommandList->SetGraphicsRootConstantBufferView(GFX_ROOT_ARG_PASS_CBV, passCBAddress);

    mCommandList->SetPipelineState(psoLib["shadow_opaque"]);

    DrawRenderItems(mCommandList.Get(), mRitemLayer[(int)RenderLayer::Opaque]);

    mTerrain->Draw(mCommandList.Get(), psoLib["terrain_shadow"]);

    // Change back to GENERIC_READ so we can read the texture in a shader.
    mCommandList->ResourceBarrier(1, &CD3DX12_RESOURCE_BARRIER::Transition(mShadowMap->Resource(),
        D3D12_RESOURCE_STATE_DEPTH_WRITE, D3D12_RESOURCE_STATE_GENERIC_READ));
}



