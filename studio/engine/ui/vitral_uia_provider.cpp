#include "vitral_uia_provider.hpp"
#include "../../core/utf_conv.hpp"

#ifdef _WIN32
#include <oleauto.h>
#endif

#include <functional>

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

int HashNodeId32(const std::string& s) noexcept {
    std::uint32_t h = 2166136261u;
    for (unsigned char c : s) h = (h ^ c) * 16777619u;
    return static_cast<int>(h & 0x7FFFFFFFu);
}

} // namespace

VitralUiaNodeProvider::VitralUiaNodeProvider(
    VitralShell* shell,
    std::shared_ptr<UiNode> node,
    HWND hostHwnd,
    std::shared_ptr<UiNode> parentNode)
    : shell_(shell)
    , node_(std::move(node))
    , parentNode_(std::move(parentNode))
    , hostHwnd_(hostHwnd)
{}

bool VitralUiaNodeProvider::IsRootNode() const noexcept {
    return shell_ && node_ && shell_->Root().get() == node_.get();
}

std::shared_ptr<UiNode> VitralUiaNodeProvider::FindParentOf(const std::shared_ptr<UiNode>& target) const {
    if (!shell_ || !target) return nullptr;
    std::shared_ptr<UiNode> found;
    std::function<void(const std::shared_ptr<UiNode>&)> walk = [&](const std::shared_ptr<UiNode>& cur) {
        if (!cur || found) return;
        for (const auto& ch : cur->children) {
            if (ch.get() == target.get()) {
                found = cur;
                return;
            }
            walk(ch);
        }
    };
    walk(shell_->Root());
    return found;
}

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
    if (riid == __uuidof(IRawElementProviderFragment)) {
        *ppInterface = static_cast<IRawElementProviderFragment*>(this);
        AddRef();
        return S_OK;
    }
    if (riid == __uuidof(IRawElementProviderFragmentRoot) && IsRootNode()) {
        *ppInterface = static_cast<IRawElementProviderFragmentRoot*>(this);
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
    if (hostHwnd_ && IsRootNode()) {
        return UiaHostProviderFromHwnd(hostHwnd_, pRetVal);
    }
    return S_OK;
}

IFACEMETHODIMP VitralUiaNodeProvider::Navigate(NavigateDirection direction, IRawElementProviderFragment** pRetVal) {
    if (!pRetVal) return E_POINTER;
    *pRetVal = nullptr;
    if (!shell_ || !node_) return S_OK;

    std::shared_ptr<UiNode> target;
    std::shared_ptr<UiNode> targetParent;

    if (direction == NavigateDirection_FirstChild) {
        if (!node_->children.empty()) {
            target = node_->children.front();
            targetParent = node_;
        }
    } else if (direction == NavigateDirection_LastChild) {
        if (!node_->children.empty()) {
            target = node_->children.back();
            targetParent = node_;
        }
    } else if (direction == NavigateDirection_Parent) {
        if (!IsRootNode()) {
            target = parentNode_ ? parentNode_ : FindParentOf(node_);
            targetParent = target ? FindParentOf(target) : nullptr;
        }
    } else if (direction == NavigateDirection_NextSibling || direction == NavigateDirection_PreviousSibling) {
        auto parent = parentNode_ ? parentNode_ : FindParentOf(node_);
        if (parent) {
            const auto& sibs = parent->children;
            for (std::size_t i = 0; i < sibs.size(); ++i) {
                if (sibs[i].get() == node_.get()) {
                    if (direction == NavigateDirection_NextSibling && i + 1u < sibs.size()) {
                        target = sibs[i + 1u];
                        targetParent = parent;
                    } else if (direction == NavigateDirection_PreviousSibling && i > 0u) {
                        target = sibs[i - 1u];
                        targetParent = parent;
                    }
                    break;
                }
            }
        }
    }

    if (target) {
        auto* prov = new VitralUiaNodeProvider(shell_, std::move(target), hostHwnd_, std::move(targetParent));
        *pRetVal = static_cast<IRawElementProviderFragment*>(prov);
    }
    return S_OK;
}

IFACEMETHODIMP VitralUiaNodeProvider::GetRuntimeId(SAFEARRAY** pRetVal) {
    if (!pRetVal) return E_POINTER;
    *pRetVal = nullptr;
    if (!node_) return S_OK;
    int rId[2] = { UiaAppendRuntimeId, HashNodeId32(node_->nodeId) };
    SAFEARRAY* psa = SafeArrayCreateVector(VT_I4, 0, 2);
    if (!psa) return E_OUTOFMEMORY;
    for (LONG i = 0; i < 2; ++i) {
        SafeArrayPutElement(psa, &i, &rId[i]);
    }
    *pRetVal = psa;
    return S_OK;
}

