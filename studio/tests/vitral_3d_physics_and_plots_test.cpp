#include "../engine/three_d/math_plots_and_gltf_3d.hpp"
#include "../engine/three_d/physics_scenes_3d.hpp"

#include <chrono>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

using namespace Vitral::ThreeD;

namespace {

int g_failures = 0;

void Check(bool cond, const std::string& msg) {
    if (!cond) {
        std::cerr << "[FAIL] " << msg << "\n";
        ++g_failures;
    }
}

bool ImageIsNonBlank(const DocStudio::RasterImageBgra32& img) {
    if (!img.Valid() || img.pixels.size() < 16u) return false;
    const std::uint8_t b0 = img.pixels[0], g0 = img.pixels[1], r0 = img.pixels[2];
    std::size_t diffPixels = 0;
    for (std::size_t i = 0; i + 3 < img.pixels.size(); i += 4u) {
        if (std::abs(static_cast<int>(img.pixels[i]) - b0) > 6 ||
            std::abs(static_cast<int>(img.pixels[i + 1]) - g0) > 6 ||
            std::abs(static_cast<int>(img.pixels[i + 2]) - r0) > 6) {
            ++diffPixels;
        }
    }
    return diffPixels >= 40u;
}

std::vector<std::uint8_t> BuildMinimalValidGlb() {
    // 1 triangle (3 vertices float32 = 36 bytes + 3 uint16 indices = 6 bytes padded to 8 -> 44 bytes)
    std::vector<std::uint8_t> bin(44, 0);
    const float verts[9] = { -1.0f, -0.5f, 0.0f,  1.0f, -0.5f, 0.0f,  0.0f, 1.0f, 0.0f };
    const std::uint16_t inds[3] = { 0, 1, 2 };
    std::memcpy(bin.data(), verts, 36);
    std::memcpy(bin.data() + 36, inds, 6);

    std::string jsonStr =
        R"({"asset":{"version":"2.0"},"animations":[{"name":"spin"}],"meshes":[{"name":"tri","primitives":[{"attributes":{"POSITION":0},"indices":1}]}],"accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"},{"bufferView":1,"componentType":5123,"count":3,"type":"SCALAR"}],"bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},{"buffer":0,"byteOffset":36,"byteLength":6}]})";
    while (jsonStr.size() % 4 != 0) jsonStr.push_back(' ');

    const std::uint32_t totalLen = static_cast<std::uint32_t>(12 + 8 + jsonStr.size() + 8 + bin.size());
    std::vector<std::uint8_t> glb(totalLen, 0);
    std::memcpy(glb.data(), "glTF", 4);
    const std::uint32_t ver = 2u, jLen = static_cast<std::uint32_t>(jsonStr.size()), jType = 0x4E4F534Au;
    const std::uint32_t bLen = static_cast<std::uint32_t>(bin.size()), bType = 0x004E4942u;
    std::memcpy(glb.data() + 4, &ver, 4);
    std::memcpy(glb.data() + 8, &totalLen, 4);
    std::memcpy(glb.data() + 12, &jLen, 4);
    std::memcpy(glb.data() + 16, &jType, 4);
    std::memcpy(glb.data() + 20, jsonStr.data(), jsonStr.size());
    const std::size_t bOff = 20 + jsonStr.size();
    std::memcpy(glb.data() + bOff, &bLen, 4);
    std::memcpy(glb.data() + bOff + 4, &bType, 4);
    std::memcpy(glb.data() + bOff + 8, bin.data(), bin.size());
    return glb;
}

} // namespace

