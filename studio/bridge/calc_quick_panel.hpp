#pragma once

#include "calc_bridge.hpp"
#include "../core/command_stack.hpp"
#include "../core/doc_types.hpp"
#include "../core/document_model.hpp"

#include <array>
#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

namespace DocStudio::CalcBridge {

// ============================================================================
// 4.1-bis: Quick-Access 4-Casio Calculator Panel Controller
//   - Discreet show/hide edge tab (Alt+C), 0% CPU / 0 GPU frames when hidden
//   - 3 visual modes: DockedSidePanel | FloatingOverlay | EmbeddedCalcSessionCard
//   - Independent preserved state for all 4 Casio models:
//       0: fx-570LA X (Blanca)
//       1: fx-570VN PLUS (Gris)
//       2: fx-CG50 PRIZM
//       3: fx-991CW (Negra)
//   - 1-tap bidirectional bridge with DocumentModel canvas & reactive variables
// ============================================================================

enum class CalcPanelMode : std::uint8_t {
    DockedSidePanel = 0,
    FloatingOverlay = 1,
    EmbeddedCard = 2
};

enum class CalcDockSide : std::uint8_t {
    Right = 0,
    Left = 1
};

struct ModelSlotState {
    CasioModel model = CasioModel::Fx991Cw;
    std::string displayLabelEs;
    CalcSessionState session{};
    std::string currentInputUtf8;
    std::string lastResultUtf8;
    std::string lastLatexUtf8;
    std::vector<std::string> expressionHistory;
    std::vector<std::string> keyHistory;
};

class CalcQuickPanelController {
public:
    CalcQuickPanelController();

    // Visibility & HIG minimal edge-tab state (0% CPU / 0 FPS when hidden)
    bool IsVisible() const noexcept { return visible_; }
    void Show() noexcept;
    void Hide() noexcept;
    void Toggle() noexcept;

    double ActiveRenderFps() const noexcept { return visible_ ? 60.0 : 0.0; }
    bool ConsumesGpuOrCpuInIdle() const noexcept { return false; }
    double LastToggleLatencyMs() const noexcept { return lastToggleLatencyMs_; }

    // Panel mode, dock side & floating overlay opacity
    CalcPanelMode Mode() const noexcept { return mode_; }
    void SetMode(CalcPanelMode m) noexcept { mode_ = m; }
    CalcDockSide DockSide() const noexcept { return dockSide_; }
    void SetDockSide(CalcDockSide side) noexcept { dockSide_ = side; }
    double FloatingOpacity() const noexcept { return floatingOpacity_; }
    void SetFloatingOpacity(double alpha) noexcept;

    // 4-model switcher preserving 100% independent state per model
    CasioModel ActiveModel() const noexcept { return activeModel_; }
    bool SelectModel(CasioModel model) noexcept;
    bool SelectModelByName(const std::string& modelIdUtf8) noexcept;

    const ModelSlotState& ActiveSlot() const noexcept;
    const ModelSlotState& SlotFor(CasioModel model) const noexcept;
    const std::array<ModelSlotState, 4>& AllSlots() const noexcept { return slots_; }

    // Interactive keystroke & sequence execution (human + AI agent parity!)
    bool PressKey(const std::string& keyTokenUtf8, const Cas::SymbolEnv& env = {});
    bool ExecuteKeySequence(const std::string& sequenceUtf8, const Cas::SymbolEnv& env = {});
    bool EvaluateExpression(const std::string& exprUtf8, const Cas::SymbolEnv& env = {});

    // 1-tap bidirectional canvas bridge: Calculator -> Canvas & Canvas -> Calculator
    std::uint64_t PasteResult2DToDocument(
        DocumentModel& doc,
        CommandStack& cmdStack,
        ObjectTarget target,
        DocPoint pos = { 72.0, 96.0 }) const;

    std::uint64_t PasteKeySequenceToDocument(
        DocumentModel& doc,
        CommandStack& cmdStack,
        ObjectTarget target,
        DocPoint pos = { 72.0, 180.0 }) const;

    std::uint64_t EmbedLiveCalcCardToDocument(
        DocumentModel& doc,
        CommandStack& cmdStack,
        ObjectTarget target,
        DocRect bounds = { 72.0, 96.0, 340.0, 170.0 }) const;

    // Assigns last result to a named variable on the reactive canvas (e.g., "x = 12.5")
    std::uint64_t LinkResultAsVariableToDocument(
        DocumentModel& doc,
        CommandStack& cmdStack,
        ObjectTarget target,
        const std::string& varNameUtf8,
        DocPoint pos = { 72.0, 260.0 }) const;

    // Canvas -> Calculator: reads selected MathBlock / TextBox expression and loads key plan
    CasioKeystrokePlan SendObjectToCalculator(
        const AnnotationObject& obj,
        const Cas::SymbolEnv& env = {});

private:
    bool visible_ = false;
    CalcPanelMode mode_ = CalcPanelMode::DockedSidePanel;
    CalcDockSide dockSide_ = CalcDockSide::Right;
    double floatingOpacity_ = 0.94;
    double lastToggleLatencyMs_ = 0.0;
    CasioModel activeModel_ = CasioModel::Fx570LaX;
    std::array<ModelSlotState, 4> slots_;

    ModelSlotState& ActiveSlotMutable() noexcept;
};

} // namespace DocStudio::CalcBridge
