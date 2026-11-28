#pragma once

#include "../rhi/vitral_rhi.hpp"
#include "../../core/camera.hpp"
#include "../../core/doc_types.hpp"
#include "../../core/document_model.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#ifdef _WIN32
#include <dcomp.h>
#endif

namespace Vitral {

// Independent visual layers in Vitral's DirectComposition tree.
enum class VitralLayer : std::uint8_t {
    PaperPdf = 0,
    DryInk = 1,
    WetInk = 2,
    UiOverlay = 3,
    Count = 4
};

// Per-layer dirty rectangle damage tracker: stationary layers do zero work and zero GPU presents.
class VitralDamageTracker {
public:
    void MarkDirty(VitralLayer layer, const DocStudio::DocRect& screenRect) noexcept;
    void MarkAllDirty(VitralLayer layer, int widthPx, int heightPx) noexcept;
    void MarkAllLayersDirty(int widthPx, int heightPx) noexcept;

    bool HasDamage(VitralLayer layer) const noexcept;
    bool HasAnyDamage() const noexcept;
    DocStudio::DocRect DamageRect(VitralLayer layer) const noexcept;

    void Clear(VitralLayer layer) noexcept;
    void ClearAll() noexcept;

private:
    struct LayerDamage {
        bool dirty = false;
        DocStudio::DocRect rect{};
    };
    std::array<LayerDamage, static_cast<std::size_t>(VitralLayer::Count)> layers_{};
};

struct VitralCompositorStats {
    bool attached = false;
    bool directCompositionActive = false;
    bool hardwareGpu = false;
    std::string adapterNameUtf8;
    int widthPx = 0;
    int heightPx = 0;
    std::uint64_t presentedFramesTotal = 0;
    std::uint64_t wetInkFramesPresented = 0;
    std::uint64_t dryLayerFramesPresented = 0;
    std::uint64_t idleTicksSkipped = 0;
    double lastWetInkLatencyMs = 0.0;
};

// Vitral 4-layer DirectComposition GPU compositor for Windows.
// Separates Paper/PDF, Dry Ink, Low-Latency Wet Ink, and UI Overlay into independent visuals.
// Guarantees 0 GPU frames presented when idle (no timers, strictly damage-driven).
class VitralCompositor {
public:
    VitralCompositor() = default;
    ~VitralCompositor() { Shutdown(); }

    VitralCompositor(const VitralCompositor&) = delete;
    VitralCompositor& operator=(const VitralCompositor&) = delete;

    // Attaches DirectComposition visual tree to an existing Win32 HWND.
    bool AttachHwnd(HWND hwnd, int widthPx, int heightPx, bool preferHardware = true, std::string* outErr = nullptr);
    bool Resize(int widthPx, int heightPx, std::string* outErr = nullptr);
    void Shutdown();

    bool IsAttached() const noexcept { return attached_; }
    bool IsDirectCompositionActive() const noexcept { return dcompActive_; }
    VitralRhiDevice& Rhi() noexcept { return rhi_; }
    VitralDamageTracker& Damage() noexcept { return damage_; }

    // Ultra-low-latency active stroke fast path: updates ONLY the WetInk visual's tight dirty rect
    // using unified studio/tinta_core contour geometry + DXGI partial present (never redraws dry strokes).
    bool PresentWetInkStroke(
        const DocStudio::AnnotationObject& draftStroke,
        const DocStudio::Camera2D& cam,
        const DocStudio::InkPoint* predictedTip = nullptr,
        double* outLatencyMs = nullptr);

    // Clears the WetInk layer on pen-up and marks the stroke's bounding box dirty on DryInk.
    bool EndWetInkStroke(const DocStudio::DocRect* committedScreenBounds = nullptr);

    // Renders a specific layer with a custom D2D1DeviceContext callback ONLY if that layer has damage.
    // Returns true if a frame was actually presented; returns false (0 GPU work) when not dirty.
#ifdef _WIN32
    bool RenderLayerIfDirty(
        VitralLayer layer,
        const std::function<void(ID2D1DeviceContext*, const DocStudio::DocRect& dirtyRect)>& drawFn,
        bool commitNow = true);
#endif

    // Advances compositor only if any layer has pending damage. Skips with 0 GPU presents when idle.
    bool CommitIfPending();

    VitralCompositorStats Stats() const;

private:
#ifdef _WIN32
    struct LayerSurface {
        Microsoft::WRL::ComPtr<IDXGISwapChain1> swapChain;
        HANDLE waitableObj = nullptr;
        Microsoft::WRL::ComPtr<ID2D1DeviceContext> d2dCtx;
        Microsoft::WRL::ComPtr<ID2D1Bitmap1> targetBitmap;
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> solidBrush;
        Microsoft::WRL::ComPtr<IDCompositionVisual> visual;
        bool hasPresentedOnce = false;

        void Reset() {
            solidBrush.Reset();
            if (d2dCtx) d2dCtx->SetTarget(nullptr);
            targetBitmap.Reset();
            d2dCtx.Reset();
            visual.Reset();
            swapChain.Reset();
            if (waitableObj) {
                CloseHandle(waitableObj);
                waitableObj = nullptr;
            }
            hasPresentedOnce = false;
        }
    };

    bool RecreateLayerSurfaces(int widthPx, int heightPx, std::string* outErr);
    bool PresentLayerSwapChain(LayerSurface& ls, const DocStudio::DocRect* dirtyRect);

    HWND hwnd_ = nullptr;
    Microsoft::WRL::ComPtr<IDCompositionDevice> dcompDevice_;
    Microsoft::WRL::ComPtr<IDCompositionTarget> dcompTarget_;
    Microsoft::WRL::ComPtr<IDCompositionVisual> rootVisual_;
    std::array<LayerSurface, static_cast<std::size_t>(VitralLayer::Count)> layers_{};
#endif

    VitralRhiDevice rhi_;
    VitralDamageTracker damage_;
    bool attached_ = false;
    bool dcompActive_ = false;
    bool pendingCommit_ = false;
    int widthPx_ = 0;
    int heightPx_ = 0;

    bool hasPrevWetRect_ = false;
    DocStudio::DocRect prevWetRect_{};

    std::uint64_t presentedFramesTotal_ = 0;
    std::uint64_t wetInkFramesPresented_ = 0;
    std::uint64_t dryLayerFramesPresented_ = 0;
    std::uint64_t idleTicksSkipped_ = 0;
    double lastWetInkLatencyMs_ = 0.0;
};

} // namespace Vitral
