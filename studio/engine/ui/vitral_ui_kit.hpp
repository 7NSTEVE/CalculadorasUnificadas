#pragma once

#include "../../app_core/agent_parity_bridge.hpp"
#include "../../core/doc_types.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace Vitral::Ui {

// ============================================================================
// Phase 5: Vitral Native UI Kit (HIG + Functional Translucent Materials)
//   - Porcelana Claro default + Dark + WCAG AAA High Contrast (7:1)
//   - 4 pt grid + concentric radii + 250-icon monochromatic vector set
//   - Structural Persona-Agent Parity: every interactive control MUST bind to
//     a valid RegistroComandos ID or RegistroAjustes key!
//   - Zero AI-slop anti-patterns (validated programmatically by VitralUiDesignAuditTest)
// ============================================================================

enum class ThemeMode : std::uint8_t {
    PorcelanaClaro = 0,
    OscuroCalibrado = 1,
    AltoContrasteAAA = 2
};

struct RgbaColor {
    std::uint8_t r = 0, g = 0, b = 0, a = 255;

    // WCAG 2.1 relative luminance & contrast ratio calculator
    double RelativeLuminance() const noexcept;
    static double ContrastRatio(RgbaColor fg, RgbaColor bg) noexcept;
};

struct ThemeTokens {
    ThemeMode mode = ThemeMode::PorcelanaClaro;
    RgbaColor canvasBg{};
    RgbaColor paperBg{};
    RgbaColor chromeGlassBg{};
    RgbaColor textPrimary{};
    RgbaColor textSecondary{};
    RgbaColor accentPrimary{};
    RgbaColor hairlineBorder{};
    RgbaColor semanticData{};
    RgbaColor semanticAsk{};
    float glassBackdropOpacity = 0.84f;
    float baseGridPt = 4.0f;
    float outerRadiusPt = 12.0f;
    float innerPaddingPt = 4.0f;
    float innerRadiusPt = 8.0f; // Concentric: max(2, outerRadiusPt - innerPaddingPt)
};

ThemeTokens BuildThemeTokens(ThemeMode mode, bool reduceTransparency = false) noexcept;

enum class UiNodeKind : std::uint8_t {
    WindowRoot = 0,
    Surface = 1,
    Toolbar = 2,
    Inspector = 3,
    Panel = 4,
    Button = 5,
    Toggle = 6,
    Slider = 7,
    TextInput = 8,
    MenuItem = 9,
    Tab = 10,
    CanvasViewport = 11,
    EdgeTab = 12,
    Label = 13
};

struct UiRect {
    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;
    float h = 0.0f;
};

struct UiNode {
    std::string nodeId;
    UiNodeKind kind = UiNodeKind::Panel;
    std::string labelEs;
    std::string labelEn;
    std::string iconId;          // Key into VitralVectorIconCatalog (zero emojis!)
    std::string boundCommandId;  // Required for Button/MenuItem/EdgeTab/Tab
    std::string boundSettingKey; // Required for Toggle/Slider/TextInput bound to settings
    std::string shortcutHint;
    UiRect rect{};
    float cornerRadiusPt = 8.0f;
    bool visible = true;
    bool enabled = true;
    bool interactive = false;
    bool isCardContainer = false;
    bool toggleState = false;
    double sliderValue = 0.0;
    double sliderMin = 0.0;
    double sliderMax = 1.0;
    std::vector<std::shared_ptr<UiNode>> children;
};

// Monochromatic 250-icon vector path catalog (1.5 pt stroke, zero emojis)
struct VectorIconDef {
    std::string id;
    std::string category;
    std::string svgPathD; // Pure geometric vector path data
};

class VitralVectorIconCatalog {
public:
    static const std::vector<VectorIconDef>& AllIcons(); // >= 250 crisp vector icons
    static const VectorIconDef* Find(const std::string& id);
};

// Complete 6-Surface Vitral Shell + Contextual Bar + 4-Casio Edge Tab + On-Demand Hoy/Inbox
enum class ActiveSurface : std::uint8_t {
    Biblioteca = 0,
    Editor = 1,
    Buscar = 2,
    Estudiar = 3,
    Compartir = 4,
    Ajustes = 5
};

struct DesignAuditReport {
    bool passed = false;
    std::size_t totalNodes = 0;
    std::size_t interactiveNodes = 0;
    std::size_t unboundInteractiveViolations = 0;
    std::size_t emojiViolations = 0;
    std::size_t bannedJargonViolations = 0;
    std::size_t nestedCardInCardViolations = 0;
    std::size_t contrastViolations = 0;
    std::size_t nonGridSpacingViolations = 0;
    std::vector<std::string> messages;
};

class VitralShell {
public:
    explicit VitralShell(CuadernU::Core::PuenteParidadAgente& bridge);

    void SetTheme(ThemeMode mode, bool reduceTransparency = false);
    const ThemeTokens& Theme() const noexcept { return theme_; }

    void SetActiveSurface(ActiveSurface surf);
    ActiveSurface CurrentSurface() const noexcept { return activeSurface_; }

    void SetDpiScale(float dpiScale) noexcept; // PerMonitorV2 1.0 .. 3.0 (4K)
    float DpiScale() const noexcept { return dpiScale_; }

    void Layout(float windowWidthPt, float windowHeightPt);

    // Invokes any interactive node directly through PuenteParidadAgente (same codepath for human, UIA & AI!)
    CuadernU::Core::ResultadoComando InvokeNode(
        const std::string& nodeId,
        const nlohmann::json& args = nlohmann::json::object(),
        const CuadernU::Core::IdentidadAgente& actor = CuadernU::Core::IdentidadAgente::UsuarioLocal(true));

    std::shared_ptr<UiNode> Root() const noexcept { return root_; }
    std::shared_ptr<UiNode> FindNodeById(const std::string& nodeId) const;
    std::shared_ptr<UiNode> FindNodeByCommandId(const std::string& commandId) const;
    std::vector<std::shared_ptr<UiNode>> CollectAllInteractiveNodes() const;

    // Audits the entire UI tree against all 18 HIG / Anti-AI-slop rules + Parity coverage!
    DesignAuditReport RunDesignAndParityAudit() const;

    // Zero idle frames tracking (incremented only if a tick renders while !dirty_)
    bool RenderFrameIfDirty() noexcept {
        if (!dirty_) return false;
        ++renderedFrames_;
        dirty_ = false;
        return true;
    }
    void MarkDirty() noexcept { dirty_ = true; }
    std::uint64_t RenderedFrames() const noexcept { return renderedFrames_; }
    std::uint64_t IdleFramesRendered() const noexcept { return idleFramesRendered_; }

private:
    CuadernU::Core::PuenteParidadAgente& bridge_;
    ThemeTokens theme_;
    ActiveSurface activeSurface_ = ActiveSurface::Editor;
    float dpiScale_ = 1.0f;
    bool dirty_ = true;
    std::uint64_t renderedFrames_ = 0;
    std::uint64_t idleFramesRendered_ = 0;
    std::shared_ptr<UiNode> root_;

    void BuildCompleteShellTree();
};

} // namespace Vitral::Ui
