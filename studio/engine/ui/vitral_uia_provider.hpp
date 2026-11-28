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
// Full IRawElementProviderSimple + IRawElementProviderFragment +
// IRawElementProviderFragmentRoot + IInvokeProvider tree backed live by
// VitralShell and served directly from CuadernU's MainWndProc (WM_GETOBJECT).
// ============================================================================

#ifdef _WIN32
class VitralUiaNodeProvider final
    : public IRawElementProviderSimple
    , public IRawElementProviderFragment
    , public IRawElementProviderFragmentRoot
    , public IInvokeProvider
{
public:
    VitralUiaNodeProvider(
        VitralShell* shell,
        std::shared_ptr<UiNode> node,
        HWND hostHwnd = nullptr,
        std::shared_ptr<UiNode> parentNode = nullptr);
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

    // IRawElementProviderFragment
    IFACEMETHODIMP Navigate(NavigateDirection direction, IRawElementProviderFragment** pRetVal) override;
    IFACEMETHODIMP GetRuntimeId(SAFEARRAY** pRetVal) override;
    IFACEMETHODIMP get_BoundingRectangle(UiaRect* pRetVal) override;
    IFACEMETHODIMP GetEmbeddedFragmentRoots(SAFEARRAY** pRetVal) override;
    IFACEMETHODIMP SetFocus() override;
    IFACEMETHODIMP get_FragmentRoot(IRawElementProviderFragmentRoot** pRetVal) override;

    // IRawElementProviderFragmentRoot
    IFACEMETHODIMP ElementProviderFromPoint(double x, double y, IRawElementProviderFragment** pRetVal) override;
    IFACEMETHODIMP GetFocus(IRawElementProviderFragment** pRetVal) override;

    // IInvokeProvider
    IFACEMETHODIMP Invoke() override;

    const std::string& NodeId() const noexcept { return node_->nodeId; }
    const std::string& BoundCommandId() const noexcept { return node_->boundCommandId; }
    bool LastInvokeSucceeded() const noexcept { return lastInvokeOk_; }

private:
    bool IsRootNode() const noexcept;
    std::shared_ptr<UiNode> FindParentOf(const std::shared_ptr<UiNode>& target) const;

    std::atomic<ULONG> refCount_{ 1 };
    VitralShell* shell_ = nullptr;
    std::shared_ptr<UiNode> node_;
    std::shared_ptr<UiNode> parentNode_;
    HWND hostHwnd_ = nullptr;
    bool lastInvokeOk_ = false;
};
#endif

} // namespace Vitral::Ui
