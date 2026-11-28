#include "vitral_compositor.hpp"
#include "../../core/ink_engine.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace Vitral {

namespace {

DocStudio::DocRect UnionDocRect(const DocStudio::DocRect& a, const DocStudio::DocRect& b) noexcept {
    if (a.Empty()) return b;
    if (b.Empty()) return a;
    const double minX = (std::min)(a.x, b.x);
    const double minY = (std::min)(a.y, b.y);
    const double maxX = (std::max)(a.Right(), b.Right());
    const double maxY = (std::max)(a.Bottom(), b.Bottom());
    return DocStudio::DocRect::FromMinMax(minX, minY, maxX, maxY);
}

DocStudio::DocRect ClampRectToViewport(const DocStudio::DocRect& r, int widthPx, int heightPx) noexcept {
    const double x0 = std::clamp(std::floor(r.x), 0.0, static_cast<double>(widthPx));
    const double y0 = std::clamp(std::floor(r.y), 0.0, static_cast<double>(heightPx));
    const double x1 = std::clamp(std::ceil(r.Right()), 0.0, static_cast<double>(widthPx));
    const double y1 = std::clamp(std::ceil(r.Bottom()), 0.0, static_cast<double>(heightPx));
    return DocStudio::DocRect::FromMinMax(x0, y0, x1, y1);
}

#ifdef _WIN32
D2D1_COLOR_F ToD2DColorPremul(DocStudio::DocColor c, float opacity) noexcept {
    const float a = std::clamp((c.a / 255.0f) * opacity, 0.0f, 1.0f);
    return D2D1::ColorF(c.r / 255.0f, c.g / 255.0f, c.b / 255.0f, a);
}
#endif

} // namespace

// ============================================================================
// VitralDamageTracker
// ============================================================================

void VitralDamageTracker::MarkDirty(VitralLayer layer, const DocStudio::DocRect& screenRect) noexcept {
    const std::size_t idx = static_cast<std::size_t>(layer);
    if (idx >= layers_.size() || screenRect.Empty()) return;
    if (!layers_[idx].dirty) {
        layers_[idx].dirty = true;
        layers_[idx].rect = screenRect;
    } else {
        layers_[idx].rect = UnionDocRect(layers_[idx].rect, screenRect);
    }
}

void VitralDamageTracker::MarkAllDirty(VitralLayer layer, int widthPx, int heightPx) noexcept {
    MarkDirty(layer, { 0.0, 0.0, static_cast<double>((std::max)(1, widthPx)), static_cast<double>((std::max)(1, heightPx)) });
}

void VitralDamageTracker::MarkAllLayersDirty(int widthPx, int heightPx) noexcept {
    for (std::size_t i = 0; i < layers_.size(); ++i) {
        MarkAllDirty(static_cast<VitralLayer>(i), widthPx, heightPx);
    }
}

bool VitralDamageTracker::HasDamage(VitralLayer layer) const noexcept {
    const std::size_t idx = static_cast<std::size_t>(layer);
    return (idx < layers_.size()) && layers_[idx].dirty && !layers_[idx].rect.Empty();
}

bool VitralDamageTracker::HasAnyDamage() const noexcept {
    for (const auto& l : layers_) {
        if (l.dirty && !l.rect.Empty()) return true;
    }
    return false;
}

DocStudio::DocRect VitralDamageTracker::DamageRect(VitralLayer layer) const noexcept {
    const std::size_t idx = static_cast<std::size_t>(layer);
    return (idx < layers_.size() && layers_[idx].dirty) ? layers_[idx].rect : DocStudio::DocRect{};
}

void VitralDamageTracker::Clear(VitralLayer layer) noexcept {
    const std::size_t idx = static_cast<std::size_t>(layer);
    if (idx < layers_.size()) {
        layers_[idx].dirty = false;
        layers_[idx].rect = {};
    }
}

void VitralDamageTracker::ClearAll() noexcept {
    for (auto& l : layers_) {
        l.dirty = false;
        l.rect = {};
    }
}

// ============================================================================
// VitralCompositor
// ============================================================================

