#include "vitral_3d_renderer.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

#ifdef _WIN32
#include <d3dcompiler.h>
#endif

namespace Vitral::ThreeD {

namespace {

constexpr float kPi = 3.14159265358979323846f;

float Dot(Vec3 a, Vec3 b) noexcept { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 Cross(Vec3 a, Vec3 b) noexcept {
    return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x };
}
float Length(Vec3 v) noexcept { return std::sqrt(Dot(v, v)); }
Vec3 Normalize(Vec3 v) noexcept {
    const float l = Length(v);
    return (l > 1e-6f) ? Vec3{ v.x / l, v.y / l, v.z / l } : Vec3{ 0.0f, 1.0f, 0.0f };
}

#ifdef _WIN32
struct alignas(16) CbPerObject3D {
    float world[16];
    float viewProj[16];
    float baseColor[4];
    float emissiveMetalRough[4]; // xyz=emissive, w=metallic
    float eyeAndRough[4];        // xyz=eyePos, w=roughness
    float clipPlanes[4][4];
    int clipCount;
    int pad[3];
};

static const char* kVitralPbrHlsl = R"(
cbuffer CbPerObject : register(b0) {
    float4x4 gWorld;
    float4x4 gViewProj;
    float4 gBaseColor;
    float4 gEmissiveMetal;
    float4 gEyeRough;
    float4 gClipPlanes[4];
    int gClipCount;
    int3 gPad;
};

struct VSIn {
    float3 pos : POSITION;
    float3 nrm : NORMAL;
    float2 uv  : TEXCOORD0;
    float4 col : COLOR0;
};

struct PSIn {
    float4 posH : SV_POSITION;
    float3 posW : TEXCOORD0;
    float3 nrmW : TEXCOORD1;
    float4 col  : COLOR0;
    float4 clipDist : SV_ClipDistance0;
};

PSIn VSMain(VSIn i) {
    PSIn o;
    float4 pw = mul(gWorld, float4(i.pos, 1.0));
    o.posW = pw.xyz;
    o.posH = mul(gViewProj, pw);
    o.nrmW = normalize(mul((float3x3)gWorld, i.nrm));
    o.col = i.col * gBaseColor;
    o.clipDist = float4(1, 1, 1, 1);
    if (gClipCount > 0) o.clipDist.x = dot(pw, gClipPlanes[0]);
    if (gClipCount > 1) o.clipDist.y = dot(pw, gClipPlanes[1]);
    if (gClipCount > 2) o.clipDist.z = dot(pw, gClipPlanes[2]);
    if (gClipCount > 3) o.clipDist.w = dot(pw, gClipPlanes[3]);
    return o;
}

float3 AcesToneMap(float3 x) {
    return saturate((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14));
}

float4 PSMain(PSIn i) : SV_TARGET {
    float3 N = normalize(i.nrmW);
    float3 V = normalize(gEyeRough.xyz - i.posW);
    if (dot(N, V) < 0.0) N = -N;

    float3 albedo = i.col.rgb;
    float metallic = saturate(gEmissiveMetal.w);
    float rough = clamp(gEyeRough.w, 0.08, 0.98);

    // Clean studio hemispherical + key/fill 2-directional PBR lighting
    float hemi = 0.5 * N.y + 0.5;
    float3 ambient = lerp(float3(0.24, 0.26, 0.30), float3(0.48, 0.50, 0.54), hemi) * albedo;

    float3 L1 = normalize(float3(0.55, 0.85, 0.65));
    float3 L2 = normalize(float3(-0.65, 0.35, -0.45));
    float3 H1 = normalize(L1 + V);
    float3 H2 = normalize(L2 + V);

    float ndl1 = max(dot(N, L1), 0.0);
    float ndl2 = max(dot(N, L2), 0.0);
    float specExp = lerp(96.0, 6.0, rough);
    float spec1 = pow(max(dot(N, H1), 0.0), specExp) * lerp(0.18, 0.85, metallic + (1.0 - rough) * 0.4);
    float spec2 = pow(max(dot(N, H2), 0.0), specExp) * 0.12;

    float3 diffCol = albedo * (1.0 - metallic * 0.65);
    float3 specTint = lerp(float3(1, 1, 1), albedo, metallic);

    float3 lit = ambient
               + diffCol * (ndl1 * 0.82 + ndl2 * 0.32)
               + specTint * (spec1 + spec2)
               + gEmissiveMetal.xyz;

    float3 mapped = AcesToneMap(lit);
    return float4(mapped, i.col.a);
}
)";
#endif

} // namespace

// ============================================================================
// Mat4 & Aabb3D & OrbitCamera3D
// ============================================================================

Mat4 Mat4::Translate(Vec3 t) noexcept {
    Mat4 r{};
    r.m[12] = t.x; r.m[13] = t.y; r.m[14] = t.z;
    return r;
}

Mat4 Mat4::Scale(Vec3 s) noexcept {
    Mat4 r{};
    r.m[0] = s.x; r.m[5] = s.y; r.m[10] = s.z;
    return r;
}

Mat4 Mat4::RotateX(float rad) noexcept {
    Mat4 r{};
    const float c = std::cos(rad), s = std::sin(rad);
    r.m[5] = c; r.m[6] = s; r.m[9] = -s; r.m[10] = c;
    return r;
}

Mat4 Mat4::RotateY(float rad) noexcept {
    Mat4 r{};
    const float c = std::cos(rad), s = std::sin(rad);
    r.m[0] = c; r.m[2] = -s; r.m[8] = s; r.m[10] = c;
    return r;
}

Mat4 Mat4::RotateZ(float rad) noexcept {
    Mat4 r{};
    const float c = std::cos(rad), s = std::sin(rad);
    r.m[0] = c; r.m[1] = s; r.m[4] = -s; r.m[5] = c;
    return r;
}

Mat4 Mat4::Multiply(const Mat4& a, const Mat4& b) noexcept {
    Mat4 r{};
    for (int col = 0; col < 4; ++col) {
        for (int row = 0; row < 4; ++row) {
            float sum = 0.0f;
            for (int k = 0; k < 4; ++k) sum += a.m[k * 4 + row] * b.m[col * 4 + k];
            r.m[col * 4 + row] = sum;
        }
    }
    return r;
}

