#include "math_plots_and_gltf_3d.hpp"
#include "../../bridge/calc_bridge.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <sstream>

using json = nlohmann::json;

namespace Vitral::ThreeD {

namespace {

Vec4 ElevationColor(float t) noexcept {
    t = std::clamp(t, 0.0f, 1.0f);
    // Clean scientific viridis-inspired perceptual ramp (no neon gamer aesthetics!)
    if (t < 0.5f) {
        const float u = t * 2.0f;
        return { 0.16f + 0.08f * u, 0.34f + 0.34f * u, 0.68f - 0.12f * u, 1.0f };
    }
    const float u = (t - 0.5f) * 2.0f;
    return { 0.24f + 0.68f * u, 0.68f + 0.14f * u, 0.56f - 0.36f * u, 1.0f };
}

DocStudio::Cas::QuantityValue MakeScalarQty(double v) noexcept {
    DocStudio::Cas::QuantityValue q{};
    q.value = { v, 0.0 };
    return q;
}

} // namespace

bool MathPlotsAndGltf3D::BuildSurfacePlotScene(const SurfacePlot3DOptions& opts, Scene3D& outScene, std::string* outErr) {
    outScene.Clear();
    outScene.titleUtf8 = "Superficie z = " + opts.exprZofXYUtf8;
    outScene.camera.ApplyPreset(CameraPreset3D::Perspectiva);

    const int N = std::clamp(opts.gridResolution, 4, 96);
    std::vector<float> zVals(static_cast<std::size_t>((N + 1) * (N + 1)), 0.0f);
    float zMin = 1e9f, zMax = -1e9f;

    DocStudio::Cas::SymbolEnv env;
    for (int iy = 0; iy <= N; ++iy) {
        const float fy = opts.yMin + (opts.yMax - opts.yMin) * (static_cast<float>(iy) / N);
        env["y"] = MakeScalarQty(fy);
        for (int ix = 0; ix <= N; ++ix) {
            const float fx = opts.xMin + (opts.xMax - opts.xMin) * (static_cast<float>(ix) / N);
            env["x"] = MakeScalarQty(fx);
            const auto r = DocStudio::Cas::EvaluateExpression(opts.exprZofXYUtf8, env);
            if (!r.ok) {
                if (outErr) *outErr = r.errorUtf8;
                return false;
            }
            const float fz = static_cast<float>(r.result.value.real());
            zVals[static_cast<std::size_t>(iy * (N + 1) + ix)] = fz;
            zMin = (std::min)(zMin, fz);
            zMax = (std::max)(zMax, fz);
        }
    }

    const float zSpan = (std::max)(1e-4f, zMax - zMin);
    const float xSpan = (std::max)(1e-4f, opts.xMax - opts.xMin);
    const float ySpan = (std::max)(1e-4f, opts.yMax - opts.yMin);

    MeshNode3D surf{};
    surf.nodeId = "surface_plot";
    surf.displayLabelUtf8 = "z = " + opts.exprZofXYUtf8;
    surf.material.baseColor = { 1, 1, 1, 1 };
    surf.material.doubleSided = true;
    surf.material.wireframe = opts.wireframe;
    surf.material.roughness = 0.45f;

    surf.vertices.reserve(static_cast<std::size_t>((N + 1) * (N + 1)));
    for (int iy = 0; iy <= N; ++iy) {
        for (int ix = 0; ix <= N; ++ix) {
            const float u = static_cast<float>(ix) / N;
            const float v = static_cast<float>(iy) / N;
            const float fz = zVals[static_cast<std::size_t>(iy * (N + 1) + ix)];
            const float tCol = (fz - zMin) / zSpan;
            const float px = (u - 0.5f) * 3.4f;
            const float pz = (v - 0.5f) * 3.4f;
            const float py = (tCol - 0.5f) * 1.8f;

            // Finite-difference surface normal
            const int ixL = (std::max)(0, ix - 1), ixR = (std::min)(N, ix + 1);
            const int iyD = (std::max)(0, iy - 1), iyU = (std::min)(N, iy + 1);
            const float dzdx = (zVals[static_cast<std::size_t>(iy * (N + 1) + ixR)] - zVals[static_cast<std::size_t>(iy * (N + 1) + ixL)]) / (xSpan / N * (ixR - ixL));
            const float dzdy = (zVals[static_cast<std::size_t>(iyU * (N + 1) + ix)] - zVals[static_cast<std::size_t>(iyD * (N + 1) + ix)]) / (ySpan / N * (iyU - iyD));
            Vec3 nrm{ -dzdx, 1.0f, -dzdy };
            const float nl = std::sqrt(nrm.x * nrm.x + nrm.y * nrm.y + nrm.z * nrm.z);
            if (nl > 1e-6f) nrm = nrm / nl;

            surf.vertices.push_back({ { px, py, pz }, nrm, u, v, ElevationColor(tCol) });
        }
    }
    const int stride = N + 1;
    for (int iy = 0; iy < N; ++iy) {
        for (int ix = 0; ix < N; ++ix) {
            const auto a = static_cast<std::uint32_t>(iy * stride + ix);
            const auto b = a + static_cast<std::uint32_t>(stride);
            surf.indices.insert(surf.indices.end(), { a, b, a + 1, a + 1, b, b + 1 });
        }
    }
    outScene.AddMesh(std::move(surf));
    outScene.labels.push_back({ "lbl_surf", { 0.0f, 1.2f, 0.0f }, "z = " + opts.exprZofXYUtf8, "dato" });
    return true;
}

bool MathPlotsAndGltf3D::BuildParametricCurveScene(const ParametricCurve3DOptions& opts, Scene3D& outScene, std::string* outErr) {
    outScene.Clear();
    outScene.titleUtf8 = "Curva parametrica 3D";
    outScene.camera.ApplyPreset(CameraPreset3D::Perspectiva);

    const int S = std::clamp(opts.samples, 8, 512);
    std::vector<Vec3> path;
    path.reserve(static_cast<std::size_t>(S + 1));
    DocStudio::Cas::SymbolEnv env;
    for (int i = 0; i <= S; ++i) {
        const float t = opts.tMin + (opts.tMax - opts.tMin) * (static_cast<float>(i) / S);
        env["t"] = MakeScalarQty(t);
        const auto rx = DocStudio::Cas::EvaluateExpression(opts.exprXUtf8, env);
        const auto ry = DocStudio::Cas::EvaluateExpression(opts.exprYUtf8, env);
        const auto rz = DocStudio::Cas::EvaluateExpression(opts.exprZUtf8, env);
        if (!rx.ok || !ry.ok || !rz.ok) {
            if (outErr) *outErr = "Error evaluando curva parametrica 3D.";
            return false;
        }
        path.push_back({
            static_cast<float>(rx.result.value.real()),
            static_cast<float>(ry.result.value.real()),
            static_cast<float>(rz.result.value.real())
        });
    }
    PbrMaterial3D mat{ { 0.14f, 0.46f, 0.88f, 1.0f }, 0.25f, 0.35f };
    outScene.AddMesh(Primitives::BuildTubeAlongCurve("param_curve_3d", path, opts.tubeRadius, 10, mat));
    return true;
}

bool MathPlotsAndGltf3D::BuildVectorFieldScene(const VectorField3DOptions& opts, Scene3D& outScene, std::string* outErr) {
    outScene.Clear();
    outScene.titleUtf8 = "Campo vectorial 3D";
    outScene.camera.ApplyPreset(CameraPreset3D::Perspectiva);

    const int G = std::clamp(opts.gridPerAxis, 2, 8);
    PbrMaterial3D mat{ { 0.88f, 0.44f, 0.14f, 1.0f }, 0.12f, 0.42f };
    DocStudio::Cas::SymbolEnv env;
    int idx = 0;
    for (int ix = 0; ix < G; ++ix) {
        const float x = -opts.extent + (2.0f * opts.extent * ix) / (G - 1);
        env["x"] = MakeScalarQty(x);
        for (int iy = 0; iy < G; ++iy) {
            const float y = -opts.extent + (2.0f * opts.extent * iy) / (G - 1);
            env["y"] = MakeScalarQty(y);
            for (int iz = 0; iz < G; ++iz) {
                const float z = -opts.extent + (2.0f * opts.extent * iz) / (G - 1);
                env["z"] = MakeScalarQty(z);
                const auto fx = DocStudio::Cas::EvaluateExpression(opts.exprFxUtf8, env);
                const auto fy = DocStudio::Cas::EvaluateExpression(opts.exprFyUtf8, env);
                const auto fz = DocStudio::Cas::EvaluateExpression(opts.exprFzUtf8, env);
                if (!fx.ok || !fy.ok || !fz.ok) {
                    if (outErr) *outErr = "Error evaluando campo vectorial.";
                    return false;
                }
                Vec3 v{ static_cast<float>(fx.result.value.real()), static_cast<float>(fy.result.value.real()), static_cast<float>(fz.result.value.real()) };
                const float mag = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
                if (mag > 1e-4f) {
                    const float len = std::min(0.65f, 0.25f + mag * 0.15f);
                    outScene.AddMesh(Primitives::BuildArrow3D("vf_" + std::to_string(idx++), { x, y, z }, Vec3{ x, y, z } + (v / mag) * len, 0.025f, mat));
                }
            }
        }
    }
    return true;
}

Scene3D MathPlotsAndGltf3D::BuildLinearAlgebraScene(const std::vector<std::pair<std::string, Vec3>>& namedVectors) {
    Scene3D sc{};
    sc.titleUtf8 = "Algebra lineal 3D";
    sc.camera.ApplyPreset(CameraPreset3D::Perspectiva);
    // Reference axes X, Y, Z
    sc.AddMesh(Primitives::BuildArrow3D("axis_x", { 0, 0, 0 }, { 2.0f, 0, 0 }, 0.02f, { { 0.82f, 0.24f, 0.24f, 1 }, 0.1f, 0.5f }));
    sc.AddMesh(Primitives::BuildArrow3D("axis_y", { 0, 0, 0 }, { 0, 2.0f, 0 }, 0.02f, { { 0.18f, 0.64f, 0.36f, 1 }, 0.1f, 0.5f }));
    sc.AddMesh(Primitives::BuildArrow3D("axis_z", { 0, 0, 0 }, { 0, 0, 2.0f }, 0.02f, { { 0.16f, 0.46f, 0.88f, 1 }, 0.1f, 0.5f }));
    for (std::size_t i = 0; i < namedVectors.size(); ++i) {
        const auto& nv = namedVectors[i];
        sc.AddMesh(Primitives::BuildArrow3D("vec_" + std::to_string(i), { 0, 0, 0 }, nv.second, 0.042f, { { 0.56f, 0.30f, 0.84f, 1 }, 0.15f, 0.4f }));
        sc.labels.push_back({ "lbl_v_" + std::to_string(i), nv.second, nv.first, "piden" });
    }
    return sc;
}

LoadedModel3D MathPlotsAndGltf3D::LoadObjText(const std::string& objTextUtf8) {
    LoadedModel3D out{};
    out.formatUtf8 = "OBJ";
    std::vector<Vec3> positions;
    MeshNode3D node{};
    node.nodeId = "obj_mesh";
    node.material = { { 0.68f, 0.72f, 0.78f, 1.0f }, 0.2f, 0.45f };

    std::istringstream iss(objTextUtf8);
    std::string line;
    while (std::getline(iss, line)) {
        if (line.size() < 2) continue;
        if (line[0] == 'v' && line[1] == ' ') {
            std::istringstream ls(line.substr(2));
            Vec3 p{};
            if (ls >> p.x >> p.y >> p.z) positions.push_back(p);
        } else if (line[0] == 'f' && line[1] == ' ') {
            std::istringstream ls(line.substr(2));
            std::vector<std::uint32_t> face;
            std::string tok;
            while (ls >> tok) {
                const std::size_t slash = tok.find('/');
                const int idx = std::stoi(slash == std::string::npos ? tok : tok.substr(0, slash));
                if (idx > 0 && static_cast<std::size_t>(idx) <= positions.size()) {
                    face.push_back(static_cast<std::uint32_t>(idx - 1));
                }
            }
            for (std::size_t i = 1; i + 1 < face.size(); ++i) {
                const Vec3 p0 = positions[face[0]], p1 = positions[face[i]], p2 = positions[face[i + 1]];
                const Vec3 e1 = p1 - p0, e2 = p2 - p0;
                Vec3 n{ e1.y * e2.z - e1.z * e2.y, e1.z * e2.x - e1.x * e2.z, e1.x * e2.y - e1.y * e2.x };
                const float l = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
                if (l > 1e-6f) n = n / l; else n = { 0, 1, 0 };
                const auto base = static_cast<std::uint32_t>(node.vertices.size());
                node.vertices.push_back({ p0, n, 0, 0, { 1, 1, 1, 1 } });
                node.vertices.push_back({ p1, n, 1, 0, { 1, 1, 1, 1 } });
                node.vertices.push_back({ p2, n, 0, 1, { 1, 1, 1, 1 } });
                node.indices.insert(node.indices.end(), { base, base + 1, base + 2 });
            }
        }
    }
    if (node.indices.empty()) {
        out.diagnosticUtf8 = "OBJ contains no valid triangles.";
        return out;
    }
    out.vertexCount = node.vertices.size();
    out.triangleCount = node.indices.size() / 3u;
    out.scene.titleUtf8 = "Modelo OBJ";
    out.scene.camera.ApplyPreset(CameraPreset3D::Perspectiva);
    out.scene.AddMesh(std::move(node));
    out.ok = true;
    return out;
}

LoadedModel3D MathPlotsAndGltf3D::LoadBinaryStlBytes(const std::vector<std::uint8_t>& stlBytes) {
    LoadedModel3D out{};
    out.formatUtf8 = "STL";
    if (stlBytes.size() < 84u) {
        out.diagnosticUtf8 = "Binary STL shorter than 84-byte header.";
        return out;
    }
    std::uint32_t triCount = 0;
    std::memcpy(&triCount, stlBytes.data() + 80, 4);
    if (stlBytes.size() < 84u + static_cast<std::size_t>(triCount) * 50u || triCount == 0u) {
        out.diagnosticUtf8 = "Binary STL truncated or empty.";
        return out;
    }

    MeshNode3D node{};
    node.nodeId = "stl_mesh";
    node.material = { { 0.56f, 0.64f, 0.74f, 1.0f }, 0.3f, 0.4f };
    for (std::uint32_t t = 0; t < triCount; ++t) {
        const std::uint8_t* ptr = stlBytes.data() + 84u + static_cast<std::size_t>(t) * 50u;
        float vals[12]{};
        std::memcpy(vals, ptr, 48);
        const Vec3 n{ vals[0], vals[1], vals[2] };
        const auto base = static_cast<std::uint32_t>(node.vertices.size());
        node.vertices.push_back({ { vals[3], vals[4], vals[5] }, n, 0, 0, { 1, 1, 1, 1 } });
        node.vertices.push_back({ { vals[6], vals[7], vals[8] }, n, 1, 0, { 1, 1, 1, 1 } });
        node.vertices.push_back({ { vals[9], vals[10], vals[11] }, n, 0, 1, { 1, 1, 1, 1 } });
        node.indices.insert(node.indices.end(), { base, base + 1, base + 2 });
    }
    out.vertexCount = node.vertices.size();
    out.triangleCount = triCount;
    out.scene.titleUtf8 = "Modelo STL";
    out.scene.camera.ApplyPreset(CameraPreset3D::Perspectiva);
    out.scene.AddMesh(std::move(node));
    out.ok = true;
    return out;
}

LoadedModel3D MathPlotsAndGltf3D::LoadGlbBytes(const std::vector<std::uint8_t>& glbBytes) {
    LoadedModel3D out{};
    out.formatUtf8 = "GLB";
    // GLB 2.0 header: magic "glTF" (0x46546C67), version 2, total length
    if (glbBytes.size() < 28u || std::memcmp(glbBytes.data(), "glTF", 4) != 0) {
        out.diagnosticUtf8 = "Invalid GLB magic header.";
        return out;
    }
    std::uint32_t version = 0, jsonLen = 0, jsonType = 0;
    std::memcpy(&version, glbBytes.data() + 4, 4);
    std::memcpy(&jsonLen, glbBytes.data() + 12, 4);
    std::memcpy(&jsonType, glbBytes.data() + 16, 4);
    if (version != 2u || jsonType != 0x4E4F534Au || 20u + jsonLen > glbBytes.size()) {
        out.diagnosticUtf8 = "Unsupported GLB version or truncated JSON chunk.";
        return out;
    }

    const std::string jsonText(reinterpret_cast<const char*>(glbBytes.data() + 20), jsonLen);
    json root;
    try {
        root = json::parse(jsonText);
    } catch (const std::exception& ex) {
        out.diagnosticUtf8 = std::string("Malformed glTF JSON: ") + ex.what();
        return out;
    }

    // Locate optional BIN chunk (0x004E4942)
    const std::uint8_t* binData = nullptr;
    std::size_t binSize = 0;
    const std::size_t binHeaderOff = 20u + jsonLen;
    if (binHeaderOff + 8u <= glbBytes.size()) {
        std::uint32_t bLen = 0, bType = 0;
        std::memcpy(&bLen, glbBytes.data() + binHeaderOff, 4);
        std::memcpy(&bType, glbBytes.data() + binHeaderOff + 4, 4);
        if (bType == 0x004E4942u && binHeaderOff + 8u + bLen <= glbBytes.size()) {
            binData = glbBytes.data() + binHeaderOff + 8u;
            binSize = bLen;
        }
    }

    if (root.contains("animations") && root["animations"].is_array()) {
        out.animationClipCount = root["animations"].size();
        out.animationDurationSec = 4.0f;
    }

    // Extract POSITION float32 accessor + optional uint16/uint32 indices from GLB BIN chunk
    if (binData && root.contains("meshes") && root["meshes"].is_array() &&
        root.contains("accessors") && root.contains("bufferViews")) {
        const auto& accessors = root["accessors"];
        const auto& views = root["bufferViews"];
        for (std::size_t mIdx = 0; mIdx < root["meshes"].size(); ++mIdx) {
            const auto& meshJ = root["meshes"][mIdx];
            if (!meshJ.contains("primitives") || !meshJ["primitives"].is_array()) continue;
            for (const auto& prim : meshJ["primitives"]) {
                if (!prim.contains("attributes") || !prim["attributes"].contains("POSITION")) continue;
                const std::size_t posAccIdx = prim["attributes"]["POSITION"].get<std::size_t>();
                if (posAccIdx >= accessors.size()) continue;
                const auto& posAcc = accessors[posAccIdx];
                const std::size_t posBvIdx = posAcc.value("bufferView", std::size_t{ 0 });
                const std::size_t count = posAcc.value("count", std::size_t{ 0 });
                if (posBvIdx >= views.size() || count == 0u) continue;
                const std::size_t byteOffset = views[posBvIdx].value("byteOffset", std::size_t{ 0 }) + posAcc.value("byteOffset", std::size_t{ 0 });
                if (byteOffset + count * 12u > binSize) continue;

                MeshNode3D node{};
                node.nodeId = meshJ.value("name", "gltf_mesh_" + std::to_string(mIdx));
                node.material = { { 0.24f, 0.56f, 0.86f, 1.0f }, 0.2f, 0.42f };
                node.vertices.reserve(count);
                for (std::size_t v = 0; v < count; ++v) {
                    float p[3]{};
                    std::memcpy(p, binData + byteOffset + v * 12u, 12u);
                    node.vertices.push_back({ { p[0], p[1], p[2] }, { 0, 1, 0 }, 0, 0, { 1, 1, 1, 1 } });
                }

                if (prim.contains("indices")) {
                    const std::size_t iAccIdx = prim["indices"].get<std::size_t>();
                    if (iAccIdx < accessors.size()) {
                        const auto& iAcc = accessors[iAccIdx];
                        const std::size_t iBvIdx = iAcc.value("bufferView", std::size_t{ 0 });
                        const std::size_t iCount = iAcc.value("count", std::size_t{ 0 });
                        const int compType = iAcc.value("componentType", 5123);
                        const std::size_t iOff = views[iBvIdx].value("byteOffset", std::size_t{ 0 }) + iAcc.value("byteOffset", std::size_t{ 0 });
                        if (compType == 5123 && iOff + iCount * 2u <= binSize) { // UNSIGNED_SHORT
                            for (std::size_t k = 0; k < iCount; ++k) {
                                std::uint16_t idx16 = 0;
                                std::memcpy(&idx16, binData + iOff + k * 2u, 2u);
                                node.indices.push_back(idx16);
                            }
                        } else if (compType == 5125 && iOff + iCount * 4u <= binSize) { // UNSIGNED_INT
                            for (std::size_t k = 0; k < iCount; ++k) {
                                std::uint32_t idx32 = 0;
                                std::memcpy(&idx32, binData + iOff + k * 4u, 4u);
                                node.indices.push_back(idx32);
                            }
                        }
                    }
                } else {
                    for (std::size_t k = 0; k < count; ++k) node.indices.push_back(static_cast<std::uint32_t>(k));
                }

                if (!node.indices.empty()) {
                    out.vertexCount += node.vertices.size();
                    out.triangleCount += node.indices.size() / 3u;
                    out.scene.AddMesh(std::move(node));
                }
            }
        }
    }

    out.scene.titleUtf8 = "Modelo glTF 2.0 (GLB)";
    out.scene.camera.ApplyPreset(CameraPreset3D::Perspectiva);
    out.ok = out.triangleCount > 0u;
    out.diagnosticUtf8 = out.ok ? "GLB 2.0 loaded cleanly." : "GLB contained no renderable primitives.";
    return out;
}

void MathPlotsAndGltf3D::ApplyAnimationTime(Scene3D& scene, float timeSec, float durationSec) {
    const float phase = (durationSec > 1e-4f) ? (std::fmod(timeSec, durationSec) / durationSec) : 0.0f;
    const float angle = phase * 6.2831853f;
    for (auto& mesh : scene.meshes) {
        mesh.worldTransform = Mat4::RotateY(angle);
        mesh.ComputeWorldBounds();
    }
}

std::vector<DocStudio::DocPoint> MathPlotsAndGltf3D::ProjectAnchoredInk3DTo2D(
    const AnchoredInk3DStroke& ink3D,
    const Scene3D& scene,
    int widthPx,
    int heightPx)
{
    std::vector<DocStudio::DocPoint> out;
    if (widthPx <= 0 || heightPx <= 0) return out;
    const float aspect = static_cast<float>(widthPx) / static_cast<float>(heightPx);
    const Mat4 vp = Mat4::Multiply(scene.camera.ProjectionMatrix(aspect), scene.camera.ViewMatrix());
    for (const auto& pt : ink3D.surfacePoints3D) {
        const Vec4 clip = vp.TransformVec4({ pt.x, pt.y, pt.z, 1.0f });
        if (clip.w > 0.05f) {
            out.push_back({
                (clip.x / clip.w * 0.5 + 0.5) * widthPx,
                (0.5 - clip.y / clip.w * 0.5) * heightPx
            });
        }
    }
    return out;
}

bool MathPlotsAndGltf3D::CaptureSnapshotPngBytes(
    Vitral3DRenderer& renderer,
    const Scene3D& scene,
    int widthPx,
    int heightPx,
    std::vector<std::uint8_t>& outPngBytes)
{
    DocStudio::RasterImageBgra32 bgra{};
    if (!renderer.RenderToBgra32(scene, widthPx, heightPx, bgra) || !bgra.Valid()) return false;
    // Convert BGRA -> RGBA and encode lossless PNG via pure C++ encoder
    std::vector<std::uint8_t> rgba(bgra.pixels.size());
    for (std::size_t i = 0; i + 3 < bgra.pixels.size(); i += 4u) {
        rgba[i + 0] = bgra.pixels[i + 2];
        rgba[i + 1] = bgra.pixels[i + 1];
        rgba[i + 2] = bgra.pixels[i + 0];
        rgba[i + 3] = bgra.pixels[i + 3];
    }
    outPngBytes = DocStudio::CalcBridge::EncodeRgbaToPng(bgra.width, bgra.height, rgba);
    return !outPngBytes.empty();
}

} // namespace Vitral::ThreeD
