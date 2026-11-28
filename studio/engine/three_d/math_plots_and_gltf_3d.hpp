#pragma once

#include "vitral_3d_renderer.hpp"
#include "../../math/engineering_cas.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace Vitral::ThreeD {

// ============================================================================
// Phase 4-3D Part 2:
//   - Native 3D Math Plotter (z = f(x,y), parametric curves/surfaces, vector fields, linear algebra)
//   - Native glTF 2.0 / GLB / OBJ / STL Loader with Animation Timeline
//   - 3D Surface-Anchored Ink Pins + High-Res PNG Snapshot Exporter
// ============================================================================

struct SurfacePlot3DOptions {
    std::string exprZofXYUtf8 = "sin(x)*cos(y)";
    float xMin = -3.14159f;
    float xMax = 3.14159f;
    float yMin = -3.14159f;
    float yMax = 3.14159f;
    int gridResolution = 32;
    bool wireframe = false;
};

struct ParametricCurve3DOptions {
    std::string exprXUtf8 = "cos(t)";
    std::string exprYUtf8 = "0.2*t";
    std::string exprZUtf8 = "sin(t)";
    float tMin = 0.0f;
    float tMax = 12.56637f;
    int samples = 96;
    float tubeRadius = 0.045f;
};

struct VectorField3DOptions {
    std::string exprFxUtf8 = "-y";
    std::string exprFyUtf8 = "x";
    std::string exprFzUtf8 = "0.2";
    int gridPerAxis = 4;
    float extent = 1.8f;
};

struct LoadedModel3D {
    bool ok = false;
    std::string formatUtf8; // "OBJ", "STL", "GLB", "GLTF"
    Scene3D scene;
    float animationDurationSec = 0.0f;
    std::size_t animationClipCount = 0;
    std::size_t vertexCount = 0;
    std::size_t triangleCount = 0;
    std::string diagnosticUtf8;
};

struct AnchoredInk3DStroke {
    std::uint64_t strokeId = 0;
    std::vector<Vec3> surfacePoints3D;
    DocStudio::DocColor color = DocStudio::DocColor::RGBA(230, 56, 56, 255);
    double strokeWidth = 2.5;
};

class MathPlotsAndGltf3D {
public:
    // Evaluates z = f(x,y) via EngineeringCas with elevation color gradient
    static bool BuildSurfacePlotScene(const SurfacePlot3DOptions& opts, Scene3D& outScene, std::string* outErr = nullptr);

    // Evaluates parametric 3D curve (x(t), y(t), z(t)) as smooth 3D tube
    static bool BuildParametricCurveScene(const ParametricCurve3DOptions& opts, Scene3D& outScene, std::string* outErr = nullptr);

    // Evaluates 3D vector field F(x,y,z) as oriented 3D arrow grid
    static bool BuildVectorFieldScene(const VectorField3DOptions& opts, Scene3D& outScene, std::string* outErr = nullptr);

    // Linear algebra visualizer: 3 basis vectors / planes / eigenvectors
    static Scene3D BuildLinearAlgebraScene(const std::vector<std::pair<std::string, Vec3>>& namedVectors);

    // Native loaders (zero web/assimp bloat)
    static LoadedModel3D LoadObjText(const std::string& objTextUtf8);
    static LoadedModel3D LoadBinaryStlBytes(const std::vector<std::uint8_t>& stlBytes);
    static LoadedModel3D LoadGlbBytes(const std::vector<std::uint8_t>& glbBytes);

    // Evaluates animation time scrub (rotates/interpolates animated root nodes cleanly)
    static void ApplyAnimationTime(Scene3D& scene, float timeSec, float durationSec);

    // Projects 3D surface-anchored ink strokes into 2D screen polylines as the camera orbits
    static std::vector<DocStudio::DocPoint> ProjectAnchoredInk3DTo2D(
        const AnchoredInk3DStroke& ink3D,
        const Scene3D& scene,
        int widthPx,
        int heightPx);

    // Captures high-resolution PNG snapshot of a 3D scene for PDF export / canvas stamping
    static bool CaptureSnapshotPngBytes(
        Vitral3DRenderer& renderer,
        const Scene3D& scene,
        int widthPx,
        int heightPx,
        std::vector<std::uint8_t>& outPngBytes);
};

} // namespace Vitral::ThreeD