Vec4 Mat4::TransformVec4(const Vec4& v) const noexcept {
    return {
        m[0] * v.x + m[4] * v.y + m[8] * v.z + m[12] * v.w,
        m[1] * v.x + m[5] * v.y + m[9] * v.z + m[13] * v.w,
        m[2] * v.x + m[6] * v.y + m[10] * v.z + m[14] * v.w,
        m[3] * v.x + m[7] * v.y + m[11] * v.z + m[15] * v.w
    };
}

Vec3 Mat4::TransformPoint(const Vec3& p) const noexcept {
    const Vec4 r = TransformVec4({ p.x, p.y, p.z, 1.0f });
    return (std::abs(r.w) > 1e-6f) ? Vec3{ r.x / r.w, r.y / r.w, r.z / r.w } : Vec3{ r.x, r.y, r.z };
}

Mat4 Mat4::LookAt(Vec3 eye, Vec3 target, Vec3 up) noexcept {
    const Vec3 f = Normalize(target - eye);
    const Vec3 s = Normalize(Cross(f, up));
    const Vec3 u = Cross(s, f);
    Mat4 r{};
    r.m[0] = s.x;  r.m[4] = s.y;  r.m[8]  = s.z;  r.m[12] = -Dot(s, eye);
    r.m[1] = u.x;  r.m[5] = u.y;  r.m[9]  = u.z;  r.m[13] = -Dot(u, eye);
    r.m[2] = -f.x; r.m[6] = -f.y; r.m[10] = -f.z; r.m[14] = Dot(f, eye);
    r.m[3] = 0.0f; r.m[7] = 0.0f; r.m[11] = 0.0f; r.m[15] = 1.0f;
    return r;
}

Mat4 Mat4::Perspective(float fovYRad, float aspect, float nearZ, float farZ) noexcept {
    const float f = 1.0f / std::tan(fovYRad * 0.5f);
    Mat4 r{};
    std::memset(r.m, 0, sizeof(r.m));
    r.m[0] = f / (std::max)(0.05f, aspect);
    r.m[5] = f;
    r.m[10] = farZ / (nearZ - farZ);
    r.m[11] = -1.0f;
    r.m[14] = (farZ * nearZ) / (nearZ - farZ);
    return r;
}

void Aabb3D::Expand(Vec3 p) noexcept {
    minPt.x = (std::min)(minPt.x, p.x);
    minPt.y = (std::min)(minPt.y, p.y);
    minPt.z = (std::min)(minPt.z, p.z);
    maxPt.x = (std::max)(maxPt.x, p.x);
    maxPt.y = (std::max)(maxPt.y, p.y);
    maxPt.z = (std::max)(maxPt.z, p.z);
}

void MeshNode3D::ComputeWorldBounds() {
    worldBounds = {};
    for (const auto& v : vertices) {
        worldBounds.Expand(worldTransform.TransformPoint(v.pos));
    }
}

void OrbitCamera3D::ApplyPreset(CameraPreset3D preset) noexcept {
    switch (preset) {
    case CameraPreset3D::Perspectiva:
        azimuthRad = 0.56f; elevationRad = 0.34f; distance = 6.2f; clipEnabled = false; activeClipPlaneCount = 0; break;
    case CameraPreset3D::Frontal:
        azimuthRad = 0.0f; elevationRad = 0.02f; distance = 6.0f; clipEnabled = false; activeClipPlaneCount = 0; break;
    case CameraPreset3D::Lateral:
        azimuthRad = kPi * 0.5f; elevationRad = 0.04f; distance = 6.0f; clipEnabled = false; activeClipPlaneCount = 0; break;
    case CameraPreset3D::Superior:
        azimuthRad = 0.01f; elevationRad = 1.44f; distance = 6.4f; clipEnabled = false; activeClipPlaneCount = 0; break;
    case CameraPreset3D::Corte:
        azimuthRad = 0.34f; elevationRad = 0.22f; distance = 5.5f; clipEnabled = true; activeClipPlaneCount = 1;
        clipPlanes[0] = { 0.0f, 0.0f, -1.0f, 0.02f }; break;
    }
}

void OrbitCamera3D::OrbitBy(float dAzimuth, float dElevation) noexcept {
    azimuthRad += dAzimuth;
    elevationRad = std::clamp(elevationRad + dElevation, -0.42f, 1.48f); // R1 rule
}

void OrbitCamera3D::ZoomBy(float factor) noexcept {
    distance = std::clamp(distance * factor, 2.2f, 13.5f);
}

Vec3 OrbitCamera3D::EyePosition() const noexcept {
    const float ce = std::cos(elevationRad);
    return {
        target.x + distance * ce * std::sin(azimuthRad),
        target.y + distance * std::sin(elevationRad),
        target.z + distance * ce * std::cos(azimuthRad)
    };
}

Mat4 OrbitCamera3D::ViewMatrix() const noexcept {
    return Mat4::LookAt(EyePosition(), target, { 0.0f, 1.0f, 0.0f });
}

Mat4 OrbitCamera3D::ProjectionMatrix(float aspect) const noexcept {
    return Mat4::Perspective(fovYRad, aspect, 0.1f, 80.0f);
}

void Scene3D::AddMesh(MeshNode3D node) {
    node.ComputeWorldBounds();
    meshes.push_back(std::move(node));
}

void Scene3D::Clear() {
    meshes.clear();
    labels.clear();
}

// ============================================================================
// Procedural Mesh Builders
// ============================================================================

