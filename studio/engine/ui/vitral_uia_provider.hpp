#pragma once

#include "vitral_ui_kit.hpp"

#ifdef _WIN32
#include <windows.h>
#include <unknwn.h>
#include <ole2.h>
#include <uiautomation.h>
#endif

#include <atomic>
#include <memory>
#include <string>

namespace Vitral::Ui {

// ============================================================================
// Native Windows UI Automation (UIA) Provider for Vitral UI Kit (Phase 5)
// Implements IRawElementProviderSimple + IInvokeProvider so NVDA, Narrator,
// JAWS, keyboard navigation, and UiaParityTest inspect & invoke EVERY control!
// ============================================================================

#ifdef _WIN32
class VitralUiaNodeProvider final : public IRawElementProviderSimple, public IInvokeProvider {
public:
    VitralUiaNodeProvider(VitralShell* shell, std::shared_ptr<UiNode> node, HWND hostHwnd = nullptr);
    ~VitralUiaNodeProvider() = default;

    // IUnknown
    IFACEMETHODIMP_(ULONG) AddRef() override;
    IFACEMETHODIMP_(ULONG) Release() override;
    IFACEMETHODIMP QueryInterface(REFIID riid, void** ppInterface) override;

    // IRawElementProviderSimple
    IFACEMETHODIMP get_ProviderOptions(ProviderOptions* pRetVal) override;
    IFACEMETHODIMP GetPatternProvider(PATTERNID patternId, IUnknown** pRetVal) override;
    IFACEMETHODIMP GetPropertyValue(PROPERTYID propertyId, VARIANT* pRetVal) override;
    IFACEMETHODIMP get_HostRawElementProvider(IRawElementProviderSimple** pRetVal) override;

    // IInvokeProvider
    IFACEMETHODIMP Invoke() override;

    const std::string& NodeId() const noexcept { return node_->nodeId; }
    const std::string& BoundCommandId() const noexcept { return node_->boundCommandId; }
    bool LastInvokeSucceeded() const noexcept { return lastInvokeOk_; }

private:
    std::atomic<ULONG> refCount_{ 1 };
    VitralShell* shell_ = nullptr;
    std::shared_ptr<UiNode> node_;
    HWND hostHwnd_ = nullptr;
    bool lastInvokeOk_ = false;
};
#endif

} // namespace Vitral::Ui
