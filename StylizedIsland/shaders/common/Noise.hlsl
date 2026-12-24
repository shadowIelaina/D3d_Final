// ─────────────────────────────────────────────────────────────
// Noise.hlsl — 值噪声 / fBm / 抖动（风场、云、地表斑点共用）
// 全部为纯函数，无外部依赖；禁止产生"纸纹/颗粒"式高频噪声。
// ─────────────────────────────────────────────────────────────
#ifndef SI_NOISE_HLSL
#define SI_NOISE_HLSL

float Hash21(float2 p) {
    p = frac(p * float2(123.34f, 456.21f));
    p += dot(p, p + 45.32f);
    return frac(p.x * p.y);
}

// 平滑值噪声（quintic 插值，避免网格感）
float ValueNoise2(float2 p) {
    float2 i = floor(p);
    float2 f = frac(p);
    float2 u = f * f * f * (f * (f * 6.0f - 15.0f) + 10.0f);
    float a = Hash21(i);
    float b = Hash21(i + float2(1.0f, 0.0f));
    float c = Hash21(i + float2(0.0f, 1.0f));
    float d = Hash21(i + float2(1.0f, 1.0f));
    return lerp(lerp(a, b, u.x), lerp(c, d, u.x), u.y);
}

// 多倍频 fBm：octaves ≤ 6，返回约 [0,1]
float Fbm2(float2 p, int octaves) {
    float sum = 0.0f;
    float amp = 0.5f;
    float norm = 0.0f;
    float2 q = p;
    for (int i = 0; i < octaves; ++i) {
        sum += ValueNoise2(q) * amp;
        norm += amp;
        q = q * 2.03f + float2(17.3f, 9.7f);
        amp *= 0.5f;
    }
    return sum / max(norm, 1e-5f);
}

// 用于输出量化前的去 banding 抖动（±0.5/255），不是风格化颗粒
float DitherNoise(float2 fragCoord) {
    return (Hash21(fragCoord + 0.5f) - 0.5f) * (1.0f / 255.0f);
}

#endif  // SI_NOISE_HLSL