namespace Primitives {

MeshNode3D BuildBox(std::string id, float sx, float sy, float sz, PbrMaterial3D mat, Mat4 xform) {
    MeshNode3D node{};
    node.nodeId = std::move(id);
    node.material = mat;
    node.worldTransform = xform;
    const float hx = sx * 0.5f, hy = sy * 0.5f, hz = sz * 0.5f;

    auto addFace = [&](Vec3 n, Vec3 p0, Vec3 p1, Vec3 p2, Vec3 p3) {
        const auto base = static_cast<std::uint32_t>(node.vertices.size());
        node.vertices.push_back({ p0, n, 0, 0, { 1, 1, 1, 1 } });
        node.vertices.push_back({ p1, n, 1, 0, { 1, 1, 1, 1 } });
        node.vertices.push_back({ p2, n, 1, 1, { 1, 1, 1, 1 } });
        node.vertices.push_back({ p3, n, 0, 1, { 1, 1, 1, 1 } });
        node.indices.insert(node.indices.end(), { base, base + 1, base + 2, base, base + 2, base + 3 });
    };
    addFace({ 0, 0, 1 }, { -hx, -hy, hz }, { hx, -hy, hz }, { hx, hy, hz }, { -hx, hy, hz });
    addFace({ 0, 0, -1 }, { hx, -hy, -hz }, { -hx, -hy, -hz }, { -hx, hy, -hz }, { hx, hy, -hz });
    addFace({ 1, 0, 0 }, { hx, -hy, hz }, { hx, -hy, -hz }, { hx, hy, -hz }, { hx, hy, hz });
    addFace({ -1, 0, 0 }, { -hx, -hy, -hz }, { -hx, -hy, hz }, { -hx, hy, hz }, { -hx, hy, -hz });
    addFace({ 0, 1, 0 }, { -hx, hy, hz }, { hx, hy, hz }, { hx, hy, -hz }, { -hx, hy, -hz });
    addFace({ 0, -1, 0 }, { -hx, -hy, -hz }, { hx, -hy, -hz }, { hx, -hy, hz }, { -hx, -hy, hz });
    return node;
}

MeshNode3D BuildCylinder(std::string id, float rTop, float rBot, float height, int segs, PbrMaterial3D mat, Mat4 xform) {
    MeshNode3D node{};
    node.nodeId = std::move(id);
    node.material = mat;
    node.worldTransform = xform;
    segs = (std::max)(6, segs);
    const float hy = height * 0.5f;

    for (int i = 0; i <= segs; ++i) {
        const float a = (2.0f * kPi * i) / segs;
        const float ca = std::cos(a), sa = std::sin(a);
        const Vec3 n = Normalize({ ca, (rBot - rTop) / (std::max)(0.01f, height), sa });
        node.vertices.push_back({ { rTop * ca, hy, rTop * sa }, n, static_cast<float>(i) / segs, 1, { 1, 1, 1, 1 } });
        node.vertices.push_back({ { rBot * ca, -hy, rBot * sa }, n, static_cast<float>(i) / segs, 0, { 1, 1, 1, 1 } });
    }
    for (int i = 0; i < segs; ++i) {
        const auto k = static_cast<std::uint32_t>(i * 2);
        node.indices.insert(node.indices.end(), { k, k + 1, k + 3, k, k + 3, k + 2 });
    }
    // Top & bottom caps
    const auto addCap = [&](float y, float r, float ny) {
        if (r <= 1e-4f) return;
        const auto cIdx = static_cast<std::uint32_t>(node.vertices.size());
        node.vertices.push_back({ { 0, y, 0 }, { 0, ny, 0 }, 0.5f, 0.5f, { 1, 1, 1, 1 } });
        for (int i = 0; i <= segs; ++i) {
            const float a = (2.0f * kPi * i) / segs;
            node.vertices.push_back({ { r * std::cos(a), y, r * std::sin(a) }, { 0, ny, 0 }, 0, 0, { 1, 1, 1, 1 } });
        }
        for (int i = 0; i < segs; ++i) {
            if (ny > 0) node.indices.insert(node.indices.end(), { cIdx, cIdx + 1 + static_cast<std::uint32_t>(i + 1), cIdx + 1 + static_cast<std::uint32_t>(i) });
            else node.indices.insert(node.indices.end(), { cIdx, cIdx + 1 + static_cast<std::uint32_t>(i), cIdx + 1 + static_cast<std::uint32_t>(i + 1) });
        }
    };
    addCap(hy, rTop, 1.0f);
    addCap(-hy, rBot, -1.0f);
    return node;
}

MeshNode3D BuildCone(std::string id, float radius, float height, int segs, PbrMaterial3D mat, Mat4 xform) {
    return BuildCylinder(std::move(id), 0.0f, radius, height, segs, mat, xform);
}

MeshNode3D BuildSphere(std::string id, float radius, int stacks, int slices, PbrMaterial3D mat, Mat4 xform) {
    MeshNode3D node{};
    node.nodeId = std::move(id);
    node.material = mat;
    node.worldTransform = xform;
    stacks = (std::max)(4, stacks);
    slices = (std::max)(6, slices);

    for (int i = 0; i <= stacks; ++i) {
        const float phi = kPi * static_cast<float>(i) / stacks;
        const float sp = std::sin(phi), cp = std::cos(phi);
        for (int j = 0; j <= slices; ++j) {
            const float theta = 2.0f * kPi * static_cast<float>(j) / slices;
            const Vec3 n{ sp * std::cos(theta), cp, sp * std::sin(theta) };
            node.vertices.push_back({ n * radius, n, static_cast<float>(j) / slices, static_cast<float>(i) / stacks, { 1, 1, 1, 1 } });
        }
    }
    const int stride = slices + 1;
    for (int i = 0; i < stacks; ++i) {
        for (int j = 0; j < slices; ++j) {
            const auto a = static_cast<std::uint32_t>(i * stride + j);
            const auto b = a + static_cast<std::uint32_t>(stride);
            node.indices.insert(node.indices.end(), { a, b, a + 1, a + 1, b, b + 1 });
        }
    }
    return node;
}

MeshNode3D BuildTorus(std::string id, float majorR, float minorR, int majSegs, int minSegs, PbrMaterial3D mat, Mat4 xform) {
    MeshNode3D node{};
    node.nodeId = std::move(id);
    node.material = mat;
    node.worldTransform = xform;
    majSegs = (std::max)(8, majSegs);
    minSegs = (std::max)(6, minSegs);

    for (int i = 0; i <= majSegs; ++i) {
        const float u = 2.0f * kPi * i / majSegs;
        const float cu = std::cos(u), su = std::sin(u);
        for (int j = 0; j <= minSegs; ++j) {
            const float v = 2.0f * kPi * j / minSegs;
            const float cv = std::cos(v), sv = std::sin(v);
            const float r = majorR + minorR * cv;
            const Vec3 pos{ r * cu, minorR * sv, r * su };
            const Vec3 nrm{ cv * cu, sv, cv * su };
            node.vertices.push_back({ pos, Normalize(nrm), static_cast<float>(i) / majSegs, static_cast<float>(j) / minSegs, { 1, 1, 1, 1 } });
        }
    }
    const int stride = minSegs + 1;
    for (int i = 0; i < majSegs; ++i) {
        for (int j = 0; j < minSegs; ++j) {
            const auto a = static_cast<std::uint32_t>(i * stride + j);
            const auto b = a + static_cast<std::uint32_t>(stride);
            node.indices.insert(node.indices.end(), { a, b, a + 1, a + 1, b, b + 1 });
        }
    }
    return node;
}

MeshNode3D BuildTubeAlongCurve(std::string id, const std::vector<Vec3>& path, float tubeRadius, int radialSegs, PbrMaterial3D mat) {
    MeshNode3D node{};
    node.nodeId = std::move(id);
    node.material = mat;
    if (path.size() < 2u) return node;
    radialSegs = (std::max)(5, radialSegs);

    for (std::size_t i = 0; i < path.size(); ++i) {
        const Vec3 tangent = (i + 1 < path.size()) ? Normalize(path[i + 1] - path[i]) : Normalize(path[i] - path[i - 1]);
        const Vec3 upRef = (std::abs(tangent.y) < 0.9f) ? Vec3{ 0, 1, 0 } : Vec3{ 1, 0, 0 };
        const Vec3 binorm = Normalize(Cross(tangent, upRef));
        const Vec3 norm = Cross(binorm, tangent);
        for (int j = 0; j <= radialSegs; ++j) {
            const float a = 2.0f * kPi * j / radialSegs;
            const Vec3 dir = norm * std::cos(a) + binorm * std::sin(a);
            node.vertices.push_back({ path[i] + dir * tubeRadius, Normalize(dir), static_cast<float>(i) / path.size(), static_cast<float>(j) / radialSegs, { 1, 1, 1, 1 } });
        }
    }
    const int stride = radialSegs + 1;
    for (std::size_t i = 0; i + 1 < path.size(); ++i) {
        for (int j = 0; j < radialSegs; ++j) {
            const auto a = static_cast<std::uint32_t>(i * stride + j);
            const auto b = a + static_cast<std::uint32_t>(stride);
            node.indices.insert(node.indices.end(), { a, b, a + 1, a + 1, b, b + 1 });
        }
    }
    return node;
}

MeshNode3D BuildHelicalSpring(std::string id, Vec3 pA, Vec3 pB, int coils, float coilRadius, float wireRadius, PbrMaterial3D mat) {
    const Vec3 axis = pB - pA;
    const float L = Length(axis);
    if (L < 1e-4f) return {};
    const Vec3 dir = axis / L;
    const Vec3 upRef = (std::abs(dir.y) < 0.9f) ? Vec3{ 0, 1, 0 } : Vec3{ 1, 0, 0 };
    const Vec3 u = Normalize(Cross(dir, upRef));
    const Vec3 v = Cross(dir, u);

    const int steps = (std::max)(24, coils * 12);
    std::vector<Vec3> pts;
    pts.reserve(static_cast<std::size_t>(steps + 1));
    for (int i = 0; i <= steps; ++i) {
        const float t = static_cast<float>(i) / steps;
        const float env = (t < 0.08f) ? (t / 0.08f) : ((t > 0.92f) ? ((1.0f - t) / 0.08f) : 1.0f);
        const float ang = t * coils * 2.0f * kPi;
        const float r = coilRadius * env;
        pts.push_back(pA + dir * (t * L) + u * (r * std::cos(ang)) + v * (r * std::sin(ang)));
    }
    return BuildTubeAlongCurve(std::move(id), pts, wireRadius, 8, mat);
}

MeshNode3D BuildLathe(std::string id, const std::vector<std::pair<float, float>>& profileRZ, int slices, PbrMaterial3D mat, Mat4 xform) {
    MeshNode3D node{};
    node.nodeId = std::move(id);
    node.material = mat;
    node.worldTransform = xform;
    if (profileRZ.size() < 2u) return node;
    slices = (std::max)(8, slices);

    for (std::size_t i = 0; i < profileRZ.size(); ++i) {
        const float r = (std::max)(0.0f, profileRZ[i].first);
        const float y = profileRZ[i].second;
        for (int j = 0; j <= slices; ++j) {
            const float a = 2.0f * kPi * j / slices;
            const Vec3 pos{ r * std::cos(a), y, r * std::sin(a) };
            const Vec3 nrm = Normalize({ std::cos(a), 0.15f, std::sin(a) });
            node.vertices.push_back({ pos, nrm, static_cast<float>(j) / slices, static_cast<float>(i) / profileRZ.size(), { 1, 1, 1, 1 } });
        }
    }
    const int stride = slices + 1;
    for (std::size_t i = 0; i + 1 < profileRZ.size(); ++i) {
        for (int j = 0; j < slices; ++j) {
            const auto a = static_cast<std::uint32_t>(i * stride + j);
            const auto b = a + static_cast<std::uint32_t>(stride);
            node.indices.insert(node.indices.end(), { a, b, a + 1, a + 1, b, b + 1 });
        }
    }
    return node;
}

MeshNode3D BuildExtrudedProfile(std::string id, const std::vector<std::pair<float, float>>& polyXY, float depthZ, PbrMaterial3D mat, Mat4 xform) {
    MeshNode3D node{};
    node.nodeId = std::move(id);
    node.material = mat;
    node.worldTransform = xform;
    if (polyXY.size() < 3u) return node;
    const float hz = depthZ * 0.5f;
    const std::size_t n = polyXY.size();

    // Front & back faces (fan triangulation)
    const auto fBase = static_cast<std::uint32_t>(node.vertices.size());
    for (const auto& p : polyXY) node.vertices.push_back({ { p.first, p.second, hz }, { 0, 0, 1 }, 0, 0, { 1, 1, 1, 1 } });
    for (std::size_t i = 1; i + 1 < n; ++i) node.indices.insert(node.indices.end(), { fBase, fBase + static_cast<std::uint32_t>(i), fBase + static_cast<std::uint32_t>(i + 1) });

    const auto bBase = static_cast<std::uint32_t>(node.vertices.size());
    for (const auto& p : polyXY) node.vertices.push_back({ { p.first, p.second, -hz }, { 0, 0, -1 }, 0, 0, { 1, 1, 1, 1 } });
    for (std::size_t i = 1; i + 1 < n; ++i) node.indices.insert(node.indices.end(), { bBase, bBase + static_cast<std::uint32_t>(i + 1), bBase + static_cast<std::uint32_t>(i) });

    // Side walls
    for (std::size_t i = 0; i < n; ++i) {
        const auto& p0 = polyXY[i];
        const auto& p1 = polyXY[(i + 1) % n];
        const Vec3 nrm = Normalize({ p1.second - p0.second, -(p1.first - p0.first), 0.0f });
        const auto s = static_cast<std::uint32_t>(node.vertices.size());
        node.vertices.push_back({ { p0.first, p0.second, hz }, nrm, 0, 0, { 1, 1, 1, 1 } });
        node.vertices.push_back({ { p1.first, p1.second, hz }, nrm, 1, 0, { 1, 1, 1, 1 } });
        node.vertices.push_back({ { p1.first, p1.second, -hz }, nrm, 1, 1, { 1, 1, 1, 1 } });
        node.vertices.push_back({ { p0.first, p0.second, -hz }, nrm, 0, 1, { 1, 1, 1, 1 } });
        node.indices.insert(node.indices.end(), { s, s + 1, s + 2, s, s + 2, s + 3 });
    }
    return node;
}

MeshNode3D BuildWaveRibbon(std::string id, float lengthX, float ampY, int harmonics, float phaseRad, float widthZ, int segs, PbrMaterial3D mat) {
    MeshNode3D node{};
    node.nodeId = std::move(id);
    node.material = mat;
    node.material.doubleSided = true;
    segs = (std::max)(16, segs);
    const float hw = widthZ * 0.5f;
    const float cosT = std::cos(phaseRad);
    for (int i = 0; i <= segs; ++i) {
        const float u = static_cast<float>(i) / segs;
        const float x = (u - 0.5f) * lengthX;
        const float y = ampY * std::sin(static_cast<float>(harmonics) * kPi * u) * cosT;
        const Vec3 n{ 0.0f, 1.0f, 0.2f };
        node.vertices.push_back({ { x, y, -hw }, Normalize(n), u, 0, { 1, 1, 1, 1 } });
        node.vertices.push_back({ { x, y, hw }, Normalize(n), u, 1, { 1, 1, 1, 1 } });
    }
    for (int i = 0; i < segs; ++i) {
        const auto k = static_cast<std::uint32_t>(i * 2);
        node.indices.insert(node.indices.end(), { k, k + 1, k + 3, k, k + 3, k + 2 });
    }
    return node;
}

MeshNode3D BuildArrow3D(std::string id, Vec3 from, Vec3 to, float shaftRadius, PbrMaterial3D mat) {
    std::vector<Vec3> pts = { from, from + (to - from) * 0.78f, to };
    auto mesh = BuildTubeAlongCurve(std::move(id), pts, shaftRadius, 8, mat);
    return mesh;
}

MeshNode3D BuildInstancedSpheres(std::string id, const std::vector<Vec3>& centers, float radius, PbrMaterial3D mat) {
    MeshNode3D combined{};
    combined.nodeId = std::move(id);
    combined.material = mat;
    const auto proto = BuildSphere("p", radius, 6, 8, mat);
    for (const auto& c : centers) {
        const auto base = static_cast<std::uint32_t>(combined.vertices.size());
        for (const auto& v : proto.vertices) {
            combined.vertices.push_back({ v.pos + c, v.normal, v.u, v.v, v.color });
        }
        for (const auto idx : proto.indices) combined.indices.push_back(base + idx);
    }
    return combined;
}

} // namespace Primitives