IFACEMETHODIMP VitralUiaNodeProvider::get_BoundingRectangle(UiaRect* pRetVal) {
    if (!pRetVal) return E_POINTER;
    *pRetVal = { 0.0, 0.0, 0.0, 0.0 };
    if (!node_) return S_OK;
    const double scale = shell_ ? static_cast<double>(shell_->DpiScale()) : 1.0;
    POINT origin{ 0, 0 };
    if (hostHwnd_ && IsWindow(hostHwnd_)) {
        ClientToScreen(hostHwnd_, &origin);
    }
    pRetVal->left = static_cast<double>(origin.x) + static_cast<double>(node_->rect.x) * scale;
    pRetVal->top = static_cast<double>(origin.y) + static_cast<double>(node_->rect.y) * scale;
    pRetVal->width = static_cast<double>(node_->rect.w) * scale;
    pRetVal->height = static_cast<double>(node_->rect.h) * scale;
    return S_OK;
}

IFACEMETHODIMP VitralUiaNodeProvider::GetEmbeddedFragmentRoots(SAFEARRAY** pRetVal) {
    if (!pRetVal) return E_POINTER;
    *pRetVal = nullptr;
    return S_OK;
}

IFACEMETHODIMP VitralUiaNodeProvider::SetFocus() {
    if (hostHwnd_ && IsWindow(hostHwnd_)) {
        ::SetFocus(hostHwnd_);
    }
    return S_OK;
}

IFACEMETHODIMP VitralUiaNodeProvider::get_FragmentRoot(IRawElementProviderFragmentRoot** pRetVal) {
    if (!pRetVal) return E_POINTER;
    *pRetVal = nullptr;
    if (!shell_ || !shell_->Root()) return S_OK;
    if (IsRootNode()) {
        *pRetVal = static_cast<IRawElementProviderFragmentRoot*>(this);
        AddRef();
        return S_OK;
    }
    auto* rootProv = new VitralUiaNodeProvider(shell_, shell_->Root(), hostHwnd_, nullptr);
    *pRetVal = static_cast<IRawElementProviderFragmentRoot*>(rootProv);
    return S_OK;
}

IFACEMETHODIMP VitralUiaNodeProvider::ElementProviderFromPoint(double x, double y, IRawElementProviderFragment** pRetVal) {
    if (!pRetVal) return E_POINTER;
    *pRetVal = nullptr;
    if (!shell_ || !shell_->Root()) return S_OK;

    const double scale = static_cast<double>(shell_->DpiScale());
    POINT origin{ 0, 0 };
    if (hostHwnd_ && IsWindow(hostHwnd_)) {
        ClientToScreen(hostHwnd_, &origin);
    }
    const float lx = static_cast<float>((x - static_cast<double>(origin.x)) / (scale > 0.0 ? scale : 1.0));
    const float ly = static_cast<float>((y - static_cast<double>(origin.y)) / (scale > 0.0 ? scale : 1.0));

    std::shared_ptr<UiNode> hit;
    std::shared_ptr<UiNode> hitParent;
    std::function<void(const std::shared_ptr<UiNode>&, const std::shared_ptr<UiNode>&)> hitTest =
        [&](const std::shared_ptr<UiNode>& cur, const std::shared_ptr<UiNode>& par) {
        if (!cur || !cur->visible) return;
        const bool inside = (cur->rect.w > 0.0f && cur->rect.h > 0.0f &&
                             lx >= cur->rect.x && lx <= cur->rect.x + cur->rect.w &&
                             ly >= cur->rect.y && ly <= cur->rect.y + cur->rect.h);
        if (inside) {
            hit = cur;
            hitParent = par;
        }
        for (const auto& ch : cur->children) {
            hitTest(ch, cur);
        }
    };
    hitTest(shell_->Root(), nullptr);
    if (!hit) hit = shell_->Root();

    auto* prov = new VitralUiaNodeProvider(shell_, std::move(hit), hostHwnd_, std::move(hitParent));
    *pRetVal = static_cast<IRawElementProviderFragment*>(prov);
    return S_OK;
}

IFACEMETHODIMP VitralUiaNodeProvider::GetFocus(IRawElementProviderFragment** pRetVal) {
    if (!pRetVal) return E_POINTER;
    *pRetVal = nullptr;
    if (!shell_ || !shell_->Root()) return S_OK;
    auto target = shell_->FindNodeById("vitral.editor.canvas");
    if (!target) target = shell_->Root();
    auto* prov = new VitralUiaNodeProvider(shell_, target, hostHwnd_, FindParentOf(target));
    *pRetVal = static_cast<IRawElementProviderFragment*>(prov);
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
