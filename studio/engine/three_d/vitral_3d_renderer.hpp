#pragma once

#include "../rhi/vitral_rhi.hpp"
#include "../../core/doc_types.hpp"
#include "../../pdf/winrt_adapters.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace Vitral::ThreeD {

struct Vec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;

    Vec3 operator+(const Vec3& o) const noexcept { return { x + o.x, y + o.y, z + o.z }; }
    Vec3 operator-(const Vec3& o) const noexcept { return { x - o.x, y - o.y, z - o.z }; }
    Vec3 operator*(float s) const noexcept { return { x * s, y * s, z * s }; }
    Vec3 operator/(float s) const noexcept { return { x / s, y / s, z / s }; }
};

struct Vec4 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float w = 0.0f;
};

struct Mat4 {
    float m[16] = {
        1, 0, 0, 0,
        0, 1, 0, 0,
        0, 0, 1, 0,
        0, 0, 0, 1
    };

    static Mat4 Identity() noexcept { return {}; }
    static Mat4 Translate(Vec3 t) noexcept;
    static Mat4 Scale(Vec3 s) noexcept;
    static Mat4 RotateX(float rad) noexcept;
    static Mat4 RotateY(float rad) noexcept;
    static Mat4 RotateZ(float rad) noexcept;
    static Mat4 LookAt(Vec3 eye, Vec3 target, Vec3 up) noexcept;
    static Mat4 Perspective(float fovYRad, float aspect, float nearZ, float farZ) noexcept;
    static Mat4 Multiply(const Mat4& a, const Mat4& b) noexcept;
    Vec4 TransformVec4(const Vec4& v) const noexcept;
    Vec3 TransformPoint(const Vec3& p) const noexcept;
};

struct Vertex3D {
    Vec3 pos{};
    Vec3 normal{ 0.0f, 1.0f, 0.0f };
    float u = 0.0f;
    float v = 0.0f;
    Vec4 color{ 1.0f, 1.0f, 1.0f, 1.0f };
};

struct Aabb3D {
    Vec3 minPt{ 1e9f, 1e9f, 1e9f };
    Vec3 maxPt{ -1e9f, -1e9f, -1e9f };

    void Expand(Vec3 p) noexcept;
    bool Valid() const noexcept { return minPt.x <= maxPt.x; }
};

struct PbrMaterial3D {
    Vec4 baseColor{ 0.22f, 0.48f, 0.88f, 1.0f };
    float metallic = 0.1f;
    float roughness = 0.48f;
    Vec3 emissive{ 0.0f, 0.0f, 0.0f };
    bool doubleSided = false;
    bool wireframe = false;
    bool clippable = true;
    // R4 invariant: translucent glass/liquid (opacity < 0.6) disables depthWrite so interior solids remain visible!
    bool DepthWriteEnabled() const noexcept { return baseColor.w >= 0.6f; }
};

struct MeshNode3D {
    std::string nodeId;
    std::string displayLabelUtf8;
    std::string detailFormulaUtf8;
    std::vector<Vertex3D> vertices;
    std::vector<std::uint32_t> indices;
    PbrMaterial3D material{};
    Mat4 worldTransform = Mat4::Identity();
    Aabb3D worldBounds{};
    bool pickable = true;

    void ComputeWorldBounds();
};

struct LabelAnchor3D {
    std::string id;
    Vec3 worldPos{};
    std::string mathTextUtf8;
    std::string categoryUtf8; // "dato" (orange), "piden" (purple), "normal"
};

struct ProjectedLabel2D {
    std::string id;
    float screenX = 0.0f;
    float screenY = 0.0f;
    bool visible = false;
    std::string mathTextUtf8;
    std::string categoryUtf8;
};

enum class CameraPreset3D : std::uint8_t {
    Perspectiva = 0, // 3D
    Frontal = 1,
    Lateral = 2,
    Superior = 3,
    Corte = 4        // Real cross-section clipping plane!
};

struct OrbitCamera3D {
    float azimuthRad = 0.56f;
    float elevationRad = 0.34f;
    float distance = 6.2f;
    Vec3 target{ 0.0f, 0.0f, 0.0f };
    float fovYRad = 0.72f;
    bool clipEnabled = false;
    Vec4 clipPlanes[4] = {
        { 0.0f, 0.0f, -1.0f, 0.0f }, // Default front-half section cut z <= 0
        { 0.0f, 0.0f, 0.0f, 1.0f },
        { 0.0f, 0.0f, 0.0f, 1.0f },
        { 0.0f, 0.0f, 0.0f, 1.0f }
    };
    int activeClipPlaneCount = 0;

    void ApplyPreset(CameraPreset3D preset) noexcept;
    void OrbitBy(float dAzimuth, float dElevation) noexcept;
    void ZoomBy(float factor) noexcept;
    Vec3 EyePosition() const noexcept;
    Mat4 ViewMatrix() const noexcept;
    Mat4 ProjectionMatrix(float aspect) const noexcept;
};

struct Scene3D {
    std::string titleUtf8;
    Vec4 clearColor{ 0.968f, 0.968f, 0.960f, 1.0f }; // Porcelana Claro default
    OrbitCamera3D camera{};
    std::vector<MeshNode3D> meshes;
    std::vector<LabelAnchor3D> labels;

    void AddMesh(MeshNode3D node);
    void Clear();
};

struct PickHit3D {
    bool hit = false;
    std::size_t meshIndex = 0;
    std::string nodeId;
    std::string displayLabelUtf8;
    std::string detailFormulaUtf8;
    float distance = 0.0f;
    Vec3 worldPoint{};
};

