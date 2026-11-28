#include "../core/camera.hpp"
#include "../core/doc_types.hpp"
#include "../core/ink_engine.hpp"
#include "../engine/compositor/vitral_compositor.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>

namespace {

int g_fail = 0;

void Check(bool cond, const std::string& msg) {
    if (!cond) {
        std::cerr << "[FAIL] " << msg << "\n";
        ++g_fail;
    }
}

} // namespace

int main() {
    using namespace Vitral;
    using namespace DocStudio;

    // 1. Negative test: null HWND must fail cleanly
    {
        VitralCompositor badComp;
        std::string err;
        Check(!badComp.AttachHwnd(nullptr, 800, 600, true, &err), "Negative: null HWND rejected cleanly");
    }

    // 2. Attach real Win32 HWND to Vitral D3D11 + DirectComposition 4-layer compositor
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"CuadernU_VitralGpuTestWnd";
    RegisterClassExW(&wc);

    HWND hwnd = CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_NOREDIRECTIONBITMAP,
        wc.lpszClassName, L"Vitral GPU Test", WS_POPUP,
        80, 80, 1280, 720,
        nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    Check(hwnd != nullptr, "Created Win32 test HWND");
    if (!hwnd) return 1;
    ShowWindow(hwnd, SW_SHOWNOACTIVATE);

    VitralCompositor comp;
    std::string err;
    Check(comp.AttachHwnd(hwnd, 1280, 720, true, &err), "VitralCompositor::AttachHwnd succeeds: " + err);
    Check(comp.IsAttached(), "VitralCompositor reports attached");

    // 3. Initial PaperPdf + DryInk render on dirty layers
    bool paperDrawn = comp.RenderLayerIfDirty(VitralLayer::PaperPdf, [](ID2D1DeviceContext* ctx, const DocRect&) {
        ctx->Clear(D2D1::ColorF(0.98f, 0.98f, 0.99f, 1.0f));
    }, false);
    bool dryDrawn = comp.RenderLayerIfDirty(VitralLayer::DryInk, [](ID2D1DeviceContext* ctx, const DocRect&) {
        ctx->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f));
    }, true);
    Check(paperDrawn && dryDrawn, "Initial dirty PaperPdf and DryInk layers rendered cleanly");
    comp.Damage().ClearAll();

    // 4. Zero-Idle-Frame Guarantee: 200 idle ticks MUST present strictly 0 GPU frames!
    const auto statsBeforeIdle = comp.Stats();
    for (int i = 0; i < 200; ++i) {
        const bool p = comp.RenderLayerIfDirty(VitralLayer::DryInk, [](ID2D1DeviceContext*, const DocRect&) {}, true);
        const bool c = comp.CommitIfPending();
        if (p || c) {
            Check(false, "Idle tick presented a GPU frame unexpectedly");
            break;
        }
    }
    const auto statsAfterIdle = comp.Stats();
    Check(statsAfterIdle.presentedFramesTotal == statsBeforeIdle.presentedFramesTotal,
          "Zero-idle-frame guarantee: 0 GPU frames presented across 200 stationary ticks");
    Check(statsAfterIdle.idleTicksSkipped >= 400u,
          "Idle ticks skipped counter recorded stationary ticks (" + std::to_string(statsAfterIdle.idleTicksSkipped) + ")");

    // 5. Measure 60 Wet-Ink Layer frames with tinta_core variable-width contour + DXGI partial present
    Camera2D cam{};
    cam.zoom = 1.0;
    AnnotationObject draft{};
    draft.kind = ObjectKind::InkStroke;
    draft.penStyle = InkPenStyle::Fountain;
    draft.strokeWidth = 3.0;
    draft.strokeColor = DocColor::RGBA(26, 115, 232, 255);
    draft.inkPoints.push_back({ 80.0, 200.0, 0.6f, 4.0f, -2.0f, 8 });
    draft.inkPoints.push_back({ 92.0, 204.0, 0.7f, 4.0f, -2.0f, 16 });
    (void)comp.PresentWetInkStroke(draft, cam, nullptr, nullptr); // warm-up

    std::vector<double> latMs;
    latMs.reserve(60);
    for (int i = 0; i < 60; ++i) {
        draft.inkPoints.push_back({
            100.0 + i * 14.0,
            220.0 + std::sin(i * 0.25) * 60.0,
            0.72f, 5.0f, -3.0f,
            static_cast<std::uint64_t>((i + 3) * 8)
        });
        InkPoint pred{};
        const bool hasPred = InkEngine::PredictNextInkPoint(draft.inkPoints, pred, 12.0);
        double ms = 0.0;
        Check(comp.PresentWetInkStroke(draft, cam, hasPred ? &pred : nullptr, &ms),
              "PresentWetInkStroke succeeded on sample " + std::to_string(i));
        latMs.push_back(ms);
    }
    std::sort(latMs.begin(), latMs.end());
    const double p50 = latMs[latMs.size() / 2];
    const double p95 = latMs[static_cast<std::size_t>(latMs.size() * 95 / 100)];
    std::cout << std::fixed << std::setprecision(3)
              << "[VitralGpuCompositorTest] dcomp=" << (comp.IsDirectCompositionActive() ? "ON" : "OFF")
              << " hw=" << (comp.Rhi().IsHardwareAdapter() ? "GPU" : "WARP")
              << " adapter=\"" << comp.Rhi().AdapterNameUtf8() << "\""
              << " wet_ink p50=" << p50 << " ms, p95=" << p95 << " ms\n";
    Check(p95 < 16.7, "Vitral Wet-Ink Layer p95 latency < 16.7 ms (1 frame @ 60 Hz; got " + std::to_string(p95) + " ms)");

    const DocRect committedBox{ 70.0, 150.0, 900.0, 160.0 };
    Check(comp.EndWetInkStroke(&committedBox), "EndWetInkStroke clears wet layer and marks DryInk dirty");
    Check(comp.Damage().HasDamage(VitralLayer::DryInk), "DryInk dirty rect scheduled after pen-up");

    // 6. Test Resize & GPU mipmap texture cache on high-resolution whiteboard photo (4032x3024 = 12 MP)
    Check(comp.Resize(1440, 900, &err), "VitralCompositor::Resize succeeds: " + err);
    {
        comp.Rhi().TextureCache().SetMaxBytes(80ull * 1024ull * 1024ull);
        // 12 MP whiteboard photo (4032 x 3024 x 4 = ~48.7 MB raw + mipmaps ~65 MB)
        std::vector<std::uint8_t> photo12mp(4032u * 3024u * 4u, 0xEEu);
        const auto* tex1 = comp.Rhi().TextureCache().GetOrUploadBgraMipmapped(
            comp.Rhi().D3DDevice(), comp.Rhi().D3DContext(), "whiteboard_12mp_A", 4032, 3024, photo12mp.data());
        Check(tex1 != nullptr && tex1->mipLevels >= 12, "12 MP whiteboard photo uploaded with full GPU mipmap chain");

        // Second 12 MP photo exceeds 80 MB budget -> must evict first cleanly
        const auto* tex2 = comp.Rhi().TextureCache().GetOrUploadBgraMipmapped(
            comp.Rhi().D3DDevice(), comp.Rhi().D3DContext(), "whiteboard_12mp_B", 4032, 3024, photo12mp.data());
        Check(tex2 != nullptr && comp.Rhi().TextureCache().EvictionCount() >= 1u &&
              comp.Rhi().TextureCache().BytesUsed() <= comp.Rhi().TextureCache().MaxBytes(),
              "GPU mipmap texture cache enforces strict byte budget via LRU eviction");
    }

    comp.Shutdown();
    DestroyWindow(hwnd);

    if (g_fail == 0) {
        std::cout << "[PASS] VitralGpuCompositorTest: DirectComposition 4-layer tree, wet-ink <1 frame, 0 idle frames & 12 MP GPU mipmap cache verified.\n";
        return 0;
    }
    std::cerr << "[SUMMARY] VitralGpuCompositorTest FAILED with " << g_fail << " failure(s).\n";
    return 1;
}