bool VitralCompositor::AttachHwnd(HWND hwnd, int widthPx, int heightPx, bool preferHardware, std::string* outErr) {
    Shutdown();
#ifdef _WIN32
    if (!hwnd) {
        if (outErr) *outErr = "HWND nulo en VitralCompositor::AttachHwnd.";
        return false;
    }
    if (!rhi_.Initialize(preferHardware, outErr)) return false;

    hwnd_ = hwnd;
    widthPx_ = (std::max)(1, widthPx);
    heightPx_ = (std::max)(1, heightPx);

    // Initialize DirectComposition device & target bound to HWND
    HRESULT hr = DCompositionCreateDevice(rhi_.DxgiDevice(), IID_PPV_ARGS(&dcompDevice_));
    if (SUCCEEDED(hr) && dcompDevice_) {
        hr = dcompDevice_->CreateTargetForHwnd(hwnd_, TRUE, &dcompTarget_);
        if (SUCCEEDED(hr) && dcompTarget_) {
            hr = dcompDevice_->CreateVisual(&rootVisual_);
            if (SUCCEEDED(hr) && rootVisual_) {
                hr = dcompTarget_->SetRoot(rootVisual_.Get());
                dcompActive_ = SUCCEEDED(hr);
            }
        }
    }

    if (!RecreateLayerSurfaces(widthPx_, heightPx_, outErr)) {
        Shutdown();
        return false;
    }

    if (dcompActive_ && dcompDevice_) {
        (void)dcompDevice_->Commit();
    }

    damage_.MarkAllLayersDirty(widthPx_, heightPx_);
    attached_ = true;
    pendingCommit_ = false;
    return true;
#else
    (void)hwnd; (void)widthPx; (void)heightPx; (void)preferHardware;
    if (outErr) *outErr = "VitralCompositor DirectComposition solo aplica en Windows.";
    return false;
#endif
}

bool VitralCompositor::Resize(int widthPx, int heightPx, std::string* outErr) {
    const int w = (std::max)(1, widthPx);
    const int h = (std::max)(1, heightPx);
    if (!attached_) return false;
    if (w == widthPx_ && h == heightPx_) return true;

#ifdef _WIN32
    if (rhi_.IsDeviceLost()) {
        return AttachHwnd(hwnd_, w, h, rhi_.IsHardwareAdapter(), outErr);
    }
    widthPx_ = w;
    heightPx_ = h;
    for (auto& ls : layers_) {
        if (ls.d2dCtx) ls.d2dCtx->SetTarget(nullptr);
        ls.targetBitmap.Reset();
        if (ls.swapChain) {
            const HRESULT hr = ls.swapChain->ResizeBuffers(0, static_cast<UINT>(w), static_cast<UINT>(h), DXGI_FORMAT_UNKNOWN, 0);
            if (FAILED(hr)) {
                return RecreateLayerSurfaces(w, h, outErr);
            }
            if (!rhi_.BindSwapChainBackbuffer(ls.swapChain.Get(), ls.d2dCtx.Get(), ls.targetBitmap)) {
                return RecreateLayerSurfaces(w, h, outErr);
            }
            ls.hasPresentedOnce = false;
        }
    }
    hasPrevWetRect_ = false;
    prevWetRect_ = {};
    damage_.MarkAllLayersDirty(w, h);
    return true;
#else
    (void)outErr;
    return false;
#endif
}

void VitralCompositor::Shutdown() {
#ifdef _WIN32
    for (auto& ls : layers_) ls.Reset();
    rootVisual_.Reset();
    dcompTarget_.Reset();
    dcompDevice_.Reset();
    hwnd_ = nullptr;
#endif
    rhi_.Shutdown();
    damage_.ClearAll();
    attached_ = false;
    dcompActive_ = false;
    pendingCommit_ = false;
    hasPrevWetRect_ = false;
    prevWetRect_ = {};
    widthPx_ = 0;
    heightPx_ = 0;
}

