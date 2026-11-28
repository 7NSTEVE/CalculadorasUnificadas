#include "calc_quick_panel.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <sstream>

namespace DocStudio::CalcBridge {

namespace {

std::size_t SlotIndex(CasioModel m) noexcept {
    const auto idx = static_cast<std::size_t>(m);
    return (idx < 4u) ? idx : 0u;
}

std::string TrimCopy(const std::string& s) {
    std::size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    std::size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

} // namespace

CalcQuickPanelController::CalcQuickPanelController() {
    const struct InitSpec {
        CasioModel model;
        const char* id;
        const char* labelEs;
    } specs[4] = {
        { CasioModel::Fx570LaX,    "fx-570LA X",    "fx-570LA X (Blanca)" },
        { CasioModel::Fx570VnPlus, "fx-570VN PLUS", "fx-570VN PLUS (Gris)" },
        { CasioModel::FxCg50,      "fx-CG50",       "fx-CG50 PRIZM" },
        { CasioModel::Fx991Cw,     "fx-991CW",      "fx-991CW (Negra)" }
    };

    for (std::size_t i = 0; i < 4u; ++i) {
        slots_[i].model = specs[i].model;
        slots_[i].displayLabelEs = specs[i].labelEs;
        slots_[i].session.calcSessionIdUtf8 = std::string("quick_") + specs[i].id;
        slots_[i].session.modelIdUtf8 = specs[i].id;
        slots_[i].session.appModeUtf8 = "Calculate";
        slots_[i].session.unitAssumptionsUtf8 = "DEG; SI";
        slots_[i].session.shiftAlphaState.angleModeUtf8 = "DEG";
    }
}

void CalcQuickPanelController::Show() noexcept {
    const auto t0 = std::chrono::steady_clock::now();
    visible_ = true;
    lastToggleLatencyMs_ = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

void CalcQuickPanelController::Hide() noexcept {
    const auto t0 = std::chrono::steady_clock::now();
    visible_ = false;
    lastToggleLatencyMs_ = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

void CalcQuickPanelController::Toggle() noexcept {
    if (visible_) Hide();
    else Show();
}

void CalcQuickPanelController::SetFloatingOpacity(double alpha) noexcept {
    floatingOpacity_ = std::clamp(alpha, 0.35, 1.0);
}

bool CalcQuickPanelController::SelectModel(CasioModel model) noexcept {
    activeModel_ = model;
    return true;
}

bool CalcQuickPanelController::SelectModelByName(const std::string& modelIdUtf8) noexcept {
    std::string low;
    low.reserve(modelIdUtf8.size());
    for (unsigned char c : modelIdUtf8) low.push_back(static_cast<char>(std::tolower(c)));

    if (low.find("570la") != std::string::npos || low.find("blanca") != std::string::npos || low.find("991la") != std::string::npos) {
        activeModel_ = CasioModel::Fx570LaX;
        return true;
    }
    if (low.find("570vn") != std::string::npos || low.find("gris") != std::string::npos || low.find("es") != std::string::npos) {
        activeModel_ = CasioModel::Fx570VnPlus;
        return true;
    }
    if (low.find("cg50") != std::string::npos || low.find("prizm") != std::string::npos) {
        activeModel_ = CasioModel::FxCg50;
        return true;
    }
    if (low.find("991cw") != std::string::npos || low.find("negra") != std::string::npos || low.find("cw") != std::string::npos) {
        activeModel_ = CasioModel::Fx991Cw;
        return true;
    }
    return false;
}

const ModelSlotState& CalcQuickPanelController::ActiveSlot() const noexcept {
    return slots_[SlotIndex(activeModel_)];
}

const ModelSlotState& CalcQuickPanelController::SlotFor(CasioModel model) const noexcept {
    return slots_[SlotIndex(model)];
}

ModelSlotState& CalcQuickPanelController::ActiveSlotMutable() noexcept {
    return slots_[SlotIndex(activeModel_)];
}

bool CalcQuickPanelController::PressKey(const std::string& keyTokenUtf8, const Cas::SymbolEnv& env) {
    const std::string k = TrimCopy(keyTokenUtf8);
    if (k.empty()) return false;

    auto& slot = ActiveSlotMutable();
    slot.keyHistory.push_back(k);

    if (k == "AC" || k == "CLR") {
        slot.currentInputUtf8.clear();
        slot.lastResultUtf8.clear();
        slot.session.shiftAlphaState.shiftActive = false;
        slot.session.shiftAlphaState.alphaActive = false;
        return true;
    }
    if (k == "DEL" || k == "BS") {
        if (!slot.currentInputUtf8.empty()) slot.currentInputUtf8.pop_back();
        return true;
    }
    if (k == "SHIFT") {
        slot.session.shiftAlphaState.shiftActive = !slot.session.shiftAlphaState.shiftActive;
        slot.session.shiftAlphaState = NormalizeShiftAlphaState(slot.session.shiftAlphaState, slot.session.modelIdUtf8);
        return true;
    }
    if (k == "ALPHA") {
        slot.session.shiftAlphaState.alphaActive = !slot.session.shiftAlphaState.alphaActive;
        slot.session.shiftAlphaState = NormalizeShiftAlphaState(slot.session.shiftAlphaState, slot.session.modelIdUtf8);
        return true;
    }
    if (k == "=" || k == "EXE" || k == "OK") {
        if (slot.currentInputUtf8.empty()) return true;
        return EvaluateExpression(slot.currentInputUtf8, env);
    }

    // Append token into current input buffer
    if (k == "PI" || k == "pi") slot.currentInputUtf8 += "pi";
    else if (k == "SQRT") slot.currentInputUtf8 += "sqrt(";
    else if (k == "SIN") slot.currentInputUtf8 += "sin(";
    else if (k == "COS") slot.currentInputUtf8 += "cos(";
    else if (k == "TAN") slot.currentInputUtf8 += "tan(";
    else if (k == "LOG") slot.currentInputUtf8 += "log10(";
    else if (k == "LN") slot.currentInputUtf8 += "ln(";
    else if (k == "X2") slot.currentInputUtf8 += "^2";
    else if (k == "MUL" || k == "x" || k == "×") slot.currentInputUtf8 += "*";
    else if (k == "DIV" || k == "÷") slot.currentInputUtf8 += "/";
    else slot.currentInputUtf8 += k;

    slot.session.inputSequenceUtf8 = slot.currentInputUtf8;
    return true;
}

bool CalcQuickPanelController::ExecuteKeySequence(const std::string& sequenceUtf8, const Cas::SymbolEnv& env) {
    if (sequenceUtf8.empty()) return false;
    // Split by spaces or '>' arrows e.g. "2 + 3 * 4 EXE" or "2>3>+>="
    std::string normalized = sequenceUtf8;
    for (char& ch : normalized) {
        if (ch == ',' || ch == '>' || ch == ';') ch = ' ';
    }
    std::istringstream iss(normalized);
    std::string tok;
    bool any = false;
    while (iss >> tok) {
        any = PressKey(tok, env) || any;
    }
    return any;
}

bool CalcQuickPanelController::EvaluateExpression(const std::string& exprUtf8, const Cas::SymbolEnv& env) {
    const std::string clean = TrimCopy(exprUtf8);
    if (clean.empty()) return false;

    auto& slot = ActiveSlotMutable();
    slot.currentInputUtf8 = clean;

    const auto evalRes = Cas::EvaluateExpression(clean, env);
    if (!evalRes.ok) {
        slot.session.verificationStatus = VerificationStatus::EvaluationError;
        slot.session.verificationNoteUtf8 = evalRes.errorUtf8;
        return false;
    }

    slot.lastResultUtf8 = evalRes.formattedResultUtf8;
    slot.lastLatexUtf8 = ExpressionToLatexUtf8(clean, evalRes.formattedResultUtf8);
    slot.expressionHistory.push_back(clean + " = " + evalRes.formattedResultUtf8);

    slot.session.formulaSourceUtf8 = clean;
    slot.session.inputSequenceUtf8 = clean;
    slot.session.resultUtf8 = evalRes.formattedResultUtf8;
    slot.session.latexUtf8 = slot.lastLatexUtf8;
    slot.session.verificationStatus = VerificationStatus::VerifiedCasMatch;
    slot.session.verificationNoteUtf8 = "Verificado por CAS interno";
    RegisterLiveSessionState(slot.session);
    return true;
}

std::uint64_t CalcQuickPanelController::PasteResult2DToDocument(
    DocumentModel& doc,
    CommandStack& cmdStack,
    ObjectTarget target,
    DocPoint pos) const
{
    const auto& slot = ActiveSlot();
    if (slot.currentInputUtf8.empty() && slot.lastResultUtf8.empty()) return 0;

    AnnotationObject math{};
    math.kind = ObjectKind::MathBlock;
    math.layerId = doc.ActiveLayerId();
    math.bounds = { pos.x, pos.y, 320.0, 56.0 };
    math.formulaExprUtf8 = slot.currentInputUtf8;
    math.evaluatedResultUtf8 = slot.lastResultUtf8;
    math.calcModelIdUtf8 = slot.session.modelIdUtf8;
    math.calcLatexUtf8 = slot.lastLatexUtf8;
    math.textUtf8 = slot.currentInputUtf8 + " = " + slot.lastResultUtf8;

    auto cmd = std::make_unique<AddObjectCommand>(target, std::move(math));
    const AddObjectCommand* raw = cmd.get();
    if (!cmdStack.Execute(doc, std::move(cmd))) return 0;
    return raw->ObjectId();
}

std::uint64_t CalcQuickPanelController::PasteKeySequenceToDocument(
    DocumentModel& doc,
    CommandStack& cmdStack,
    ObjectTarget target,
    DocPoint pos) const
{
    const auto& slot = ActiveSlot();
    const auto plan = TranslateExpressionToCasioKeys(
        slot.currentInputUtf8.empty() ? "2 + 2" : slot.currentInputUtf8,
        slot.session.modelIdUtf8);

    AnnotationObject tb{};
    tb.kind = ObjectKind::TextBox;
    tb.layerId = doc.ActiveLayerId();
    tb.bounds = { pos.x, pos.y, 360.0, 68.0 };
    tb.calcModelIdUtf8 = slot.session.modelIdUtf8;
    tb.calcKeySeqUtf8 = plan.keySequenceUtf8;
    tb.textUtf8 = "[" + slot.displayLabelEs + "] " + plan.keySequenceUtf8;

    auto cmd = std::make_unique<AddObjectCommand>(target, std::move(tb));
    const AddObjectCommand* raw = cmd.get();
    if (!cmdStack.Execute(doc, std::move(cmd))) return 0;
    return raw->ObjectId();
}

std::uint64_t CalcQuickPanelController::EmbedLiveCalcCardToDocument(
    DocumentModel& doc,
    CommandStack& cmdStack,
    ObjectTarget target,
    DocRect bounds) const
{
    const auto& slot = ActiveSlot();
    AnnotationObject card = BuildCalcSessionCard(slot.session, bounds);
    card.layerId = doc.ActiveLayerId();
    auto cmd = std::make_unique<AddObjectCommand>(target, std::move(card));
    const AddObjectCommand* raw = cmd.get();
    if (!cmdStack.Execute(doc, std::move(cmd))) return 0;
    return raw->ObjectId();
}

std::uint64_t CalcQuickPanelController::LinkResultAsVariableToDocument(
    DocumentModel& doc,
    CommandStack& cmdStack,
    ObjectTarget target,
    const std::string& varNameUtf8,
    DocPoint pos) const
{
    const auto& slot = ActiveSlot();
    if (varNameUtf8.empty() || slot.lastResultUtf8.empty()) return 0;

    AnnotationObject math{};
    math.kind = ObjectKind::MathBlock;
    math.layerId = doc.ActiveLayerId();
    math.bounds = { pos.x, pos.y, 260.0, 48.0 };
    math.formulaVarNameUtf8 = varNameUtf8;
    math.formulaExprUtf8 = varNameUtf8 + " = " + slot.lastResultUtf8;
    math.evaluatedResultUtf8 = slot.lastResultUtf8;
    math.textUtf8 = varNameUtf8 + " = " + slot.lastResultUtf8;
    math.calcModelIdUtf8 = slot.session.modelIdUtf8;

    auto cmd = std::make_unique<AddObjectCommand>(target, std::move(math));
    const AddObjectCommand* raw = cmd.get();
    if (!cmdStack.Execute(doc, std::move(cmd))) return 0;
    return raw->ObjectId();
}

CasioKeystrokePlan CalcQuickPanelController::SendObjectToCalculator(
    const AnnotationObject& obj,
    const Cas::SymbolEnv& env)
{
    const std::string expr = !obj.formulaExprUtf8.empty() ? obj.formulaExprUtf8 : obj.textUtf8;
    const auto& slot = ActiveSlot();
    auto plan = TranslateExpressionToCasioKeys(expr, slot.session.modelIdUtf8, env);
    if (!expr.empty()) {
        EvaluateExpression(expr, env);
    }
    return plan;
}

} // namespace DocStudio::CalcBridge
