// ─────────────────────────────────────────────────────────────
// HeroAnim.hlsl — 主角逐帧顶点动画查表（P1.5 H-04/H-06）
//   · 数据：assets/hero.sihero 的 pos / nrm / snrm 三段，由 C++ 连续拷成一块
//           StructuredBuffer<float3>（frameCount × 3 × N 个 float3），走根 SRV 绑定（t3，无描述符）
//   · 寻址：gHeroAnim[(frame * 3 + kind) * N + vid]，kind = 0 位置 / 1 着色法线 / 2 描边平滑法线
//   · 姿态：A、B 各自按 frac 在相邻两帧间线性插值，再按 mix 混合 A→B
//           （主通道 / 背面描边 / 阴影三个 VS 都调这一个函数 → 姿态天然一致）
//   · SI_HERO_VERT_COUNT 必须等于 assets/hero.sihero 的顶点数（--hero-check 会核对）
// ─────────────────────────────────────────────────────────────
#pragma once

#define SI_HERO_VERT_COUNT 5227
#define SI_HERO_FRAME_COUNT 118

StructuredBuffer<float3> gHeroAnim : register(t3);

struct HeroPose {
    float3 pos;    // 角色局部空间（米，脚底 y=0、高 1.6、面朝 +Z）
    float3 nrm;    // 着色法线
    float3 snrm;   // 描边专用平滑法线
};

// 数据是「块主序」：整块位置 → 整块着色法线 → 整块平滑法线，每块 frameCount × vertexCount 个 float3
//   offset = kind * (F * N) + frame * N + vid
//   ⚠ 不是「按帧交错」的 (frame * 3 + kind) * N —— 那样位置会以 3 倍速度前进，
//     且 frame ≥ F/3 之后会越出位置段读到法线段（奔跑段整只模型炸开）。
float3 HeroFetch(uint frame, uint kind, uint vid) {
    return gHeroAnim[kind * (uint)(SI_HERO_FRAME_COUNT * SI_HERO_VERT_COUNT) +
                     frame * (uint)SI_HERO_VERT_COUNT + vid];
}

// 相邻两帧按 frac 插值出单个姿态
HeroPose HeroSampleFrame(uint f0, uint f1, float frac, uint vid) {
    HeroPose p;
    p.pos = lerp(HeroFetch(f0, 0u, vid), HeroFetch(f1, 0u, vid), frac);
    p.nrm = normalize(lerp(HeroFetch(f0, 1u, vid), HeroFetch(f1, 1u, vid), frac));
    p.snrm = normalize(lerp(HeroFetch(f0, 2u, vid), HeroFetch(f1, 2u, vid), frac));
    return p;
}

// a0 = (A0, A1, fracA, B0)；a1 = (B1, fracB, blend, _)——与 si::HeroAnimPose 一致
HeroPose SampleHeroPose(uint vid, float4 a0, float4 a1) {
    const HeroPose pa = HeroSampleFrame((uint)a0.x, (uint)a0.y, a0.z, vid);
    const float blend = saturate(a1.z);
    if (blend <= 0.0001f) return pa;

    const HeroPose pb = HeroSampleFrame((uint)a0.w, (uint)a1.x, a1.y, vid);
    HeroPose o;
    o.pos = lerp(pa.pos, pb.pos, blend);
    o.nrm = normalize(lerp(pa.nrm, pb.nrm, blend));
    o.snrm = normalize(lerp(pa.snrm, pb.snrm, blend));
    return o;
}