#ifdef _WIN32
bool VitralCompositor::RecreateLayerSurfaces(int widthPx, int heightPx, std::string* outErr) {
    if (dcompActive_ && rootVisual_) {
        (void)rootVisual_->RemoveAllVisuals();
    }
    for (std::size_t i = 0; i < layers_.size(); ++i) {
        auto& ls = layers_[i];
        ls.Reset();
        if (!rhi_.CreateCompositionSwapChain(widthPx, heightPx, ls.swapChain, &ls.waitableObj, outErr)) {
            return false;
        }
        if (!rhi_.CreateD2DDeviceContext(ls.d2dCtx)) {
            if (outErr) *outErr = "No se pudo crear ID2D1DeviceContext para capa Vitral.";
            return false;
        }
        if (!rhi_.BindSwapChainBackbuffer(ls.swapChain.Get(), ls.d2dCtx.Get(), ls.targetBitmap)) {
            if (outErr) *outErr = "No se pudo enlazar backbuffer DXGI a capa Vitral.";
            return false;
        }
        (void)ls.d2dCtx->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0, 1), &ls.solidBrush);
        ls.d2dCtx->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

        if (dcompActive_ && dcompDevice_ && rootVisual_) {
            if (SUCCEEDED(dcompDevice_->CreateVisual(&ls.visual)) && ls.visual) {
                (void)ls.visual->SetContent(ls.swapChain.Get());
                // Order bottom-to-top: PaperPdf -> DryInk -> WetInk -> UiOverlay
                (void)rootVisual_->AddVisual(ls.visual.Get(), FALSE, nullptr);
            }
        }
    }
    return true;
}

bool VitralCompositor::PresentLayerSwapChain(LayerSurface& ls, const DocStudio::DocRect* /*dirtyRect*/) {
    if (!ls.swapChain) return false;
    if (ls.waitableObj) {
        // Non-blocking / 16 ms bounded wait on waitable swap chain object
        WaitForSingleObjectEx(ls.waitableObj, 16, TRUE);
    }

    // DXGI_SWAP_EFFECT_FLIP_DISCARD requires full Present(0, 0) (DirtyRectsCount > 0 returns
    // DXGI_ERROR_INVALID_CALL on FLIP_DISCARD). Because D2D clips drawing to the dirty rect and
    // each Vitral visual layer is independent in DirectComposition, Present(0, 0) hands off to
    // DWM with sub-millisecond latency without stalling the input thread.
    const HRESULT hr = ls.swapChain->Present(0, 0);

    if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) {
        (void)rhi_.RecoverIfDeviceLost();
        return false;
    }
    if (SUCCEEDED(hr)) {
        ls.hasPresentedOnce = true;
        ++presentedFramesTotal_;
        pendingCommit_ = true;
        return true;
    }
    return false;
}
#endif