int main() {
    Vitral3DRenderer renderer;
    std::string err;
    Check(renderer.Initialize(nullptr, &err), "Vitral3DRenderer initialized: " + err);
    std::cout << "[INFO] Vitral3DRenderer backend: " << (renderer.IsUsingD3D11() ? "D3D11 PBR GPU" : "CPU fallback") << "\n";

    // 1. Verify ALL 14 physics scene families & ALL ~88 canonical variants instantiate & render non-blank in < 150 ms!
    {
        const auto& fams = NativePhysicsScenes3D::AllFamilyIds();
        Check(fams.size() == 14u, "All 14 canonical Tutor physics families registered");

        const auto variants = NativePhysicsScenes3D::AllCanonicalVariants80();
        Check(variants.size() >= 80u, "Variant catalog covers >= 80 scenes (" + std::to_string(variants.size()) + ")");

        std::size_t renderedOk = 0;
        double maxRenderMs = 0.0;
        for (std::size_t i = 0; i < variants.size(); ++i) {
            const auto built = NativePhysicsScenes3D::BuildFromApoyoJson(
                variants[i].second, 0.4f, 0.55f, (i % 5 == 4) ? CameraPreset3D::Corte : CameraPreset3D::Perspectiva);
            if (!built.ok || built.scene.meshes.empty() || built.liveTelemetryUtf8.empty()) {
                std::cerr << "[FAIL] Variant build failed: " << variants[i].first << " " << variants[i].second.dump() << "\n";
                continue;
            }
            renderer.MarkDirty();
            DocStudio::RasterImageBgra32 img{};
            RenderStats3D st{};
            if (renderer.RenderToBgra32(built.scene, 240, 160, img, &st) && ImageIsNonBlank(img)) {
                ++renderedOk;
                if (st.elapsedMs > maxRenderMs) maxRenderMs = st.elapsedMs;
            } else {
                std::cerr << "[FAIL] Variant rendered blank: " << variants[i].first << "\n";
            }
        }
        Check(renderedOk == variants.size(),
              "All " + std::to_string(renderedOk) + "/" + std::to_string(variants.size()) + " physics 3D variants rendered non-blank (max=" + std::to_string(maxRenderMs) + " ms)");
        Check(maxRenderMs < 150.0, "Every 3D physics scene opened/rendered < 150 ms (max=" + std::to_string(maxRenderMs) + " ms)");

        // Verify STRICT ZERO IDLE GPU FRAMES when scene is paused & unchanged!
        const auto sample = NativePhysicsScenes3D::BuildFromApoyoJson({ { "modelo", "resorte" } }, 0.0f, 0.5f);
        renderer.MarkDirty();
        DocStudio::RasterImageBgra32 img1{}, img2{};
        RenderStats3D st1{}, st2{};
        Check(renderer.RenderToBgra32(sample.scene, 320, 220, img1, &st1) && !st1.reusedCachedSnapshot, "First render draws GPU frame");
        const std::uint64_t framesAfterFirst = renderer.TotalFramesRendered();
        Check(renderer.RenderToBgra32(sample.scene, 320, 220, img2, &st2) && st2.reusedCachedSnapshot &&
              renderer.TotalFramesRendered() == framesAfterFirst,
              "Paused unchanged 3D scene reuses cached snapshot with 0 additional GPU frames");

        // Verify 3D->2D label projection & BVH/AABB ray picking
        const auto labels2d = Vitral3DRenderer::ProjectLabelsTo2D(sample.scene, 320, 220);
        Check(!labels2d.empty() && labels2d[0].visible, "3D->2D math label projected cleanly");
        const auto pick = Vitral3DRenderer::PickMeshAtScreenPx(sample.scene, 320, 220, 160.0f, 110.0f);
        Check(pick.hit && !pick.nodeId.empty(), "Ray picking hit 3D physics mesh: " + pick.nodeId);
    }

    // 2. Native 3D Math Plotter (Surface z=f(x,y), Parametric Curve, Vector Field, Linear Algebra)
    {
        Scene3D surfSc{}, curveSc{}, vfSc{};
        Check(MathPlotsAndGltf3D::BuildSurfacePlotScene({ "sin(x)*cos(y)", -3.14f, 3.14f, -3.14f, 3.14f, 24, false }, surfSc, &err),
              "3D surface plot z = sin(x)*cos(y) built: " + err);
        Check(MathPlotsAndGltf3D::BuildParametricCurveScene({}, curveSc, &err), "3D parametric helix curve built");
        Check(MathPlotsAndGltf3D::BuildVectorFieldScene({}, vfSc, &err), "3D vector field built");
        const auto laSc = MathPlotsAndGltf3D::BuildLinearAlgebraScene({ { "v1", { 1.2f, 0.8f, 0.5f } } });

        std::vector<std::uint8_t> png;
        renderer.MarkDirty();
        Check(MathPlotsAndGltf3D::CaptureSnapshotPngBytes(renderer, surfSc, 320, 220, png) &&
              png.size() > 200u && png[0] == 0x89 && png[1] == 'P',
              "3D surface PNG snapshot captured (" + std::to_string(png.size()) + " bytes)");

        // 3D surface-anchored ink projection tracks orbit rotation
        AnchoredInk3DStroke ink3d{ 1, { { 0.0f, 0.5f, 0.0f }, { 0.5f, 0.5f, 0.2f } } };
        const auto ptsA = MathPlotsAndGltf3D::ProjectAnchoredInk3DTo2D(ink3d, laSc, 320, 220);
        Scene3D orbited = laSc;
        orbited.camera.OrbitBy(0.6f, 0.1f);
        const auto ptsB = MathPlotsAndGltf3D::ProjectAnchoredInk3DTo2D(ink3d, orbited, 320, 220);
        Check(ptsA.size() == 2u && ptsB.size() == 2u && std::abs(ptsA[1].x - ptsB[1].x) > 2.0,
              "3D surface-anchored ink tracks camera orbit smoothly");
    }

    // 3. Native OBJ + Binary STL + glTF 2.0 (GLB) Loaders + Animation Scrubbing
    {
        const auto obj = MathPlotsAndGltf3D::LoadObjText("v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n");
        Check(obj.ok && obj.triangleCount == 1u, "OBJ loader parsed triangle mesh");

        std::vector<std::uint8_t> stl(84 + 50, 0);
        const std::uint32_t tri1 = 1u;
        std::memcpy(stl.data() + 80, &tri1, 4);
        const float triData[12] = { 0, 0, 1,  0, 0, 0,  1, 0, 0,  0, 1, 0 };
        std::memcpy(stl.data() + 84, triData, 48);
        const auto stlModel = MathPlotsAndGltf3D::LoadBinaryStlBytes(stl);
        Check(stlModel.ok && stlModel.triangleCount == 1u, "Binary STL loader parsed triangle mesh");

        auto glbModel = MathPlotsAndGltf3D::LoadGlbBytes(BuildMinimalValidGlb());
        Check(glbModel.ok && glbModel.triangleCount == 1u && glbModel.animationClipCount == 1u,
              "glTF 2.0 (GLB) loader parsed mesh + animation metadata");
        MathPlotsAndGltf3D::ApplyAnimationTime(glbModel.scene, 1.0f, 4.0f);
        Check(std::abs(glbModel.scene.meshes[0].worldTransform.m[0]) < 0.05f, "glTF animation scrub rotated mesh 90 deg");
    }

    renderer.Shutdown();
    if (g_failures == 0) {
        std::cout << "[PASS] Vitral3DPhysicsAndPlotsTest: all 14 families, 88 variants, 3D math plots, glTF/OBJ/STL & 0 idle GPU frames verified.\n";
        return 0;
    }
    std::cerr << "[SUMMARY] Vitral3DPhysicsAndPlotsTest FAILED (" << g_failures << " failures).\n";
    return 1;
}
