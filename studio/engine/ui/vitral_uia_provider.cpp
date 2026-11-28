#include "vitral_uia_provider.hpp"
#include "../../core/utf_conv.hpp"

#ifdef _WIN32
#include <oleauto.h>
#endif

namespace Vitral::Ui {

#ifdef _WIN32

namespace {

CONTROLTYPEID MapNodeKindToUiaControlType(UiNodeKind k) noexcept {
    switch (k) {
    case UiNodeKind::WindowRoot: return UIA_WindowControlTypeId;
    case UiNodeKind::Toolbar: return UIA_ToolBarControlTypeId;
    case UiNodeKind::Button:
    case UiNodeKind::EdgeTab: return UIA_ButtonControlTypeId;
    case UiNodeKind::Toggle: return UIA_CheckBoxControlTypeId;
    case UiNodeKind::Slider: return UIA_SliderControlTypeId;
    case UiNodeKind::TextInput: return UIA_EditControlTypeId;
    case UiNodeKind::MenuItem: return UIA_MenuItemControlTypeId;
    case UiNodeKind::Tab: return UIA_TabItemControlTypeId;
    case UiNodeKind::Label: return UIA_TextControlTypeId;
    default: return UIA_PaneControlTypeId;
    }
}

} // namespace

VitralUiaNodeProvider::VitralUiaNodeProvider(VitralShell* shell, std::shared_ptr<UiNode> node, HWND hostHwnd)
    : shell_(shell), node_(std::move(node)), hostHwnd_(hostHwnd) {}

IFACEMETHODIMP_(ULONG) VitralUiaNodeProvider::AddRef() {
    return ++refCount_;
}

IFACEMETHODIMP_(ULONG) VitralUiaNodeProvider::Release() {
    const ULONG c = --refCount_;
    if (c == 0) delete this;
    return c;
}

IFACEMETHODIMP VitralUiaNodeProvider::QueryInterface(REFIID riid, void** ppInterface) {
    if (!ppInterface) return E_POINTER;
    *ppInterface = nullptr;
    if (riid == __uuidof(IUnknown) || riid == __uuidof(IRawElementProviderSimple)) {
        *ppInterface = static_cast<IRawElementProviderSimple*>(this);
        AddRef();
        return S_OK;
    }
    if (riid == __uuidof(IInvokeProvider) && node_ && node_->interactive) {
        *ppInterface = static_cast<IInvokeProvider*>(this);
        AddRef();
        return S_OK;
    }
    return E_NOINTERFACE;
}

IFACEMETHODIMP VitralUiaNodeProvider::get_ProviderOptions(ProviderOptions* pRetVal) {
    if (!pRetVal) return E_POINTER;
    *pRetVal = static_cast<ProviderOptions>(ProviderOptions_ServerSideProvider | ProviderOptions_UseComThreading);
    return S_OK;
}

IFACEMETHODIMP VitralUiaNodeProvider::GetPatternProvider(PATTERNID patternId, IUnknown** pRetVal) {
    if (!pRetVal) return E_POINTER;
    *pRetVal = nullptr;
    if (patternId == UIA_InvokePatternId && node_ && node_->interactive) {
        *pRetVal = static_cast<IInvokeProvider*>(this);
        AddRef();
        return S_OK;
    }
    return S_OK;
}

IFACEMETHODIMP VitralUiaNodeProvider::GetPropertyValue(PROPERTYID propertyId, VARIANT* pRetVal) {
    if (!pRetVal) return E_POINTER;
    VariantInit(pRetVal);
    if (!node_) return S_OK;

    if (propertyId == UIA_NamePropertyId) {
        const std::wstring w = DocStudio::Utf8ToWide(node_->labelEs);
        pRetVal->vt = VT_BSTR;
        pRetVal->bstrVal = SysAllocString(w.c_str());
    } else if (propertyId == UIA_AutomationIdPropertyId) {
        const std::wstring w = DocStudio::Utf8ToWide(node_->nodeId);
        pRetVal->vt = VT_BSTR;
        pRetVal->bstrVal = SysAllocString(w.c_str());
    } else if (propertyId == UIA_ControlTypePropertyId) {
        pRetVal->vt = VT_I4;
        pRetVal->lVal = MapNodeKindToUiaControlType(node_->kind);
    } else if (propertyId == UIA_IsKeyboardFocusablePropertyId) {
        pRetVal->vt = VT_BOOL;
        pRetVal->boolVal = node_->interactive ? VARIANT_TRUE : VARIANT_FALSE;
    } else if (propertyId == UIA_IsEnabledPropertyId) {
        pRetVal->vt = VT_BOOL;
        pRetVal->boolVal = node_->enabled ? VARIANT_TRUE : VARIANT_FALSE;
    } else if (propertyId == UIA_AcceleratorKeyPropertyId && !node_->shortcutHint.empty()) {
        const std::wstring w = DocStudio::Utf8ToWide(node_->shortcutHint);
        pRetVal->vt = VT_BSTR;
        pRetVal->bstrVal = SysAllocString(w.c_str());
    }
    return S_OK;
}

IFACEMETHODIMP VitralUiaNodeProvider::get_HostRawElementProvider(IRawElementProviderSimple** pRetVal) {
    if (!pRetVal) return E_POINTER;
    *pRetVal = nullptr;
    if (hostHwnd_) {
        return UiaHostProviderFromHwnd(hostHwnd_, pRetVal);
    }
    return S_OK;
}

IFACEMETHODIMP VitralUiaNodeProvider::Invoke() {
    if (!shell_ || !node_ || !node_->interactive) return E_FAIL;
    const auto res = shell_->InvokeNode(node_->nodeId);
    lastInvokeOk_ = res.ok;
    return res.ok ? S_OK : S_FALSE;
}

#endif

} // namespace Vitral::Ui