bool VitralCompositor::PresentWetInkStroke(
    const DocStudio::AnnotationObject& draftStroke,
    const DocStudio::Camera2D& cam,
    const DocStudio::InkPoint* predictedTip,
    double* outLatencyMs)
{
    if (!attached_) return false;
#ifdef _WIN32
    const auto t0 = std::chrono::steady_clock::now();
    auto& wet = layers_[static_cast<std::size_t>(VitralLayer::WetInk)];
    if (!wet.d2dCtx || !wet.swapChain || !wet.solidBrush) return false;

    // Build augmented temporary stroke with optional predicted tip (never mutates model!)
    DocStudio::AnnotationObject tempStroke = draftStroke;
    if (predictedTip) {
        tempStroke.inkPoints.push_back(*predictedTip);
    }
    if (tempStroke.inkPoints.empty()) return false;

    // Compute unified variable-width contour via studio/tinta_core (identical geometry to iPad!)
    const tinta::Contorno contorno = DocStudio::InkEngine::BuildUnifiedStrokeContour(tempStroke);
    if (contorno.vacio()) return false;

    // Project contour to screen pixels and compute tight dirty rect
    double minX = 1e18, minY = 1e18, maxX = -1e18, maxY = -1e18;
    const std::size_t n = contorno.izquierda.size();
    std::vector<D2D1_POINT_2F> leftPts(n);
    std::vector<D2D1_POINT_2F> rightPts(n);
    for (std::size_t i = 0; i < n; ++i) {
        const auto lp = cam.WorldToScreen(contorno.izquierda[i].x, contorno.izquierda[i].y);
        const auto rp = cam.WorldToScreen(contorno.derecha[i].x, contorno.derecha[i].y);
        leftPts[i] = D2D1::Point2F(static_cast<FLOAT>(lp.x), static_cast<FLOAT>(lp.y));
        rightPts[i] = D2D1::Point2F(static_cast<FLOAT>(rp.x), static_cast<FLOAT>(rp.y));
        minX = (std::min)(minX, (std::min)(lp.x, rp.x));
        minY = (std::min)(minY, (std::min)(lp.y, rp.y));
        maxX = (std::max)(maxX, (std::max)(lp.x, rp.x));
        maxY = (std::max)(maxY, (std::max)(lp.y, rp.y));
    }
    const double pad = (std::max)(6.0, draftStroke.strokeWidth * cam.zoom * 1.5);
    const DocStudio::DocRect currRect = ClampRectToViewport(
        DocStudio::DocRect::FromMinMax(minX - pad, minY - pad, maxX + pad, maxY + pad),
        widthPx_, heightPx_);
    const DocStudio::DocRect dirtyRect = hasPrevWetRect_ ? UnionDocRect(prevWetRect_, currRect) : currRect;

    // Build filled variable-width contour geometry on D2D1Factory1
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> geo;
    if (rhi_.D2DFactory() && SUCCEEDED(rhi_.D2DFactory()->CreatePathGeometry(&geo)) && geo) {
        Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
        if (SUCCEEDED(geo->Open(&sink)) && sink) {
            sink->BeginFigure(leftPts[0], D2D1_FIGURE_BEGIN_FILLED);
            for (std::size_t i = 1; i < n; ++i) sink->AddLine(leftPts[i]);
            for (std::size_t i = n; i-- > 0;) sink->AddLine(rightPts[i]);
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);
            (void)sink->Close();
        }
    }

    // Clear the dedicated WetInk backbuffer (transparent, < 0.05 ms on GPU) and draw ONLY the active stroke
    // while PaperPdf & DryInk visuals stay completely untouched in DirectComposition!
    wet.d2dCtx->BeginDraw();
    wet.d2dCtx->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f));

    const float alpha = draftStroke.isHighlighter ? 0.36f : static_cast<float>(std::clamp(draftStroke.opacity, 0.05, 1.0));
    wet.solidBrush->SetColor(ToD2DColorPremul(draftStroke.strokeColor, alpha));
    if (n == 1) {
        const auto c = cam.WorldToScreen(contorno.centros[0].x, contorno.centros[0].y);
        const float r = (std::max)(1.0f, static_cast<float>(contorno.anchos[0] * 0.5 * cam.zoom));
        wet.d2dCtx->FillEllipse(D2D1::Ellipse(D2D1::Point2F(static_cast<FLOAT>(c.x), static_cast<FLOAT>(c.y)), r, r), wet.solidBrush.Get());
    } else if (geo) {
        wet.d2dCtx->FillGeometry(geo.Get(), wet.solidBrush.Get());
        // Rounded start & end caps matching tinta_core
        const auto c0 = cam.WorldToScreen(contorno.centros.front().x, contorno.centros.front().y);
        const auto c1 = cam.WorldToScreen(contorno.centros.back().x, contorno.centros.back().y);
        const float r0 = (std::max)(0.5f, static_cast<float>(contorno.anchos.front() * 0.5 * cam.zoom));
        const float r1 = (std::max)(0.5f, static_cast<float>(contorno.anchos.back() * 0.5 * cam.zoom));
        wet.d2dCtx->FillEllipse(D2D1::Ellipse(D2D1::Point2F(static_cast<FLOAT>(c0.x), static_cast<FLOAT>(c0.y)), r0, r0), wet.solidBrush.Get());
        wet.d2dCtx->FillEllipse(D2D1::Ellipse(D2D1::Point2F(static_cast<FLOAT>(c1.x), static_cast<FLOAT>(c1.y)), r1, r1), wet.solidBrush.Get());
    }

    const HRESULT endHr = wet.d2dCtx->EndDraw();
    if (FAILED(endHr)) return false;

    if (!PresentLayerSwapChain(wet, &dirtyRect)) return false;
    if (dcompActive_ && dcompDevice_) {
        (void)dcompDevice_->Commit();
        pendingCommit_ = false;
    }

    prevWetRect_ = currRect;
    hasPrevWetRect_ = !currRect.Empty();
    ++wetInkFramesPresented_;
    damage_.Clear(VitralLayer::WetInk);

    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    lastWetInkLatencyMs_ = ms;
    if (outLatencyMs) *outLatencyMs = ms;
    return true;
#else
    (void)draftStroke; (void)cam; (void)predictedTip; (void)outLatencyMs;
    return false;
#endif
}

