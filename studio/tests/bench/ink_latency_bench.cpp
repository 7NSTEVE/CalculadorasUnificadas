#include "bench_common.hpp"

#include "../../core/camera.hpp"
#include "../../core/doc_types.hpp"
#include "../../core/document_model.hpp"
#include "../../core/ink_engine.hpp"
#include "../../engine/compositor/vitral_compositor.hpp"
#include "../../render/d2d_renderer.hpp"

#include <cmath>
#include <vector>

namespace CuadernuBench {

namespace {

using CreateSynthDevFn = HSYNTHETICPOINTERDEVICE(WINAPI*)(POINTER_INPUT_TYPE, ULONG, POINTER_FEEDBACK_MODE);
using InjectSynthFn = BOOL(WINAPI*)(HSYNTHETICPOINTERDEVICE, const POINTER_TYPE_INFO*, UINT32);
using DestroySynthDevFn = VOID(WINAPI*)(HSYNTHETICPOINTERDEVICE);

struct BenchWindowState {
    DocStudio::DocumentModel* doc = nullptr;
    DocStudio::D2DRenderer* renderer = nullptr;
    DocStudio::Camera2D camera{};
    DocStudio::AnnotationObject activeDraft{};
    DocStudio::ViewportOverlayState overlay{};
    int width = 1280;
    int height = 720;

    std::int64_t pendingSampleStartQpc = 0;
    bool expectingSample = false;
    std::vector<double> latenciesMs;
    std::uint64_t syntheticClockMs = 0;
};

LRESULT CALLBACK InkBenchWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* st = reinterpret_cast<BenchWindowState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        return TRUE;
    }
    if (!st) return DefWindowProcW(hwnd, msg, wParam, lParam);

    auto handleStrokeSample = [&](double sx, double sy, float pressure, float tiltX, float tiltY) {
        const DocStudio::DocPoint wp = st->camera.ScreenToWorld(sx, sy);
        st->syntheticClockMs += 8;
        st->activeDraft.inkPoints.push_back({ wp.x, wp.y, pressure, tiltX, tiltY, st->syntheticClockMs });
        if (st->activeDraft.inkPoints.size() > 64u) {
            st->activeDraft.inkPoints.erase(st->activeDraft.inkPoints.begin());
        }
        st->activeDraft.RecomputeBounds();

        // Mirror main_studio.cpp behavior: prediction + full scene repaint via RenderViewport
        DocStudio::InkPoint predicted{};
        (void)DocStudio::InkEngine::PredictNextInkPoint(st->activeDraft.inkPoints, predicted, 12.0);

        st->overlay.draftObject = &st->activeDraft;
        st->renderer->RenderViewport(*st->doc, st->camera, st->width, st->height, nullptr, 1, nullptr, &st->overlay);
        const std::int64_t tEnd = QpcNow();
        if (st->expectingSample) {
            st->latenciesMs.push_back(QpcDeltaMs(st->pendingSampleStartQpc, tEnd));
            st->expectingSample = false;
        }
    };

