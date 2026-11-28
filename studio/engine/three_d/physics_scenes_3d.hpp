#pragma once

#include "vitral_3d_renderer.hpp"

#include <nlohmann/json.hpp>

#include <string>
#include <vector>

namespace Vitral::ThreeD {

// ============================================================================
// Phase 4-3D: Native C++23 Port of ALL 14 Physics 3D Scene Families (~80 Variants)
// Replaces Three.js / WebView2 in Tutor while preserving 100% compatibility
// with existing `apoyo.modelo` + `apoyo.parametros` JSON from Python banks!
// ============================================================================

struct MiniGraphPoint2D {
    float x = 0.0f;
    float y = 0.0f;
    std::string labelUtf8;
};

struct BuiltPhysicsScene3D {
    bool ok = false;
    std::string familyIdUtf8;
    std::string variantIdUtf8;
    Scene3D scene;
    std::string liveTelemetryUtf8; // 1-line live physical readout (accessible + visual)
    std::string controlLabelEs;    // Slider caption matching visor_escena_3d.js
    std::vector<MiniGraphPoint2D> coupledMiniGraph; // Live p-V cycle or K+U energy bars
};

class NativePhysicsScenes3D {
public:
    // Lists all 14 canonical families:
    // resorte, pendulo, cuerda, sonido, compuerta, flotacion, tuberia,
    // manometro, tension, solido, piston, dilatacion, calor, radiacion
    static const std::vector<std::string>& AllFamilyIds();

    // Returns the full ~80-variant catalog (family + variant/mode parameter JSON) for exhaustive testing
    static std::vector<std::pair<std::string, nlohmann::json>> AllCanonicalVariants80();

    static bool SupportsFamily(const std::string& modeloUtf8);

    // Builds the exact native 3D scene from `apoyoJson` (compatible with tutor_runtime/fisica3)
    // at normalized time/parameter `tSec` and interactive slice/portion `porcion` in [0..1].
    static BuiltPhysicsScene3D BuildFromApoyoJson(
        const nlohmann::json& apoyoJson,
        float tSec = 0.0f,
        float porcion = 0.5f,
        CameraPreset3D cameraPreset = CameraPreset3D::Perspectiva);
};

} // namespace Vitral::ThreeD
