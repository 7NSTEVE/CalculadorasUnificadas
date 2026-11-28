#include "studio_tutor_panel.hpp"
#include "../core/utf_conv.hpp"
#include "../engine/three_d/physics_scenes_3d.hpp"
#include "../engine/three_d/vitral_3d_renderer.hpp"
#include "../pdf/winrt_adapters.hpp"
#include "../tutor/tutor_whiteboard_protocol.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace DocStudio::Tutor {

using nlohmann::json;

#ifdef _WIN32
namespace {

constexpr wchar_t kTutorWndClass[] = L"CuadernU_VitralNativeTutor3DWnd";

UINT DpiDeVentana(HWND h) {
    using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
    using GetDpiForSystemFn = UINT(WINAPI*)();
    static const auto pGetDpiWnd = reinterpret_cast<GetDpiForWindowFn>(
        GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow"));
    static const auto pGetDpiSys = reinterpret_cast<GetDpiForSystemFn>(
        GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForSystem"));
    UINT dpi = 0;
    if (pGetDpiWnd && h && IsWindow(h)) dpi = pGetDpiWnd(h);
    else if (pGetDpiSys) dpi = pGetDpiSys();
    return dpi >= 96 ? dpi : 96;
}

const std::vector<std::string>& AllPhysicsFamilyKeys() {
    static const std::vector<std::string> kFams = {
        "resorte", "pendulo", "cuerda", "onda_tubo", "interferencia",
        "gauss", "capacitor", "circuito_dc", "campo_b", "induccion",
        "ciclo_termo", "carnot", "lente_espejo", "prisma_snell"
    };
    return kFams;
}

} // namespace
#endif

struct StudioTutorPanel::Impl {
#ifdef _WIN32
    HWND hwnd = nullptr;
    HWND ownerHwnd = nullptr;
    UiGlass::GlassSettings glass{};
    BakeCallbackFn onBake;
    StatusCallbackFn onStatus;

    Vitral::ThreeD::Vitral3DRenderer renderer3d;
    Vitral::ThreeD::Scene3D scene;
    RasterImageBgra32 lastFrame;
    std::string activeFamily = "resorte";
    json activeParams = json::object();
    std::string telemetryUtf8;
    std::size_t familyIndex = 0;
    bool native3dReady = false;
    bool dirty = true;
    bool dragging = false;
    POINT lastMouse{};

    void RebuildActiveScene() {
        const auto prevCam = scene.camera;
        const bool hadMeshes = !scene.meshes.empty();
        const auto built = Vitral::ThreeD::NativePhysicsScenes3D::BuildFromApoyoJson(
            json{ { "modelo", activeFamily }, { "parametros", activeParams } }, 0.25f, 0.5f);
        if (built.ok) {
            scene = built.scene;
            if (hadMeshes) scene.camera = prevCam;
            telemetryUtf8 = built.liveTelemetryUtf8;
            dirty = true;
            renderer3d.MarkDirty();
        }
    }

    void RenderIfDirty(int w, int h) {
        const int rw = std::clamp(w, 320, 1920);
        const int rh = std::clamp(h, 240, 1200);
        if (!dirty && lastFrame.Valid() && lastFrame.width == rw && lastFrame.height == rh) {
            return; // Strict 0 idle GPU frames!
        }
        if (!renderer3d.IsInitialized()) {
            renderer3d.Initialize();
        }
        if (scene.meshes.empty()) {
            RebuildActiveScene();
        }
        scene.clearColor = glass.IsDark()
            ? Vitral::ThreeD::Vec4{ 0.086f, 0.090f, 0.102f, 1.0f }
            : Vitral::ThreeD::Vec4{ 0.969f, 0.969f, 0.961f, 1.0f };
        renderer3d.MarkDirty();
        if (renderer3d.RenderToBgra32(scene, rw, rh, lastFrame)) {
            dirty = false;
            native3dReady = true;
        }
    }

    void PaintNative3D(HWND wnd) {
        PAINTSTRUCT ps{};
        HDC hdc = BeginPaint(wnd, &ps);
        RECT rc{};
        GetClientRect(wnd, &rc);
        const int w = (std::max)(1, static_cast<int>(rc.right - rc.left));
        const int h = (std::max)(1, static_cast<int>(rc.bottom - rc.top));
        const int headerH = MulDiv(44, static_cast<int>(DpiDeVentana(wnd)), 96);
        const int viewH = (std::max)(1, h - headerH);

        RenderIfDirty(w, viewH);

        const auto pal = UiGlass::GetPalette(glass);
        RECT hdrRc{ 0, 0, w, headerH };
        HBRUSH hBr = CreateSolidBrush(RGB(pal.contentPaper.r, pal.contentPaper.g, pal.contentPaper.b));
        FillRect(hdc, &hdrRc, hBr);
        DeleteObject(hBr);

        const int dpi = static_cast<int>(DpiDeVentana(wnd));
        HFONT hf = CreateFontW(-MulDiv(14, dpi, 96), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
            DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
        HFONT oldF = hf ? static_cast<HFONT>(SelectObject(hdc, hf)) : nullptr;
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, RGB(pal.labelPrimary.r, pal.labelPrimary.g, pal.labelPrimary.b));
        const std::wstring titleW = Utf8ToWide("Vitral 3D Nativo \xC2\xB7 " + activeFamily + " \xC2\xB7 " + telemetryUtf8 +
            "  [Arrastrar: orbitar | Rueda: zoom | \xE2\x86\x90/\xE2\x86\x92: escena | C: corte]");
        RECT txtRc{ 14, 0, w - 14, headerH };
        DrawTextW(hdc, titleW.c_str(), -1, &txtRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        if (oldF) SelectObject(hdc, oldF);
        if (hf) DeleteObject(hf);

        if (lastFrame.Valid()) {
            BITMAPINFO bmi{};
            bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bmi.bmiHeader.biWidth = lastFrame.width;
            bmi.bmiHeader.biHeight = -lastFrame.height;
            bmi.bmiHeader.biPlanes = 1;
            bmi.bmiHeader.biBitCount = 32;
            bmi.bmiHeader.biCompression = BI_RGB;
            StretchDIBits(
                hdc,
                0, headerH, w, viewH,
                0, 0, lastFrame.width, lastFrame.height,
                lastFrame.pixels.data(), &bmi, DIB_RGB_COLORS, SRCCOPY);
        }

        EndPaint(wnd, &ps);
    }

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        Impl* self = reinterpret_cast<Impl*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (msg == WM_NCCREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            self = reinterpret_cast<Impl*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
            return TRUE;
        }
        if (!self) return DefWindowProcW(hwnd, msg, wp, lp);

        switch (msg) {
        case WM_PAINT:
            self->PaintNative3D(hwnd);
            return 0;
        case WM_SIZE:
            self->dirty = true;
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case WM_LBUTTONDOWN:
            self->dragging = true;
            self->lastMouse = { static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp)) };
            SetCapture(hwnd);
            return 0;
        case WM_LBUTTONUP:
            if (self->dragging) {
                self->dragging = false;
                ReleaseCapture();
            }
            return 0;
        case WM_MOUSEMOVE:
            if (self->dragging) {
                const POINT pt{ static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp)) };
                self->scene.camera.OrbitBy(
                    static_cast<float>(pt.x - self->lastMouse.x) * 0.01f,
                    static_cast<float>(pt.y - self->lastMouse.y) * 0.01f);
                self->lastMouse = pt;
                self->dirty = true;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            break;
        case WM_MOUSEWHEEL: {
            const int delta = GET_WHEEL_DELTA_WPARAM(wp);
            self->scene.camera.ZoomBy(delta > 0 ? 0.9f : 1.11f);
            self->dirty = true;
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        case WM_KEYDOWN: {
            const auto& fams = AllPhysicsFamilyKeys();
            if (wp == VK_RIGHT || wp == VK_LEFT) {
                self->familyIndex = (wp == VK_RIGHT)
                    ? ((self->familyIndex + 1u) % fams.size())
                    : ((self->familyIndex + fams.size() - 1u) % fams.size());
                self->activeFamily = fams[self->familyIndex];
                self->RebuildActiveScene();
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (wp == 'C') {
                self->scene.camera.clipEnabled = !self->scene.camera.clipEnabled;
                self->scene.camera.activeClipPlaneCount = self->scene.camera.clipEnabled ? 1 : 0;
                self->dirty = true;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (wp == 'R') {
                self->scene.camera.ApplyPreset(Vitral::ThreeD::CameraPreset3D::Perspectiva);
                self->dirty = true;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            break;
        }
        case WM_CLOSE:
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            self->native3dReady = false;
            self->hwnd = nullptr;
            return 0;
        default:
            break;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
#endif
};

StudioTutorPanel::StudioTutorPanel() : impl_(new Impl()) {}

StudioTutorPanel::~StudioTutorPanel() {
#ifdef _WIN32
    Close();
#endif
    delete impl_;
    impl_ = nullptr;
}

#ifdef _WIN32
bool StudioTutorPanel::OpenOrFocus(
    HWND ownerHwnd,
    const UiGlass::GlassSettings& glassSettings,
    const AiProviderVault* /*optionalVault*/,
    BakeCallbackFn onBakeToDocument,
    StatusCallbackFn onStatusUpdate,
    std::string* outErr,
    bool backgroundStealth)
{
    impl_->glass = glassSettings;
    impl_->ownerHwnd = ownerHwnd;
    impl_->onBake = std::move(onBakeToDocument);
    impl_->onStatus = std::move(onStatusUpdate);

    if (impl_->hwnd && IsWindow(impl_->hwnd)) {
        if (!backgroundStealth) {
            if (IsIconic(impl_->hwnd)) ShowWindow(impl_->hwnd, SW_RESTORE);
            SetForegroundWindow(impl_->hwnd);
        }
        SyncAppearance(glassSettings);
        return true;
    }

    impl_->scene.camera.ApplyPreset(Vitral::ThreeD::CameraPreset3D::Perspectiva);
    impl_->RebuildActiveScene();

    HINSTANCE hInst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    if (!GetClassInfoExW(hInst, kTutorWndClass, &wc)) {
        wc.style = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = Impl::WndProc;
        wc.hInstance = hInst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
        wc.lpszClassName = kTutorWndClass;
        RegisterClassExW(&wc);
    }

    const UINT dpi = DpiDeVentana(ownerHwnd);
    const int w = MulDiv(1080, static_cast<int>(dpi), 96);
    const int h = MulDiv(720, static_cast<int>(dpi), 96);
    const DWORD exStyle = backgroundStealth ? (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE) : 0u;
    impl_->hwnd = CreateWindowExW(
        exStyle,
        kTutorWndClass,
        L"CuadernU \u00B7 Tutor 3D Nativo (Vitral)",
        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
        backgroundStealth ? 64 : CW_USEDEFAULT,
        backgroundStealth ? 64 : CW_USEDEFAULT,
        w, h,
        backgroundStealth ? nullptr : ownerHwnd,
        nullptr,
        hInst,
        impl_);

    if (!impl_->hwnd) {
        if (outErr) *outErr = "No se pudo crear la ventana nativa Vitral 3D del Tutor.";
        return false;
    }

    UiGlass::ApplyWindowsNativeMicaBackdrop(impl_->hwnd, glassSettings.IsDark(), glassSettings.reduceTransparency);
    impl_->RenderIfDirty(w, h);

    if (backgroundStealth) {
        if (HMODULE hDwm = LoadLibraryW(L"dwmapi.dll")) {
            using DwmSetAttrFn = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);
            if (auto fn = reinterpret_cast<DwmSetAttrFn>(GetProcAddress(hDwm, "DwmSetWindowAttribute"))) {
                BOOL cloak = TRUE;
                fn(impl_->hwnd, 13 /*DWMWA_CLOAK*/, &cloak, sizeof(cloak));
            }
            FreeLibrary(hDwm);
        }
        ShowWindow(impl_->hwnd, SW_SHOWNOACTIVATE);
    } else {
        ShowWindow(impl_->hwnd, SW_SHOW);
    }
    UpdateWindow(impl_->hwnd);
    if (impl_->onStatus) {
        impl_->onStatus("Tutor 3D Nativo Vitral listo (0 WebView2)");
    }
    return true;
}

void StudioTutorPanel::SyncAppearance(const UiGlass::GlassSettings& glassSettings) {
    impl_->glass = glassSettings;
    impl_->dirty = true;
    if (impl_->hwnd && IsWindow(impl_->hwnd)) {
        UiGlass::ApplyWindowsNativeMicaBackdrop(impl_->hwnd, glassSettings.IsDark(), glassSettings.reduceTransparency);
        InvalidateRect(impl_->hwnd, nullptr, FALSE);
    }
}

void StudioTutorPanel::SendActionToWeb(const std::string& actionTypeUtf8, const std::string& payloadJsonUtf8) {
    if (!impl_) return;
    try {
        const json p = payloadJsonUtf8.empty() ? json::object() : json::parse(payloadJsonUtf8);
        if (actionTypeUtf8 == "SET_SCENE" || actionTypeUtf8 == "LOAD_MODEL") {
            const std::string fam = p.value("modelo", p.value("family", ""));
            if (!fam.empty()) {
                impl_->activeFamily = fam;
                impl_->activeParams = p.value("parametros", json::object());
                impl_->RebuildActiveScene();
                if (impl_->hwnd && IsWindow(impl_->hwnd)) InvalidateRect(impl_->hwnd, nullptr, FALSE);
            }
        } else if (actionTypeUtf8 == "BAKE_SESSION" && impl_->onBake) {
            const auto rep = impl_->onBake(p.contains("beats") ? p["beats"].dump() : "[]");
            if (impl_->onStatus) impl_->onStatus(rep.summaryUtf8);
        }
    } catch (...) {}
}

bool StudioTutorPanel::IsWebReady() const noexcept {
    return impl_ && impl_->native3dReady;
}

bool StudioTutorPanel::CaptureWebViewPng(const std::wstring& outPathW, int /*timeoutMs*/) {
    if (!impl_ || outPathW.empty()) return false;
    RECT rc{ 0, 0, 800, 560 };
    if (impl_->hwnd && IsWindow(impl_->hwnd)) GetClientRect(impl_->hwnd, &rc);
    const int w = (std::max)(320, static_cast<int>(rc.right - rc.left));
    const int h = (std::max)(240, static_cast<int>(rc.bottom - rc.top));
    impl_->RenderIfDirty(w, h);
    if (!impl_->lastFrame.Valid()) return false;

    std::vector<std::uint8_t> png;
    if (!WinRtPdfRenderer::EncodeBgra32ToPngBytes(impl_->lastFrame, png) || png.empty()) return false;
    std::error_code ec;
    const std::filesystem::path p(outPathW);
    if (p.has_parent_path()) std::filesystem::create_directories(p.parent_path(), ec);
    std::ofstream ofs(p, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) return false;
    ofs.write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size()));
    return ofs.good();
}

void StudioTutorPanel::Close() {
    if (impl_->hwnd && IsWindow(impl_->hwnd)) {
        DestroyWindow(impl_->hwnd);
    }
    impl_->native3dReady = false;
}

bool StudioTutorPanel::IsOpen() const noexcept {
    return impl_->hwnd != nullptr && IsWindow(impl_->hwnd) != FALSE;
}

HWND StudioTutorPanel::Hwnd() const noexcept {
    return impl_->hwnd;
}
#endif

} // namespace DocStudio::Tutor