// ============================================================================
// Vitral3DRenderer (D3D11 + CPU fallback + 0 Idle Frames + Labels + Ray Picking)
// ============================================================================

bool Vitral3DRenderer::Initialize(VitralRhiDevice* sharedRhi, std::string* outErr) {
    if (initialized_) return true;
    if (sharedRhi && sharedRhi->IsInitialized()) {
        rhi_ = sharedRhi;
    } else {
        if (ownedRhi_.Initialize(true, outErr)) {
            rhi_ = &ownedRhi_;
        }
    }
#ifdef _WIN32
    if (rhi_ && rhi_->D3DDevice()) {
        d3dReady_ = InitD3D11Pipeline(outErr);
    }
#endif
    initialized_ = true;
    dirty_ = true;
    return true;
}

void Vitral3DRenderer::Shutdown() {
#ifdef _WIN32
    vs_.Reset(); ps_.Reset(); inputLayout_.Reset(); cbPerObject_.Reset();
    rsSolidBack_.Reset(); rsSolidNone_.Reset(); rsWireframe_.Reset();
    dsWrite_.Reset(); dsNoWrite_.Reset(); bsAlpha_.Reset();
#endif
    ownedRhi_.Shutdown();
    rhi_ = nullptr;
    d3dReady_ = false;
    initialized_ = false;
}

