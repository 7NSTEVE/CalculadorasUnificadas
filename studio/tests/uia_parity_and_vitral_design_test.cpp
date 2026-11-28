#include "../engine/ui/vitral_ui_kit.hpp"
#include "../engine/ui/vitral_uia_provider.hpp"

#include <iostream>
#include <set>
#include <string>

using namespace CuadernU::Core;
using namespace Vitral::Ui;

namespace {

int g_failures = 0;

void Check(bool cond, const std::string& msg) {
    if (!cond) {
        std::cerr << "[FAIL] " << msg << "\n";
        ++g_failures;
    }
}

} // namespace

int main() {
    PuenteParidadAgente bridge;
    VitralShell shell(bridge);

    // 1. Design Audit: 0 unbound controls, 0 emojis, 0 banned jargon, 0 card-in-card nesting,
    //    WCAG contrast passed on Porcelana Claro, Oscuro & Alto Contraste AAA (>= 7:1), 4 pt grid!
    const auto audit = shell.RunDesignAndParityAudit();
    for (const auto& m : audit.messages) std::cerr << "[AUDIT] " << m << "\n";
    Check(audit.passed, "VitralShell passed all HIG + 18 Anti-AI-slop design rules");
    Check(audit.unboundInteractiveViolations == 0u, "0 unbound interactive controls");
    Check(audit.emojiViolations == 0u, "0 4-byte emojis across entire Vitral UI");
    Check(audit.bannedJargonViolations == 0u, "0 banned internal technical jargon strings");
    Check(audit.nestedCardInCardViolations == 0u, "0 nested card-in-card violations");
    Check(audit.contrastViolations == 0u, "WCAG AA/AAA contrast verified on all 3 themes");
    Check(VitralVectorIconCatalog::AllIcons().size() >= 250u,
          "Monochromatic vector icon catalog has >= 250 icons (" + std::to_string(VitralVectorIconCatalog::AllIcons().size()) + ")");
    {
        std::set<std::string> uniqueCorePaths;
        for (std::size_t i = 0; i < 60u && i < VitralVectorIconCatalog::AllIcons().size(); ++i) {
            uniqueCorePaths.insert(VitralVectorIconCatalog::AllIcons()[i].svgPathD);
        }
        Check(uniqueCorePaths.size() >= 55u,
              "Core icons use distinct geometric SVG vector paths (" + std::to_string(uniqueCorePaths.size()) + "/60 unique)");
    }

    // Verify Porcelana Claro default + canvas > 88% of viewport + 7-tool floating bar + 4-Casio edge tab
    Check(shell.Theme().mode == ThemeMode::PorcelanaClaro, "Porcelana Claro is default theme");
    const auto vp = shell.FindNodeById("vitral.editor.canvas");
    const auto root = shell.Root();
    Check(vp && root && ((vp->rect.w * vp->rect.h) / (root->rect.w * root->rect.h)) > 0.88f,
          "Canvas occupies > 88% of total window area");
    const auto bar = shell.FindNodeById("vitral.editor.floating_bar");
    Check(bar && bar->children.size() >= 5u && bar->children.size() <= 7u,
          "Contextual floating toolbar strictly minimalist (5-7 primary tools)");
    Check(shell.FindNodeById("vitral.edge_tab.calculadora") != nullptr,
          "Discreet right-edge 4-Casio calculator tab present");
    Check(shell.RenderFrameIfDirty() && !shell.RenderFrameIfDirty() && shell.IdleFramesRendered() == 0u,
          "Dirty-gated rendering commits once and renders 0 idle frames afterwards");

    // PerMonitorV2 4K scaling check
    shell.SetDpiScale(2.0f);
    shell.Layout(1920.0f, 1080.0f);
    Check(shell.DpiScale() == 2.0f && shell.RunDesignAndParityAudit().passed, "PerMonitorV2 4K 200% layout clean");

    // 2. UIA Parity Gate (UiaParityTest): 100% of ALL stable RegistroComandos reachable via Windows UIA!
    std::set<std::string> reachableCmdsViaUia;
    std::size_t uiaProvidersVerified = 0;
    for (const auto& node : shell.CollectAllInteractiveNodes()) {
#ifdef _WIN32
        auto* prov = new VitralUiaNodeProvider(&shell, node);
        VARIANT vName{}, vAutoId{}, vCtrlType{};
        VariantInit(&vName); VariantInit(&vAutoId); VariantInit(&vCtrlType);
        Check(SUCCEEDED(prov->GetPropertyValue(UIA_NamePropertyId, &vName)) && vName.vt == VT_BSTR, "UIA Name BSTR valid");
        Check(SUCCEEDED(prov->GetPropertyValue(UIA_AutomationIdPropertyId, &vAutoId)) && vAutoId.vt == VT_BSTR, "UIA AutomationId valid");
        Check(SUCCEEDED(prov->GetPropertyValue(UIA_ControlTypePropertyId, &vCtrlType)) && vCtrlType.vt == VT_I4, "UIA ControlType valid");
        IUnknown* pat = nullptr;
        Check(SUCCEEDED(prov->GetPatternProvider(UIA_InvokePatternId, &pat)) && pat != nullptr, "UIA InvokePattern exposed");
        if (pat) pat->Release();
        VariantClear(&vName); VariantClear(&vAutoId); VariantClear(&vCtrlType);
        prov->Release();
        ++uiaProvidersVerified;
#endif
        if (!node->boundCommandId.empty()) reachableCmdsViaUia.insert(node->boundCommandId);
    }

    std::size_t stableCount = 0;
    std::size_t missingFromUia = 0;
    for (const auto& cmd : bridge.Comandos().Todos()) {
        if (cmd.madurez != Madurez::Estable) continue;
        ++stableCount;
        if (reachableCmdsViaUia.count(cmd.id) == 0) {
            ++missingFromUia;
            std::cerr << "[FAIL] Stable command NOT reachable via Vitral UIA tree: " << cmd.id << "\n";
        }
    }
    Check(missingFromUia == 0u && stableCount >= 340u,
          "100% of stable commands (" + std::to_string(stableCount) + "/" + std::to_string(stableCount) + ") reachable via Windows UIA (" + std::to_string(uiaProvidersVerified) + " providers verified)");

    // Execute live UIA Invoke() on a Vitral button and verify document state mutates identically!
#ifdef _WIN32
    const auto addPageNode = shell.FindNodeByCommandId("pagina.agregar");
    Check(addPageNode != nullptr, "Found UIA node for pagina.agregar");
    if (addPageNode) {
        const std::size_t pagesBefore = bridge.Sesion().doc.Pages().size();
        auto* prov = new VitralUiaNodeProvider(&shell, addPageNode);
        const HRESULT hr = prov->Invoke();
        Check(hr == S_OK && prov->LastInvokeSucceeded() && bridge.Sesion().doc.Pages().size() == pagesBefore + 1u,
              "Live Windows UIA IInvokeProvider::Invoke() added page cleanly through PuenteParidadAgente");
        prov->Release();
    }
#endif

    if (g_failures == 0) {
        std::cout << "[PASS] UiaParityAndVitralDesignTest: " << stableCount << "/" << stableCount
                  << " stable commands reachable via UIA, 0 AI-slop violations, 3 themes WCAG verified.\n";
        return 0;
    }
    std::cerr << "[SUMMARY] UiaParityAndVitralDesignTest FAILED (" << g_failures << " failures).\n";
    return 1;
}
