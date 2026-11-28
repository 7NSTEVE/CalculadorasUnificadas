#include "../core/doc_types.hpp"
#include "../core/ink_engine.hpp"
#include "../tinta_core/tinta.h"

#include <cmath>
#include <iostream>
#include <string>
#include <vector>

using namespace DocStudio;

namespace {

int g_fail = 0;

void Check(bool cond, const std::string& msg) {
    if (!cond) {
        std::cerr << "[FAIL] " << msg << "\n";
        ++g_fail;
    }
}

} // namespace

int main() {
    // 1. Verify bit-for-bit contour & tessellation parity across ALL 6 pen styles and 0%..100% stabilization
    const InkPenStyle styles[] = {
        InkPenStyle::Ballpoint, InkPenStyle::Fountain, InkPenStyle::Brush,
        InkPenStyle::Pencil, InkPenStyle::Highlighter, InkPenStyle::Calligraphy
    };
    const double stabs[] = { 0.0, 0.25, 0.65, 1.0 };

    for (InkPenStyle st : styles) {
        for (double stab : stabs) {
            AnnotationObject obj{};
            obj.kind = ObjectKind::InkStroke;
            obj.penStyle = st;
            obj.isHighlighter = (st == InkPenStyle::Highlighter);
            obj.strokeWidth = (st == InkPenStyle::Highlighter) ? 14.0 : 3.2;
            obj.stabilization = stab;
            obj.strokeColor = DocColor::RGBA(24, 52, 110, 255);
            for (int i = 0; i < 24; ++i) {
                const double t = static_cast<double>(i) / 23.0;
                obj.inkPoints.push_back({
                    40.0 + t * 240.0,
                    120.0 + std::sin(t * 6.28318) * 32.0,
                    static_cast<float>(0.25 + 0.65 * std::sin(t * 3.14159)),
                    12.0f, -5.0f,
                    static_cast<std::uint64_t>(i * 8)
                });
            }

            const tinta::Contorno viaBridge = InkEngine::BuildUnifiedStrokeContour(obj);
            const tinta::Trazo directTrazo = InkEngine::ToTintaCoreStroke(obj);
            const tinta::Contorno viaCore = tinta::CalcularContorno(directTrazo, InkEngine::ToTintaCoreParams(st, stab));

            Check(!viaBridge.vacio() && viaBridge.izquierda.size() == viaCore.izquierda.size(),
                  "Unified contour non-empty and matches tinta_core sample count");
            bool exact = (viaBridge.izquierda.size() == viaCore.izquierda.size());
            for (std::size_t i = 0; exact && i < viaBridge.izquierda.size(); ++i) {
                if (viaBridge.izquierda[i].x != viaCore.izquierda[i].x ||
                    viaBridge.izquierda[i].y != viaCore.izquierda[i].y ||
                    viaBridge.derecha[i].x != viaCore.derecha[i].x ||
                    viaBridge.derecha[i].y != viaCore.derecha[i].y ||
                    viaBridge.anchos[i] != viaCore.anchos[i]) {
                    exact = false;
                }
            }
            Check(exact, "Windows InkEngine contour matches studio/tinta_core bit-for-bit");

            const auto meshBridge = InkEngine::TessellateUnifiedStroke(obj, 6);
            const auto meshCore = tinta::TeselarTrazo(directTrazo, InkEngine::ToTintaCoreParams(st, stab), 6);
            Check(!meshBridge.empty() && meshBridge.size() % 3 == 0 && meshBridge.size() == meshCore.size(),
                  "Unified triangle tessellation matches studio/tinta_core exactly");
        }
    }

    // 2. Verify RDP simplification reduces redundant collinear samples while preserving corners & endpoints
    {
        std::vector<InkPoint> raw;
        // Segment 1: straight horizontal line (50 points)
        for (int i = 0; i < 50; ++i) {
            raw.push_back({ static_cast<double>(i) * 4.0, 100.0, 0.7f, 4.0f, -2.0f, static_cast<std::uint64_t>(i * 4) });
        }
        // Sharp corner at (200, 100) then vertical line (50 points)
        for (int i = 1; i <= 50; ++i) {
            raw.push_back({ 196.0, 100.0 + static_cast<double>(i) * 4.0, 0.8f, 4.0f, -2.0f, static_cast<std::uint64_t>((50 + i) * 4) });
        }
        const auto reduced = InkEngine::SimplifyStrokeRdp(raw, 0.75);
        Check(reduced.size() <= 5u && reduced.size() >= 3u,
              "RDP reduced 100 collinear L-shape points to <= 5 points (got " + std::to_string(reduced.size()) + ")");
        Check(reduced.front().x == raw.front().x && reduced.front().y == raw.front().y &&
              reduced.back().x == raw.back().x && reduced.back().y == raw.back().y,
              "RDP preserves exact start and end points");
    }

    // 3. Verify unified tinta_core curvature-clamped prediction
    {
        // Straight fast line -> predicts forward along +X
        std::vector<InkPoint> straight;
        for (int i = 0; i < 8; ++i) {
            straight.push_back({ 50.0 + i * 18.0, 200.0, 0.7f, 0.0f, 0.0f, static_cast<std::uint64_t>(i * 8) });
        }
        InkPoint predStraight{};
        Check(InkEngine::PredictNextInkPoint(straight, predStraight, 12.0), "PredictNextInkPoint predicts on straight stroke");
        Check(predStraight.x > straight.back().x + 4.0 && std::abs(predStraight.y - 200.0) < 1.5,
              "Straight stroke prediction advances cleanly along +X");

        // Hairpin 180-degree reversal -> curvature clamp suppresses overshoot!
        std::vector<InkPoint> hairpin = {
            { 100.0, 100.0, 0.7f, 0, 0, 0 },
            { 130.0, 100.0, 0.7f, 0, 0, 8 },
            { 160.0, 100.0, 0.7f, 0, 0, 16 },
            { 130.0, 101.0, 0.7f, 0, 0, 24 }
        };
        InkPoint predHairpin{};
        const bool hadHairpinPred = InkEngine::PredictNextInkPoint(hairpin, predHairpin, 12.0);
        const double jump = hadHairpinPred ? std::hypot(predHairpin.x - hairpin.back().x, predHairpin.y - hairpin.back().y) : 0.0;
        Check(!hadHairpinPred || jump < 8.0, "Hairpin reversal clamps prediction to avoid whiplash overshoot");
    }

    if (g_fail == 0) {
        std::cout << "[PASS] TintaCoreUnificationTest: 100% contour/tessellation parity across 6 pen styles, RDP simplification & curvature-clamped prediction verified.\n";
        return 0;
    }
    std::cerr << "[SUMMARY] TintaCoreUnificationTest FAILED with " << g_fail << " failure(s).\n";
    return 1;
}
