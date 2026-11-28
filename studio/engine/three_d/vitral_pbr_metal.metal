// Vitral 3D PBR Metallic-Roughness + ACES + 4 Real Clipping Planes (Metal 3 Shader)
// Parity shader corresponding 1:1 to vitral_pbr.hlsl on Windows D3D11 (Phase 6).

#include <metal_stdlib>
using namespace metal;

struct VertexIn {
    float3 pos [[attribute(0)]];
    float3 nrm [[attribute(1)]];
    float2 uv  [[attribute(2)]];
    float4 col [[attribute(3)]];
};

struct Uniforms3D {
    float4x4 world;
    float4x4 viewProj;
    float4 baseColor;
    float4 emissiveMetal;
    float4 eyeRough;
    float4 clipPlanes[4];
    int clipCount;
};

struct VertexOut {
    float4 posH [[position]];
    float3 posW;
    float3 nrmW;
    float4 col;
    // En Metal el atributo va entre el nombre y la dimensión del arreglo.
    float clipDist [[clip_distance]] [4];
};

// Entrada del fragmento: lo mismo sin las distancias de recorte, que solo existen a la salida del
// vértice. Los campos se emparejan por nombre con VertexOut.
struct FragmentIn {
    float4 posH [[position]];
    float3 posW;
    float3 nrmW;
    float4 col;
};

vertex VertexOut vitral_pbr_vs(VertexIn in [[stage_in]], constant Uniforms3D& u [[buffer(0)]]) {
    VertexOut out;
    float4 pw = u.world * float4(in.pos, 1.0);
    out.posW = pw.xyz;
    out.posH = u.viewProj * pw;
    out.nrmW = normalize((u.world * float4(in.nrm, 0.0)).xyz);
    out.col = in.col * u.baseColor;
    for (int i = 0; i < 4; ++i) {
        out.clipDist[i] = (i < u.clipCount) ? dot(pw, u.clipPlanes[i]) : 1.0;
    }
    return out;
}

static inline float3 aces_tonemap(float3 x) {
    return saturate((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14));
}

fragment float4 vitral_pbr_fs(FragmentIn in [[stage_in]], constant Uniforms3D& u [[buffer(0)]]) {
    float3 N = normalize(in.nrmW);
    float3 V = normalize(u.eyeRough.xyz - in.posW);
    if (dot(N, V) < 0.0) N = -N;

    float3 albedo = in.col.rgb;
    float metallic = saturate(u.emissiveMetal.w);
    float rough = clamp(u.eyeRough.w, 0.08, 0.98);

    float hemi = 0.5 * N.y + 0.5;
    float3 ambient = mix(float3(0.24, 0.26, 0.30), float3(0.48, 0.50, 0.54), hemi) * albedo;
    float3 L1 = normalize(float3(0.55, 0.85, 0.65));
    float3 L2 = normalize(float3(-0.65, 0.35, -0.45));
    float3 H1 = normalize(L1 + V);
    float3 H2 = normalize(L2 + V);

    float ndl1 = max(dot(N, L1), 0.0);
    float ndl2 = max(dot(N, L2), 0.0);
    float specExp = mix(96.0, 6.0, rough);
    float spec1 = pow(max(dot(N, H1), 0.0), specExp) * mix(0.18, 0.85, metallic + (1.0 - rough) * 0.4);
    float spec2 = pow(max(dot(N, H2), 0.0), specExp) * 0.12;

    float3 diffCol = albedo * (1.0 - metallic * 0.65);
    float3 specTint = mix(float3(1.0), albedo, metallic);
    float3 lit = ambient + diffCol * (ndl1 * 0.82 + ndl2 * 0.32) + specTint * (spec1 + spec2) + u.emissiveMetal.xyz;
    return float4(aces_tonemap(lit), in.col.a);
}