    switch (msg) {
    case WM_POINTERDOWN:
    case WM_POINTERUPDATE: {
        const UINT32 pid = GET_POINTERID_WPARAM(wParam);
        POINTER_INFO pi{};
        if (GetPointerInfo(pid, &pi)) {
            POINT pt = pi.ptPixelLocation;
            ScreenToClient(hwnd, &pt);
            float pressure = 0.65f;
            float tiltX = 0.0f;
            float tiltY = 0.0f;
            if (pi.pointerType == PT_PEN) {
                POINTER_PEN_INFO pen{};
                if (GetPointerPenInfo(pid, &pen)) {
                    if (pen.penMask & PEN_MASK_PRESSURE) {
                        pressure = static_cast<float>(pen.pressure) / 1024.0f;
                    }
                    if (pen.penMask & PEN_MASK_TILT_X) tiltX = static_cast<float>(pen.tiltX);
                    if (pen.penMask & PEN_MASK_TILT_Y) tiltY = static_cast<float>(pen.tiltY);
                }
            }
            handleStrokeSample(static_cast<double>(pt.x), static_cast<double>(pt.y), pressure, tiltX, tiltY);
            return 0;
        }
        break;
    }
    case WM_MOUSEMOVE: {
        const int x = static_cast<int>(static_cast<short>(LOWORD(lParam)));
        const int y = static_cast<int>(static_cast<short>(HIWORD(lParam)));
        handleStrokeSample(static_cast<double>(x), static_cast<double>(y), 0.72f, 8.0f, -4.0f);
        return 0;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        BeginPaint(hwnd, &ps);
        EndPaint(hwnd, &ps);
        return 0;
    }
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

DocStudio::DocumentModel BuildRealisticInkPage(int strokeCount) {
    DocStudio::DocumentModel doc;
    doc.ResetToBlank(DocStudio::DocumentMode::InfiniteCanvas);
    doc.SetCanvasBackground(DocStudio::PaperPattern::Grid);

    for (int s = 0; s < strokeCount; ++s) {
        DocStudio::AnnotationObject obj{};
        obj.kind = DocStudio::ObjectKind::InkStroke;
        obj.penStyle = (s % 10 == 0) ? DocStudio::InkPenStyle::Highlighter : DocStudio::InkPenStyle::Fountain;
        obj.isHighlighter = (obj.penStyle == DocStudio::InkPenStyle::Highlighter);
        obj.strokeWidth = obj.isHighlighter ? 14.0 : 2.4;
        obj.strokeColor = obj.isHighlighter
            ? DocStudio::DocColor::RGBA(245, 200, 40, 255)
            : DocStudio::DocColor::RGBA(24, 38, 66, 255);
        const double baseX = 40.0 + (s % 10) * 115.0;
        const double baseY = 40.0 + (s / 10) * 42.0;
        obj.inkPoints.reserve(40);
        for (int p = 0; p < 40; ++p) {
            const double t = static_cast<double>(p) / 39.0;
            const double x = baseX + t * 95.0;
            const double y = baseY + std::sin(t * 9.42 + static_cast<double>(s) * 0.3) * 10.0;
            obj.inkPoints.push_back({ x, y, 0.35f + 0.45f * static_cast<float>(std::sin(t * 3.14159)), 6.0f, -3.0f,
                                      static_cast<std::uint64_t>(s * 400 + p * 8) });
        }
        obj.RecomputeBounds();
        doc.AddCanvasObject(std::move(obj));
    }
    return doc;
}

LatencyStats MeasurePassOnHwnd(
    DocStudio::DocumentModel& doc,
    bool hardwareAccel,
    int sampleCount,
    bool& outSyntheticPenUsed,
    std::string& outMethod)
{
    outSyntheticPenUsed = false;
    outMethod = "offscreen_d2d";

    static bool clsRegistered = false;
    const wchar_t* kCls = L"CuadernU_InkLatencyBenchWnd";
    if (!clsRegistered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = InkBenchWndProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = kCls;
        RegisterClassExW(&wc);
        clsRegistered = true;
    }

    DocStudio::D2DRenderer ren;
    ren.InitializeFactories();
    ren.SetHardwareAcceleration(hardwareAccel);

    BenchWindowState st{};
    st.doc = &doc;
    st.renderer = &ren;
    st.width = 1280;
    st.height = 720;
    st.camera.panX = 0.0;
    st.camera.panY = 0.0;
    st.camera.zoom = 1.0;
    st.activeDraft.kind = DocStudio::ObjectKind::InkStroke;
    st.activeDraft.strokeWidth = 2.6;
    st.activeDraft.strokeColor = DocStudio::DocColor::RGBA(26, 115, 232, 255);
    st.activeDraft.penStyle = DocStudio::InkPenStyle::Fountain;

    // Place window on the primary monitor top-left without stealing focus
    HWND hwnd = CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        kCls,
        L"CuadernU Ink Bench",
        WS_POPUP,
        40, 40, st.width, st.height,
        nullptr, nullptr, GetModuleHandleW(nullptr), &st);

    if (!hwnd) {
        // Fallback: offscreen measurement
        std::vector<double> samples;
        samples.reserve(static_cast<std::size_t>(sampleCount));
        DocStudio::RasterImageBgra32 img;
        for (int i = 0; i < sampleCount; ++i) {
            st.activeDraft.inkPoints.push_back({ 120.0 + i * 6.0, 240.0 + std::sin(i * 0.25) * 40.0, 0.7f, 0, 0, static_cast<std::uint64_t>(i * 8) });
            st.activeDraft.RecomputeBounds();
            st.overlay.draftObject = &st.activeDraft;
            const auto t0 = QpcNow();
            ren.RenderHwndViewportToOffscreen(doc, st.camera, st.width, st.height, nullptr, img, &st.overlay);
            const auto t1 = QpcNow();
            samples.push_back(QpcDeltaMs(t0, t1));
        }
        return ComputeStats(std::move(samples));
    }

    ShowWindow(hwnd, SW_SHOWNOACTIVATE);
    UpdateWindow(hwnd);
    ren.AttachHwnd(hwnd, st.width, st.height);
    // Warm up 2 frames
    for (int w = 0; w < 2; ++w) {
        ren.RenderViewport(doc, st.camera, st.width, st.height, nullptr, 1, nullptr, &st.overlay);
    }

    // Attempt real Windows InjectSyntheticPointerInput(PT_PEN) first
    HMODULE hUser32 = GetModuleHandleW(L"user32.dll");
    auto pCreate = hUser32 ? reinterpret_cast<CreateSynthDevFn>(GetProcAddress(hUser32, "CreateSyntheticPointerDevice")) : nullptr;
    auto pInject = hUser32 ? reinterpret_cast<InjectSynthFn>(GetProcAddress(hUser32, "InjectSyntheticPointerInput")) : nullptr;
    auto pDestroy = hUser32 ? reinterpret_cast<DestroySynthDevFn>(GetProcAddress(hUser32, "DestroySyntheticPointerDevice")) : nullptr;

    HSYNTHETICPOINTERDEVICE hPenDev = nullptr;
    if (pCreate && pInject && pDestroy) {
        hPenDev = pCreate(PT_PEN, 1, POINTER_FEEDBACK_NONE);
    }

    RECT winRect{};
    GetWindowRect(hwnd, &winRect);

    auto pumpMessagesUntil = [&](DWORD maxWaitMs) {
        const std::int64_t deadlineStart = QpcNow();
        MSG m{};
        while (st.expectingSample && QpcDeltaMs(deadlineStart, QpcNow()) < static_cast<double>(maxWaitMs)) {
            while (PeekMessageW(&m, hwnd, 0, 0, PM_REMOVE)) {
                TranslateMessage(&m);
                DispatchMessageW(&m);
            }
            if (st.expectingSample) Sleep(0);
        }
    };

    if (hPenDev) {
        bool injectedOk = true;
        for (int i = 0; i < sampleCount; ++i) {
            POINTER_TYPE_INFO pti{};
            pti.type = PT_PEN;
            pti.penInfo.pointerInfo.pointerType = PT_PEN;
            pti.penInfo.pointerInfo.pointerId = 1;
            pti.penInfo.pointerInfo.ptPixelLocation.x = winRect.left + 120 + (i * 7) % (st.width - 240);
            pti.penInfo.pointerInfo.ptPixelLocation.y = winRect.top + 220 + static_cast<LONG>(std::sin(i * 0.22) * 80.0);
            pti.penInfo.pointerInfo.pointerFlags =
                (i == 0)
                    ? (POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT | POINTER_FLAG_DOWN)
                    : (POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT | POINTER_FLAG_UPDATE);
            pti.penInfo.penFlags = PEN_FLAG_NONE;
            pti.penInfo.penMask = PEN_MASK_PRESSURE | PEN_MASK_TILT_X | PEN_MASK_TILT_Y;
            pti.penInfo.pressure = 520 + static_cast<UINT32>((i * 19) % 420);
            pti.penInfo.tiltX = 12;
            pti.penInfo.tiltY = -6;

            st.expectingSample = true;
            st.pendingSampleStartQpc = QpcNow();
            if (!pInject(hPenDev, &pti, 1)) {
                injectedOk = false;
                st.expectingSample = false;
                break;
            }
            pumpMessagesUntil(250);
            if (st.expectingSample) {
                // Window might be occluded or UIPI prevented delivery
                injectedOk = false;
                st.expectingSample = false;
                break;
            }
        }
        // Release pen cleanly
        POINTER_TYPE_INFO upInfo{};
        upInfo.type = PT_PEN;
        upInfo.penInfo.pointerInfo.pointerType = PT_PEN;
        upInfo.penInfo.pointerInfo.pointerId = 1;
        upInfo.penInfo.pointerInfo.ptPixelLocation.x = winRect.left + 200;
        upInfo.penInfo.pointerInfo.ptPixelLocation.y = winRect.top + 220;
        upInfo.penInfo.pointerInfo.pointerFlags = POINTER_FLAG_UP;
        pInject(hPenDev, &upInfo, 1);
        pDestroy(hPenDev);

        if (injectedOk && st.latenciesMs.size() >= static_cast<std::size_t>(sampleCount / 2)) {
            outSyntheticPenUsed = true;
            outMethod = hardwareAccel ? "synthetic_pen_hwnd_d2d_hw" : "synthetic_pen_hwnd_d2d_sw";
        }
    }

    if (!outSyntheticPenUsed) {
        // Fallback: direct synchronous WM_MOUSEMOVE dispatch into the live HWND D2D render target
        st.latenciesMs.clear();
        st.activeDraft.inkPoints.clear();
        for (int i = 0; i < sampleCount; ++i) {
            const int x = 120 + (i * 7) % (st.width - 240);
            const int y = 220 + static_cast<int>(std::sin(i * 0.22) * 80.0);
            st.expectingSample = true;
            st.pendingSampleStartQpc = QpcNow();
            SendMessageW(hwnd, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(x, y));
        }
        outMethod = hardwareAccel ? "wm_mousemove_hwnd_d2d_hw" : "wm_mousemove_hwnd_d2d_sw";
    }

    ren.DiscardDeviceResources();
    DestroyWindow(hwnd);
    return ComputeStats(std::move(st.latenciesMs));
}

} // namespace