#ifdef _WIN32
bool Vitral3DRenderer::InitD3D11Pipeline(std::string* outErr) {
    ID3D11Device* dev = rhi_->D3DDevice();
    if (!dev) return false;

    // Dynamically load d3dcompiler_47.dll (keep loaded until ID3DBlob COM objects are fully released!)
    HMODULE hComp = ::LoadLibraryW(L"d3dcompiler_47.dll");
    if (!hComp) return false;
    struct DllGuard { HMODULE h; ~DllGuard() { if (h) ::FreeLibrary(h); } } dllGuard{ hComp };
    using PfnD3DCompile = HRESULT(WINAPI*)(LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO*, ID3DInclude*, LPCSTR, LPCSTR, UINT, UINT, ID3DBlob**, ID3DBlob**);
    auto pCompile = reinterpret_cast<PfnD3DCompile>(::GetProcAddress(hComp, "D3DCompile"));
    if (!pCompile) return false;

    Microsoft::WRL::ComPtr<ID3DBlob> vsBlob, psBlob, errBlob;
    HRESULT hr = pCompile(kVitralPbrHlsl, std::strlen(kVitralPbrHlsl), "vitral_pbr.hlsl", nullptr, nullptr, "VSMain", "vs_4_0", 0, 0, &vsBlob, &errBlob);
    if (FAILED(hr)) {
        if (outErr && errBlob) *outErr = std::string(static_cast<const char*>(errBlob->GetBufferPointer()), errBlob->GetBufferSize());
        return false;
    }
    hr = pCompile(kVitralPbrHlsl, std::strlen(kVitralPbrHlsl), "vitral_pbr.hlsl", nullptr, nullptr, "PSMain", "ps_4_0", 0, 0, &psBlob, &errBlob);
    if (FAILED(hr)) return false;

    if (FAILED(dev->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr, &vs_))) return false;
    if (FAILED(dev->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr, &ps_))) return false;

    const D3D11_INPUT_ELEMENT_DESC layoutDesc[] = {
        { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "NORMAL",   0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,    0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "COLOR",    0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 32, D3D11_INPUT_PER_VERTEX_DATA, 0 }
    };
    if (FAILED(dev->CreateInputLayout(layoutDesc, 4, vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), &inputLayout_))) return false;
    vsBlob.Reset();
    psBlob.Reset();
    errBlob.Reset();

    D3D11_BUFFER_DESC cbd{};
    cbd.ByteWidth = sizeof(CbPerObject3D);
    cbd.Usage = D3D11_USAGE_DYNAMIC;
    cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(dev->CreateBuffer(&cbd, nullptr, &cbPerObject_))) return false;

    D3D11_RASTERIZER_DESC rsd{};
    rsd.FillMode = D3D11_FILL_SOLID;
    rsd.CullMode = D3D11_CULL_BACK;
    rsd.DepthClipEnable = TRUE;
    dev->CreateRasterizerState(&rsd, &rsSolidBack_);
    rsd.CullMode = D3D11_CULL_NONE;
    dev->CreateRasterizerState(&rsd, &rsSolidNone_);
    rsd.FillMode = D3D11_FILL_WIREFRAME;
    dev->CreateRasterizerState(&rsd, &rsWireframe_);

    D3D11_DEPTH_STENCIL_DESC dsd{};
    dsd.DepthEnable = TRUE;
    dsd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
    dsd.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
    dev->CreateDepthStencilState(&dsd, &dsWrite_);
    dsd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO; // R4 translucent depth rule
    dev->CreateDepthStencilState(&dsd, &dsNoWrite_);

    D3D11_BLEND_DESC bsd{};
    bsd.RenderTarget[0].BlendEnable = TRUE;
    bsd.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
    bsd.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    bsd.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    bsd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    bsd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    bsd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    bsd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    dev->CreateBlendState(&bsd, &bsAlpha_);
    return true;
}