// ============================================================================
// Procedural 3D Geometry Builders (Parity with motor_3d.js + geometria_pared.js)
// ============================================================================

namespace Primitives {
MeshNode3D BuildBox(std::string id, float sx, float sy, float sz, PbrMaterial3D mat, Mat4 xform = Mat4::Identity());
MeshNode3D BuildCylinder(std::string id, float rTop, float rBot, float height, int segs, PbrMaterial3D mat, Mat4 xform = Mat4::Identity());
MeshNode3D BuildCone(std::string id, float radius, float height, int segs, PbrMaterial3D mat, Mat4 xform = Mat4::Identity());
MeshNode3D BuildSphere(std::string id, float radius, int stacks, int slices, PbrMaterial3D mat, Mat4 xform = Mat4::Identity());
MeshNode3D BuildTorus(std::string id, float majorR, float minorR, int majSegs, int minSegs, PbrMaterial3D mat, Mat4 xform = Mat4::Identity());
MeshNode3D BuildTubeAlongCurve(std::string id, const std::vector<Vec3>& path, float tubeRadius, int radialSegs, PbrMaterial3D mat);
MeshNode3D BuildHelicalSpring(std::string id, Vec3 pA, Vec3 pB, int coils, float coilRadius, float wireRadius, PbrMaterial3D mat);
MeshNode3D BuildLathe(std::string id, const std::vector<std::pair<float, float>>& profileRZ, int slices, PbrMaterial3D mat, Mat4 xform = Mat4::Identity());
MeshNode3D BuildExtrudedProfile(std::string id, const std::vector<std::pair<float, float>>& polygonXY, float depthZ, PbrMaterial3D mat, Mat4 xform = Mat4::Identity());
MeshNode3D BuildWaveRibbon(std::string id, float lengthX, float ampY, int harmonics, float phaseRad, float widthZ, int segs, PbrMaterial3D mat);
MeshNode3D BuildArrow3D(std::string id, Vec3 from, Vec3 to, float shaftRadius, PbrMaterial3D mat);
MeshNode3D BuildInstancedSpheres(std::string id, const std::vector<Vec3>& centers, float radius, PbrMaterial3D mat);
} // namespace Primitives

// ============================================================================
// Native Vitral 3D Renderer (D3D11 PBR + ACES + Clipping Planes + 0 Idle Frames)
// ============================================================================

struct RenderStats3D {
    bool usedD3D11Gpu = false;
    bool reusedCachedSnapshot = false;
    std::uint64_t renderedFrameCount = 0;
    std::size_t trianglesDrawn = 0;
    double elapsedMs = 0.0;
};

class Vitral3DRenderer {
public:
    Vitral3DRenderer() = default;
    ~Vitral3DRenderer() { Shutdown(); }

    bool Initialize(VitralRhiDevice* sharedRhi = nullptr, std::string* outErr = nullptr);
    void Shutdown();

    bool IsInitialized() const noexcept { return initialized_; }
    bool IsUsingD3D11() const noexcept { return d3dReady_; }

    // Marks scene dirty so next RenderToBgra32 produces a new frame.
    // When NOT dirty and dimensions match, returns the cached BGRA snapshot with 0 GPU work!
    void MarkDirty() noexcept { dirty_ = true; }
    bool IsDirty() const noexcept { return dirty_; }
    std::uint64_t TotalFramesRendered() const noexcept { return framesRendered_; }

    bool RenderToBgra32(
        const Scene3D& scene,
        int widthPx,
        int heightPx,
        DocStudio::RasterImageBgra32& outImage,
        RenderStats3D* outStats = nullptr);

    // Projects 3D math label anchors to crisp 2D screen coordinates (for DirectWrite 2D math overlay)
    static std::vector<ProjectedLabel2D> ProjectLabelsTo2D(
        const Scene3D& scene,
        int widthPx,
        int heightPx);

    // Ray-picking against scene meshes (returns closest hit along camera ray)
    static PickHit3D PickMeshAtScreenPx(
        const Scene3D& scene,
        int widthPx,
        int heightPx,
        float screenX,
        float screenY);

private:
    bool initialized_ = false;
    bool d3dReady_ = false;
    bool dirty_ = true;
    std::uint64_t framesRendered_ = 0;
    int cachedW_ = 0;
    int cachedH_ = 0;
    DocStudio::RasterImageBgra32 cachedSnapshot_{};

    VitralRhiDevice ownedRhi_;
    VitralRhiDevice* rhi_ = nullptr;

#ifdef _WIN32
    Microsoft::WRL::ComPtr<ID3D11VertexShader> vs_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> ps_;
    Microsoft::WRL::ComPtr<ID3D11InputLayout> inputLayout_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> cbPerObject_;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> rsSolidBack_;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> rsSolidNone_;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> rsWireframe_;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> dsWrite_;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> dsNoWrite_;
    Microsoft::WRL::ComPtr<ID3D11BlendState> bsAlpha_;
    bool InitD3D11Pipeline(std::string* outErr);
    bool RenderViaD3D11(const Scene3D& scene, int w, int h, DocStudio::RasterImageBgra32& outImg, std::size_t& outTris);
#endif
    bool RenderViaCpuFallback(const Scene3D& scene, int w, int h, DocStudio::RasterImageBgra32& outImg, std::size_t& outTris);
};

} // namespace Vitral::ThreeD