InkLatencyBenchResult RunInkLatencyBench(bool quickMode) {
    InkLatencyBenchResult res{};
    res.backgroundStrokeCount = 150;
    res.viewportW = 1280;
    res.viewportH = 720;

    DocStudio::DocumentModel doc = BuildRealisticInkPage(res.backgroundStrokeCount);
    const int sampleCount = quickMode ? 35 : 90;

    bool synSw = false;
    bool synHw = false;
    res.softwareFullFrameMs = MeasurePassOnHwnd(doc, false, sampleCount, synSw, res.methodSoftware);
    res.hardwareFullFrameMs = MeasurePassOnHwnd(doc, true, sampleCount, synHw, res.methodHardware);
    res.syntheticPointerApiUsed = (synSw || synHw);

    // Phase 2: Measure Vitral DirectComposition dedicated Wet-Ink Layer latency over an HWND
    {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"CuadernU_VitralWetInkBenchWnd";
        RegisterClassExW(&wc);

        HWND vHwnd = CreateWindowExW(
            WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_NOREDIRECTIONBITMAP,
            wc.lpszClassName, L"Vitral WetInk Bench", WS_POPUP,
            60, 60, res.viewportW, res.viewportH,
            nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        if (vHwnd) {
            ShowWindow(vHwnd, SW_SHOWNOACTIVATE);
            Vitral::VitralCompositor comp;
            if (comp.AttachHwnd(vHwnd, res.viewportW, res.viewportH, true, nullptr)) {
                res.vitralDirectCompositionUsed = comp.IsDirectCompositionActive();
                DocStudio::Camera2D cam{};
                cam.zoom = 1.0;
                DocStudio::AnnotationObject wetStroke{};
                wetStroke.kind = DocStudio::ObjectKind::InkStroke;
                wetStroke.penStyle = DocStudio::InkPenStyle::Fountain;
                wetStroke.strokeWidth = 2.6;
                wetStroke.strokeColor = DocStudio::DocColor::RGBA(26, 115, 232, 255);

                // Warm up 2 frames
                wetStroke.inkPoints.push_back({ 100.0, 200.0, 0.7f, 6.0f, -3.0f, 8 });
                wetStroke.inkPoints.push_back({ 110.0, 204.0, 0.72f, 6.0f, -3.0f, 16 });
                (void)comp.PresentWetInkStroke(wetStroke, cam, nullptr, nullptr);

                std::vector<double> wetSamples;
                wetSamples.reserve(static_cast<std::size_t>(sampleCount));
                for (int i = 0; i < sampleCount; ++i) {
                    wetStroke.inkPoints.push_back({
                        120.0 + (i * 7) % (res.viewportW - 240),
                        220.0 + std::sin(i * 0.22) * 80.0,
                        0.68f, 6.0f, -3.0f,
                        static_cast<std::uint64_t>((i + 3) * 8)
                    });
                    if (wetStroke.inkPoints.size() > 64u) wetStroke.inkPoints.erase(wetStroke.inkPoints.begin());
                    DocStudio::InkPoint pred{};
                    const bool hasPred = DocStudio::InkEngine::PredictNextInkPoint(wetStroke.inkPoints, pred, 12.0);
                    double latMs = 0.0;
                    if (comp.PresentWetInkStroke(wetStroke, cam, hasPred ? &pred : nullptr, &latMs)) {
                        wetSamples.push_back(latMs);
                    }
                }
                (void)comp.EndWetInkStroke();
                res.vitralWetInkMs = ComputeStats(std::move(wetSamples));
                comp.Shutdown();
            }
            DestroyWindow(vHwnd);
        }
    }

    // Pure InkEngine CPU smoothing + prediction microbenchmark (120-point stroke)
    std::vector<DocStudio::InkPoint> rawStroke;
    rawStroke.reserve(120);
    for (int i = 0; i < 120; ++i) {
        const double t = static_cast<double>(i) / 119.0;
        rawStroke.push_back({ 80.0 + t * 420.0, 180.0 + std::sin(t * 12.56) * 35.0,
                              0.55f + 0.35f * static_cast<float>(std::cos(t * 6.28)), 5.0f, -2.0f,
                              static_cast<std::uint64_t>(i * 8) });
    }
    const int cpuIters = quickMode ? 80 : 250;
    std::vector<double> cpuUs;
    cpuUs.reserve(static_cast<std::size_t>(cpuIters));
    for (int i = 0; i < cpuIters; ++i) {
        const auto t0 = QpcNow();
        auto smoothed = DocStudio::InkEngine::SmoothInkStroke(rawStroke, 0.65);
        DocStudio::InkPoint pred{};
        (void)DocStudio::InkEngine::PredictNextInkPoint(smoothed, pred, 12.0);
        const auto t1 = QpcNow();
        cpuUs.push_back(QpcDeltaUs(t0, t1));
    }
    res.inkSmoothPredictUs = ComputeStats(std::move(cpuUs));

    res.notes = res.syntheticPointerApiUsed
        ? "Measured via real Windows InjectSyntheticPointerInput(PT_PEN) -> WM_POINTER -> D2DRenderer::RenderViewport (EndDraw)."
        : "InjectSyntheticPointerInput unavailable or occluded; measured via live HWND WM_MOUSEMOVE -> D2DRenderer::RenderViewport (EndDraw).";
    return res;
}

} // namespace CuadernuBench