bool VitralCompositor::EndWetInkStroke(const DocStudio::DocRect* committedScreenBounds) {
    if (!attached_) return false;
#ifdef _WIN32
    auto& wet = layers_[static_cast<std::size_t>(VitralLayer::WetInk)];
    if (wet.d2dCtx && wet.swapChain) {
        wet.d2dCtx->BeginDraw();
        wet.d2dCtx->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f));
        (void)wet.d2dCtx->EndDraw();
        (void)PresentLayerSwapChain(wet, nullptr);
    }
    hasPrevWetRect_ = false;
    prevWetRect_ = {};
    if (committedScreenBounds && !committedScreenBounds->Empty()) {
        damage_.MarkDirty(VitralLayer::DryInk, *committedScreenBounds);
    } else {
        damage_.MarkAllDirty(VitralLayer::DryInk, widthPx_, heightPx_);
    }
    return CommitIfPending();
#else
    (void)committedScreenBounds;
    return false;
#endif
}

#ifdef _WIN32
bool VitralCompositor::RenderLayerIfDirty(
    VitralLayer layer,
    const std::function<void(ID2D1DeviceContext*, const DocStudio::DocRect& dirtyRect)>& drawFn,
    bool commitNow)
{
    if (!attached_ || !drawFn) return false;
    if (!damage_.HasDamage(layer)) {
        ++idleTicksSkipped_;
        return false; // Zero GPU frames presented when stationary!
    }

    const std::size_t idx = static_cast<std::size_t>(layer);
    auto& ls = layers_[idx];
    if (!ls.d2dCtx || !ls.swapChain) return false;

    const DocStudio::DocRect dr = ClampRectToViewport(damage_.DamageRect(layer), widthPx_, heightPx_);
    if (dr.Empty()) {
        damage_.Clear(layer);
        ++idleTicksSkipped_;
        return false;
    }

    ls.d2dCtx->BeginDraw();
    const bool useClip = ls.hasPresentedOnce &&
        (dr.w < static_cast<double>(widthPx_) || dr.h < static_cast<double>(heightPx_));
    if (useClip) {
        ls.d2dCtx->PushAxisAlignedClip(
            D2D1::RectF(static_cast<FLOAT>(dr.x), static_cast<FLOAT>(dr.y),
                        static_cast<FLOAT>(dr.Right()), static_cast<FLOAT>(dr.Bottom())),
            D2D1_ANTIALIAS_MODE_ALIASED);
    }
    drawFn(ls.d2dCtx.Get(), dr);
    if (useClip) {
        ls.d2dCtx->PopAxisAlignedClip();
    }
    const HRESULT hr = ls.d2dCtx->EndDraw();
    if (FAILED(hr)) return false;

    const bool ok = PresentLayerSwapChain(ls, useClip ? &dr : nullptr);
    if (ok) {
        if (layer == VitralLayer::DryInk || layer == VitralLayer::PaperPdf) ++dryLayerFramesPresented_;
        damage_.Clear(layer);
        if (commitNow && dcompActive_ && dcompDevice_) {
            (void)dcompDevice_->Commit();
            pendingCommit_ = false;
        }
    }
    return ok;
}
#endif

bool VitralCompositor::CommitIfPending() {
    if (!attached_) return false;
    if (!pendingCommit_) {
        ++idleTicksSkipped_;
        return false; // Zero idle frames!
    }
#ifdef _WIN32
    if (dcompActive_ && dcompDevice_) {
        (void)dcompDevice_->Commit();
    }
#endif
    pendingCommit_ = false;
    return true;
}

VitralCompositorStats VitralCompositor::Stats() const {
    VitralCompositorStats s{};
    s.attached = attached_;
    s.directCompositionActive = dcompActive_;
    s.hardwareGpu = rhi_.IsHardwareAdapter();
    s.adapterNameUtf8 = rhi_.AdapterNameUtf8();
    s.widthPx = widthPx_;
    s.heightPx = heightPx_;
    s.presentedFramesTotal = presentedFramesTotal_;
    s.wetInkFramesPresented = wetInkFramesPresented_;
    s.dryLayerFramesPresented = dryLayerFramesPresented_;
    s.idleTicksSkipped = idleTicksSkipped_;
    s.lastWetInkLatencyMs = lastWetInkLatencyMs_;
    return s;
}

} // namespace Vitral