bool Vitral3DRenderer::RenderViaD3D11(const Scene3D& scene, int w, int h, DocStudio::RasterImageBgra32& outImg, std::size_t& outTris) {
    ID3D11Device* dev = rhi_->D3DDevice();
    ID3D11DeviceContext* ctx = rhi_->D3DContext();
    if (!dev || !ctx || !vs_ || !ps_) return false;

    D3D11_TEXTURE2D_DESC td{};
    td.Width = static_cast<UINT>(w);
    td.Height = static_cast<UINT>(h);
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_RENDER_TARGET;

    Microsoft::WRL::ComPtr<ID3D11Texture2D> colorTex, depthTex, stagingTex;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> rtv;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilView> dsv;
    if (FAILED(dev->CreateTexture2D(&td, nullptr, &colorTex))) return false;
    if (FAILED(dev->CreateRenderTargetView(colorTex.Get(), nullptr, &rtv))) return false;

    D3D11_TEXTURE2D_DESC dd = td;
    dd.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
    dd.BindFlags = D3D11_BIND_DEPTH_STENCIL;
    if (FAILED(dev->CreateTexture2D(&dd, nullptr, &depthTex))) return false;
    if (FAILED(dev->CreateDepthStencilView(depthTex.Get(), nullptr, &dsv))) return false;

    D3D11_TEXTURE2D_DESC sd = td;
    sd.Usage = D3D11_USAGE_STAGING;
    sd.BindFlags = 0;
    sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    if (FAILED(dev->CreateTexture2D(&sd, nullptr, &stagingTex))) return false;

    const float clear[4] = { scene.clearColor.x, scene.clearColor.y, scene.clearColor.z, scene.clearColor.w };
    ctx->ClearRenderTargetView(rtv.Get(), clear);
    ctx->ClearDepthStencilView(dsv.Get(), D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);

    ID3D11RenderTargetView* rtvs[1] = { rtv.Get() };
    ctx->OMSetRenderTargets(1, rtvs, dsv.Get());

    D3D11_VIEWPORT vp{ 0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h), 0.0f, 1.0f };
    ctx->RSSetViewports(1, &vp);
    ctx->IASetInputLayout(inputLayout_.Get());
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(vs_.Get(), nullptr, 0);
    ctx->PSSetShader(ps_.Get(), nullptr, 0);
    const float blendFactor[4] = { 0, 0, 0, 0 };
    ctx->OMSetBlendState(bsAlpha_.Get(), blendFactor, 0xFFFFFFFFu);

    const float aspect = static_cast<float>(w) / static_cast<float>((std::max)(1, h));
    const Mat4 viewProj = Mat4::Multiply(scene.camera.ProjectionMatrix(aspect), scene.camera.ViewMatrix());
    const Vec3 eye = scene.camera.EyePosition();

    // Sort draw order: opaque meshes first, then transparent meshes back-to-front (R4 compliance)
    std::vector<std::size_t> order(scene.meshes.size());
    for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::stable_sort(order.begin(), order.end(), [&](std::size_t ia, std::size_t ib) {
        const bool ta = scene.meshes[ia].material.baseColor.w < 0.99f;
        const bool tb = scene.meshes[ib].material.baseColor.w < 0.99f;
        if (ta != tb) return !ta; // Opaque first
        if (!ta) return false;
        const Vec3 ca = (scene.meshes[ia].worldBounds.minPt + scene.meshes[ia].worldBounds.maxPt) * 0.5f;
        const Vec3 cb = (scene.meshes[ib].worldBounds.minPt + scene.meshes[ib].worldBounds.maxPt) * 0.5f;
        return Length(ca - eye) > Length(cb - eye); // Back-to-front
    });

    outTris = 0;
    for (std::size_t idx : order) {
        const auto& mesh = scene.meshes[idx];
        if (mesh.vertices.empty() || mesh.indices.empty()) continue;

        D3D11_BUFFER_DESC vbd{};
        vbd.ByteWidth = static_cast<UINT>(mesh.vertices.size() * sizeof(Vertex3D));
        vbd.Usage = D3D11_USAGE_IMMUTABLE;
        vbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        D3D11_SUBRESOURCE_DATA vsd{ mesh.vertices.data(), 0, 0 };
        Microsoft::WRL::ComPtr<ID3D11Buffer> vb, ib;
        if (FAILED(dev->CreateBuffer(&vbd, &vsd, &vb))) continue;

        D3D11_BUFFER_DESC ibd{};
        ibd.ByteWidth = static_cast<UINT>(mesh.indices.size() * sizeof(std::uint32_t));
        ibd.Usage = D3D11_USAGE_IMMUTABLE;
        ibd.BindFlags = D3D11_BIND_INDEX_BUFFER;
        D3D11_SUBRESOURCE_DATA isd{ mesh.indices.data(), 0, 0 };
        if (FAILED(dev->CreateBuffer(&ibd, &isd, &ib))) continue;

        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (SUCCEEDED(ctx->Map(cbPerObject_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
            auto* cb = static_cast<CbPerObject3D*>(mapped.pData);
            std::memcpy(cb->world, mesh.worldTransform.m, sizeof(cb->world));
            std::memcpy(cb->viewProj, viewProj.m, sizeof(cb->viewProj));
            cb->baseColor[0] = mesh.material.baseColor.x;
            cb->baseColor[1] = mesh.material.baseColor.y;
            cb->baseColor[2] = mesh.material.baseColor.z;
            cb->baseColor[3] = mesh.material.baseColor.w;
            cb->emissiveMetalRough[0] = mesh.material.emissive.x;
            cb->emissiveMetalRough[1] = mesh.material.emissive.y;
            cb->emissiveMetalRough[2] = mesh.material.emissive.z;
            cb->emissiveMetalRough[3] = mesh.material.metallic;
            cb->eyeAndRough[0] = eye.x; cb->eyeAndRough[1] = eye.y; cb->eyeAndRough[2] = eye.z;
            cb->eyeAndRough[3] = mesh.material.roughness;
            cb->clipCount = (scene.camera.clipEnabled && mesh.material.clippable)
                ? std::clamp(scene.camera.activeClipPlaneCount, 0, 4) : 0;
            for (int c = 0; c < 4; ++c) {
                cb->clipPlanes[c][0] = scene.camera.clipPlanes[c].x;
                cb->clipPlanes[c][1] = scene.camera.clipPlanes[c].y;
                cb->clipPlanes[c][2] = scene.camera.clipPlanes[c].z;
                cb->clipPlanes[c][3] = scene.camera.clipPlanes[c].w;
            }
            ctx->Unmap(cbPerObject_.Get(), 0);
        }

        ID3D11Buffer* cbs[1] = { cbPerObject_.Get() };
        ctx->VSSetConstantBuffers(0, 1, cbs);
        ctx->PSSetConstantBuffers(0, 1, cbs);
        ctx->OMSetDepthStencilState(mesh.material.DepthWriteEnabled() ? dsWrite_.Get() : dsNoWrite_.Get(), 0);
        ctx->RSSetState(mesh.material.wireframe ? rsWireframe_.Get()
            : ((mesh.material.doubleSided || scene.camera.clipEnabled) ? rsSolidNone_.Get() : rsSolidBack_.Get()));

        UINT stride = sizeof(Vertex3D), offset = 0;
        ID3D11Buffer* vbs[1] = { vb.Get() };
        ctx->IASetVertexBuffers(0, 1, vbs, &stride, &offset);
        ctx->IASetIndexBuffer(ib.Get(), DXGI_FORMAT_R32_UINT, 0);
        ctx->DrawIndexed(static_cast<UINT>(mesh.indices.size()), 0, 0);
        outTris += mesh.indices.size() / 3u;
    }

    ctx->CopyResource(stagingTex.Get(), colorTex.Get());
    D3D11_MAPPED_SUBRESOURCE readMap{};
    if (FAILED(ctx->Map(stagingTex.Get(), 0, D3D11_MAP_READ, 0, &readMap))) return false;

    outImg.width = w;
    outImg.height = h;
    outImg.pixels.resize(static_cast<std::size_t>(w) * h * 4u);
    for (int y = 0; y < h; ++y) {
        std::memcpy(outImg.pixels.data() + static_cast<std::size_t>(y) * w * 4u,
                    static_cast<const std::uint8_t*>(readMap.pData) + static_cast<std::size_t>(y) * readMap.RowPitch,
                    static_cast<std::size_t>(w) * 4u);
    }
    ctx->Unmap(stagingTex.Get(), 0);
    return true;
}
#endif

bool Vitral3DRenderer::RenderViaCpuFallback(const Scene3D& scene, int w, int h, DocStudio::RasterImageBgra32& outImg, std::size_t& outTris) {
    outImg.width = w;
    outImg.height = h;
    outImg.pixels.resize(static_cast<std::size_t>(w) * h * 4u);
    const std::uint8_t cr = static_cast<std::uint8_t>(std::clamp(scene.clearColor.x * 255.0f, 0.0f, 255.0f));
    const std::uint8_t cg = static_cast<std::uint8_t>(std::clamp(scene.clearColor.y * 255.0f, 0.0f, 255.0f));
    const std::uint8_t cb = static_cast<std::uint8_t>(std::clamp(scene.clearColor.z * 255.0f, 0.0f, 255.0f));
    for (std::size_t i = 0; i < outImg.pixels.size(); i += 4u) {
        outImg.pixels[i + 0] = cb; outImg.pixels[i + 1] = cg; outImg.pixels[i + 2] = cr; outImg.pixels[i + 3] = 255;
    }

    const float aspect = static_cast<float>(w) / static_cast<float>((std::max)(1, h));
    const Mat4 vp = Mat4::Multiply(scene.camera.ProjectionMatrix(aspect), scene.camera.ViewMatrix());
    outTris = 0;
    for (const auto& mesh : scene.meshes) {
        outTris += mesh.indices.size() / 3u;
        const std::uint8_t r = static_cast<std::uint8_t>(std::clamp(mesh.material.baseColor.x * 255.0f, 0.0f, 255.0f));
        const std::uint8_t g = static_cast<std::uint8_t>(std::clamp(mesh.material.baseColor.y * 255.0f, 0.0f, 255.0f));
        const std::uint8_t b = static_cast<std::uint8_t>(std::clamp(mesh.material.baseColor.z * 255.0f, 0.0f, 255.0f));
        for (const auto& v : mesh.vertices) {
            const Vec3 pw = mesh.worldTransform.TransformPoint(v.pos);
            const Vec4 clip = vp.TransformVec4({ pw.x, pw.y, pw.z, 1.0f });
            if (clip.w <= 0.01f) continue;
            const int sx = static_cast<int>((clip.x / clip.w * 0.5f + 0.5f) * w);
            const int sy = static_cast<int>((0.5f - clip.y / clip.w * 0.5f) * h);
            if (sx >= 1 && sx < w - 1 && sy >= 1 && sy < h - 1) {
                const std::size_t idx = (static_cast<std::size_t>(sy) * w + sx) * 4u;
                outImg.pixels[idx + 0] = b; outImg.pixels[idx + 1] = g; outImg.pixels[idx + 2] = r; outImg.pixels[idx + 3] = 255;
            }
        }
    }
    return true;
}

bool Vitral3DRenderer::RenderToBgra32(
    const Scene3D& scene,
    int widthPx,
    int heightPx,
    DocStudio::RasterImageBgra32& outImage,
    RenderStats3D* outStats)
{
    if (!initialized_) Initialize();
    if (widthPx <= 0 || heightPx <= 0) return false;
    const auto t0 = std::chrono::steady_clock::now();

    // STRICT ZERO-IDLE-FRAME CACHE: if unchanged & paused, return cached snapshot with 0 GPU frames!
    if (!dirty_ && cachedW_ == widthPx && cachedH_ == heightPx && cachedSnapshot_.Valid()) {
        outImage = cachedSnapshot_;
        if (outStats) {
            outStats->usedD3D11Gpu = d3dReady_;
            outStats->reusedCachedSnapshot = true;
            outStats->renderedFrameCount = framesRendered_;
            outStats->elapsedMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        }
        return true;
    }

    std::size_t tris = 0;
    bool ok = false;
#ifdef _WIN32
    if (d3dReady_) {
        ok = RenderViaD3D11(scene, widthPx, heightPx, outImage, tris);
    }
#endif
    if (!ok) {
        ok = RenderViaCpuFallback(scene, widthPx, heightPx, outImage, tris);
    }
    if (ok) {
        ++framesRendered_;
        dirty_ = false;
        cachedW_ = widthPx;
        cachedH_ = heightPx;
        cachedSnapshot_ = outImage;
    }
    if (outStats) {
        outStats->usedD3D11Gpu = d3dReady_;
        outStats->reusedCachedSnapshot = false;
        outStats->renderedFrameCount = framesRendered_;
        outStats->trianglesDrawn = tris;
        outStats->elapsedMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    }
    return ok;
}

std::vector<ProjectedLabel2D> Vitral3DRenderer::ProjectLabelsTo2D(const Scene3D& scene, int widthPx, int heightPx) {
    std::vector<ProjectedLabel2D> out;
    if (widthPx <= 0 || heightPx <= 0) return out;
    const float aspect = static_cast<float>(widthPx) / static_cast<float>(heightPx);
    const Mat4 vp = Mat4::Multiply(scene.camera.ProjectionMatrix(aspect), scene.camera.ViewMatrix());

    for (const auto& lbl : scene.labels) {
        const Vec4 clip = vp.TransformVec4({ lbl.worldPos.x, lbl.worldPos.y, lbl.worldPos.z, 1.0f });
        ProjectedLabel2D p{};
        p.id = lbl.id;
        p.mathTextUtf8 = lbl.mathTextUtf8;
        p.categoryUtf8 = lbl.categoryUtf8;
        if (clip.w > 0.05f) {
            const float ndcX = clip.x / clip.w;
            const float ndcY = clip.y / clip.w;
            p.screenX = (ndcX * 0.5f + 0.5f) * static_cast<float>(widthPx);
            p.screenY = (0.5f - ndcY * 0.5f) * static_cast<float>(heightPx);
            p.visible = (ndcX >= -1.05f && ndcX <= 1.05f && ndcY >= -1.05f && ndcY <= 1.05f);
        }
        out.push_back(std::move(p));
    }
    return out;
}

PickHit3D Vitral3DRenderer::PickMeshAtScreenPx(
    const Scene3D& scene,
    int widthPx,
    int heightPx,
    float screenX,
    float screenY)
{
    PickHit3D best{};
    if (widthPx <= 0 || heightPx <= 0) return best;

    const Vec3 eye = scene.camera.EyePosition();
    const Vec3 forward = Normalize(scene.camera.target - eye);
    const Vec3 right = Normalize(Cross(forward, { 0, 1, 0 }));
    const Vec3 up = Cross(right, forward);

    const float aspect = static_cast<float>(widthPx) / static_cast<float>(heightPx);
    const float ndcX = (screenX / static_cast<float>(widthPx)) * 2.0f - 1.0f;
    const float ndcY = 1.0f - (screenY / static_cast<float>(heightPx)) * 2.0f;
    const float tanHalf = std::tan(scene.camera.fovYRad * 0.5f);
    const Vec3 rayDir = Normalize(forward + right * (ndcX * aspect * tanHalf) + up * (ndcY * tanHalf));

    float closestT = 1e9f;
    for (std::size_t i = 0; i < scene.meshes.size(); ++i) {
        const auto& m = scene.meshes[i];
        if (!m.pickable || !m.worldBounds.Valid()) continue;

        // Slab ray-AABB intersection test
        float tMin = 0.01f, tMax = 1e9f;
        const float orig[3] = { eye.x, eye.y, eye.z };
        const float dir[3] = { rayDir.x, rayDir.y, rayDir.z };
        const float bmin[3] = { m.worldBounds.minPt.x, m.worldBounds.minPt.y, m.worldBounds.minPt.z };
        const float bmax[3] = { m.worldBounds.maxPt.x, m.worldBounds.maxPt.y, m.worldBounds.maxPt.z };
        bool intersects = true;
        for (int a = 0; a < 3; ++a) {
            if (std::abs(dir[a]) < 1e-6f) {
                if (orig[a] < bmin[a] || orig[a] > bmax[a]) { intersects = false; break; }
            } else {
                float t1 = (bmin[a] - orig[a]) / dir[a];
                float t2 = (bmax[a] - orig[a]) / dir[a];
                if (t1 > t2) std::swap(t1, t2);
                tMin = (std::max)(tMin, t1);
                tMax = (std::min)(tMax, t2);
                if (tMin > tMax) { intersects = false; break; }
            }
        }
        if (intersects && tMin < closestT) {
            closestT = tMin;
            best.hit = true;
            best.meshIndex = i;
            best.nodeId = m.nodeId;
            best.displayLabelUtf8 = m.displayLabelUtf8;
            best.detailFormulaUtf8 = m.detailFormulaUtf8;
            best.distance = tMin;
            best.worldPoint = eye + rayDir * tMin;
        }
    }
    return best;
}

} // namespace Vitral::ThreeD
