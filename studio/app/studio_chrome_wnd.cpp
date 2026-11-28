#include "studio_app_state.hpp"
#include "studio_win32_ui_builder.hpp"

namespace DocStudio::App {

std::wstring GetFileExtLower(const std::wstring& path) {
    const auto dot = path.rfind(L'.');
    if (dot == std::wstring::npos) return {};
    std::wstring ext = path.substr(dot);
    for (wchar_t& c : ext) c = static_cast<wchar_t>(towlower(c));
    return ext;
}

bool ShowOpenDialog(HWND owner, const wchar_t* title, const COMDLG_FILTERSPEC* specs, UINT specCount, std::vector<std::wstring>& outPaths, bool multiSelect,
                    const wchar_t* initialFolder) {
    outPaths.clear();
    Microsoft::WRL::ComPtr<IFileOpenDialog> dlg;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg))) || !dlg) return false;
    DWORD opts = FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_FILEMUSTEXIST;
    if (multiSelect) opts |= FOS_ALLOWMULTISELECT;
    dlg->SetOptions(opts);
    if (title) dlg->SetTitle(title);
    if (specs && specCount > 0) dlg->SetFileTypes(specCount, specs);
    if (initialFolder && *initialFolder) {
        Microsoft::WRL::ComPtr<IShellItem> folder;
        if (SUCCEEDED(SHCreateItemFromParsingName(initialFolder, nullptr, IID_PPV_ARGS(&folder))) && folder) {
            dlg->SetFolder(folder.Get());
        }
    }
    if (FAILED(dlg->Show(owner))) return false;

    Microsoft::WRL::ComPtr<IShellItemArray> arr;
    if (SUCCEEDED(dlg->GetResults(&arr)) && arr) {
        DWORD cnt = 0;
        arr->GetCount(&cnt);
        for (DWORD i = 0; i < cnt; ++i) {
            Microsoft::WRL::ComPtr<IShellItem> item;
            if (SUCCEEDED(arr->GetItemAt(i, &item)) && item) {
                PWSTR p = nullptr;
                if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &p)) && p) {
                    outPaths.emplace_back(p);
                    CoTaskMemFree(p);
                }
            }
        }
    }
    return !outPaths.empty();
}

bool ShowSaveDialog(HWND owner, const wchar_t* title, const COMDLG_FILTERSPEC* specs, UINT specCount, const wchar_t* defExt, const wchar_t* defName, std::wstring& outPath) {
    outPath.clear();
    Microsoft::WRL::ComPtr<IFileSaveDialog> dlg;
    if (FAILED(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg))) || !dlg) return false;
    dlg->SetOptions(FOS_FORCEFILESYSTEM | FOS_OVERWRITEPROMPT | FOS_PATHMUSTEXIST);
    if (title) dlg->SetTitle(title);
    if (specs && specCount > 0) dlg->SetFileTypes(specCount, specs);
    if (defExt) dlg->SetDefaultExtension(defExt);
    if (defName) dlg->SetFileName(defName);
    if (FAILED(dlg->Show(owner))) return false;
    Microsoft::WRL::ComPtr<IShellItem> item;
    if (SUCCEEDED(dlg->GetResult(&item)) && item) {
        PWSTR p = nullptr;
        if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &p)) && p) {
            outPath = p;
            CoTaskMemFree(p);
        }
    }
    return !outPath.empty();
}

// Dynamic modal text prompt (no .rc dependency, guías de interfaz + material translúcido 2.0 synchronized)
struct PromptState {
    std::wstring label1;
    std::wstring val1;
    std::wstring label2;
    std::wstring val2;
    bool twoFields = false;
    bool multiline = false;
    bool passwordMask = false;
    bool accepted = false;
    UiGlass::GlassSettings glassSettings{};
    HWND hwndEdit1 = nullptr;
    HWND hwndEdit2 = nullptr;
    HFONT hFont = nullptr;
    HFONT hBoldFont = nullptr;
    HBRUSH hBgBrush = nullptr;
    HBRUSH hCardBrush = nullptr;
};

LRESULT CALLBACK PromptWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    PromptState* ps = reinterpret_cast<PromptState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
    case WM_CREATE: {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        ps = reinterpret_cast<PromptState*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(ps));
        UiGlass::ApplyGoldenGateWindowFrame(hwnd, ps->glassSettings.IsDark(),
            ps->glassSettings.reduceTransparency || ps->glassSettings.IsHighContrast());
        ps->hFont = UiGlass::CreateHigUiFont(13, FW_NORMAL);
        ps->hBoldFont = UiGlass::CreateHigUiFont(13, FW_SEMIBOLD);
        const UiGlass::GlassPalette pal = UiGlass::GetPalette(ps->glassSettings);
        ps->hBgBrush = CreateSolidBrush(pal.sidebarBg.ToColorRef());
        ps->hCardBrush = CreateSolidBrush(pal.contentCard.ToColorRef());
        HFONT hf = ps->hFont ? ps->hFont : static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));

        HWND l1 = CreateWindowW(L"STATIC", ps->label1.c_str(), WS_CHILD | WS_VISIBLE, 14, 12, 390, 20, hwnd, nullptr, nullptr, nullptr);
        SendMessageW(l1, WM_SETFONT, reinterpret_cast<WPARAM>(hf), TRUE);
        DWORD ed1Style = WS_CHILD | WS_VISIBLE | WS_TABSTOP;
        int ed1H = 24;
        if (ps->multiline) {
            ed1Style |= ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN | WS_VSCROLL;
            ed1H = 104;
        } else {
            ed1Style |= ES_AUTOHSCROLL;
            if (ps->passwordMask) ed1Style |= ES_PASSWORD;
        }
        ps->hwndEdit1 = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", ps->val1.c_str(),
            ed1Style, 14, 34, 390, ed1H, hwnd, reinterpret_cast<HMENU>(101), nullptr, nullptr);
        SendMessageW(ps->hwndEdit1, WM_SETFONT, reinterpret_cast<WPARAM>(hf), TRUE);

        int btnY = ps->multiline ? 150 : 72;
        if (ps->twoFields) {
            HWND l2 = CreateWindowW(L"STATIC", ps->label2.c_str(), WS_CHILD | WS_VISIBLE, 14, 68, 390, 20, hwnd, nullptr, nullptr, nullptr);
            SendMessageW(l2, WM_SETFONT, reinterpret_cast<WPARAM>(hf), TRUE);
            ps->hwndEdit2 = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", ps->val2.c_str(),
                WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL | WS_TABSTOP, 14, 90, 390, 24, hwnd, reinterpret_cast<HMENU>(102), nullptr, nullptr);
            SendMessageW(ps->hwndEdit2, WM_SETFONT, reinterpret_cast<WPARAM>(hf), TRUE);
            btnY = 128;
        }

        HWND bOk = CreateWindowW(L"BUTTON", L"Aceptar", WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON | WS_TABSTOP,
            234, btnY, 82, 28, hwnd, reinterpret_cast<HMENU>(IDOK), nullptr, nullptr);
        HWND bCancel = CreateWindowW(L"BUTTON", L"Cancelar", WS_CHILD | WS_VISIBLE | WS_TABSTOP,
            322, btnY, 82, 28, hwnd, reinterpret_cast<HMENU>(IDCANCEL), nullptr, nullptr);
        SendMessageW(bOk, WM_SETFONT, reinterpret_cast<WPARAM>(ps->hBoldFont ? ps->hBoldFont : hf), TRUE);
        SendMessageW(bCancel, WM_SETFONT, reinterpret_cast<WPARAM>(hf), TRUE);
        UiGlass::ApplyControlDarkTheme(ps->hwndEdit1, ps->glassSettings.IsDark());
        if (ps->hwndEdit2) UiGlass::ApplyControlDarkTheme(ps->hwndEdit2, ps->glassSettings.IsDark());
        UiGlass::ApplyControlDarkTheme(bOk, ps->glassSettings.IsDark());
        UiGlass::ApplyControlDarkTheme(bCancel, ps->glassSettings.IsDark());
        SetFocus(ps->hwndEdit1);
        return 0;
    }
    case WM_ERASEBKGND: {
        if (ps && ps->hBgBrush) {
            RECT rc{};
            GetClientRect(hwnd, &rc);
            FillRect(reinterpret_cast<HDC>(wp), &rc, ps->hBgBrush);
            return 1;
        }
        break;
    }
    case WM_CTLCOLORSTATIC: {
        if (ps && ps->hBgBrush) {
            const UiGlass::GlassPalette pal = UiGlass::GetPalette(ps->glassSettings);
            HDC hdcS = reinterpret_cast<HDC>(wp);
            SetTextColor(hdcS, pal.labelPrimary.ToColorRef());
            SetBkColor(hdcS, pal.sidebarBg.ToColorRef());
            return reinterpret_cast<LRESULT>(ps->hBgBrush);
        }
        break;
    }
    case WM_CTLCOLOREDIT: {
        if (ps && ps->hCardBrush) {
            const UiGlass::GlassPalette pal = UiGlass::GetPalette(ps->glassSettings);
            HDC hdcE = reinterpret_cast<HDC>(wp);
            SetTextColor(hdcE, pal.labelPrimary.ToColorRef());
            SetBkColor(hdcE, pal.contentCard.ToColorRef());
            return reinterpret_cast<LRESULT>(ps->hCardBrush);
        }
        break;
    }
    case WM_DPICHANGED: {
        const RECT* suggested = reinterpret_cast<const RECT*>(lp);
        if (suggested) {
            SetWindowPos(hwnd, nullptr, suggested->left, suggested->top,
                suggested->right - suggested->left, suggested->bottom - suggested->top,
                SWP_NOZORDER | SWP_NOACTIVATE);
        }
        InvalidateRect(hwnd, nullptr, TRUE);
        return 0;
    }
    case WM_COMMAND:
        if (!ps) break;
        if (LOWORD(wp) == IDOK) {
            wchar_t buf[2048]{};
            GetWindowTextW(ps->hwndEdit1, buf, 2048);
            ps->val1 = buf;
            if (ps->twoFields && ps->hwndEdit2) {
                GetWindowTextW(ps->hwndEdit2, buf, 2048);
                ps->val2 = buf;
            }
            ps->accepted = true;
            DestroyWindow(hwnd);
            return 0;
        }
        if (LOWORD(wp) == IDCANCEL) {
            ps->accepted = false;
            DestroyWindow(hwnd);
            return 0;
        }
        break;
    case WM_CLOSE:
        if (ps) ps->accepted = false;
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        if (ps) {
            if (ps->hFont) { DeleteObject(ps->hFont); ps->hFont = nullptr; }
            if (ps->hBoldFont) { DeleteObject(ps->hBoldFont); ps->hBoldFont = nullptr; }
            if (ps->hBgBrush) { DeleteObject(ps->hBgBrush); ps->hBgBrush = nullptr; }
            if (ps->hCardBrush) { DeleteObject(ps->hCardBrush); ps->hCardBrush = nullptr; }
        }
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

bool ShowTextPrompt(
    HWND owner,
    const wchar_t* title,
    const wchar_t* label1,
    std::wstring& val1,
    const wchar_t* label2,
    std::wstring* val2,
    bool multiline,
    bool passwordMask)
{
    PromptState ps;
    ps.label1 = label1 ? label1 : L"";
    ps.val1 = val1;
    ps.twoFields = (label2 != nullptr && val2 != nullptr);
    ps.multiline = multiline && !ps.twoFields;
    ps.passwordMask = passwordMask && !ps.multiline;
    if (ps.twoFields) {
        ps.label2 = label2;
        ps.val2 = *val2;
    }
    if (owner) {
        if (const auto* ownerSt = reinterpret_cast<const StudioAppState*>(GetWindowLongPtrW(owner, GWLP_USERDATA))) {
            ps.glassSettings = ownerSt->glassSettings;
        }
    }

    RECT ownerRc{};
    GetWindowRect(owner, &ownerRc);
    const int w = 434;
    const int h = ps.multiline ? 232 : (ps.twoFields ? 204 : 150);
    const int x = (ownerRc.left + ownerRc.right - w) / 2;
    const int y = (ownerRc.top + ownerRc.bottom - h) / 2;

    EnableWindow(owner, FALSE);
    HWND dlg = CreateWindowExW(WS_EX_DLGMODALFRAME, kPromptClassName, title,
        WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE, x, y, w, h, owner, nullptr, GetModuleHandleW(nullptr), &ps);

    MSG msg{};
    while (IsWindow(dlg) && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN &&
            (!ps.multiline || (GetKeyState(VK_CONTROL) & 0x8000) != 0)) {
            SendMessageW(dlg, WM_COMMAND, IDOK, 0);
            continue;
        }
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) {
            SendMessageW(dlg, WM_COMMAND, IDCANCEL, 0);
            continue;
        }
        if (!IsDialogMessageW(dlg, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    EnableWindow(owner, TRUE);
    SetForegroundWindow(owner);
    if (ps.accepted) {
        val1 = ps.val1;
        if (ps.twoFields && val2) *val2 = ps.val2;
    }
    return ps.accepted;
}

bool CaptureWindowToPng(HWND hwnd, const std::wstring& outPath) {
    RECT rc{};
    GetClientRect(hwnd, &rc);
    const int w = (std::max)(1, static_cast<int>(rc.right - rc.left));
    const int h = (std::max)(1, static_cast<int>(rc.bottom - rc.top));

    HDC hdcWin = GetDC(hwnd);
    HDC hdcMem = CreateCompatibleDC(hdcWin);
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h; // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP hBmp = CreateDIBSection(hdcWin, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!hBmp || !bits) {
        if (hBmp) DeleteObject(hBmp);
        DeleteDC(hdcMem);
        ReleaseDC(hwnd, hdcWin);
        return false;
    }

    HGDIOBJ old = SelectObject(hdcMem, hBmp);
    if (!PrintWindow(hwnd, hdcMem, PW_CLIENTONLY | PW_RENDERFULLCONTENT)) {
        BitBlt(hdcMem, 0, 0, w, h, hdcWin, 0, 0, SRCCOPY);
    }

    RasterImageBgra32 img;
    img.width = w;
    img.height = h;
    img.pixels.resize(static_cast<std::size_t>(w) * h * 4u);
    std::memcpy(img.pixels.data(), bits, img.pixels.size());
    // Ensure opaque alpha on GDI chrome pixels
    for (std::size_t i = 3; i < img.pixels.size(); i += 4) img.pixels[i] = 255;

    SelectObject(hdcMem, old);
    DeleteObject(hBmp);
    DeleteDC(hdcMem);
    ReleaseDC(hwnd, hdcWin);

    std::vector<std::uint8_t> png;
    if (!WinRtPdfRenderer::EncodeBgra32ToPngBytes(img, png)) return false;

    HANDLE hf = CreateFileW(outPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf == INVALID_HANDLE_VALUE) return false;
    DWORD wr = 0;
    const BOOL ok = WriteFile(hf, png.data(), static_cast<DWORD>(png.size()), &wr, nullptr);
    CloseHandle(hf);
    return ok && wr == png.size();
}


// Composite Direct2D viewport onto GDI capture if Direct2D Present isn't copied by PrintWindow on some GPUs
bool CaptureStudioCombinedToPng(StudioAppState* st, const std::wstring& outPath) {
    RECT mainRc{}, vpRc{};
    GetClientRect(st->hwndMain, &mainRc);
    GetWindowRect(st->hwndViewport, &vpRc);
    MapWindowPoints(HWND_DESKTOP, st->hwndMain, reinterpret_cast<LPPOINT>(&vpRc), 2);

    const int mw = (std::max)(1, static_cast<int>(mainRc.right - mainRc.left));
    const int mh = (std::max)(1, static_cast<int>(mainRc.bottom - mainRc.top));
    HDC hdcWin = GetDC(st->hwndMain);
    HDC hdcMem = CreateCompatibleDC(hdcWin);
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = mw;
    bmi.bmiHeader.biHeight = -mh;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP hBmp = CreateDIBSection(hdcWin, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!hBmp || !bits) {
        if (hBmp) DeleteObject(hBmp);
        DeleteDC(hdcMem);
        ReleaseDC(st->hwndMain, hdcWin);
        return false;
    }

    HGDIOBJ old = SelectObject(hdcMem, hBmp);
    PrintWindow(st->hwndMain, hdcMem, PW_CLIENTONLY | PW_RENDERFULLCONTENT);
    GdiFlush();

    RasterImageBgra32 composite;
    composite.width = mw;
    composite.height = mh;
    composite.pixels.resize(static_cast<std::size_t>(mw) * mh * 4u);
    std::memcpy(composite.pixels.data(), bits, composite.pixels.size());
    for (std::size_t i = 3; i < composite.pixels.size(); i += 4) composite.pixels[i] = 255;

    // Blit crisp synchronous offscreen Direct2D render straight into viewport region so screenshot is 100% deterministic
    const int vw = (std::max)(1, static_cast<int>(vpRc.right - vpRc.left));
    const int vh = (std::max)(1, static_cast<int>(vpRc.bottom - vpRc.top));
    RasterImageBgra32 vpImg;
    ViewportOverlayState ov{};
    PopulateViewportOverlay(st, ov);
    if (st->renderer.RenderHwndViewportToOffscreen(st->doc, st->camera, vw, vh, &st->pageCache, vpImg, &ov)) {
        for (int y = 0; y < vh; ++y) {
            const int dy = vpRc.top + y;
            if (dy < 0 || dy >= mh) continue;
            for (int x = 0; x < vw; ++x) {
                const int dx = vpRc.left + x;
                if (dx < 0 || dx >= mw) continue;
                const std::uint8_t* s = &vpImg.pixels[(static_cast<std::size_t>(y) * vw + x) * 4u];
                std::uint8_t* d = &composite.pixels[(static_cast<std::size_t>(dy) * mw + dx) * 4u];
                d[0] = s[0];
                d[1] = s[1];
                d[2] = s[2];
                d[3] = 255;
            }
        }
    }

    // Composite floating material translúcido 2.0 Appearance Popover over live D2D content when open
    if (st->appearancePopoverOpen) {
        std::memcpy(bits, composite.pixels.data(), composite.pixels.size());
        PaintAppearancePopoverOnHdc(st, hdcMem, mw, mh);
        GdiFlush();
        std::memcpy(composite.pixels.data(), bits, composite.pixels.size());
        for (std::size_t i = 3; i < composite.pixels.size(); i += 4) composite.pixels[i] = 255;
    }

    SelectObject(hdcMem, old);
    DeleteObject(hBmp);
    DeleteDC(hdcMem);
    ReleaseDC(st->hwndMain, hdcWin);

    std::vector<std::uint8_t> png;
    if (!WinRtPdfRenderer::EncodeBgra32ToPngBytes(composite, png)) return false;
    HANDLE hf = CreateFileW(outPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf == INVALID_HANDLE_VALUE) return false;
    DWORD wr = 0;
    const BOOL ok = WriteFile(hf, png.data(), static_cast<DWORD>(png.size()), &wr, nullptr);
    CloseHandle(hf);
    return ok && wr == png.size();
}

// ---------------- App Helpers ----------------

void RefreshActivePageFromCamera(StudioAppState* st) {
    if (st->doc.Mode() != DocumentMode::PaginatedPdf || st->doc.Pages().empty()) return;
    RECT rc{};
    GetClientRect(st->hwndViewport, &rc);
    const double midY = st->camera.ScreenToWorld(0.0, (rc.bottom - rc.top) * 0.4).y;
    std::size_t f = 0, l = 0;
    if (st->doc.Layout().ComputeVisibleRange(midY, midY + 10.0, f, l, 0)) {
        st->activePageIndex = f;
    }
}

void CenterCameraOnPage(StudioAppState* st, std::size_t pageIdx) {
    if (st->doc.Pages().empty()) return;
    const std::size_t idx = (std::min)(pageIdx, st->doc.Pages().size() - 1);
    const auto* pl = st->doc.Layout().PlacementAt(idx);
    if (!pl) return;
    RECT rc{};
    GetClientRect(st->hwndViewport, &rc);
    const double vw = (std::max)(200.0, static_cast<double>(rc.right - rc.left));
    st->camera.zoom = std::clamp((vw - 64.0) / (std::max)(120.0, pl->widthWorld), 0.25, 2.2);
    st->camera.panX = -vw / (2.0 * st->camera.zoom);
    st->camera.panY = pl->topWorld - 16.0;
    st->activePageIndex = idx;
}

void CenterCameraOnWorldRect(StudioAppState* st, const DocRect& worldBox) {
    if (!st || worldBox.Empty()) return;
    RECT rc{};
    GetClientRect(st->hwndViewport, &rc);
    const double vw = (std::max)(200.0, static_cast<double>(rc.right - rc.left));
    const double vh = (std::max)(200.0, static_cast<double>(rc.bottom - rc.top));
    // Keep current zoom if comfortable, otherwise fit target box nicely
    const double fitZoom = std::clamp((vw * 0.72) / (std::max)(160.0, worldBox.w), 0.45, 1.45);
    if (st->camera.zoom < 0.35 || st->camera.zoom > 2.4) {
        st->camera.zoom = fitZoom;
    }
    const double cx = worldBox.x + worldBox.w * 0.5;
    const double cy = worldBox.y + worldBox.h * 0.5;
    st->camera.panX = cx - (vw / (2.0 * st->camera.zoom));
    st->camera.panY = cy - (vh / (2.0 * st->camera.zoom));
}

void UpdateWindowTitle(StudioAppState* st) {
    const std::wstring dirtyMark = st->doc.IsDirty() ? L"*" : L"";
    const std::wstring name = st->currentDocPath.empty()
        ? Utf8ToWide(st->doc.Title())
        : std::filesystem::path(st->currentDocPath).filename().wstring();
    std::wstring extra;
    if (st->tabs.size() > 1) {
        extra += L"  [" + std::to_wstring(st->activeTabIdx + 1) + L"/" + std::to_wstring(st->tabs.size()) + L"]";
    }
    if (st->splitViewActive) extra += L"  [Vista Dividida]";
    if (st->examModeLocked) extra += L"  [Modo Examen]";
    const std::wstring title = L"CuadernU \u2014 " + name + extra + dirtyMark;
    SetWindowTextW(st->hwndMain, title.c_str());
}

ObjectTarget CurrentTarget(const StudioAppState* st) noexcept {
    if (!st) return { true, 0 };
    const bool isCanvas = (st->doc.Mode() == DocumentMode::InfiniteCanvas);
    const std::size_t pg = st->doc.Pages().empty() ? 0 : (std::min)(st->activePageIndex, st->doc.Pages().size() - 1);
    return { isCanvas, isCanvas ? 0u : pg };
}

void NextCardPlacement(const StudioAppState* st, double& outX, double& outY) noexcept {
    const ObjectTarget t = CurrentTarget(st);
    const std::size_t count = t.isCanvas
        ? st->doc.CanvasObjects().size()
        : (t.pageIndex < st->doc.Pages().size() ? st->doc.Pages()[t.pageIndex].objects.size() : 0);
    const std::size_t col = count / 4;
    const std::size_t row = count % 4;
    outX = 80.0 + static_cast<double>(col) * 390.0;
    outY = 80.0 + static_cast<double>(row) * 145.0;
}

std::uint64_t CurrentStrokeRelMs(StudioAppState* st) noexcept {
    const auto nowMs = static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count());
    if (st->strokeOriginEpochMs == 0) st->strokeOriginEpochMs = nowMs;
    return (nowMs >= st->strokeOriginEpochMs) ? (nowMs - st->strokeOriginEpochMs) : 0ull;
}


void RebuildScaledUiFonts(StudioAppState* st) {
    if (!st) return;
    const double dpiScale = static_cast<double>(std::clamp(st->currentDpi, 72u, 384u)) / 96.0;
    const double sc = dpiScale * (std::clamp(st->uiPrefs.accessibility.uiFontScalePct, 100, 150) / 100.0);
    auto mkSz = [&](int basePx) -> int {
        return (std::max)(10, static_cast<int>(std::lround(basePx * sc)));
    };
    HFONT newUiFont      = UiGlass::CreateHigUiFont(mkSz(13), FW_NORMAL);
    HFONT newUiBoldFont  = UiGlass::CreateHigUiFont(mkSz(13), FW_SEMIBOLD);
    HFONT newUiSmallFont = UiGlass::CreateHigUiFont(mkSz(12), FW_NORMAL);
    HFONT newUiTitleFont = UiGlass::CreateHigUiFont(mkSz(15), FW_SEMIBOLD);
    if (st->hwndSearchEdit && newUiFont) {
        SendMessageW(st->hwndSearchEdit, WM_SETFONT, reinterpret_cast<WPARAM>(newUiFont), FALSE);
    }
    if (st->hwndInlineEdit && newUiFont) {
        SendMessageW(st->hwndInlineEdit, WM_SETFONT, reinterpret_cast<WPARAM>(newUiFont), FALSE);
    }
    if (st->hUiFont)      DeleteObject(st->hUiFont);
    if (st->hUiBoldFont)  DeleteObject(st->hUiBoldFont);
    if (st->hUiSmallFont) DeleteObject(st->hUiSmallFont);
    if (st->hUiTitleFont) DeleteObject(st->hUiTitleFont);
    st->hUiFont      = newUiFont;
    st->hUiBoldFont  = newUiBoldFont;
    st->hUiSmallFont = newUiSmallFont;
    st->hUiTitleFont = newUiTitleFont;
}

DocumentExtensionBundle BuildExtensionBundle(StudioAppState* st) {
    DocumentExtensionBundle b{};
    b.yamlFrontmatterUtf8 = st->docYamlFrontmatterUtf8;
    b.properties = st->docProperties;
    b.aliasesUtf8 = st->docAliasesUtf8;
    b.tagsUtf8 = st->docTagsUtf8;
    b.comments = &st->commentThreads;
    b.database = &st->activeDatabase;
    b.permissions = &st->permissions;
    b.automations = &st->automations;
    b.flexcil = &st->flexcilOverlay;
    b.studyDeck = &st->activeDeck;
    b.customCssUtf8 = st->uiPrefs.customCssSnippetUtf8;
    b.activeDbViewKind = st->activeDbViewCycle;
    return b;
}

void PersistStudioProfileNow(StudioAppState* st) {
    if (!st || st->noProfileWrite || st->backgroundStealth) return;
    const std::wstring rootDir = StudioProfileStore::DefaultProfileRootDir();
    st->audioSession.SetWhisperCliConfig(st->uiPrefs.whisperExePathUtf8, st->uiPrefs.whisperModelPathUtf8);
    StudioProfileStore::SaveAllProfileState(
        rootDir,
        st->contentViews,
        st->snippetLibrary,
        st->keymapProfile,
        st->knowledgeVault,
        st->uiPrefs);
    st->aiVault.SaveToDirectory(rootDir);
}

// Que no dañe ni mienta (27-nov-2026): con «Mostrar funciones experimentales» apagado, Explorar
// no lista los comandos simulados y la base de datos no abre en una vista que dibuja mal.
void RefreshExperimentalVisibility(StudioAppState* st) {
    if (!st) return;
    SyncPaletteFromRegistry(st);
}

// Todos los menús de CuadernU pasan por aquí: sin lo experimental mientras está escondido.
UINT TrackStudioPopupMenu(StudioAppState* st, HMENU menu, POINT pt, bool alignRight) {
    if (!st->showExperimental) Experimental::PruneMenu(menu);
    return UiGlass::TrackTranslucentPopupMenu(menu, pt, st->hwndMain, st->glassSettings, alignRight);
}

void LoadStudioProfileAtStartup(StudioAppState* st) {
    if (!st) return;
    if (st->commandPalette.All().empty()) SyncPaletteFromRegistry(st);
    const std::wstring rootDir = StudioProfileStore::DefaultProfileRootDir();
    StudioProfileStore::LoadAllProfileState(
        rootDir,
        st->contentViews,
        st->snippetLibrary,
        st->keymapProfile,
        st->knowledgeVault,
        st->uiPrefs);
    st->aiVault.LoadFromDirectory(rootDir);
    st->speechSynth.SetRate(st->uiPrefs.accessibility.ttsRate);
    st->speechSynth.SetVolume(st->uiPrefs.accessibility.ttsVolume);
    if (!st->uiPrefs.accessibility.ttsVoiceNameUtf8.empty()) {
        st->speechSynth.SelectVoiceByName(st->uiPrefs.accessibility.ttsVoiceNameUtf8);
    }
    st->audioSession.SetWhisperCliConfig(st->uiPrefs.whisperExePathUtf8, st->uiPrefs.whisperModelPathUtf8);
    st->renderer.SetHardwareAcceleration(st->uiPrefs.hardwareGpuAcceleration);
    // Que no dañe ni mienta: formas, tachar y funciones experimentales arrancan apagadas
    st->snapShapes = st->uiPrefs.snapShapesEnabled;
    st->scribbleEraseEnabled = st->uiPrefs.scribbleEraseEnabled;
    st->showExperimental = st->uiPrefs.showExperimentalFeatures;
    RefreshExperimentalVisibility(st);
}

void RebuildReadingViewText(StudioAppState* st) {
    if (!st) return;
    std::ostringstream oss;
    if (!st->docProperties.empty()) {
        for (const auto& p : st->docProperties) {
            oss << p.keyUtf8 << ": " << p.valueUtf8 << "   ";
        }
        oss << "\n\n";
    }
    auto emitObj = [&](const AnnotationObject& o) {
        if (!o.textUtf8.empty()) {
            // Expand Obsidian-style ![[Note]] / ![[Note#Heading]] / ![[Note#^block]] transclusions (OB-EDIT-031)
            std::string expanded = o.textUtf8;
            std::size_t pos = 0;
            while ((pos = expanded.find("![[", pos)) != std::string::npos) {
                const auto end = expanded.find("]]", pos + 3);
                if (end == std::string::npos) break;
                const std::string expr = expanded.substr(pos + 3, end - (pos + 3));
                const std::string resolved = st->knowledgeVault.ResolveTransclusionMarkdown(expr);
                if (!resolved.empty()) {
                    expanded.replace(pos, (end + 2) - pos, resolved);
                    pos += resolved.size();
                } else {
                    pos = end + 2;
                }
            }
            oss << expanded << "\n\n";
        } else if (!o.formulaExprUtf8.empty()) {
            oss << o.formulaExprUtf8;
            if (!o.evaluatedResultUtf8.empty()) oss << "  =  " << o.evaluatedResultUtf8;
            oss << "\n\n";
        }
    };
    if (st->doc.Mode() == DocumentMode::InfiniteCanvas) {
        for (const auto& o : st->doc.CanvasObjects()) emitObj(o);
    } else {
        for (std::size_t i = 0; i < st->doc.Pages().size(); ++i) {
            const auto& pg = st->doc.Pages()[i];
            if (st->doc.Pages().size() > 1) oss << "P\xC3\xA1gina " << (i + 1) << "\n";
            if (!pg.ocrTextUtf8.empty()) oss << pg.ocrTextUtf8 << "\n\n";
            for (const auto& o : pg.objects) emitObj(o);
        }
    }
    st->cachedReadingTextUtf8 = oss.str();
}

void PropagateSyncedBlocksInDocAndVault(StudioAppState* st, const std::string& editedTextUtf8) {
    if (!st) return;
    const auto openPos = editedTextUtf8.find(":::sync[");
    if (openPos == std::string::npos) return;
    const auto closeBr = editedTextUtf8.find(']', openPos + 8);
    if (closeBr == std::string::npos) return;
    const std::string syncId = editedTextUtf8.substr(openPos + 8, closeBr - (openPos + 8));
    if (syncId.empty()) return;
    const std::string tagPrefix = ":::sync[" + syncId + "]";
    std::vector<std::uint64_t> canvasIds;
    for (const auto& o : st->doc.CanvasObjects()) {
        if (o.kind == ObjectKind::TextBox && o.textUtf8.find(tagPrefix) != std::string::npos && o.textUtf8 != editedTextUtf8) {
            canvasIds.push_back(o.id);
        }
    }
    for (std::uint64_t cid : canvasIds) {
        if (AnnotationObject* mo = CanvasManip::FindObjectMut(st->doc, ObjectTarget{ true, 0 }, cid)) {
            mo->textUtf8 = editedTextUtf8;
        }
    }
    for (auto& pg : st->doc.MutablePages()) {
        for (auto& o : pg.objects) {
            if (o.kind == ObjectKind::TextBox && o.textUtf8.find(tagPrefix) != std::string::npos && o.textUtf8 != editedTextUtf8) {
                o.textUtf8 = editedTextUtf8;
            }
        }
    }
    st->doc.BumpRevision();
    std::string innerBody = editedTextUtf8.substr(closeBr + 1);
    const auto endMark = innerBody.rfind(":::");
    if (endMark != std::string::npos) innerBody.resize(endMark);
    while (!innerBody.empty() && (innerBody.front() == '\n' || innerBody.front() == '\r')) innerBody.erase(innerBody.begin());
    while (!innerBody.empty() && (innerBody.back() == '\n' || innerBody.back() == '\r')) innerBody.pop_back();
    st->knowledgeVault.UpdateSyncedBlock(syncId, innerBody);
}

bool IsDocumentLockedForEdit(StudioAppState* st) {
    if (!st || !st->permissions.IsNoteLocked()) return false;
    st->statusBannerUtf8 = "Nota bloqueada (solo lectura) \xE2\x80\x94 desbloquee con /bloquear-nota";
    InvalidateViews(st);
    return true;
}

void PopulateViewportOverlay(const StudioAppState* st, ViewportOverlayState& ov) {
    ov.draftObject = st->drawing ? &st->draftObj : nullptr;
    ov.draftPageIndex = st->draftPageIdx;
    ov.selectedObjectId = st->selectedObjectId;
    ov.lassoSelectedIds = st->lassoSelectedIds;
    ov.hasCropPreview = st->hasDraftCrop;
    ov.cropPageIndex = st->draftPageIdx;
    ov.cropPreviewPageLocal = st->draftCropPageLocal;
    ov.searchMatches = st->searchMatches.empty() ? nullptr : &st->searchMatches;
    ov.activeSearchMatchIndex = st->activeSearchIdx;
    ov.replayActive = st->replayActive;
    ov.replayCursorMs = st->replayCursorMs;
    ov.laserPointer = st->laserPointer;
    ov.presenterMode = st->presenterMode;
    ov.minimapVisible = st->minimapVisible;
    ov.rulerState = st->rulerState;
    ov.focusMode = st->focusMode;
    ov.darkTheme = st->glassSettings.IsDark();
    ov.highContrast = st->glassSettings.IsHighContrast();
    ov.hasPdfTextSel = st->pdfSelectingText && !st->pdfSelRectLocal.Empty();
    ov.pdfTextSelPage = st->pdfSelPage;
    ov.pdfTextSelRectLocal = st->pdfSelRectLocal;
    ov.showSelectionHandles = !st->presenterMode;
    ov.graphOverlayVisible = st->graphOverlayVisible;
    ov.graphOverlay = st->graphOverlayVisible ? &st->activeGraphView : nullptr;
    ov.flexcilPopupVisible = st->flexcilOverlay.IsPopupNoteVisible();
    ov.flexcilGestureMode = st->flexcilOverlay.IsGestureModeActive();
    ov.flexcilOverlay = &st->flexcilOverlay;
    ov.zoomWritingBox = st->zoomWritingBox.active ? &st->zoomWritingBox : nullptr;
    ov.zoomWritingPageIndex = st->activePageIndex;
    ov.dbPanelVisible = st->dbPanelVisible;
    ov.dbViewKind = st->activeDbViewCycle;
    ov.activeDatabase = st->dbPanelVisible ? &st->activeDatabase : nullptr;
    ov.commentThreads = st->commentThreads.AllThreads().empty() ? nullptr : &st->commentThreads;
    ov.commentsPanelVisible = st->commentsPanelVisible;
    ov.selectedCommentThreadId = st->selectedCommentThreadId;
    ov.readingViewMode = st->readingViewMode;
    ov.readingModeTitleUtf8 = st->doc.Title();
    ov.readingModeTextUtf8 = st->cachedReadingTextUtf8;
    ov.audioTimelineVisible = st->audioTimelineVisible;
    ov.audioRecording = st->audioSession.IsContinuousRecording();
    ov.audioPlaying = st->audioSession.IsPlaying();
    ov.audioCursorMs = st->replayActive ? st->replayCursorMs : st->audioSession.CursorMs();
    ov.audioDurationMs = st->audioSession.DurationMs();
    ov.audioSpeed = st->audioSession.PlaybackSpeed();
    if (ov.audioTimelineVisible || ov.audioRecording || ov.audioPlaying) {
        ov.audioEnvelopeBins = st->audioSession.ComputeEnvelopeBins(64);
        for (const auto& bm : st->audioSession.Bookmarks()) ov.audioBookmarkMs.push_back(bm.timestampMs);
    }
    ov.noteLocked = st->permissions.IsNoteLocked();
    ov.graphLocalMode = st->graphLocalMode;
    ov.graphFilterLabelUtf8 = !st->graphFilter.requiredTagUtf8.empty() ? st->graphFilter.requiredTagUtf8 : st->graphFilter.folderPrefixUtf8;
    ov.hasHoverPreview = st->hasHoverPreview;
    ov.hoverPreviewScreenPt = st->hoverPreviewScreenPt;
    ov.hoverPreviewTitleUtf8 = st->hoverPreviewTitleUtf8;
    ov.hoverPreviewExcerptUtf8 = st->hoverPreviewExcerptUtf8;
    ov.animationTick = st->animationTick;
    ov.readingRulerEnabled = st->uiPrefs.accessibility.readingRulerEnabled;
    ov.readingRulerCursorY = st->readingRulerCursorY;
    ov.readingRulerHeightPx = st->uiPrefs.accessibility.readingRulerHeightPx;
    ov.readingRulerMaskOpacity = st->uiPrefs.accessibility.readingRulerMaskOpacity;
    ov.dyslexiaFriendlyMode = st->uiPrefs.accessibility.dyslexiaFriendlyMode;
    ov.paperTintPreset = static_cast<int>(st->uiPrefs.accessibility.paperTint);
    ov.colorBlindPaletteMode = static_cast<int>(st->uiPrefs.accessibility.colorBlindMode);
    ov.enhancedFocusRing = st->uiPrefs.accessibility.enhancedFocusRing;
    ov.pomodoroVisible = st->pomodoro.running;
    ov.pomodoroBreakPhase = st->pomodoro.inBreakPhase;
    if (st->pomodoro.running) ov.pomodoroBadgeUtf8 = st->pomodoro.FormatHudBadgeUtf8();
    ov.animationClockMs = GetTickCount64();
    ov.activeVideoObjectId = st->videoPlayer.ActiveObjectId();
    ov.activeVideoPlaying = st->videoPlayer.IsPlaying();
    ov.activeVideoPosMs = st->videoPlayer.CurrentPositionMs();
    ov.activeVideoFrameBgra = (st->videoPlayer.IsPlaying() && st->videoPlayer.CurrentFrameBgra().Valid())
        ? &st->videoPlayer.CurrentFrameBgra() : nullptr;
    ov.activeHtmlObjectId = st->activeHtmlObjectId;
}

void ApplyCliCalcCardSpec(StudioAppState* st) {
    if (!st || st->cliCalcCardSpec.empty()) return;
    CalcBridge::CalcStepRecord rec{};
    const auto b1 = st->cliCalcCardSpec.find('|');
    if (b1 == std::string::npos) {
        rec.modelIdUtf8 = "fx-991CW";
        rec.expressionUtf8 = st->cliCalcCardSpec;
    } else {
        rec.modelIdUtf8 = b1 > 0 ? st->cliCalcCardSpec.substr(0, b1) : "fx-991CW";
        const auto b2 = st->cliCalcCardSpec.find('|', b1 + 1);
        if (b2 == std::string::npos) {
            rec.keySeqUtf8 = st->cliCalcCardSpec.substr(b1 + 1);
            rec.expressionUtf8 = rec.keySeqUtf8;
        } else {
            rec.keySeqUtf8 = st->cliCalcCardSpec.substr(b1 + 1, b2 - (b1 + 1));
            rec.expressionUtf8 = st->cliCalcCardSpec.substr(b2 + 1);
        }
    }
    double x = 80.0, y = 80.0;
    NextCardPlacement(st, x, y);
    const ObjectTarget tgt = CurrentTarget(st);
    const std::uint64_t newObjId = AppActions::AddCalcCardAction(st->doc, st->cmdStack, tgt, x, y, rec, st->statusBannerUtf8);
    if (newObjId != 0) {
        st->selectedObjectId = newObjId;
        st->selectedIsCanvas = tgt.isCanvas;
        st->selectedPageIndex = tgt.pageIndex;
    }
}

void RebuildToolbarButtons(StudioAppState* st) {
    RebuildToolbarButtonsFromRegistry(st);
}

bool IsToolbarButtonChecked(const StudioAppState* st, WORD id) {
    switch (id) {
    case CMD_TOGGLE_SIDEBAR:    return st->sidebarVisible && !st->focusMode;
    case CMD_TOGGLE_INSPECTOR:  return st->inspectorVisible && !st->focusMode;
    case CMD_TOGGLE_ACADEMIC:   return st->inspectorVisible && st->inspectorTab == 5 && !st->focusMode;
    case CMD_TOGGLE_SEARCH:     return st->searchVisible;
    case CMD_TOGGLE_APPEARANCE: return st->appearancePopoverOpen;
    case CMD_MODE_PDF:          return st->doc.Mode() == DocumentMode::PaginatedPdf;
    case CMD_MODE_CANVAS:       return st->doc.Mode() == DocumentMode::InfiniteCanvas;
    case CMD_TOOL_HAND:         return st->activeTool == ToolKind::Hand;
    case CMD_TOOL_PEN:          return st->activeTool == ToolKind::Pen;
    case CMD_TOOL_HL:           return st->activeTool == ToolKind::Highlighter;
    case CMD_TOOL_ERASER:       return st->activeTool == ToolKind::Eraser;
    case CMD_TOOL_LASSO:        return st->activeTool == ToolKind::Lasso;
    case CMD_TOOL_LASER:        return st->activeTool == ToolKind::Laser;
    case CMD_TOOL_RECT:         return st->activeTool == ToolKind::ShapeRect;
    case CMD_TOOL_ARROW:        return st->activeTool == ToolKind::ShapeArrow;
    case CMD_TOOL_TEXT:         return st->activeTool == ToolKind::TextBox;
    case CMD_TOOL_CROP:         return st->activeTool == ToolKind::Crop;
    case CMD_TOGGLE_SNAP:       return st->snapShapes;
    case CMD_COL_BLACK:         return st->penColor.r <= 30 && st->penColor.g <= 35;
    case CMD_COL_BLUE:          return st->penColor.b >= 220 && st->penColor.r <= 40;
    case CMD_COL_RED:           return st->penColor.r >= 210 && st->penColor.g <= 70;
    case CMD_COL_GREEN:         return st->penColor.g >= 120 && st->penColor.r <= 60;
    case CMD_COL_YELLOW:        return st->penColor.r >= 230 && st->penColor.g >= 170;
    default: return false;
    }
}


void LayoutMainChildren(StudioAppState* st) {
    if (!st || !st->hwndMain) return;
    RECT rc{};
    GetClientRect(st->hwndMain, &rc);
    const int w = (std::max)(360, static_cast<int>(rc.right - rc.left));
    const int h = (std::max)(260, static_cast<int>(rc.bottom - rc.top));
    const UINT dpi = (st->currentDpi >= 72u && st->currentDpi <= 480u) ? st->currentDpi : 96u;
    auto S = [&](int px) -> int { return DpiSc(px, dpi); };

    const int topH = S(kTopChromeH);
    const int botH = S(kBottomStatusH);
    const int sideWBase = S(kSidebarWidth);
    const int inspWBase = S(kInspectorWidth);

    // Responsive DPI-aware breakpoints: guarantee ZERO clipping/overlap from 600 DIPs up to 4K 200% DPI
    const bool showInkCapsule = (w >= S(1240));
    const bool showHubCapsule = (w >= S(980));
    const bool compactTools   = (w < S(860));
    const bool ultraCompact   = (w < S(760));
    const bool allowSidebars  = (w >= S(620)) && !st->focusMode;

    // Dynamically collapse "Explorar" text pill to icon-only on narrow windows so zones never collide
    for (auto& b : st->buttons) {
        if (b.id == CMD_COMMAND_PALETTE) {
            b.hasLabel = !ultraCompact;
            b.width = ultraCompact ? 28 : 84;
        }
    }

    const int sideW = (allowSidebars && st->sidebarVisible) ? sideWBase : 0;
    const int inspW = (allowSidebars && st->inspectorVisible) ? inspWBase : 0;

    st->buttonRects.assign(st->buttons.size(), RECT{ 0, 0, 0, 0 });
    st->toolbarCapsules.clear();

    const int capTop = S(9);
    const int capH   = S(36);
    const int padX   = S(5);
    const int gapBtn = S(2);
    const int itemY0 = capTop + S(3);
    const int itemY1 = capTop + capH - S(3);

    auto layoutZoneGroup = [&](ToolbarZone z, int startX, bool visible, bool prominent, int& outEndX, int maxRight = 100000) {
        if (!visible || startX + padX * 2 + S(24) > maxRight) {
            for (auto& b : st->buttons) {
                if (b.zone == z) b.visible = false;
            }
            outEndX = startX;
            return;
        }
        int x = startX + padX;
        int placed = 0;
        for (std::size_t i = 0; i < st->buttons.size(); ++i) {
            auto& b = st->buttons[i];
            if (b.zone != z) continue;
            if (compactTools && z == ToolbarZone::CenterTools &&
                (b.id == CMD_TOOL_LASSO || b.id == CMD_TOOL_ARROW || b.id == CMD_TOOL_LASER || b.id == CMD_TOOL_CROP)) {
                b.visible = false;
                continue;
            }
            const int bw = S(b.width);
            if (x + bw + padX > maxRight) {
                b.visible = false;
                continue;
            }
            b.visible = true;
            st->buttonRects[i] = { x, itemY0, x + bw, itemY1 };
            x += bw + gapBtn;
            placed++;
        }
        if (placed > 0) {
            x = x - gapBtn + padX;
            st->toolbarCapsules.push_back({ RECT{ startX, capTop, x, capTop + capH }, prominent, true });
            outEndX = x;
        } else {
            outEndX = startX;
        }
    };

    auto measureZoneWidth = [&](ToolbarZone z, bool visible) -> int {
        if (!visible) return 0;
        int sum = padX * 2;
        int cnt = 0;
        for (const auto& b : st->buttons) {
            if (b.zone != z) continue;
            if (compactTools && z == ToolbarZone::CenterTools &&
                (b.id == CMD_TOOL_LASSO || b.id == CMD_TOOL_ARROW || b.id == CMD_TOOL_LASER || b.id == CMD_TOOL_CROP)) {
                continue;
            }
            sum += S(b.width) + gapBtn;
            cnt++;
        }
        return cnt > 0 ? (sum - gapBtn) : 0;
    };

    // 1. Leading Zone
    int leadEnd = S(12);
    layoutZoneGroup(ToolbarZone::Leading, S(12), true, false, leadEnd);

    // 2. Trailing Zone
    const int promW = measureZoneWidth(ToolbarZone::TrailingProminent, true);
    const int utilW = measureZoneWidth(ToolbarZone::TrailingUtility, true);
    const int promX = w - S(12) - promW;
    const int utilX = promX - S(7) - utilW;
    int dummyEnd = 0;
    layoutZoneGroup(ToolbarZone::TrailingUtility, utilX, true, false, dummyEnd);
    layoutZoneGroup(ToolbarZone::TrailingProminent, promX, true, true, dummyEnd);

    // 3. Center Zone (strictly bounded within [availLeft, availRight] — mathematically zero overlap!)
    const int toolsW = measureZoneWidth(ToolbarZone::CenterTools, true);
    const int inkW   = measureZoneWidth(ToolbarZone::CenterInk, showInkCapsule);
    const int hubW   = measureZoneWidth(ToolbarZone::CenterHub, showHubCapsule);
    int centerTotal = toolsW + (inkW > 0 ? (S(6) + inkW) : 0) + (hubW > 0 ? (S(6) + hubW) : 0);
    const int availLeft = leadEnd + S(8);
    const int availRight = utilX - S(8);
    const int availCenterW = (std::max)(0, availRight - availLeft);

    bool effInk = showInkCapsule;
    bool effHub = showHubCapsule;
    if (centerTotal > availCenterW && effInk) {
        effInk = false;
        centerTotal = toolsW + (effHub ? (S(6) + hubW) : 0);
    }
    if (centerTotal > availCenterW && effHub) {
        effHub = false;
        centerTotal = toolsW;
    }

    int cx = availLeft + (std::max)(0, (availCenterW - centerTotal) / 2);
    int cEnd = cx;
    layoutZoneGroup(ToolbarZone::CenterTools, cx, true, false, cEnd, availRight);
    if (effInk) {
        cx = cEnd + S(6);
        layoutZoneGroup(ToolbarZone::CenterInk, cx, true, false, cEnd, availRight);
    } else {
        layoutZoneGroup(ToolbarZone::CenterInk, 0, false, false, dummyEnd);
    }
    if (effHub) {
        cx = cEnd + S(6);
        layoutZoneGroup(ToolbarZone::CenterHub, cx, true, false, cEnd, availRight);
    } else {
        layoutZoneGroup(ToolbarZone::CenterHub, 0, false, false, dummyEnd);
    }

    // 4. Bottom Status Zoom Stepper
    int zx = w - S(112);
    const int zy0 = h - botH + S(4);
    const int zy1 = h - S(4);
    for (std::size_t i = 0; i < st->buttons.size(); ++i) {
        if (st->buttons[i].zone != ToolbarZone::StatusZoom) continue;
        st->buttons[i].visible = true;
        const int bw = S(st->buttons[i].width);
        st->buttonRects[i] = { zx, zy0, zx + bw, zy1 };
        zx += bw + S(2);
    }

    // Optional Docked 4-Casio Quick Panel (exact fit width to active Casio faceplate, zero whitespace)
    const bool showCalcPanel = st->parity.Sesion().calcQuickPanel.IsVisible() && !st->focusMode && w >= S(720);
    const int calcPanelH = (std::max)(100, h - topH - botH);
    const int activeCalcIdx = CasioModelToRealIndex(st->parity.Sesion().calcQuickPanel.ActiveModel());
    const int calcW = showCalcPanel ? ComputeFitCalcPanelWidth(activeCalcIdx, calcPanelH, dpi) : 0;
    const bool showCalcEdgeTab = !st->focusMode && !showCalcPanel && w >= S(640);
    const int calcTabStripW = showCalcEdgeTab ? S(kCalcEdgeTabWidth) : 0;
    const int rightPanelsW = inspW + calcW + calcTabStripW;

    // 5. Optional Document Tabs Strip + Search bar (respects right Casio/Inspector panels — zero overlap!)
    st->docTabRects.clear();
    const int tabStripH = (st->tabs.size() > 1) ? S(28) : 0;
    if (tabStripH > 0) {
        int tx = sideW + S(10);
        const int availTabW = (std::max)(S(80), w - sideW - rightPanelsW - S(24));
        const int maxTabW = (std::max)(S(64), (std::min)(S(180), availTabW / static_cast<int>(st->tabs.size())));
        for (std::size_t ti = 0; ti < st->tabs.size(); ++ti) {
            st->docTabRects.push_back(RECT{ tx, topH + S(3), tx + maxTabW - S(4), topH + tabStripH - S(2) });
            tx += maxTabW;
        }
    }

    const int searchBandH = st->searchVisible ? S(38) : 0;
    if (st->hwndSearchEdit) {
        if (st->searchVisible) {
            const int sx = (std::max)(sideW + S(22), w - rightPanelsW - S(340));
            const int sw = (std::max)(S(140), (w - rightPanelsW - S(122)) - sx);
            MoveWindow(st->hwndSearchEdit, sx, topH + tabStripH + S(10), sw, S(18), TRUE);
            ShowWindow(st->hwndSearchEdit, SW_SHOW);
        } else {
            ShowWindow(st->hwndSearchEdit, SW_HIDE);
        }
    }

    const int contentTop = topH + tabStripH + searchBandH;
    const int contentH = (std::max)(100, h - contentTop - botH);

    // Optional Vertical Tool Rail
    const int railW = (st->uiPrefs.toolbarOrientation == 1 || st->uiPrefs.toolbarOrientation == 2) ? S(44) : 0;
    const int vpLeft = sideW + ((st->uiPrefs.toolbarOrientation == 1) ? railW : 0);
    const int vpRightEdge = w - inspW - calcW - calcTabStripW - ((st->uiPrefs.toolbarOrientation == 2) ? railW : 0);
    if (railW > 0) {
        const int railX = (st->uiPrefs.toolbarOrientation == 1) ? (sideW + S(6)) : (vpRightEdge + S(6));
        int ry = contentTop + S(12);
        for (std::size_t i = 0; i < st->buttons.size(); ++i) {
            if (st->buttons[i].zone != ToolbarZone::CenterTools) continue;
            st->buttons[i].visible = true;
            st->buttonRects[i] = { railX, ry, railX + S(32), ry + S(30) };
            ry += S(34);
        }
    }

    if (st->hwndSidebar) {
        if (sideW > 0) {
            ShowWindow(st->hwndSidebar, SW_SHOW);
            MoveWindow(st->hwndSidebar, 0, topH, sideW, (std::max)(100, h - topH - botH), TRUE);
        } else {
            ShowWindow(st->hwndSidebar, SW_HIDE);
        }
    }
    if (st->hwndInspector) {
        if (inspW > 0) {
            ShowWindow(st->hwndInspector, SW_SHOW);
            MoveWindow(st->hwndInspector, w - inspW, topH, inspW, (std::max)(100, h - topH - botH), TRUE);
        } else {
            ShowWindow(st->hwndInspector, SW_HIDE);
        }
    }
    if (st->hwndCalcPanel) {
        if (calcW > 0) {
            ShowWindow(st->hwndCalcPanel, SW_SHOW);
            MoveWindow(st->hwndCalcPanel, w - inspW - calcW, topH, calcW, (std::max)(100, h - topH - botH), TRUE);
        } else {
            ShowWindow(st->hwndCalcPanel, SW_HIDE);
        }
    }
    if (showCalcEdgeTab) {
        const int tabX0 = w - inspW - calcTabStripW;
        const int tabH = (std::min)(S(92), (std::max)(S(56), contentH / 3));
        const int tabY0 = contentTop + (contentH - tabH) / 2;
        st->calcEdgeTabRc = { tabX0, tabY0, w - inspW, tabY0 + tabH };
    } else {
        st->calcEdgeTabRc = {};
    }
    if (st->hwndViewport) {
        const int vw = (std::max)(120, vpRightEdge - vpLeft);
        MoveWindow(st->hwndViewport, vpLeft, contentTop, vw, contentH, TRUE);
        st->renderer.Resize(vw, contentH);
        if (st->vitralCompositor.IsAttached()) {
            st->vitralCompositor.Resize(vw, contentH);
        }
    }

    const int popW = S(304);
    const int popH = S(248);
    const int vpRight = w - inspW - calcW;
    const int popX = (std::max)(sideW + S(12), vpRight - popW - S(16));
    const int popY = contentTop + S(8);
    st->appearancePopoverRc = { popX, popY, popX + popW, popY + popH };
    st->opacityTrackRc = { popX + S(20), popY + S(124), popX + popW - S(20), popY + S(144) };
    SyncActiveHtmlBounds(st);
}

void InvalidateRibbonOnly(StudioAppState* st) {
    if (!st || !st->hwndMain) return;
    RECT rc{};
    GetClientRect(st->hwndMain, &rc);
    const int topH = DpiSc(kTopChromeH, st->currentDpi) + (st->tabs.size() > 1 ? DpiSc(28, st->currentDpi) : 0) + (st->searchVisible ? DpiSc(40, st->currentDpi) : 0);
    RECT topRc{ 0, 0, rc.right, topH };
    InvalidateRect(st->hwndMain, &topRc, FALSE);
}

void InvalidateStatusOnly(StudioAppState* st) {
    if (!st || !st->hwndMain) return;
    RECT rc{};
    GetClientRect(st->hwndMain, &rc);
    const int botH = DpiSc(kBottomStatusH, st->currentDpi);
    RECT botRc{ 0, rc.bottom - botH, rc.right, rc.bottom };
    InvalidateRect(st->hwndMain, &botRc, FALSE);
}

void InvalidateViewportOnly(StudioAppState* st) {
    if (!st) return;
    if (st->hwndViewport) InvalidateRect(st->hwndViewport, nullptr, FALSE);
    SyncActiveHtmlBounds(st);
}

void InvalidateViews(StudioAppState* st) {
    if (!st) return;
    if (st->hwndViewport) InvalidateRect(st->hwndViewport, nullptr, FALSE);
    if (st->hwndSidebar && IsWindowVisible(st->hwndSidebar)) InvalidateRect(st->hwndSidebar, nullptr, FALSE);
    if (st->hwndInspector && IsWindowVisible(st->hwndInspector)) InvalidateRect(st->hwndInspector, nullptr, FALSE);
    if (st->hwndCalcPanel && IsWindowVisible(st->hwndCalcPanel)) InvalidateRect(st->hwndCalcPanel, nullptr, FALSE);
    if (st->hwndMain && st->calcEdgeTabRc.right > st->calcEdgeTabRc.left) {
        RECT edgeStrip{ st->calcEdgeTabRc.left, 0, st->calcEdgeTabRc.right, 4096 };
        InvalidateRect(st->hwndMain, &edgeStrip, FALSE);
    }
    if (st->projectorWnd.IsOpen()) {
        ViewportOverlayState pv{};
        PopulateViewportOverlay(st, pv);
        st->projectorWnd.SyncFromMain(&st->doc, &st->camera, &st->pageCache, pv);
    }
    InvalidateRibbonOnly(st);
    InvalidateStatusOnly(st);
    SyncActiveHtmlBounds(st);
}

bool IsAnimatedGifObject(const DocumentModel& doc, const AnnotationObject& obj) {
    if (obj.kind != ObjectKind::Image) return false;
    const std::vector<std::uint8_t>* bytes = !obj.pngBytes.empty() ? &obj.pngBytes : doc.FindAsset(obj.assetKey);
    return bytes && bytes->size() >= 6 && std::memcmp(bytes->data(), "GIF8", 4) == 0;
}

void SyncActiveHtmlBounds(StudioAppState* st) {
    if (!st || st->activeHtmlObjectId == 0 || !st->hwndViewport) return;
    const ObjectTarget tgt = st->activeHtmlTarget;
    const AnnotationObject* obj = CanvasManip::FindObjectConst(st->doc, tgt, st->activeHtmlObjectId);
    if (!obj || obj->kind != ObjectKind::HtmlEmbed) {
        st->htmlHost.DeactivateBlock(st->activeHtmlObjectId);
        st->activeHtmlObjectId = 0;
        return;
    }
    const bool modeMatches = (tgt.isCanvas == (st->doc.Mode() == DocumentMode::InfiniteCanvas));
    if (!modeMatches) {
        RECT emptyRc{ 0, 0, 0, 0 };
        st->htmlHost.SyncBlockBounds(st->activeHtmlObjectId, emptyRc, false);
        return;
    }
    RECT vpRc{};
    GetClientRect(st->hwndViewport, &vpRc);
    DocRect wr = obj->bounds;
    if (!tgt.isCanvas) {
        if (const auto* pl = st->doc.Layout().PlacementAt(tgt.pageIndex)) {
            wr.x += pl->leftWorld;
            wr.y += pl->topWorld;
        }
    }
    const DocPoint p0 = st->camera.WorldToScreen(wr.x, wr.y);
    const DocPoint p1 = st->camera.WorldToScreen(wr.Right(), wr.Bottom());
    const int hdrH = (std::min)(26, static_cast<int>((p1.y - p0.y) * 0.22));
    RECT bnd{
        static_cast<LONG>(std::lround(p0.x)) + 2,
        static_cast<LONG>(std::lround(p0.y)) + hdrH + 1,
        static_cast<LONG>(std::lround(p1.x)) - 2,
        static_cast<LONG>(std::lround(p1.y)) - 2
    };
    const bool visible = !st->isMinimized &&
        bnd.right > 0 && bnd.bottom > 0 && bnd.left < vpRc.right && bnd.top < vpRc.bottom &&
        (bnd.right - bnd.left) >= 32 && (bnd.bottom - bnd.top) >= 28;
    st->htmlHost.SyncBlockBounds(st->activeHtmlObjectId, bnd, visible);
}

// Corridas automáticas (pruebas, capturas, vistas previas por línea de comandos): nunca
// preguntan ni escriben borradores, para que nada se quede esperando a una persona.
bool IsAutomationRun(const StudioAppState* st) noexcept {
    return st && (st->smokeTestMode || st->testDpiCycleCli || !st->screenshotOutPath.empty() ||
                  st->cliTecPreviewSection >= 0 || st->backgroundStealth);
}

void SyncDynamicTimers(StudioAppState* st) {
    if (!st || !st->hwndMain) return;
    // 1. GIF timer: active ONLY when a visible non-paused animated GIF exists & not minimized
    const bool needGif = !st->isMinimized && st->renderer.LastFrameHadVisibleAnimatedGif();
    const UINT wantGifMs = st->renderer.LastFrameMinGifDelayMs();
    if (needGif) {
        if (!st->timerGifActive || st->currentGifTimerMs != wantGifMs) {
            SetTimer(st->hwndMain, kTimerIdGif, wantGifMs, nullptr);
            st->timerGifActive = true;
            st->currentGifTimerMs = wantGifMs;
        }
    } else if (st->timerGifActive) {
        KillTimer(st->hwndMain, kTimerIdGif);
        st->timerGifActive = false;
        st->currentGifTimerMs = 0;
    }

    // 2. Pomodoro / Study timer: 1 Hz ONLY when running & not minimized (0% minimized CPU)
    const bool needPomo = !st->isMinimized && (st->pomodoro.running || st->studyTimerRunning);
    if (needPomo && !st->timerPomoActive) {
        SetTimer(st->hwndMain, kTimerIdPomodoro, 1000, nullptr);
        st->timerPomoActive = true;
    } else if (!needPomo && st->timerPomoActive) {
        KillTimer(st->hwndMain, kTimerIdPomodoro);
        st->timerPomoActive = false;
    }

    // 3. Native Video timer: 30 fps ONLY while actively playing & not minimized
    const bool needVideo = !st->isMinimized && (st->videoPlayer.IsPlaying() || st->parity.Sesion().youtubeSession.IsPlaying());
    if (needVideo && !st->timerVideoActive) {
        SetTimer(st->hwndMain, kTimerIdVideo, 33, nullptr);
        st->timerVideoActive = true;
    } else if (!needVideo && st->timerVideoActive) {
        KillTimer(st->hwndMain, kTimerIdVideo);
        st->timerVideoActive = false;
    }

    // 4. Auto-sync timer: 30 s ONLY when explicitly enabled & not minimized
    const bool waitingForSyncPhrase = st->uiPrefs.autoSyncEncrypted && st->autoSyncPassphraseUtf8.empty();
    const bool needSync = !st->isMinimized && st->uiPrefs.autoSyncEnabled && !st->uiPrefs.autoSyncFolderUtf8.empty() &&
        !waitingForSyncPhrase;
    if (needSync && !st->timerSyncActive) {
        SetTimer(st->hwndMain, kTimerIdAutoSync, 30000, nullptr);
        st->timerSyncActive = true;
    } else if (!needSync && st->timerSyncActive) {
        KillTimer(st->hwndMain, kTimerIdAutoSync);
        st->timerSyncActive = false;
    }

    // 5. Borrador: cada 60 s SOLO mientras haya cambios sin guardar (también minimizado:
    //    es justo cuando más fácil se olvida). En pruebas automáticas no corre.
    const bool needDraft = !IsAutomationRun(st) && st->doc.IsDirty();
    if (needDraft && !st->timerDraftActive) {
        SetTimer(st->hwndMain, kTimerIdDraftAutosave, kDraftAutosaveMs, nullptr);
        st->timerDraftActive = true;
    } else if (!needDraft && st->timerDraftActive) {
        KillTimer(st->hwndMain, kTimerIdDraftAutosave);
        st->timerDraftActive = false;
    }
}

void TrimApplicationMemoryNow(StudioAppState* st, bool aggressive) {
    if (!st) return;
    st->renderer.TrimCaches(aggressive);
    if (aggressive) {
        st->pageCache.SetMaxBytes(16ull * 1024ull * 1024ull);
        st->pageCache.SetMaxBytes(64ull * 1024ull * 1024ull);
        WinRtPdfRenderer::ClearOpenDocumentCache();
        SetProcessWorkingSetSizeEx(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1), 0);
        EmptyWorkingSet(GetCurrentProcess());
    }
}


void StartCasioInboxWatcher(StudioAppState* st) {
    if (!st || !st->hwndMain || st->hCasioWatchStop) return;
    std::filesystem::path inbox = std::filesystem::path(GetCuadernUDataDir()) / L"ipc_inbox";
    std::error_code ec;
    std::filesystem::create_directories(inbox, ec);
    st->hCasioWatchStop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!st->hCasioWatchStop) return;
    HWND targetHwnd = st->hwndMain;
    HANDLE stopEvt = st->hCasioWatchStop;
    const std::wstring watchDir = inbox.wstring();
    st->casioWatchThread = std::thread([targetHwnd, stopEvt, watchDir]() {
        HANDLE hChange = FindFirstChangeNotificationW(
            watchDir.c_str(), FALSE, FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_LAST_WRITE);
        if (hChange == INVALID_HANDLE_VALUE) return;
        HANDLE waits[2] = { stopEvt, hChange };
        for (;;) {
            const DWORD res = WaitForMultipleObjects(2, waits, FALSE, INFINITE);
            if (res == WAIT_OBJECT_0) break; // clean shutdown
            if (res == WAIT_OBJECT_0 + 1) {
                if (IsWindow(targetHwnd)) PostMessageW(targetHwnd, WM_APP_CASIO_INBOX_READY, 0, 0);
                if (!FindNextChangeNotification(hChange)) break;
            } else {
                break;
            }
        }
        FindCloseChangeNotification(hChange);
    });
}

void StopCasioInboxWatcher(StudioAppState* st) {
    if (!st) return;
    if (st->hCasioWatchStop) {
        SetEvent(st->hCasioWatchStop);
    }
    if (st->casioWatchThread.joinable()) {
        st->casioWatchThread.join();
    }
    if (st->hCasioWatchStop) {
        CloseHandle(st->hCasioWatchStop);
        st->hCasioWatchStop = nullptr;
    }
}

std::wstring ResolveVideoPathOnDisk(const StudioAppState* st, const AnnotationObject& obj) {
    if (!obj.videoSourcePathUtf8.empty()) {
        const std::wstring p = Utf8ToWide(obj.videoSourcePathUtf8);
        std::error_code ec;
        if (std::filesystem::exists(std::filesystem::path(p), ec)) return p;
    }
    if (st && !obj.videoAssetKey.empty()) {
        if (const auto* bytes = st->doc.FindAsset(obj.videoAssetKey); bytes && !bytes->empty()) {
            wchar_t tmp[MAX_PATH]{};
            GetTempPathW(MAX_PATH, tmp);
            std::filesystem::path dir = std::filesystem::path(tmp) / L"CuadernU" / L"video_cache";
            std::error_code ec;
            std::filesystem::create_directories(dir, ec);
            std::filesystem::path out = dir / (L"vid_" + std::to_wstring(obj.id) + L".mp4");
            if (!std::filesystem::exists(out, ec) || std::filesystem::file_size(out, ec) != bytes->size()) {
                std::ofstream ofs(out, std::ios::binary | std::ios::trunc);
                if (ofs.is_open()) {
                    ofs.write(reinterpret_cast<const char*>(bytes->data()), static_cast<std::streamsize>(bytes->size()));
                }
            }
            return out.wstring();
        }
    }
    return {};
}

std::wstring GetCuadernUDataDir() {
    return StudioProfileStore::DefaultProfileRootDir();
}

std::wstring GetPersistentUndoPath(const StudioAppState* st) {
    std::filesystem::path dir = std::filesystem::path(GetCuadernUDataDir()) / L"history";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    std::string uuid = st ? st->doc.DocumentUuid() : "default";
    for (char& ch : uuid) {
        if (!std::isalnum(static_cast<unsigned char>(ch)) && ch != '-' && ch != '_') ch = '_';
    }
    return (dir / (Utf8ToWide(uuid) + L".undo.json")).wstring();
}

void SavePersistentUndoAndTruncateWal(StudioAppState* st) {
    if (!st) return;
    if (!st->currentDocPath.empty()) {
        CudocWal::Truncate(st->currentDocPath + L"-wal");
    }
    st->cmdStack.SaveSessionHistoryToFile(GetPersistentUndoPath(st), st->doc);
}

void TryLoadPersistentUndo(StudioAppState* st) {
    if (!st) return;
    if (st->cmdStack.LoadSessionHistoryFromFile(GetPersistentUndoPath(st), st->doc)) {
        st->statusBannerUtf8 += " (historial Undo restaurado)";
    }
}

void AppendWalMutation(StudioAppState* st, const std::string& opTag) {
    if (!st || st->currentDocPath.empty()) return;
    WalRecord rec{};
    std::vector<std::uint8_t> bytes;
    if (CudocStorage::SerializeToBytes(st->doc, bytes, nullptr) && !bytes.empty() && bytes.size() <= 2u * 1024u * 1024u) {
        static constexpr char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        std::string b64;
        b64.reserve(((bytes.size() + 2u) / 3u) * 4u);
        for (std::size_t i = 0; i < bytes.size(); i += 3u) {
            const std::uint32_t b0 = bytes[i];
            const std::uint32_t b1 = (i + 1u < bytes.size()) ? bytes[i + 1u] : 0u;
            const std::uint32_t b2 = (i + 2u < bytes.size()) ? bytes[i + 2u] : 0u;
            const std::uint32_t t = (b0 << 16) | (b1 << 8) | b2;
            b64.push_back(kB64[(t >> 18) & 0x3Fu]);
            b64.push_back(kB64[(t >> 12) & 0x3Fu]);
            b64.push_back((i + 1u < bytes.size()) ? kB64[(t >> 6) & 0x3Fu] : '=');
            b64.push_back((i + 2u < bytes.size()) ? kB64[t & 0x3Fu] : '=');
        }
        rec.opTag = "snapshot";
        rec.payloadJson = nlohmann::json{ {"op", opTag}, {"rev", st->doc.Revision()}, {"cudocB64", std::move(b64)} }.dump();
    } else {
        rec.opTag = opTag;
        rec.payloadJson = "{\"rev\":" + std::to_string(st->doc.Revision()) + "}";
    }
    CudocWal::AppendRecord(st->currentDocPath + L"-wal", rec);
}

const char* PaperPatternLabelUtf8(PaperPattern pat) noexcept {
    switch (pat) {
    case PaperPattern::Plain:      return "Blanco";
    case PaperPattern::Ruled:      return "Rayado";
    case PaperPattern::Grid:       return "Cuadr\xC3\xAD" "cula";
    case PaperPattern::Dots:       return "Puntos";
    case PaperPattern::Millimeter: return "Milimetrado";
    case PaperPattern::Isometric:  return "Isom\xC3\xA9trico 30\xC2\xB0";
    case PaperPattern::LogLog:     return "Log-Log";
    case PaperPattern::Polar:      return "Polar";
    case PaperPattern::SmithChart: return "Carta de Smith";
    case PaperPattern::Cornell:    return "Cornell";
    case PaperPattern::MusicStaff: return "Pentagrama";
    }
    return "Blanco";
}

GuiDialogs::PromptFn MakePromptAdapter(StudioAppState* st) {
    return [st](const std::wstring& title, const std::wstring& label, std::wstring& value, bool multiline) -> bool {
        return ShowTextPrompt(st->hwndMain, title.c_str(), label.c_str(), value, nullptr, nullptr, multiline, false);
    };
}

GuiDialogs::PasswordPromptFn MakePasswordPromptAdapter(StudioAppState* st) {
    return [st](const std::wstring& title, const std::wstring& label, std::wstring& value) -> bool {
        return ShowTextPrompt(st->hwndMain, title.c_str(), label.c_str(), value, nullptr, nullptr, false, true);
    };
}


void CommitInlineTextEdit(StudioAppState* st, bool save) {
    if (!st || !st->hwndInlineEdit) return;
    HWND hEdit = st->hwndInlineEdit;
    const std::uint64_t objId = st->inlineEditObjId;
    const ObjectTarget tgt = st->inlineEditTarget;
    st->hwndInlineEdit = nullptr;
    st->inlineEditObjId = 0;
    WORD slashDispatchedCmd = 0;

    if (save && objId != 0) {
        const int len = GetWindowTextLengthW(hEdit);
        std::wstring buf(static_cast<std::size_t>((std::max)(0, len)) + 1u, L'\0');
        GetWindowTextW(hEdit, buf.data(), static_cast<int>(buf.size()));
        buf.resize(static_cast<std::size_t>((std::max)(0, len)));
        if (AnnotationObject* obj = CanvasManip::FindObjectMut(st->doc, tgt, objId)) {
            AnnotationObject before = *obj;
            AnnotationObject after = *obj;
            after.textUtf8 = WideToUtf8(buf);
            if (!after.textUtf8.empty() && after.textUtf8.front() == '/') {
                if (st->commandPalette.All().empty()) SyncPaletteFromRegistry(st);
                if (after.textUtf8 == "/") {
                    slashDispatchedCmd = CMD_COMMAND_PALETTE;
                } else {
                    const auto matches = st->commandPalette.Search(after.textUtf8, 1);
                    if (!matches.empty() && matches.front().commandId > 0) {
                        slashDispatchedCmd = static_cast<WORD>(matches.front().commandId);
                    }
                }
            }
            if (after.textUtf8 != before.textUtf8) {
                const std::string editedText = after.textUtf8;
                st->cmdStack.Execute(st->doc, std::make_unique<ModifyObjectCommand>(tgt, std::move(before), std::move(after)));
                PropagateSyncedBlocksInDocAndVault(st, editedText);
                // Live reactive math variable cascade when editing "var = number" (AP-MATH-056)
                const auto eqPos = editedText.find('=');
                if (eqPos != std::string::npos && eqPos > 0 && editedText.find('\n') == std::string::npos) {
                    std::string lhs = editedText.substr(0, eqPos);
                    std::string rhs = editedText.substr(eqPos + 1);
                    while (!lhs.empty() && lhs.front() == ' ') lhs.erase(lhs.begin());
                    while (!lhs.empty() && lhs.back() == ' ') lhs.pop_back();
                    while (!rhs.empty() && rhs.front() == ' ') rhs.erase(rhs.begin());
                    char* endPtr = nullptr;
                    const double numVal = std::strtod(rhs.c_str(), &endPtr);
                    if (!lhs.empty() && std::isalpha(static_cast<unsigned char>(lhs.front())) && endPtr && endPtr != rhs.c_str()) {
                        MathChem::ReactiveMathChemistryEngine::UpdateDeclaredVariableAndRecompute(st->doc, st->cmdStack, tgt, lhs, numVal);
                    }
                }
                AppendWalMutation(st, "edit_textbox");
                st->statusBannerUtf8 = "Texto actualizado";
            }
        }
    }
    if (IsWindow(hEdit)) DestroyWindow(hEdit);
    if (slashDispatchedCmd != 0) {
        ExecuteToolbarCommand(st, slashDispatchedCmd);
    }
    UpdateWindowTitle(st);
    InvalidateViews(st);
}

void BeginInlineTextEdit(StudioAppState* st, ObjectTarget tgt, const AnnotationObject& obj) {
    if (!st || !st->hwndViewport) return;
    CommitInlineTextEdit(st, true);
    double ox = 0.0, oy = 0.0;
    if (!tgt.isCanvas) {
        if (const auto* pl = st->doc.Layout().PlacementAt(tgt.pageIndex)) {
            const DocRect wr = pl->WorldRect();
            ox = wr.x; oy = wr.y;
        }
    }
    const DocRect scr = st->camera.WorldRectToScreen({ ox + obj.bounds.x, oy + obj.bounds.y, obj.bounds.w, obj.bounds.h });
    const int x = static_cast<int>(std::lround(scr.x));
    const int y = static_cast<int>(std::lround(scr.y));
    const int w = (std::max)(160, static_cast<int>(std::lround(scr.w)));
    const int h = (std::max)(44, static_cast<int>(std::lround(scr.h)));

    st->hwndInlineEdit = CreateWindowExW(
        WS_EX_CLIENTEDGE, L"EDIT", Utf8ToWide(obj.textUtf8).c_str(),
        WS_CHILD | WS_VISIBLE | ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN,
        x, y, w, h, st->hwndViewport, reinterpret_cast<HMENU>(CMD_INLINE_EDIT_CTRL),
        GetModuleHandleW(nullptr), nullptr);
    if (st->hwndInlineEdit) {
        st->inlineEditObjId = obj.id;
        st->inlineEditTarget = tgt;
        SendMessageW(st->hwndInlineEdit, WM_SETFONT, reinterpret_cast<WPARAM>(st->hUiFont), TRUE);
        SetFocus(st->hwndInlineEdit);
        SendMessageW(st->hwndInlineEdit, EM_SETSEL, 0, -1);
    }
}

void SaveActiveTabSnapshot(StudioAppState* st) {
    if (!st) return;
    if (st->tabs.empty()) {
        st->tabs.push_back({});
        st->activeTabIdx = 0;
    }
    if (st->activeTabIdx >= st->tabs.size()) st->activeTabIdx = st->tabs.size() - 1;
    auto& t = st->tabs[st->activeTabIdx];
    t.path = st->currentDocPath;
    t.cam = st->camera;
    t.title = st->doc.Title();
    t.serializedCudoc.clear();
    CudocStorage::SerializeToBytes(st->doc, t.serializedCudoc);
}

void SwitchToDocTab(StudioAppState* st, std::size_t newIdx) {
    if (!st || st->tabs.empty()) return;
    SaveActiveTabSnapshot(st);
    newIdx %= st->tabs.size();
    st->activeTabIdx = newIdx;
    auto& t = st->tabs[newIdx];
    if (!t.serializedCudoc.empty()) {
        DocumentModel loaded;
        if (CudocStorage::DeserializeFromBytes(t.serializedCudoc.data(), t.serializedCudoc.size(), loaded)) {
            st->doc = std::move(loaded);
        }
    }
    st->currentDocPath = t.path;
    st->camera = t.cam;
    st->selectedObjectId = 0;
    st->lassoSelectedIds.clear();
    st->cmdStack.Clear();
    st->pageCache.InvalidateAll(++st->asyncGen);
    st->statusBannerUtf8 = "Pesta\xC3\xB1""a " + std::to_string(newIdx + 1) + "/" + std::to_string(st->tabs.size()) + ": " + st->doc.Title();
    LayoutMainChildren(st);
    UpdateWindowTitle(st);
    InvalidateViews(st);
}

void AddNewDocTab(StudioAppState* st, bool quickNote) {
    if (!st) return;
    SaveActiveTabSnapshot(st);
    StudioAppState::OpenDocTab nt{};
    DocumentModel fresh;
    fresh.ResetToBlank(quickNote ? DocumentMode::InfiniteCanvas : DocumentMode::PaginatedPdf);
    if (quickNote) {
        fresh.SetCanvasBackground(PaperPattern::Dots);
        fresh.SetTitle("Nota R\xC3\xA1pida");
    } else {
        fresh.SetTitle("Cuaderno " + std::to_string(st->tabs.size() + 1));
    }
    CudocStorage::SerializeToBytes(fresh, nt.serializedCudoc);
    nt.title = fresh.Title();
    nt.cam.zoom = 1.0;
    nt.cam.panX = -48.0;
    nt.cam.panY = -48.0;
    st->tabs.push_back(std::move(nt));
    SwitchToDocTab(st, st->tabs.size() - 1);
}

void PollCasioIpcInbox(StudioAppState* st) {
    if (!st) return;
    std::filesystem::path inbox = std::filesystem::path(GetCuadernUDataDir()) / L"ipc_inbox";
    std::error_code ec;
    if (!std::filesystem::exists(inbox, ec)) return;
    bool anyAdded = false;
    for (const auto& ent : std::filesystem::directory_iterator(inbox, ec)) {
        if (!ent.is_regular_file()) continue;
        if (ent.path().extension() != L".json") continue;
        std::ifstream ifs(ent.path(), std::ios::binary);
        if (!ifs.is_open()) continue;
        std::string raw((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        ifs.close();
        try {
            auto j = nlohmann::json::parse(raw);
            CalcBridge::CalcStepRecord rec{};
            rec.modelIdUtf8 = j.value("model", "fx-991CW");
            rec.keySeqUtf8 = j.value("keySeq", "[CALC]");
            rec.expressionUtf8 = j.value("expression", "");
            if (!rec.expressionUtf8.empty() || !rec.keySeqUtf8.empty()) {
                double x = 80.0, y = 80.0;
                NextCardPlacement(st, x, y);
                const ObjectTarget tgt = CurrentTarget(st);
                const auto newId = AppActions::AddCalcCardAction(st->doc, st->cmdStack, tgt, x, y, rec, st->statusBannerUtf8);
                if (newId != 0) {
                    st->selectedObjectId = newId;
                    st->selectedIsCanvas = tgt.isCanvas;
                    st->selectedPageIndex = tgt.pageIndex;
                    st->statusBannerUtf8 = "Tarjeta CASIO recibida en vivo (" + rec.modelIdUtf8 + ")";
                    anyAdded = true;
                }
            }
        } catch (...) {}
        std::filesystem::remove(ent.path(), ec);
    }
    if (anyAdded) {
        UpdateWindowTitle(st);
        InvalidateViews(st);
    }
}

bool SnipWorldRegionAsImage(
    StudioAppState* st,
    const DocRect& worldRect,
    const std::vector<DocPoint>* optionalPolyWorld)
{
    if (!st || worldRect.w < 12.0 || worldRect.h < 12.0) return false;
    const double maxDim = (std::max)(worldRect.w, worldRect.h);
    const double scale = std::clamp(1100.0 / maxDim, 1.5, 2.75);
    const int pxW = std::clamp(static_cast<int>(std::lround(worldRect.w * scale)), 24, 2800);
    const int pxH = std::clamp(static_cast<int>(std::lround(worldRect.h * scale)), 24, 2800);

    Camera2D snipCam{};
    snipCam.panX = worldRect.x;
    snipCam.panY = worldRect.y;
    snipCam.zoom = static_cast<double>(pxW) / worldRect.w;

    ViewportOverlayState snipOv{};
    snipOv.showSelectionHandles = false;
    snipOv.darkTheme = false;
    snipOv.highContrast = false;

    RasterImageBgra32 bgra;
    if (!st->renderer.RenderHwndViewportToOffscreen(st->doc, snipCam, pxW, pxH, &st->pageCache, bgra, &snipOv) ||
        !bgra.Valid()) {
        return false;
    }

    const bool hasPolyMask = (optionalPolyWorld && optionalPolyWorld->size() >= 3);
    if (hasPolyMask) {
        CanvasManip::ApplyPolygonMaskToBgra32(bgra, worldRect, *optionalPolyWorld);
    }

    std::vector<std::uint8_t> pngBytes;
    if (!WinRtPdfRenderer::EncodeBgra32ToPngBytes(bgra, pngBytes) || pngBytes.empty()) {
        return false;
    }

    AnnotationObject snipObj{};
    snipObj.kind = ObjectKind::Image;
    snipObj.layerId = st->doc.ActiveLayerId();
    snipObj.bounds = worldRect;
    snipObj.pngBytes = std::move(pngBytes);
    snipObj.imagePixelW = bgra.width;
    snipObj.imagePixelH = bgra.height;
    snipObj.captionUtf8 = hasPolyMask ? "Recorte Lazo/Circular" : "Recorte Rectangular";

    st->objectClipboard = { snipObj };
    CanvasManip::CopyBgra32ToClipboardWin32(st->hwndMain, bgra);
    st->statusBannerUtf8 = std::string(hasPolyMask ? "Recorte circular/lazo" : "Recorte rectangular") +
        " copiado como imagen (" + std::to_string(bgra.width) + "x" + std::to_string(bgra.height) +
        " px) \xE2\x80\x94 Presione Ctrl+V o clic derecho -> Pegar en cualquier hoja o lienzo";
    return true;
}

// ---------------------------------------------------------------------------
// Borradores y pregunta al cerrar (auditoría de concentración, P0): olvidarse de guardar no debe costar
// el trabajo. Mientras haya cambios sin guardar se escribe cada 60 s una copia en
// <perfil>\borradores; al cerrar o al abrir otro documento se pregunta Guardar / No guardar /
// Cancelar, y «No guardar» deja igual una copia por kDraftKeepDays días.
// ---------------------------------------------------------------------------
std::filesystem::path DraftsDirectory() {
    std::filesystem::path dir = std::filesystem::path(StudioProfileStore::DefaultProfileRootDir()) / L"borradores";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return dir;
}

std::wstring DocumentDisplayName(const StudioAppState* st) {
    if (!st->currentDocPath.empty()) return std::filesystem::path(st->currentDocPath).filename().wstring();
    const std::wstring title = Utf8ToWide(st->doc.Title());
    return title.empty() ? std::wstring(L"Documento nuevo") : title;
}

// "<prefijo> 2026-11-26 17-45-03 - <nombre> [<pid>].cudoc" (el pid distingue ventanas abiertas a la vez)
std::wstring MakeDraftFileName(const wchar_t* prefix, const std::wstring& title) {
    SYSTEMTIME t{};
    GetLocalTime(&t);
    wchar_t stamp[40]{};
    swprintf_s(stamp, L"%04u-%02u-%02u %02u-%02u-%02u", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    std::wstring clean;
    for (wchar_t c : title) clean.push_back((c < 32 || wcschr(L"\\/:*?\"<>|[]", c)) ? L'-' : c);
    if (clean.size() > 60) clean.resize(60);
    while (!clean.empty() && (clean.back() == L' ' || clean.back() == L'.')) clean.pop_back();
    if (clean.empty()) clean = L"Documento";
    return std::wstring(prefix) + L" " + stamp + L" - " + clean + L" [" + std::to_wstring(GetCurrentProcessId()) + L"].cudoc";
}

// Copia del documento activo: no toca el archivo de la persona ni lo marca como guardado.
// CudocStorage::SaveToFile termina con doc.SetDirty(false); sin restaurar la marca, después del
// primer autoguardado CuadernU dejaba de preguntar al cerrar y el trabajo se perdía.
bool WriteDocumentCopy(StudioAppState* st, const std::wstring& target) {
    const bool wasDirty = st->doc.IsDirty();
    std::string err;
    const bool ok = CudocStorage::SaveToFile(target, st->doc, &err);
    st->doc.SetDirty(wasDirty);
    return ok;
}

void DiscardSessionDraft(StudioAppState* st) {
    if (!st || st->sessionDraftPath.empty()) return;
    std::error_code ec;
    std::filesystem::remove(st->sessionDraftPath, ec);
    std::filesystem::remove(st->sessionDraftPath + L".bak", ec);
    st->sessionDraftPath.clear();
}

void AutosaveSessionDraft(StudioAppState* st) {
    if (!st || IsAutomationRun(st) || !st->doc.IsDirty()) return;
    if (st->sessionDraftPath.empty()) {
        st->sessionDraftPath = (DraftsDirectory() / MakeDraftFileName(L"Autoguardado", DocumentDisplayName(st))).wstring();
    }
    WriteDocumentCopy(st, st->sessionDraftPath);
}

// «No guardar»: queda una copia con nombre propio y se borra la copia automática de esta sesión.
void KeepDiscardedCopy(StudioAppState* st) {
    if (!st) return;
    WriteDocumentCopy(st, (DraftsDirectory() / MakeDraftFileName(L"Sin guardar", DocumentDisplayName(st))).wstring());
    DiscardSessionDraft(st);
}

// Las otras pestañas viven en memoria; al cerrar se dejan como borrador para no perderlas.
void KeepInactiveTabsAsDrafts(StudioAppState* st) {
    if (!st || IsAutomationRun(st) || st->tabs.size() < 2) return;
    for (std::size_t i = 0; i < st->tabs.size(); ++i) {
        if (i == st->activeTabIdx) continue;
        const auto& tab = st->tabs[i];
        if (tab.serializedCudoc.empty()) continue;
        const std::wstring name = tab.path.empty() ? Utf8ToWide(tab.title)
                                                   : std::filesystem::path(tab.path).filename().wstring();
        std::ofstream out(DraftsDirectory() / MakeDraftFileName(L"Pestaña", name), std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(tab.serializedCudoc.data()),
                  static_cast<std::streamsize>(tab.serializedCudoc.size()));
    }
}

// Pregunta qué hacer con los cambios sin guardar antes de cerrar o de reemplazar el documento.
// true = se puede seguir (no había cambios, se guardó, o se eligió «No guardar» con copia).
bool ConfirmUnsavedChanges(StudioAppState* st, const wchar_t* beforeWhat) {
    if (!st) return true;
    CommitInlineTextEdit(st, true);
    if (IsAutomationRun(st) || !st->doc.IsDirty()) return true;
    // Cerrar desde la barra de tareas con la ventana minimizada: sin esto la pregunta queda escondida.
    if (st->hwndMain && IsIconic(st->hwndMain)) ShowWindow(st->hwndMain, SW_RESTORE);

    const std::wstring question = L"¿Guardar los cambios de «" + DocumentDisplayName(st) +
                                  L"» antes de " + beforeWhat + L"?";
    const std::wstring detail = L"Si elige «No guardar», queda igual una copia de seguridad durante " +
                                std::to_wstring(kDraftKeepDays) + L" días en Archivo → Recuperar borradores.";
    enum : int { kBtnSave = 1001, kBtnDontSave = 1002 };
    const TASKDIALOG_BUTTON buttons[] = {
        { kBtnSave, L"Guardar" },
        { kBtnDontSave, L"No guardar" },
        { IDCANCEL, L"Cancelar" },
    };
    TASKDIALOGCONFIG cfg{};
    cfg.cbSize = sizeof(cfg);
    cfg.hwndParent = st->hwndMain;
    cfg.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW;
    cfg.pszWindowTitle = L"CuadernU";
    cfg.pszMainInstruction = question.c_str();
    cfg.pszContent = detail.c_str();
    cfg.cButtons = ARRAYSIZE(buttons);
    cfg.pButtons = buttons;
    cfg.nDefaultButton = kBtnSave;
    int choice = IDCANCEL;
    if (FAILED(TaskDialogIndirect(&cfg, &choice, nullptr, nullptr))) {
        KeepDiscardedCopy(st); // sin diálogo no se puede preguntar: al menos no se pierde nada
        return true;
    }
    if (choice == kBtnSave) {
        ExecuteToolbarCommand(st, CMD_SAVE_CUDOC);
        return !st->doc.IsDirty(); // si canceló «Guardar como» o falló, no se sigue
    }
    if (choice == kBtnDontSave) {
        KeepDiscardedCopy(st);
        return true;
    }
    return false;
}

void PruneOldDrafts() {
    std::error_code ec;
    const auto limit = std::filesystem::file_time_type::clock::now() - std::chrono::hours(24 * kDraftKeepDays);
    for (const auto& entry : std::filesystem::directory_iterator(DraftsDirectory(), ec)) {
        std::error_code e2;
        if (!entry.is_regular_file(e2)) continue;
        const auto when = entry.last_write_time(e2);
        if (!e2 && when < limit) std::filesystem::remove(entry.path(), e2);
    }
}

bool IsCuadernUProcessAlive(DWORD pid) {
    if (pid == 0 || pid == GetCurrentProcessId()) return pid != 0;
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return false;
    wchar_t image[MAX_PATH]{};
    DWORD len = MAX_PATH;
    DWORD code = 0;
    const bool alive = GetExitCodeProcess(h, &code) && code == STILL_ACTIVE &&
                       QueryFullProcessImageNameW(h, 0, image, &len);
    CloseHandle(h);
    if (!alive) return false;
    std::wstring name = std::filesystem::path(image).filename().wstring();
    for (wchar_t& c : name) c = static_cast<wchar_t>(towlower(c));
    return name == L"cuadernu.exe" || name == L"documentstudio.exe";
}

// Abre un borrador como documento sin guardar: «Guardar» pedirá dónde dejarlo (nunca dentro de
// la carpeta de borradores) y cerrar volverá a preguntar.
bool OpenDraftAsUnsaved(StudioAppState* st, const std::wstring& draftPath) {
    std::string err;
    if (!OpenDocumentFile(st, draftPath, &err)) {
        if (!err.empty()) MessageBoxW(st->hwndMain, Utf8ToWide(err).c_str(), L"No se pudo abrir el borrador", MB_ICONERROR);
        return false;
    }
    st->currentDocPath.clear();
    // Sin archivo propio todavía: ni deshacer hasta el principio lo vuelve «guardado».
    st->cmdStack.MarkCleanUnreachable(st->doc);
    st->statusBannerUtf8 = "Borrador recuperado: use Guardar para elegir d\xC3\xB3nde dejarlo";
    UpdateWindowTitle(st);
    SyncDynamicTimers(st);
    InvalidateViews(st);
    return true;
}

// Al arrancar: copias «Autoguardado» de una sesión que ya no corre = cierre inesperado.
void OfferDraftsFromPreviousSession(StudioAppState* st) {
    if (!st || IsAutomationRun(st)) return;
    struct Leftover { std::filesystem::path path; std::filesystem::file_time_type when; };
    std::vector<Leftover> leftovers;
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(DraftsDirectory(), ec)) {
        std::error_code e2;
        if (!entry.is_regular_file(e2) || entry.path().extension() != L".cudoc") continue;
        const std::wstring name = entry.path().filename().wstring();
        if (name.rfind(L"Autoguardado ", 0) != 0) continue;
        DWORD pid = 0;
        const auto open = name.rfind(L'[');
        const auto close = name.rfind(L']');
        if (open != std::wstring::npos && close != std::wstring::npos && close > open + 1) {
            pid = static_cast<DWORD>(wcstoul(name.substr(open + 1, close - open - 1).c_str(), nullptr, 10));
        }
        if (IsCuadernUProcessAlive(pid)) continue; // es de otra ventana de CuadernU abierta ahora
        leftovers.push_back({ entry.path(), entry.last_write_time(e2) });
    }
    if (leftovers.empty()) return;
    std::sort(leftovers.begin(), leftovers.end(), [](const Leftover& a, const Leftover& b) { return a.when > b.when; });

    // Se renombran a «Recuperado …» para no volver a preguntar; siguen en Recuperar borradores.
    std::vector<std::filesystem::path> renamed;
    for (const auto& lo : leftovers) {
        std::wstring name = lo.path.filename().wstring();
        name.replace(0, wcslen(L"Autoguardado"), L"Recuperado");
        std::filesystem::path target = lo.path.parent_path() / name;
        std::error_code e3;
        std::filesystem::rename(lo.path, target, e3);
        renamed.push_back(e3 ? lo.path : target);
    }

    std::wstring shown = renamed.front().stem().wstring();
    if (const auto dash = shown.find(L" - "); dash != std::wstring::npos) shown = shown.substr(dash + 3);
    if (const auto bracket = shown.rfind(L" ["); bracket != std::wstring::npos) shown.resize(bracket);
    std::wstring detail = L"«" + shown + L"» quedó sin guardar cuando CuadernU se cerró de golpe.";
    if (renamed.size() > 1) {
        detail += L" Hay " + std::to_wstring(renamed.size() - 1) + L" copia(s) más en Archivo → Recuperar borradores.";
    }
    detail += L" Si elige «Ahora no», queda ahí durante " + std::to_wstring(kDraftKeepDays) + L" días.";
    enum : int { kBtnOpen = 1001 };
    const TASKDIALOG_BUTTON buttons[] = { { kBtnOpen, L"Abrirlo ahora" }, { IDCANCEL, L"Ahora no" } };
    TASKDIALOGCONFIG cfg{};
    cfg.cbSize = sizeof(cfg);
    cfg.hwndParent = st->hwndMain;
    cfg.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW;
    cfg.pszWindowTitle = L"CuadernU";
    cfg.pszMainInstruction = L"Hay un trabajo que no se guardó la última vez";
    cfg.pszContent = detail.c_str();
    cfg.cButtons = ARRAYSIZE(buttons);
    cfg.pButtons = buttons;
    cfg.nDefaultButton = kBtnOpen;
    int choice = IDCANCEL;
    if (SUCCEEDED(TaskDialogIndirect(&cfg, &choice, nullptr, nullptr)) && choice == kBtnOpen) {
        OpenDraftAsUnsaved(st, renamed.front().wstring());
    }
}


void UpdateAppearanceFromPoint(StudioAppState* st, POINT pt, bool isDrag) {
    if (!st || !st->appearancePopoverOpen || isDrag) return;
    const UINT dpi = st->currentDpi;
    auto S = [&](int px) { return DpiSc(px, dpi); };
    const RECT& pr = st->appearancePopoverRc;

    // 1. Theme segmented buttons: Claro | Oscuro | Contraste
    const int segY0 = pr.top + S(44);
    const int segY1 = pr.top + S(74);
    if (pt.y >= segY0 && pt.y <= segY1 && pt.x >= pr.left + S(16) && pt.x <= pr.right - S(16)) {
        const int segW = (pr.right - pr.left - S(32)) / 3;
        const int idx = std::clamp(static_cast<int>((pt.x - (pr.left + S(16))) / (std::max)(1, segW)), 0, 2);
        st->glassSettings.mode = static_cast<UiGlass::AppearanceMode>(idx);
        const bool isHcMode = (st->glassSettings.mode == UiGlass::AppearanceMode::HighContrast);
        st->glassSettings.increaseContrast = isHcMode;
        st->glassSettings.reduceTransparency = isHcMode;
        UiGlass::ApplyWindowsNativeMicaBackdrop(st->hwndMain, st->glassSettings.IsDark(), st->glassSettings.reduceTransparency);
        UiGlass::SaveGlassSettings(st->glassSettings);
        InvalidateViews(st);
        return;
    }

    if (pt.x >= pr.left + S(16) && pt.x <= pr.right - S(16)) {
        // 2. Zero-GPU software render toggle row
        if (pt.y >= pr.top + S(88) && pt.y <= pr.top + S(114)) {
            ExecuteToolbarCommand(st, CMD_TOGGLE_GPU_ACCEL);
            return;
        }
        // 3. Reduce Transparency (Windows Mica toggle)
        if (pt.y >= pr.top + S(120) && pt.y <= pr.top + S(146)) {
            st->glassSettings.reduceTransparency = !st->glassSettings.reduceTransparency;
            UiGlass::ApplyWindowsNativeMicaBackdrop(st->hwndMain, st->glassSettings.IsDark(), st->glassSettings.reduceTransparency);
            UiGlass::SaveGlassSettings(st->glassSettings);
            InvalidateViews(st);
            return;
        }
        // 4. Increase Contrast
        if (pt.y >= pr.top + S(152) && pt.y <= pr.top + S(178)) {
            st->glassSettings.increaseContrast = !st->glassSettings.increaseContrast;
            UiGlass::SaveGlassSettings(st->glassSettings);
            InvalidateViews(st);
            return;
        }
        // 5. Trim RAM / Cache action button
        if (pt.y >= pr.top + S(194) && pt.y <= pr.top + S(226)) {
            ExecuteToolbarCommand(st, CMD_MEDIA_TRIM_MEMORY);
            return;
        }
    }
}

void PaintAppearancePopoverOnHdc(StudioAppState* st, HDC hdcTarget, int clientW, int clientH) {
    if (!st || !st->appearancePopoverOpen) return;
    (void)clientW;
    (void)clientH;
    const UINT dpi = st->currentDpi;
    auto S = [&](int px) { return DpiSc(px, dpi); };
    const RECT pr = st->appearancePopoverRc;
    const UiGlass::GlassPalette pal = UiGlass::GetPalette(st->glassSettings);

    Gdiplus::Graphics g(hdcTarget);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    SetBkMode(hdcTarget, TRANSPARENT);

    // Clean flat zero-GPU guías de interfaz floating surface (zero Dual Kawase blur, zero GPU shaders)
    {
        Gdiplus::GraphicsPath cardP;
        UiGlass::AddRoundPath(cardP, static_cast<float>(pr.left), static_cast<float>(pr.top),
            static_cast<float>(pr.right - pr.left), static_cast<float>(pr.bottom - pr.top), static_cast<float>(S(14)));
        Gdiplus::SolidBrush fillBr(UiGlass::ToGdip(pal.contentCard));
        g.FillPath(&fillBr, &cardP);
        Gdiplus::Pen borderPen(UiGlass::ToGdip(st->glassSettings.IsHighContrast() ? pal.borderStrong : pal.borderSubtle), 1.0f);
        g.DrawPath(&borderPen, &cardP);
    }

    HGDIOBJ oldF = SelectObject(hdcTarget, st->hUiBoldFont ? st->hUiBoldFont : st->hUiFont);
    SetTextColor(hdcTarget, pal.labelPrimary.ToColorRef());
    RECT titleRc{ pr.left + S(16), pr.top + S(12), pr.right - S(16), pr.top + S(34) };
    DrawTextW(hdcTarget, L"Apariencia y Rendimiento", -1, &titleRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    // Theme Segmented Control: Claro | Oscuro | Contraste
    RECT segOuter{ pr.left + S(16), pr.top + S(44), pr.right - S(16), pr.top + S(74) };
    Gdiplus::GraphicsPath segTrack;
    UiGlass::AddRoundPath(segTrack, static_cast<float>(segOuter.left), static_cast<float>(segOuter.top),
        static_cast<float>(segOuter.right - segOuter.left), static_cast<float>(segOuter.bottom - segOuter.top), static_cast<float>(S(9)));
    Gdiplus::SolidBrush trBr(st->glassSettings.IsDark() ? Gdiplus::Color(255, 28, 32, 42) : Gdiplus::Color(255, 232, 236, 244));
    g.FillPath(&trBr, &segTrack);

    const wchar_t* themeNames[3] = { L"Claro", L"Oscuro", L"Contraste" };
    const int sw = (segOuter.right - segOuter.left - S(6)) / 3;
    SelectObject(hdcTarget, st->hUiSmallFont ? st->hUiSmallFont : st->hUiFont);
    for (int i = 0; i < 3; ++i) {
        const bool sel = (static_cast<int>(st->glassSettings.mode) == i);
        RECT sr{ segOuter.left + S(3) + i * sw, segOuter.top + S(3), segOuter.left + S(3) + (i + 1) * sw, segOuter.bottom - S(3) };
        if (sel) {
            Gdiplus::GraphicsPath sp;
            UiGlass::AddRoundPath(sp, static_cast<float>(sr.left), static_cast<float>(sr.top),
                static_cast<float>(sr.right - sr.left), static_cast<float>(sr.bottom - sr.top), static_cast<float>(S(7)));
            Gdiplus::SolidBrush sbr(UiGlass::ToGdip(pal.contentCardElevated));
            g.FillPath(&sbr, &sp);
            Gdiplus::Pen spen(UiGlass::ToGdip(pal.accentBlue, 190), 1.0f);
            g.DrawPath(&spen, &sp);
        }
        SetTextColor(hdcTarget, sel ? pal.accentBlue.ToColorRef() : pal.labelSecondary.ToColorRef());
        DrawTextW(hdcTarget, themeNames[i], -1, &sr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    auto drawToggleRow = [&](int y0, const wchar_t* text, bool on) {
        RECT txt{ pr.left + S(16), y0, pr.right - S(62), y0 + S(24) };
        SetTextColor(hdcTarget, pal.labelPrimary.ToColorRef());
        DrawTextW(hdcTarget, text, -1, &txt, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        const float tx = static_cast<float>(pr.right - S(52));
        const float ty0 = static_cast<float>(y0 + S(3));
        const float tw = static_cast<float>(S(36));
        const float th = static_cast<float>(S(18));
        Gdiplus::GraphicsPath tp;
        UiGlass::AddRoundPath(tp, tx, ty0, tw, th, th * 0.5f);
        Gdiplus::SolidBrush tb(on ? UiGlass::ToGdip(pal.accentBlue) : Gdiplus::Color(255, 168, 176, 190));
        g.FillPath(&tb, &tp);
        const float knobD = static_cast<float>(S(14));
        const float kx = on ? (tx + tw - knobD - static_cast<float>(S(2))) : (tx + static_cast<float>(S(2)));
        Gdiplus::SolidBrush kb(Gdiplus::Color(255, 255, 255, 255));
        g.FillEllipse(&kb, kx, ty0 + static_cast<float>(S(2)), knobD, knobD);
    };
    drawToggleRow(pr.top + S(88),  L"Renderizado por software (D2D)", !st->renderer.IsHardwareAccelerationEnabled());
    drawToggleRow(pr.top + S(120), L"Reducir transparencia (Mica)", st->glassSettings.reduceTransparency);
    drawToggleRow(pr.top + S(152), L"Aumentar contraste", st->glassSettings.increaseContrast);

    // Trim RAM / Cache button
    RECT trimBtn{ pr.left + S(16), pr.top + S(194), pr.right - S(16), pr.top + S(226) };
    {
        Gdiplus::GraphicsPath bp;
        UiGlass::AddRoundPath(bp, static_cast<float>(trimBtn.left), static_cast<float>(trimBtn.top),
            static_cast<float>(trimBtn.right - trimBtn.left), static_cast<float>(trimBtn.bottom - trimBtn.top), static_cast<float>(S(8)));
        Gdiplus::SolidBrush bb(UiGlass::ToGdip(pal.contentCardElevated));
        g.FillPath(&bb, &bp);
        Gdiplus::Pen bpen(UiGlass::ToGdip(pal.borderSubtle), 1.0f);
        g.DrawPath(&bpen, &bp);
        SelectObject(hdcTarget, st->hUiBoldFont ? st->hUiBoldFont : st->hUiFont);
        SetTextColor(hdcTarget, pal.accentBlue.ToColorRef());
        DrawTextW(hdcTarget, L"Liberar cach\u00E9 y RAM ahora", -1, &trimBtn, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    if (oldF) SelectObject(hdcTarget, oldF);
}

// ---------------- Borderless Edge-to-Edge guías de interfaz Sidebar WndProc ----------------

LRESULT CALLBACK SidebarWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    StudioAppState* st = reinterpret_cast<StudioAppState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
    case WM_CREATE: {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        st = reinterpret_cast<StudioAppState*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_MOUSEWHEEL: {
        if (!st) break;
        const int delta = GET_WHEEL_DELTA_WPARAM(wp);
        st->sidebarContentScrollY = std::clamp(st->sidebarContentScrollY - (delta / 3), 0, (std::max)(0, st->sidebarMaxScrollY));
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_MOUSEMOVE: {
        if (!st) break;
        const POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        int hit = -1;
        for (std::size_t i = 0; i < st->sidebarHits.size(); ++i) {
            if (PtInRect(&st->sidebarHits[i].rc, pt)) { hit = static_cast<int>(i); break; }
        }
        if (hit != st->sidebarHoverIdx) {
            st->sidebarHoverIdx = hit;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        TRACKMOUSEEVENT tme{ sizeof(tme), TME_LEAVE, hwnd, 0 };
        TrackMouseEvent(&tme);
        return 0;
    }
    case WM_MOUSELEAVE: {
        if (st && st->sidebarHoverIdx != -1) {
            st->sidebarHoverIdx = -1;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }
    case WM_LBUTTONDOWN: {
        if (!st) break;
        const POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        for (const auto& hit : st->sidebarHits) {
            if (PtInRect(&hit.rc, pt)) {
                if (hit.tabIdx >= 0 && hit.tabIdx < 100) {
                    // Inspector domain tab switch
                    st->inspectorTab = hit.tabIdx;
                    st->inspectorScrollY = 0;
                    st->inspectorVisible = true;
                    LayoutMainChildren(st);
                    InvalidateViews(st);
                } else if (hit.tabIdx >= 1000) {
                    // PDF page index jump (1000 + pageIdx)
                    const std::size_t pIdx = static_cast<std::size_t>(hit.tabIdx - 1000);
                    if (pIdx < st->doc.Pages().size()) {
                        st->activePageIndex = pIdx;
                        CenterCameraOnPage(st, pIdx);
                        InvalidateViews(st);
                    }
                } else if (hit.cmdId != 0) {
                    ExecuteToolbarCommand(st, hit.cmdId);
                }
                return 0;
            }
        }
        return 0;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        if (st) {
            RECT rc{};
            GetClientRect(hwnd, &rc);
            const int w = (std::max)(1, static_cast<int>(rc.right - rc.left));
            const int h = (std::max)(1, static_cast<int>(rc.bottom - rc.top));
            const UINT dpi = st->currentDpi;
            auto S = [&](int px) { return DpiSc(px, dpi); };

            HDC mem = CreateCompatibleDC(hdc);
            HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
            HGDIOBJ old = SelectObject(mem, bmp);

            const UiGlass::GlassPalette pal = UiGlass::GetPalette(st->glassSettings);
            Gdiplus::Graphics g(mem);
            g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);

            Gdiplus::SolidBrush bgBr(UiGlass::ToGdip(pal.sidebarBg));
            g.FillRectangle(&bgBr, 0, 0, w, h);
            SetBkMode(mem, TRANSPARENT);

            st->sidebarHits.clear();
            int y = S(8) - st->sidebarContentScrollY;

            auto drawSectionHeader = [&](const wchar_t* title) {
                RECT sr{ S(14), y, w - S(12), y + S(16) };
                if (sr.bottom >= 0 && sr.top <= h) {
                    SelectObject(mem, st->hUiSmallFont ? st->hUiSmallFont : st->hUiFont);
                    SetTextColor(mem, pal.labelTertiary.ToColorRef());
                    DrawTextW(mem, title, -1, &sr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
                }
                y += S(18);
            };

            auto drawHairline = [&]() {
                if (y >= 0 && y <= h) {
                    Gdiplus::Pen sepPen(UiGlass::ToGdip(pal.separator), 1.0f);
                    g.DrawLine(&sepPen, static_cast<float>(S(14)), static_cast<float>(y), static_cast<float>(w - S(14)), static_cast<float>(y));
                }
                y += S(6);
            };

            // Pure guías de interfaz borderless row (ZERO boxed cards!)
            auto drawRow = [&](const wchar_t* title, UiGlass::IconId icon, UiGlass::Rgba8 accent, bool active, WORD cmdId, int tabIdx = -1) {
                const int rowH = S(25);
                RECT r{ S(8), y, w - S(8), y + rowH };
                const int idx = static_cast<int>(st->sidebarHits.size());
                st->sidebarHits.push_back({ r, cmdId, tabIdx });
                if (r.bottom >= 0 && r.top <= h) {
                    const bool hov = (idx == st->sidebarHoverIdx);
                    if (active || hov) {
                        Gdiplus::GraphicsPath rp;
                        UiGlass::AddRoundPath(rp, static_cast<float>(r.left), static_cast<float>(r.top),
                            static_cast<float>(r.right - r.left), static_cast<float>(r.bottom - r.top), static_cast<float>(S(6)));
                        Gdiplus::SolidBrush rb(UiGlass::ToGdip(active ? pal.sidebarSelected : pal.glassPillHover));
                        g.FillPath(&rb, &rp);
                    }
                    UiGlass::DrawVectorIconGdiPlus(g, icon,
                        static_cast<float>(r.left + S(14)), static_cast<float>(r.top + rowH / 2),
                        static_cast<float>(S(13)), UiGlass::ToGdip(accent), 1.55f);
                    SelectObject(mem, active && st->hUiBoldFont ? st->hUiBoldFont : st->hUiFont);
                    SetTextColor(mem, active ? pal.labelPrimary.ToColorRef() : pal.labelSecondary.ToColorRef());
                    RECT tr{ r.left + S(28), r.top, r.right - S(8), r.bottom };
                    DrawTextW(mem, title, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
                }
                y += rowH + S(1);
            };

            // 1. ESPACIOS
            drawSectionHeader(L"ESPACIOS");
            drawRow(L"Biblioteca",       UiGlass::IconId::LibraryBooks,   pal.accentBlue,   false, CMD_CONTENT_VIEWS);
            drawRow(L"P\u00E1ginas PDF", UiGlass::IconId::PdfPages,       pal.accentBlue,   st->doc.Mode() == DocumentMode::PaginatedPdf, CMD_MODE_PDF);
            drawRow(L"Lienzo Infinito",  UiGlass::IconId::InfiniteCanvas, pal.accentIndigo, st->doc.Mode() == DocumentMode::InfiniteCanvas, CMD_MODE_CANVAS);
            drawRow(L"B\u00F3veda y Grafo", UiGlass::IconId::GraphNetwork, pal.accentPurple, st->graphOverlayVisible, CMD_TOGGLE_GRAPH_VIEW);
            drawRow(L"Bases de Datos",   UiGlass::IconId::DatabaseTable,  pal.accentTeal,   st->dbPanelVisible, CMD_TOGGLE_DB_PANEL);
            drawRow(L"Modo Lectura",     UiGlass::IconId::ReadingBook,    pal.accentOrange, st->readingViewMode, CMD_TOGGLE_READING_VIEW);

            y += S(4); drawHairline();

            // 2. DOMINIOS (opens right Contextual Inspector on each semantic tab)
            drawSectionHeader(L"DOMINIOS");
            drawRow(L"Tinta y Objetos",        UiGlass::IconId::PenTool,             pal.accentBlue,   st->inspectorVisible && st->inspectorTab == 0, 0, 0);
            drawRow(L"Ingenier\u00EDa STEM",   UiGlass::IconId::StemAtom,            pal.accentGreen,  st->inspectorVisible && st->inspectorTab == 2, 0, 2);
            drawRow(L"IA y Estudio",           UiGlass::IconId::StudySparkles,       pal.accentPurple, st->inspectorVisible && st->inspectorTab == 3, 0, 3);
            drawRow(L"Accesibilidad y Gr\x00E1""ficos", UiGlass::IconId::AccessibilityPerson, pal.accentTeal,   st->inspectorVisible && st->inspectorTab == 4, 0, 4);
            drawRow(L"Capas, Audio y TEC",     UiGlass::IconId::AcademicCap,         pal.accentOrange, st->inspectorVisible && st->inspectorTab == 5, 0, 5);

            y += S(4); drawHairline();

            // 3. INSERTAR MULTIMEDIA Y BLOQUES
            drawSectionHeader(L"INSERTAR");
            drawRow(L"Enlace interactivo",  UiGlass::IconId::LinkChain,  pal.accentBlue,   false, CMD_INSERT_LINK_CARD);
            drawRow(L"Video reproducible",  UiGlass::IconId::VideoPlay,  pal.accentRed,    false, CMD_INSERT_VIDEO_CLIP);
            drawRow(L"GIF animado",         UiGlass::IconId::CompareGrid,pal.accentPurple, false, CMD_INSERT_GIF);
            drawRow(L"Bloque HTML animado", UiGlass::IconId::HtmlCode,   pal.accentTeal,   false, CMD_INSERT_HTML_EMBED);
            drawRow(L"F\u00F3rmula 2D / CAS",UiGlass::IconId::TextMath,  pal.accentGreen,  false, CMD_ADD_FORMULA);
            drawRow(L"Copia impresa",       UiGlass::IconId::Document,   pal.accentOrange, false, CMD_INSERT_PRINTOUT);

            y += S(4); drawHairline();

            // 4. CONTEXTUAL: PDF Pages/TOC OR Infinite Canvas Tools
            if (st->doc.Mode() == DocumentMode::PaginatedPdf) {
                if (!st->doc.Bookmarks().empty()) {
                    drawSectionHeader(L"\u00CDNDICE");
                    const std::size_t bmShow = (std::min<std::size_t>)(st->doc.Bookmarks().size(), 6u);
                    for (std::size_t b = 0; b < bmShow; ++b) {
                        const auto& bm = st->doc.Bookmarks()[b];
                        const std::wstring bTxt = Utf8ToWide(bm.titleUtf8);
                        drawRow(bTxt.c_str(), UiGlass::IconId::ChevronRight, pal.accentBlue,
                            bm.pageIndex == st->activePageIndex, 0, 1000 + static_cast<int>(bm.pageIndex));
                    }
                    y += S(4); drawHairline();
                }
                const std::wstring pgHdr = L"P\u00C1GINAS (" + std::to_wstring(st->doc.Pages().size()) + L")";
                drawSectionHeader(pgHdr.c_str());
                const int itemH = S(78);
                for (std::size_t i = 0; i < st->doc.Pages().size(); ++i) {
                    RECT r{ S(10), y, w - S(10), y + itemH - S(6) };
                    const int idx = static_cast<int>(st->sidebarHits.size());
                    st->sidebarHits.push_back({ r, 0, 1000 + static_cast<int>(i) });
                    if (r.bottom >= 0 && r.top <= h) {
                        const bool active = (i == st->activePageIndex);
                        const bool hov = (idx == st->sidebarHoverIdx);
                        if (active || hov) {
                            Gdiplus::GraphicsPath rp;
                            UiGlass::AddRoundPath(rp, static_cast<float>(r.left), static_cast<float>(r.top),
                                static_cast<float>(r.right - r.left), static_cast<float>(r.bottom - r.top), static_cast<float>(S(8)));
                            Gdiplus::SolidBrush rb(UiGlass::ToGdip(active ? pal.sidebarSelected : pal.glassPillHover));
                            g.FillPath(&rb, &rp);
                        }
                        const auto& pg = st->doc.Pages()[i];
                        RECT thumb{ r.left + S(6), r.top + S(6), r.left + S(52), r.bottom - S(6) };
                        Gdiplus::SolidBrush tBg(Gdiplus::Color(255, 255, 255, 255));
                        g.FillRectangle(&tBg, static_cast<int>(thumb.left), static_cast<int>(thumb.top),
                            static_cast<int>(thumb.right - thumb.left), static_cast<int>(thumb.bottom - thumb.top));
                        if (pg.hasPdfSource) {
                            const PageCacheKey tkey = PageRenderCache::MakeKey(pg, 160);
                            RasterImageBgra32 img;
                            if (st->pageCache.TryGet(tkey, img) && img.Valid()) {
                                BITMAPINFO bmi{};
                                bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
                                bmi.bmiHeader.biWidth = img.width;
                                bmi.bmiHeader.biHeight = -img.height;
                                bmi.bmiHeader.biPlanes = 1;
                                bmi.bmiHeader.biBitCount = 32;
                                bmi.bmiHeader.biCompression = BI_RGB;
                                SetStretchBltMode(mem, HALFTONE);
                                StretchDIBits(mem, thumb.left + 1, thumb.top + 1, (thumb.right - thumb.left) - 2, (thumb.bottom - thumb.top) - 2,
                                    0, 0, img.width, img.height, img.pixels.data(), &bmi, DIB_RGB_COLORS, SRCCOPY);
                            } else {
                                HWND mainH = st->hwndMain;
                                st->pageCache.RequestAsync(tkey, st->asyncGen, [mainH]() {
                                    if (IsWindow(mainH)) PostMessageW(mainH, WM_APP_ASYNC_PAGE_READY, 0, 0);
                                });
                            }
                        }
                        Gdiplus::Pen tPen(UiGlass::ToGdip(active ? pal.accentBlue : pal.borderSubtle), active ? 1.5f : 1.0f);
                        g.DrawRectangle(&tPen, static_cast<int>(thumb.left), static_cast<int>(thumb.top),
                            static_cast<int>(thumb.right - thumb.left), static_cast<int>(thumb.bottom - thumb.top));

                        SelectObject(mem, active && st->hUiBoldFont ? st->hUiBoldFont : st->hUiFont);
                        SetTextColor(mem, pal.labelPrimary.ToColorRef());
                        const std::wstring lbl = L"P\u00E1g. " + std::to_wstring(i + 1);
                        RECT txtRc{ thumb.right + S(10), r.top + S(10), r.right - S(8), r.top + S(30) };
                        DrawTextW(mem, lbl.c_str(), -1, &txtRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

                        SelectObject(mem, st->hUiSmallFont ? st->hUiSmallFont : st->hUiFont);
                        SetTextColor(mem, pal.labelTertiary.ToColorRef());
                        const std::wstring dimLbl = std::to_wstring(static_cast<int>(pg.EffectiveWidthPt())) + L" \u00D7 " +
                            std::to_wstring(static_cast<int>(pg.EffectiveHeightPt())) + L" pt";
                        RECT dimRc{ thumb.right + S(10), r.top + S(32), r.right - S(8), r.top + S(50) };
                        DrawTextW(mem, dimLbl.c_str(), -1, &dimRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
                    }
                    y += itemH;
                }
            } else {
                drawSectionHeader(L"HERRAMIENTAS");
                drawRow(L"Plantilla de papel",   UiGlass::IconId::PaperGrid,      pal.accentBlue,   false, CMD_PAPER_NEXT);
                drawRow(L"Regla graduada",       UiGlass::IconId::RulerGraduated, pal.accentTeal,   st->rulerState.visible, CMD_TOGGLE_RULER);
                drawRow(L"Minimapa espacial",    UiGlass::IconId::CompareGrid,    pal.accentIndigo, st->minimapVisible, CMD_TOGGLE_MINIMAP);
                drawRow(L"Caja de zoom",         UiGlass::IconId::ZoomBox,        pal.accentBlue,   st->zoomWritingBox.active, CMD_ZOOM_WRITING_BOX);
                drawRow(st->audioSession.IsContinuousRecording() ? L"Detener audio (Mic)" : L"Audio sincronizado",
                                                 UiGlass::IconId::AudioWave,      pal.accentRed,    st->audioSession.IsContinuousRecording(), CMD_AUDIO_REC);
                drawRow(L"Comentarios anclados", UiGlass::IconId::CommentBubble,  pal.accentOrange, st->commentsPanelVisible, CMD_ANCHORED_COMMENTS);
                drawRow(L"Modo Concentraci\u00F3n", UiGlass::IconId::ContrastCircle, pal.accentPurple, st->focusMode, CMD_FOCUS_MODE);
            }

            const int totalContentH = y + st->sidebarContentScrollY + S(14);
            st->sidebarMaxScrollY = (std::max)(0, totalContentH - h);
            if (st->sidebarContentScrollY > st->sidebarMaxScrollY) st->sidebarContentScrollY = st->sidebarMaxScrollY;

            // Subtle iPadOS-style scroll thumb when scrollable
            if (st->sidebarMaxScrollY > 0) {
                const float barH = (std::max)(24.0f, static_cast<float>(h * h) / static_cast<float>((std::max)(1, totalContentH)));
                const float barY = (static_cast<float>(st->sidebarContentScrollY) / static_cast<float>(st->sidebarMaxScrollY)) * (static_cast<float>(h) - barH - 8.0f) + 4.0f;
                Gdiplus::GraphicsPath sp;
                UiGlass::AddRoundPath(sp, static_cast<float>(w - 5), barY, 3.0f, barH, 1.5f);
                Gdiplus::SolidBrush sb(UiGlass::ToGdip(pal.labelTertiary, 110));
                g.FillPath(&sb, &sp);
            }

            // Crisp right separator hairline
            Gdiplus::Pen sepPen(UiGlass::ToGdip(pal.separator), 1.0f);
            g.DrawLine(&sepPen, static_cast<float>(w - 1), 0.0f, static_cast<float>(w - 1), static_cast<float>(h));

            BitBlt(hdc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
            SelectObject(mem, old);
            DeleteObject(bmp);
            DeleteDC(mem);
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// ---------------- Right Collapsible Contextual 6-Tab Inspector (guías de interfaz) ----------------

LRESULT CALLBACK InspectorWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    StudioAppState* st = reinterpret_cast<StudioAppState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
    case WM_CREATE: {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        st = reinterpret_cast<StudioAppState*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_MOUSEWHEEL: {
        if (!st) break;
        const int delta = GET_WHEEL_DELTA_WPARAM(wp);
        st->inspectorScrollY = std::clamp(st->inspectorScrollY - (delta / 3), 0, (std::max)(0, st->inspectorMaxScrollY));
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_MOUSEMOVE: {
        if (!st) break;
        const POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        int hit = -1;
        for (std::size_t i = 0; i < st->inspectorHits.size(); ++i) {
            if (PtInRect(&st->inspectorHits[i].rc, pt)) { hit = static_cast<int>(i); break; }
        }
        if (hit != st->inspectorHoverIdx) {
            st->inspectorHoverIdx = hit;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        TRACKMOUSEEVENT tme{ sizeof(tme), TME_LEAVE, hwnd, 0 };
        TrackMouseEvent(&tme);
        return 0;
    }
    case WM_MOUSELEAVE: {
        if (st && st->inspectorHoverIdx != -1) {
            st->inspectorHoverIdx = -1;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }
    case WM_LBUTTONDOWN: {
        if (!st) break;
        const POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        for (const auto& hit : st->inspectorHits) {
            if (PtInRect(&hit.rc, pt)) {
                if (hit.tabIdx >= 0) {
                    st->inspectorTab = hit.tabIdx;
                    st->inspectorScrollY = 0;
                    InvalidateRect(hwnd, nullptr, FALSE);
                    if (st->hwndSidebar && IsWindowVisible(st->hwndSidebar)) InvalidateRect(st->hwndSidebar, nullptr, FALSE);
                } else if (!hit.parityCmdId.empty()) {
                    const std::string pcid = hit.parityCmdId;
                    auto& yt = st->parity.Sesion().youtubeSession;
                    if (pcid == "youtube.abrir") {
                        std::wstring urlW;
                        if (ShowTextPrompt(st->hwndMain, L"Abrir Video de YouTube",
                            L"Enlace de YouTube (https://youtu.be/...):", urlW) && !urlW.empty()) {
                            const std::string urlUtf8 = WideToUtf8(urlW);
                            YoutubeNative::YoutubeVideoMetadata meta{};
                            const auto rSt = YoutubeNative::ResolveLiveViaYtDlp(urlUtf8, meta);
                            st->lastYoutubeFallbackUrlUtf8 = meta.fallbackSystemBrowserUrl;
                            if (rSt == YoutubeNative::YoutubeResolveStatus::Ok &&
                                yt.OpenFromMetadata(std::move(meta), 0) == YoutubeNative::YoutubeResolveStatus::Ok) {
                                if (const auto* sVar = yt.ActiveStream(); sVar && !sVar->streamUrlUtf8.empty()) {
                                    yt.OpenMediaFoundationSource(Utf8ToWide(sVar->streamUrlUtf8));
                                }
                                st->statusBannerUtf8 = "Video YouTube cargado en visor nativo";
                            } else {
                                st->statusBannerUtf8 = meta.diagnosticUtf8.empty()
                                    ? "No se pudo resolver flujo directo; usa 'Abrir en Navegador'."
                                    : meta.diagnosticUtf8;
                            }
                        }
                    } else if (pcid == "youtube.abrir_local") {
                        static constexpr COMDLG_FILTERSPEC kVidFilters[] = {
                            { L"Videos (*.mp4;*.wmv;*.mkv;*.avi)", L"*.mp4;*.wmv;*.mkv;*.avi" }
                        };
                        std::vector<std::wstring> paths;
                        if (ShowOpenDialog(st->hwndMain, L"Abrir video local", kVidFilters, 1, paths, false) && !paths.empty()) {
                            std::string mfErr;
                            if (yt.OpenMediaFoundationSource(paths[0], &mfErr)) {
                                st->statusBannerUtf8 = "Video local cargado y listo";
                            } else {
                                st->statusBannerUtf8 = mfErr.empty() ? "No se pudo abrir el video local." : mfErr;
                            }
                        }
                    } else if (pcid == "youtube.reproducir_pausar") {
                        yt.TogglePlayPause();
                        st->statusBannerUtf8 = yt.IsPlaying() ? "Reproduciendo video nativo" : "Video en pausa";
                        SyncDynamicTimers(st);
                    } else if (pcid == "youtube.capturar_fotograma") {
                        SyncGuiToParity(st);
                        const auto actor = CuadernU::Core::IdentidadAgente::UsuarioLocal(true);
                        CuadernU::Core::ContextoComando ctx{ st->parity.Sesion(), &st->parity.Ajustes(), actor };
                        const auto res = st->parity.Comandos().Ejecutar("youtube.capturar_fotograma", ctx, nlohmann::json::object());
                        SyncParityToGui(st);
                        st->statusBannerUtf8 = res.mensaje;
                    } else if (pcid == "youtube.abrir_navegador") {
                        const std::string url = !yt.Metadata().fallbackSystemBrowserUrl.empty()
                            ? yt.Metadata().fallbackSystemBrowserUrl
                            : st->lastYoutubeFallbackUrlUtf8;
                        if (IsSafeExternalLinkUrl(url)) {
                            ShellExecuteW(st->hwndMain, L"open", Utf8ToWide(url).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                        }
                    } else if (pcid == "ia.agente_ejecutar") {
                        std::wstring goalW;
                        if (ShowTextPrompt(st->hwndMain, L"Agente Aut\u00F3nomo de Cuaderno",
                            L"Objetivo para el agente IA:", goalW) && !goalW.empty()) {
                            SyncGuiToParity(st);
                            std::string cfgErr;
                            auto planner = AiCanvas::CreateVaultLlmPlanner(st->aiVault, &cfgErr);
                            if (!planner) {
                                st->lastAiAgentDiagUtf8 = cfgErr;
                                st->statusBannerUtf8 = cfgErr;
                            } else {
                                if (!st->liveAiAgent) {
                                    st->liveAiAgent = std::make_unique<AiCanvas::AutonomousNotebookAgent>(st->parity);
                                }
                                const std::uint32_t safeScopes =
                                    CuadernU::Core::MaskOf(CuadernU::Core::AmbitoPermiso::Leer) |
                                    CuadernU::Core::MaskOf(CuadernU::Core::AmbitoPermiso::EditarContenido);
                                st->liveAiAgent->Configure(st->aiVault.ActiveProviderId(), AiCanvas::AgentAutonomyLevel::Live,
                                    { 6, 30000, 16000 }, safeScopes);
                                const auto rep = st->liveAiAgent->RunTask(WideToUtf8(goalW), planner);
                                SyncParityToGui(st);
                                st->lastAiAgentDiagUtf8 = rep.completed
                                    ? ("Agente complet\xC3\xB3 " + std::to_string(rep.stepsExecuted) + " paso(s).")
                                    : (rep.stoppedByUser ? "Agente detenido por el usuario."
                                       : (rep.auditTrail.empty() ? "Sin pasos v\xC3\xA1lidos del proveedor IA."
                                          : rep.auditTrail.back().diagnosticUtf8));
                                st->statusBannerUtf8 = st->lastAiAgentDiagUtf8;
                            }
                        }
                    } else if (pcid == "ia.agente_detener") {
                        if (st->liveAiAgent) st->liveAiAgent->RequestStop();
                        st->parity.Sesion().agentStopRequested = true;
                        st->lastAiAgentDiagUtf8 = "Agente detenido.";
                        st->statusBannerUtf8 = st->lastAiAgentDiagUtf8;
                    } else if (pcid == "ia.agente_revertir") {
                        std::size_t rev = 0;
                        if (st->liveAiAgent) rev += st->liveAiAgent->RevertAllAgentActions();
                        SyncGuiToParity(st);
                        const auto actor = CuadernU::Core::IdentidadAgente::UsuarioLocal(true);
                        CuadernU::Core::ContextoComando ctx{ st->parity.Sesion(), &st->parity.Ajustes(), actor };
                        const auto res = st->parity.Comandos().Ejecutar("ia.agente_revertir", ctx, nlohmann::json::object());
                        SyncParityToGui(st);
                        rev += res.datos.value("revertidos", std::size_t{ 0 });
                        st->lastAiAgentDiagUtf8 = "Revertidos " + std::to_string(rev) + " objeto(s) del agente.";
                        st->statusBannerUtf8 = st->lastAiAgentDiagUtf8;
                    }
                    UpdateWindowTitle(st);
                    InvalidateViews(st);
                } else if (hit.cmdId != 0) {
                    ExecuteToolbarCommand(st, hit.cmdId);
                }
                return 0;
            }
        }
        return 0;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        if (st) {
            RECT rc{};
            GetClientRect(hwnd, &rc);
            const int w = (std::max)(1, static_cast<int>(rc.right - rc.left));
            const int h = (std::max)(1, static_cast<int>(rc.bottom - rc.top));
            const UINT dpi = st->currentDpi;
            auto S = [&](int px) { return DpiSc(px, dpi); };

            HDC mem = CreateCompatibleDC(hdc);
            HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
            HGDIOBJ old = SelectObject(mem, bmp);

            const UiGlass::GlassPalette pal = UiGlass::GetPalette(st->glassSettings);
            Gdiplus::Graphics g(mem);
            g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            st->inspectorHits.clear();

            Gdiplus::SolidBrush bgBr(UiGlass::ToGdip(pal.inspectorBg));
            g.FillRectangle(&bgBr, 0, 0, w, h);
            Gdiplus::Pen sepPen(UiGlass::ToGdip(pal.separator), 1.0f);
            g.DrawLine(&sepPen, 0.0f, 0.0f, 0.0f, static_cast<float>(h));
            SetBkMode(mem, TRANSPARENT);

            // Clean 6-tab segmented grid (2 rows x 3 cols) at top of Inspector
            const int tabAreaTop = S(10);
            const int tabRowH = S(26);
            const int tabAreaH = tabRowH * 2 + S(8);
            RECT segOuter{ S(12), tabAreaTop, w - S(12), tabAreaTop + tabAreaH };
            {
                Gdiplus::GraphicsPath segP;
                UiGlass::AddRoundPath(segP, static_cast<float>(segOuter.left), static_cast<float>(segOuter.top),
                    static_cast<float>(segOuter.right - segOuter.left), static_cast<float>(segOuter.bottom - segOuter.top), static_cast<float>(S(9)));
                Gdiplus::SolidBrush segTr(st->glassSettings.IsHighContrast()
                    ? Gdiplus::Color(255, 240, 243, 248)
                    : (st->glassSettings.IsDark() ? Gdiplus::Color(255, 16, 19, 25) : Gdiplus::Color(255, 232, 236, 244)));
                g.FillPath(&segTr, &segP);
                if (st->glassSettings.IsHighContrast()) {
                    Gdiplus::Pen segB(UiGlass::ToGdip(pal.borderSubtle), 1.0f);
                    g.DrawPath(&segB, &segP);
                }
            }

            const wchar_t* tabLabels[6] = { L"Tinta", L"B\u00F3veda", L"STEM", L"IA", L"A11y", L"TEC" };
            const int tw = (segOuter.right - segOuter.left - S(6)) / 3;
            for (int i = 0; i < 6; ++i) {
                const int row = i / 3;
                const int col = i % 3;
                RECT tr{
                    segOuter.left + S(3) + col * tw,
                    segOuter.top + S(3) + row * (tabRowH + S(2)),
                    segOuter.left + S(3) + (col + 1) * tw,
                    segOuter.top + S(3) + row * (tabRowH + S(2)) + tabRowH
                };
                st->inspectorHits.push_back({ tr, 0, i });
                const bool sel = (st->inspectorTab == i);
                if (sel) {
                    Gdiplus::GraphicsPath tp;
                    UiGlass::AddRoundPath(tp, static_cast<float>(tr.left), static_cast<float>(tr.top),
                        static_cast<float>(tr.right - tr.left), static_cast<float>(tr.bottom - tr.top), static_cast<float>(S(6)));
                    const UiGlass::Rgba8 selFill = st->glassSettings.IsHighContrast()
                        ? pal.sidebarSelected
                        : (st->glassSettings.IsDark() ? pal.contentCardElevated : pal.contentCard);
                    Gdiplus::SolidBrush tb(UiGlass::ToGdip(selFill));
                    g.FillPath(&tb, &tp);
                    if (st->glassSettings.IsHighContrast() || st->glassSettings.IsDark()) {
                        Gdiplus::Pen tpen(UiGlass::ToGdip(st->glassSettings.IsHighContrast() ? pal.borderStrong : pal.borderStrong),
                            st->glassSettings.IsHighContrast() ? 1.5f : 1.0f);
                        g.DrawPath(&tpen, &tp);
                    }
                }
                SelectObject(mem, sel && st->hUiBoldFont ? st->hUiBoldFont : (st->hUiSmallFont ? st->hUiSmallFont : st->hUiFont));
                const COLORREF tabFg = sel
                    ? (st->glassSettings.IsDark() ? pal.labelPrimary.ToColorRef() : pal.accentBlue.ToColorRef())
                    : pal.labelSecondary.ToColorRef();
                SetTextColor(mem, tabFg);
                DrawTextW(mem, tabLabels[i], -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            }

            const int contentTop = segOuter.bottom + S(10);
            g.DrawLine(&sepPen, static_cast<float>(S(12)), static_cast<float>(contentTop - S(4)),
                static_cast<float>(w - S(12)), static_cast<float>(contentTop - S(4)));

            // Clip scrollable body strictly below tab bar
            HRGN bodyClip = CreateRectRgn(1, contentTop, w, h);
            SelectClipRgn(mem, bodyClip);
            g.SetClip(Gdiplus::Rect(1, contentTop, (std::max)(1, w - 1), (std::max)(1, h - contentTop)));

            int y = contentTop + S(4) - st->inspectorScrollY;
            const int padX = S(14);
            const int bodyW = (std::max)(60, w - padX * 2);

            auto drawSecHdr = [&](const wchar_t* title, UiGlass::IconId icon, UiGlass::Rgba8 accent) {
                RECT hr{ padX, y, w - padX, y + S(22) };
                if (hr.bottom >= contentTop && hr.top <= h) {
                    UiGlass::DrawVectorIconGdiPlus(g, icon, static_cast<float>(padX + S(8)), static_cast<float>(y + S(11)),
                        static_cast<float>(S(13)), UiGlass::ToGdip(accent), 1.55f);
                    SelectObject(mem, st->hUiBoldFont ? st->hUiBoldFont : st->hUiFont);
                    SetTextColor(mem, pal.labelPrimary.ToColorRef());
                    RECT tr{ padX + S(22), y, w - padX, y + S(22) };
                    DrawTextW(mem, title, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
                }
                y += S(25);
            };

            auto drawInfoText = [&](const std::wstring& txt, int lines = 2) {
                const int th = S(16) * lines + S(4);
                RECT ir{ padX, y, w - padX, y + th };
                if (ir.bottom >= contentTop && ir.top <= h) {
                    SelectObject(mem, st->hUiSmallFont ? st->hUiSmallFont : st->hUiFont);
                    SetTextColor(mem, pal.labelSecondary.ToColorRef());
                    DrawTextW(mem, txt.c_str(), -1, &ir, DT_LEFT | DT_WORDBREAK);
                }
                y += th + S(4);
            };

            auto drawBadge = [&](const std::wstring& txt, UiGlass::Rgba8 accent) {
                RECT bdg{ padX, y, w - padX, y + S(22) };
                if (bdg.bottom >= contentTop && bdg.top <= h) {
                    Gdiplus::GraphicsPath bp;
                    UiGlass::AddRoundPath(bp, static_cast<float>(bdg.left), static_cast<float>(bdg.top),
                        static_cast<float>(bdg.right - bdg.left), static_cast<float>(bdg.bottom - bdg.top), static_cast<float>(S(6)));
                    const std::uint8_t tintA = st->glassSettings.IsHighContrast() ? 16u : (st->glassSettings.IsDark() ? 46u : 22u);
                    Gdiplus::SolidBrush bbr(UiGlass::ToGdip(accent, tintA));
                    g.FillPath(&bbr, &bp);
                    if (st->glassSettings.IsHighContrast()) {
                        Gdiplus::Pen bpen(UiGlass::ToGdip(accent, 220), 1.0f);
                        g.DrawPath(&bpen, &bp);
                    }
                    SelectObject(mem, st->hUiSmallFont ? st->hUiSmallFont : st->hUiFont);
                    SetTextColor(mem, accent.ToColorRef());
                    DrawTextW(mem, txt.c_str(), -1, &bdg, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
                }
                y += S(28);
            };

            auto drawDivider = [&]() {
                if (y >= contentTop && y <= h) {
                    g.DrawLine(&sepPen, static_cast<float>(padX), static_cast<float>(y),
                        static_cast<float>(w - padX), static_cast<float>(y));
                }
                y += S(10);
            };

            auto drawBtn = [&](const wchar_t* lbl, WORD cmd, bool primary = false) {
                if (!st->showExperimental && Experimental::IsExperimentalCommand(cmd)) return;
                const int bh = S(28);
                RECT br{ padX, y, w - padX, y + bh };
                const int hitIdx = static_cast<int>(st->inspectorHits.size());
                if (br.bottom >= contentTop && br.top <= h) {
                    st->inspectorHits.push_back({ br, cmd, -1 });
                    const bool hov = (hitIdx == st->inspectorHoverIdx);
                    Gdiplus::GraphicsPath bp;
                    UiGlass::AddRoundPath(bp, static_cast<float>(br.left), static_cast<float>(br.top),
                        static_cast<float>(br.right - br.left), static_cast<float>(br.bottom - br.top), static_cast<float>(S(7)));
                    Gdiplus::SolidBrush bb(primary
                        ? UiGlass::ToGdip(pal.accentBlue)
                        : UiGlass::ToGdip(hov ? pal.glassPillHover : pal.contentCard));
                    g.FillPath(&bb, &bp);
                    if (!primary) {
                        Gdiplus::Pen bpen(UiGlass::ToGdip(pal.borderSubtle), 1.0f);
                        g.DrawPath(&bpen, &bp);
                    }
                    SelectObject(mem, primary && st->hUiBoldFont ? st->hUiBoldFont : (st->hUiSmallFont ? st->hUiSmallFont : st->hUiFont));
                    SetTextColor(mem, primary ? RGB(255, 255, 255) : pal.labelPrimary.ToColorRef());
                    RECT tx{ br.left + S(8), br.top, br.right - S(8), br.bottom };
                    DrawTextW(mem, lbl, -1, &tx, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
                }
                y += bh + S(6);
            };

            auto drawBtnPair = [&](const wchar_t* l1, WORD c1, const wchar_t* l2, WORD c2) {
                // Lo experimental no se muestra: si queda uno solo, ocupa la fila entera
                const bool hide1 = !st->showExperimental && Experimental::IsExperimentalCommand(c1);
                const bool hide2 = !st->showExperimental && Experimental::IsExperimentalCommand(c2);
                if (hide1 && hide2) return;
                if (hide1 || hide2) {
                    drawBtn(hide1 ? l2 : l1, hide1 ? c2 : c1);
                    return;
                }
                const int bh = S(26);
                const int gap = S(6);
                const int bw = (bodyW - gap) / 2;
                RECT b1{ padX, y, padX + bw, y + bh };
                RECT b2{ padX + bw + gap, y, w - padX, y + bh };
                auto paintOne = [&](const RECT& br, const wchar_t* lbl, WORD cmd) {
                    const int hitIdx = static_cast<int>(st->inspectorHits.size());
                    if (br.bottom >= contentTop && br.top <= h) {
                        st->inspectorHits.push_back({ br, cmd, -1 });
                        const bool hov = (hitIdx == st->inspectorHoverIdx);
                        Gdiplus::GraphicsPath bp;
                        UiGlass::AddRoundPath(bp, static_cast<float>(br.left), static_cast<float>(br.top),
                            static_cast<float>(br.right - br.left), static_cast<float>(br.bottom - br.top), static_cast<float>(S(6)));
                        Gdiplus::SolidBrush bb(UiGlass::ToGdip(hov ? pal.glassPillHover : pal.contentCard));
                        g.FillPath(&bb, &bp);
                        Gdiplus::Pen bpen(UiGlass::ToGdip(pal.borderSubtle), 1.0f);
                        g.DrawPath(&bpen, &bp);
                        SelectObject(mem, st->hUiSmallFont ? st->hUiSmallFont : st->hUiFont);
                        SetTextColor(mem, pal.labelPrimary.ToColorRef());
                        RECT tx{ br.left + S(4), br.top, br.right - S(4), br.bottom };
                        DrawTextW(mem, lbl, -1, &tx, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
                    }
                };
                paintOne(b1, l1, c1);
                paintOne(b2, l2, c2);
                y += bh + S(6);
            };

            auto drawParityBtn = [&](const wchar_t* lbl, const char* parityId, bool primary = false) {
                const int bh = S(28);
                RECT br{ padX, y, w - padX, y + bh };
                const int hitIdx = static_cast<int>(st->inspectorHits.size());
                if (br.bottom >= contentTop && br.top <= h) {
                    st->inspectorHits.push_back({ br, 0, -1, parityId });
                    const bool hov = (hitIdx == st->inspectorHoverIdx);
                    Gdiplus::GraphicsPath bp;
                    UiGlass::AddRoundPath(bp, static_cast<float>(br.left), static_cast<float>(br.top),
                        static_cast<float>(br.right - br.left), static_cast<float>(br.bottom - br.top), static_cast<float>(S(7)));
                    Gdiplus::SolidBrush bb(primary
                        ? UiGlass::ToGdip(pal.accentBlue)
                        : UiGlass::ToGdip(hov ? pal.glassPillHover : pal.contentCard));
                    g.FillPath(&bb, &bp);
                    if (!primary) {
                        Gdiplus::Pen bpen(UiGlass::ToGdip(pal.borderSubtle), 1.0f);
                        g.DrawPath(&bpen, &bp);
                    }
                    SelectObject(mem, primary && st->hUiBoldFont ? st->hUiBoldFont : (st->hUiSmallFont ? st->hUiSmallFont : st->hUiFont));
                    SetTextColor(mem, primary ? RGB(255, 255, 255) : pal.labelPrimary.ToColorRef());
                    RECT tx{ br.left + S(8), br.top, br.right - S(8), br.bottom };
                    DrawTextW(mem, lbl, -1, &tx, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
                }
                y += bh + S(6);
            };

            auto drawParityBtnPair = [&](const wchar_t* l1, const char* p1, const wchar_t* l2, const char* p2) {
                const int bh = S(26);
                const int gap = S(6);
                const int bw = (bodyW - gap) / 2;
                RECT b1{ padX, y, padX + bw, y + bh };
                RECT b2{ padX + bw + gap, y, w - padX, y + bh };
                auto paintOne = [&](const RECT& br, const wchar_t* lbl, const char* pid) {
                    const int hitIdx = static_cast<int>(st->inspectorHits.size());
                    if (br.bottom >= contentTop && br.top <= h) {
                        st->inspectorHits.push_back({ br, 0, -1, pid });
                        const bool hov = (hitIdx == st->inspectorHoverIdx);
                        Gdiplus::GraphicsPath bp;
                        UiGlass::AddRoundPath(bp, static_cast<float>(br.left), static_cast<float>(br.top),
                            static_cast<float>(br.right - br.left), static_cast<float>(br.bottom - br.top), static_cast<float>(S(6)));
                        Gdiplus::SolidBrush bb(UiGlass::ToGdip(hov ? pal.glassPillHover : pal.contentCard));
                        g.FillPath(&bb, &bp);
                        Gdiplus::Pen bpen(UiGlass::ToGdip(pal.borderSubtle), 1.0f);
                        g.DrawPath(&bpen, &bp);
                        SelectObject(mem, st->hUiSmallFont ? st->hUiSmallFont : st->hUiFont);
                        SetTextColor(mem, pal.labelPrimary.ToColorRef());
                        RECT tx{ br.left + S(4), br.top, br.right - S(4), br.bottom };
                        DrawTextW(mem, lbl, -1, &tx, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
                    }
                };
                paintOne(b1, l1, p1);
                paintOne(b2, l2, p2);
                y += bh + S(6);
            };

            if (st->inspectorTab == 0) {
                // TAB 0: Tinta, Objetos y Multimedia Contextual
                const AnnotationObject* selObj = (st->selectedObjectId != 0)
                    ? CanvasManip::FindObjectConst(st->doc, ObjectTarget{ st->selectedIsCanvas, st->selectedPageIndex }, st->selectedObjectId)
                    : nullptr;
                if (selObj) {
                    drawSecHdr(L"Objeto Seleccionado", UiGlass::IconId::SlidersGlass, pal.accentBlue);
                    if (selObj->kind == ObjectKind::VideoClip) {
                        const bool playing = st->videoPlayer.IsPlaying() && st->videoPlayer.ActiveObjectId() == selObj->id;
                        drawBadge(playing ? L"Video reproduciendo" : L"Video en pausa", pal.accentRed);
                        drawBtn(playing ? L"Pausar Video" : L"Reproducir Video", CMD_MEDIA_PLAY_PAUSE, true);
                        drawBtn(L"Capturar Fotograma como Imagen", CMD_MEDIA_CAPTURE_FRAME);
                    } else if (selObj->kind == ObjectKind::HtmlEmbed) {
                        const bool live = (st->activeHtmlObjectId == selObj->id);
                        drawBadge(live ? L"HTML interactivo activo" : L"HTML congelado", pal.accentTeal);
                        drawBtn(live ? L"Congelar HTML" : L"Activar HTML Interactivo", CMD_HTML_FREEZE_RESUME, true);
                        drawBtn(L"Capturar Vista como Imagen", CMD_MEDIA_CAPTURE_FRAME);
                    } else if (selObj->kind == ObjectKind::LinkCard) {
                        drawBadge(selObj->linkTargetPageIndex >= 0
                            ? (L"Enlace interno -> P\u00E1g. " + std::to_wstring(selObj->linkTargetPageIndex + 1))
                            : Utf8ToWide(ExtractUrlDomainUtf8(selObj->linkUrlUtf8)), pal.accentBlue);
                    } else if (IsAnimatedGifObject(st->doc, *selObj)) {
                        drawBtn(selObj->gifPaused ? L"Reanudar GIF Animado" : L"Pausar GIF Animado", CMD_MEDIA_PLAY_PAUSE, true);
                    }
                    drawBtnPair(L"Duplicar", CMD_DUPLICATE_OBJECTS, L"Fijar/Desfijar", CMD_TOGGLE_LOCK_IN_PLACE);
                    drawDivider();
                }

                drawSecHdr(L"Multimedia en Lienzo", UiGlass::IconId::VideoPlay, pal.accentRed);
                drawBtnPair(L"+ Enlace", CMD_INSERT_LINK_CARD, L"+ Video", CMD_INSERT_VIDEO_CLIP);
                drawBtnPair(L"+ GIF", CMD_INSERT_GIF, L"+ HTML", CMD_INSERT_HTML_EMBED);
                drawDivider();

                // Native Video / YouTube Study Player (Zero WebView)
                drawSecHdr(L"Video / YouTube", UiGlass::IconId::VideoPlay, pal.accentBlue);
                const auto& yt = st->parity.Sesion().youtubeSession;
                if (yt.HasRealDecodedFrame()) {
                    const auto& fr = yt.CurrentFrameBgra();
                    const int vidH = (std::max)(S(96), (bodyW * 9) / 16);
                    RECT vrc{ padX, y, w - padX, y + vidH };
                    if (vrc.bottom >= contentTop && vrc.top <= h) {
                        BITMAPINFO bmi{};
                        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
                        bmi.bmiHeader.biWidth = fr.width;
                        bmi.bmiHeader.biHeight = -fr.height;
                        bmi.bmiHeader.biPlanes = 1;
                        bmi.bmiHeader.biBitCount = 32;
                        bmi.bmiHeader.biCompression = BI_RGB;
                        SetStretchBltMode(mem, HALFTONE);
                        StretchDIBits(mem, vrc.left, vrc.top, vrc.right - vrc.left, vrc.bottom - vrc.top,
                            0, 0, fr.width, fr.height, fr.pixels.data(), &bmi, DIB_RGB_COLORS, SRCCOPY);
                        Gdiplus::Pen vpen(UiGlass::ToGdip(pal.borderSubtle), 1.0f);
                        g.DrawRectangle(&vpen, static_cast<int>(vrc.left), static_cast<int>(vrc.top),
                            static_cast<int>(vrc.right - vrc.left), static_cast<int>(vrc.bottom - vrc.top));
                    }
                    y += vidH + S(6);
                    drawBadge(yt.IsPlaying() ? L"Reproduciendo video" : L"Video en pausa", pal.accentGreen);
                } else {
                    drawInfoText(L"Sin video activo. Abre un archivo MP4 o un enlace de YouTube.", 2);
                }
                drawParityBtnPair(L"Abrir YouTube...", "youtube.abrir", L"Abrir MP4...", "youtube.abrir_local");
                if (yt.IsLoaded()) {
                    drawParityBtnPair(yt.IsPlaying() ? L"Pausar" : L"Reproducir", "youtube.reproducir_pausar",
                        L"Capturar Fotograma", "youtube.capturar_fotograma");
                }
                if (!yt.Metadata().fallbackSystemBrowserUrl.empty() || !st->lastYoutubeFallbackUrlUtf8.empty()) {
                    drawParityBtn(L"Abrir en Navegador del Sistema", "youtube.abrir_navegador");
                }
                drawDivider();

                drawSecHdr(L"Tinta, Escritura y HTR", UiGlass::IconId::PenTool, pal.accentBlue);
                drawBtn(L"Cambiar Estilo de L\u00E1piz", CMD_CYCLE_PEN_STYLE, true);
                drawBtnPair(L"Fino 1.5", CMD_PEN_WIDTH_FINE, L"Medio 2.6", CMD_PEN_WIDTH_MED);
                drawBtnPair(L"Grueso 4.8", CMD_PEN_WIDTH_BOLD, L"Marcador 8", CMD_PEN_WIDTH_MARKER);
                drawBtnPair(L"Letra -> Texto", CMD_HTR_TO_TEXT, L"Letra -> 1 línea", CMD_HTR_TO_MATH);
                drawBtnPair(L"Enderezar", CMD_RESTYLE_INK, L"Caja de Zoom", CMD_ZOOM_WRITING_BOX);
                drawBtnPair(L"Regla / Comp\u00E1s", CMD_CYCLE_GEOMETRY_TOOL, L"Estabilizador", CMD_TOGGLE_STAB);
                drawDivider();

                drawSecHdr(L"Texto e Im\u00E1genes", UiGlass::IconId::TextMath, pal.accentIndigo);
                drawBtnPair(L"Negrita", CMD_TEXT_BOLD, L"Cursiva", CMD_TEXT_ITALIC);
                drawBtnPair(L"Vi\u00F1""etas", CMD_TEXT_BULLET_LIST, L"Casilla", CMD_TEXT_CHECKBOX_TOGGLE);
                drawBtnPair(L"Pizarra", CMD_IMG_ENHANCE_WHITEBOARD, L"Rotar +90\u00B0", CMD_IMG_ROTATE_90);
                drawBtnPair(L"Agrupar", CMD_GROUP_OBJECTS, L"Conector", CMD_ADD_CONNECTOR);
            } else if (st->inspectorTab == 1) {
                // TAB 1: Bóveda de Conocimiento, Grafo y Bases de Datos (.base)
                drawSecHdr(L"B\u00F3veda y Grafo", UiGlass::IconId::GraphNetwork, pal.accentPurple);
                drawBtn(st->graphOverlayVisible ? L"Ocultar Grafo Visual" : L"Mostrar Vista de Grafo", CMD_TOGGLE_GRAPH_VIEW, true);
                drawBtnPair(L"Grafo Local", CMD_GRAPH_LOCAL_FILTER, L"Backlinks", CMD_VIEW_BACKLINKS);
                drawBtnPair(L"Nota Diaria", CMD_OPEN_DAILY_NOTE, L"Buscar B\u00F3veda", CMD_VAULT_SEARCH_RENAME);
                drawBtnPair(L"Propiedades", CMD_EDIT_PROPERTIES, L"Esquema", CMD_DOCUMENT_OUTLINE);
                drawBtnPair(L"Plantilla", CMD_NEW_TEMPLATE_NOTE, L"Bloque Sync", CMD_INSERT_SYNCED_BLOCK);
                drawBtn(L"Capturar Web (Web Clipper)", CMD_WEB_CLIPPER_CAPTURE);
                drawDivider();

                drawSecHdr(L"Bases de Datos (9 Vistas)", UiGlass::IconId::DatabaseTable, pal.accentTeal);
                drawBtn(st->dbPanelVisible ? L"Ocultar Panel de Base" : L"Abrir Base de Datos Visual", CMD_TOGGLE_DB_PANEL, true);
                drawBtnPair(L"Editor BD", CMD_DB_EDITOR_MGR, L"Rotar Vista", CMD_CYCLE_DB_VIEW);
                drawBtnPair(L"Formulario", CMD_DB_SUBMIT_FORM, L"Automatizar", CMD_AUTOMATION_RULES);
                drawBtnPair(L"Exportar .base", CMD_EXPORT_BASE_FILE, L"Importar .base", CMD_IMPORT_BASE_FILE);
            } else if (st->inspectorTab == 2) {
                // TAB 2: Ingeniería STEM, CAS y Puente CASIO
                drawSecHdr(L"Motor STEM 2D y CAS", UiGlass::IconId::StemAtom, pal.accentGreen);
                drawBtn(L"+ F\u00F3rmula Natural 2D / CAS", CMD_ADD_FORMULA, true);
                drawBtnPair(L"Lab EDO/Eigen", CMD_ADV_MATH, L"Matriz / SEL", CMD_ADD_MATRIX_SEL);
                drawBtnPair(L"Tabla CSV", CMD_ADD_TABLE, L"C\u00F3digo / MCU", CMD_ADD_CODE_BLOCK);
                drawBtnPair(L"Qu\u00EDmica 2D", CMD_CHEMISTRY_BALANCER, L"Variables SI", CMD_VAR_INSPECTOR);
                drawBtnPair(L"Slider Param", CMD_PARAM_SLIDER, L"Verificar Paso", CMD_CHECK_STEP);
                drawDivider();

                drawSecHdr(L"Circuitos y Gr\u00E1ficas", UiGlass::IconId::CompareGrid, pal.accentBlue);
                drawBtn(L"+ Circuito MNA (DC / AC)", CMD_ADD_CIRCUIT, true);
                drawBtnPair(L"Osciloscopio", CMD_ADD_TRANSIENT_LAPLACE, L"Bode |H(jw)|", CMD_ADD_BODE_PLOT);
                drawBtnPair(L"Fasores", CMD_ADD_PHASOR_DIAG, L"Control PID", CMD_CONTROL_BLOCK_LAB);
                drawBtnPair(L"Gr\u00E1fica 2D", CMD_ADD_PLOT, L"Superficie 3D", CMD_ADD_PLOT_3D);
                drawBtnPair(L"Mapa Karnaugh", CMD_ADD_KMAP, L"Caja Ing.", CMD_ENG_TOOLBOX);
                drawDivider();

                drawSecHdr(L"Puente CASIO Gr\u00E1fico", UiGlass::IconId::Calculator, pal.accentOrange);
                drawBtnPair(L"Tarjeta CASIO", CMD_ADD_CALC_CARD, L"Ecuac -> Teclas", CMD_CASIO_REVERSE_KEYS);
                drawBtnPair(L"Comparar 4", CMD_COMPARE_4_CASIO, L"Memoria HTML", CMD_EXPORT_LAB_HTML);
            } else if (st->inspectorTab == 3) {
                // TAB 3: IA Multi-Proveedor y Apoyo al Estudio
                drawSecHdr(L"Proveedores de IA", UiGlass::IconId::KeyVault, pal.accentPurple);
                const auto* actP = st->aiVault.FindProvider(st->aiVault.ActiveProviderId());
                const bool hasRealProvider = st->aiVault.IsEnabled() && st->aiVault.HasConfiguredCloudOrLocalProvider();
                const std::wstring provBadge = (hasRealProvider && actP)
                    ? Utf8ToWide("Activo: " + actP->displayNameUtf8)
                    : L"Sin clave API configurada";
                drawBadge(provBadge, hasRealProvider ? pal.accentGreen : pal.accentBlue);
                drawBtn(L"Pizarra Tutor Audiovisual...", CMD_TUTOR_WHITEBOARD_OPEN, true);
                drawBtn(L"Configurar Claves API de IA...", CMD_AI_PROVIDERS_VAULT);
                drawParityBtn(L"Ejecutar Agente en Cuaderno...", "ia.agente_ejecutar");
                drawParityBtnPair(L"Detener Agente", "ia.agente_detener", L"Revertir IA", "ia.agente_revertir");
                if (!st->lastAiAgentDiagUtf8.empty()) {
                    drawInfoText(Utf8ToWide(st->lastAiAgentDiagUtf8), 2);
                }
                drawBtn(L"Consulta IA con Citas", CMD_GROUNDED_AI_CITATIONS);
                drawBtnPair(L"Tutor Socr\u00E1tico", CMD_STUDY_TUTOR_STEP, L"Revisar Pasos", CMD_CHECK_MY_WORK);
                drawBtnPair(L"Extracto sin IA", CMD_SUMMARIZE_NOTES, L"Traducir ES/EN", CMD_TRANSLATE_SELECTION);
                drawDivider();

                drawSecHdr(L"Estudio y Automatizaciones", UiGlass::IconId::Flashcards, pal.accentBlue);
                drawBtn(L"Generar Flashcards + Cinta", CMD_STUDY_GEN_FLASHCARDS_AI, true);
                drawBtnPair(L"Repasar SM-2", CMD_STUDY_DECK, L"Cuestionario", CMD_AUTO_QUIZ_GENERATOR);
                drawBtnPair(L"Mapa Concept.", CMD_STUDY_CONCEPT_MAP, L"Hoja F\u00F3rmulas", CMD_STUDY_FORMULA_GLOSSARY);
                drawBtnPair(L"Pomodoro", CMD_STUDY_POMODORO, L"Tareas -> .ics", CMD_AUTO_EXTRACT_TASKS_ICS);
                drawBtnPair(L"Post-Audio", CMD_AUTO_POST_LECTURE, L"Citas APA/IEEE", CMD_STUDY_BIBLIOGRAPHY_CITE);
            } else if (st->inspectorTab == 4) {
                // TAB 4: Accesibilidad Universal, Rendimiento 0% GPU y Seguridad
                drawSecHdr(L"Rendimiento y GPU", UiGlass::IconId::SettingsGear, pal.accentGreen);
                const bool isSw = !st->renderer.IsHardwareAccelerationEnabled();
                drawBadge(isSw ? L"Modo de gr\u00E1ficos: Software (D2D)" : L"Aceleraci\u00F3n GPU (opcional)", isSw ? pal.accentGreen : pal.accentOrange);
                PROCESS_MEMORY_COUNTERS pmc{};
                std::wstring ramW = L"Cach\u00E9s acotadas (64 MB)";
                if (GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc))) {
                    char mbBuf[64]{};
                    std::snprintf(mbBuf, sizeof(mbBuf), "Memoria activa: %.1f MB",
                        static_cast<double>(pmc.WorkingSetSize) / (1024.0 * 1024.0));
                    ramW = Utf8ToWide(mbBuf);
                }
                drawInfoText(ramW, 1);
                drawBtnPair(isSw ? L"Activar GPU" : L"Modo Software", CMD_TOGGLE_GPU_ACCEL, L"Liberar RAM", CMD_MEDIA_TRIM_MEMORY);
                drawDivider();

                drawSecHdr(L"Accesibilidad Universal", UiGlass::IconId::AccessibilityPerson, pal.accentTeal);
                drawBtn(L"Centro de Accesibilidad...", CMD_A11Y_CENTER, true);
                drawBtnPair(L"Leer en Voz Alta", CMD_A11Y_TTS_SPEAK, L"Detener Voz", CMD_A11Y_TTS_STOP);
                drawBtnPair(L"Regla Lectura", CMD_A11Y_READING_RULER, L"Modo Dislexia", CMD_A11Y_DYSLEXIA_MODE);
                drawBtnPair(L"Tinte Papel", CMD_A11Y_CYCLE_TINT, L"Daltonismo", CMD_A11Y_CYCLE_COLORBLIND);
                drawDivider();

                drawSecHdr(L"Seguridad y Sincronizaci\u00F3n", UiGlass::IconId::SyncCloud, pal.accentBlue);
                drawBtnPair(L"Bloquear edición", CMD_LOCK_NOTE_PASSPHRASE, L"Guardar cifrado", CMD_SAVE_ENCRYPTED);
                drawBtnPair(L"Sync 3 Modos", CMD_FOLDER_SYNC_3MODES, L"Colab LAN", CMD_TOGGLE_LAN_COLLAB_SERVER);
                drawBtn(L"Explorar Comandos (Ctrl+K)", CMD_COMMAND_PALETTE);
            } else {
                // TAB 5: TEC Digital, Capas y Audio Sincronizado
                drawSecHdr(L"TEC Digital", UiGlass::IconId::AcademicCap, pal.accentBlue);
#if defined(DOC_STUDIO_HAS_ACADEMIC)
                const bool tecAuthed = st->tecStore && st->tecStore->IsAuthenticated();
#else
                const bool tecAuthed = false;
#endif
                drawBadge(tecAuthed ? L"Conectado" : L"Sin conectar", tecAuthed ? pal.accentGreen : pal.accentBlue);
                drawInfoText(Utf8ToWide(st->academicStatusUtf8), 2);
                drawBtn(L"Abrir TEC Digital", CMD_ACADEMIC_SYNC_TEC, true);
                drawBtnPair(L"Mis Cursos", CMD_ACADEMIC_EVALS_TEC, L"Horario", CMD_ACADEMIC_SOLVE_SCHEDULE);
                drawBtnPair(L"Malla Curricular", CMD_ACADEMIC_MALLA_TEC, L"Notas", CMD_ACADEMIC_NOTAS_TEC);
                drawBtnPair(L"Calendario", CMD_ACADEMIC_CALENDAR_TEC, L"Biblioteca", CMD_ACADEMIC_SEARCH_MATERIALS);
                drawBtn(L"Matr\u00EDcula TEC Aut\u00F3noma...", CMD_ACADEMIC_MATRICULA_TEC);
                drawDivider();

                drawSecHdr(L"Gemini Notebook", UiGlass::IconId::SyncCloud, pal.accentBlue);
                drawBtn(L"Abrir Gemini Notebook...", CMD_GEMINI_NOTEBOOK_HUB, true);
                drawBtnPair(L"Enviar Cuaderno", CMD_GEMINI_NOTEBOOK_SEND_DOC, L"Agentes IA", CMD_GEMINI_NOTEBOOK_MCP_CONFIG);
                drawDivider();

                drawSecHdr(L"Capas del Documento", UiGlass::IconId::LayersStack, pal.accentIndigo);
                drawInfoText(L"Capas: " + std::to_wstring(st->doc.Layers().size()) + L"  |  Activa #" + std::to_wstring(st->doc.ActiveLayerId()), 1);
                drawBtn(L"Gestor de Capas...", CMD_LAYERS_MANAGER);
                drawBtnPair(L"+ Nueva Capa", CMD_LAYER_ADD, L"Capa Docente", CMD_TEACHER_PRIVATE_LAYER);
                drawDivider();

                drawSecHdr(L"Audio e Ink Replay", UiGlass::IconId::MicAudio, pal.accentRed);
                drawBtn(st->audioSession.IsContinuousRecording() ? L"Detener Grabaci\u00F3n (Mic)" : L"Grabar Audio Continuo", CMD_AUDIO_REC, true);
                drawBtnPair(L"Ink Replay", CMD_REPLAY_TOGGLE, L"Transcribir", CMD_AUDIO_TRANSCRIBE);
                drawBtnPair(L"Diarizar", CMD_AUDIO_DIARIZE, L"Acta .ics", CMD_MEETING_MINUTES_ICS);
                drawBtnPair(L"Anotac. PDF", CMD_PDF_ANNOTATIONS_MGR, L"Firmar PKCS#7", CMD_SIGN_PDF);
            }

            const int totalH = (y + st->inspectorScrollY) - contentTop + S(16);
            const int visH = (std::max)(1, h - contentTop);
            st->inspectorMaxScrollY = (std::max)(0, totalH - visH);
            if (st->inspectorScrollY > st->inspectorMaxScrollY) st->inspectorScrollY = st->inspectorMaxScrollY;

            SelectClipRgn(mem, nullptr);
            DeleteObject(bodyClip);
            g.ResetClip();

            if (st->inspectorMaxScrollY > 0) {
                const float barH = (std::max)(24.0f, static_cast<float>(visH * visH) / static_cast<float>((std::max)(1, totalH)));
                const float barY = static_cast<float>(contentTop) + (static_cast<float>(st->inspectorScrollY) / static_cast<float>(st->inspectorMaxScrollY)) * (static_cast<float>(visH) - barH - 8.0f) + 4.0f;
                Gdiplus::GraphicsPath sp;
                UiGlass::AddRoundPath(sp, static_cast<float>(w - 5), barY, 3.0f, barH, 1.5f);
                Gdiplus::SolidBrush sb(UiGlass::ToGdip(pal.labelTertiary, 110));
                g.FillPath(&sb, &sp);
            }

            BitBlt(hdc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
            SelectObject(mem, old);
            DeleteObject(bmp);
            DeleteDC(mem);
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// ---------------- Flat Zero-GPU guías de interfaz Chrome & Interactive Status Renderer ----------------

void PaintRibbonAndStatus(StudioAppState* st, HDC hdc) {
    RECT rc{};
    GetClientRect(st->hwndMain, &rc);
    const int w = (std::max)(1, static_cast<int>(rc.right - rc.left));
    const int h = (std::max)(1, static_cast<int>(rc.bottom - rc.top));
    const UINT dpi = st->currentDpi;
    auto S = [&](int px) { return DpiSc(px, dpi); };

    const UiGlass::GlassPalette pal = UiGlass::GetPalette(st->glassSettings);
    const int topChromeH = S(kTopChromeH);
    const int botStatusH = S(kBottomStatusH);
    const int tabStripH = (st->tabs.size() > 1) ? S(28) : 0;
    const int topTotalH = topChromeH + tabStripH + (st->searchVisible ? S(38) : 0);
    const bool sideRail = (st->uiPrefs.toolbarOrientation == 1 || st->uiPrefs.toolbarOrientation == 2);
    const int wantTopH = sideRail ? h : (std::max)(1, topTotalH);

    // Persistent strip double-buffers (ZERO CreateCompatibleBitmap allocations on hover/paint!)
    if (!st->hTopBufDc) st->hTopBufDc = CreateCompatibleDC(hdc);
    if (!st->hTopBufBmp || st->topBufW != w || st->topBufH != wantTopH) {
        if (st->hTopBufBmp) DeleteObject(st->hTopBufBmp);
        st->hTopBufBmp = CreateCompatibleBitmap(hdc, w, wantTopH);
        st->topBufW = w;
        st->topBufH = wantTopH;
        SelectObject(st->hTopBufDc, st->hTopBufBmp);
    }
    if (!st->hBotBufDc) st->hBotBufDc = CreateCompatibleDC(hdc);
    if (!st->hBotBufBmp || st->botBufW != w || st->botBufH != botStatusH) {
        if (st->hBotBufBmp) DeleteObject(st->hBotBufBmp);
        st->hBotBufBmp = CreateCompatibleBitmap(hdc, w, botStatusH);
        st->botBufW = w;
        st->botBufH = botStatusH;
        SelectObject(st->hBotBufDc, st->hBotBufBmp);
    }
    HDC mem = st->hTopBufDc;
    HDC memBot = st->hBotBufDc;

    {
        Gdiplus::Graphics g(mem);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        SetBkMode(mem, TRANSPARENT);

        // Clean flat guías de interfaz top chrome surface (ZERO Dual Kawase blur, ZERO GPU shaders)
        Gdiplus::SolidBrush topBg(UiGlass::ToGdip(pal.windowCanvasTop));
        g.FillRectangle(&topBg, 0, 0, w, topTotalH);
        Gdiplus::Pen sepPen(UiGlass::ToGdip(pal.separator), 1.0f);
        g.DrawLine(&sepPen, 0.0f, static_cast<float>(topTotalH - 1), static_cast<float>(w), static_cast<float>(topTotalH - 1));

        // Clean flat guías de interfaz rounded toolbar group containers (single prominent blue CTA)
        const float capR = static_cast<float>(S(10));
        for (const auto& cap : st->toolbarCapsules) {
            if (!cap.visible) continue;
            Gdiplus::GraphicsPath cp;
            UiGlass::AddRoundPath(cp,
                static_cast<float>(cap.rc.left), static_cast<float>(cap.rc.top),
                static_cast<float>(cap.rc.right - cap.rc.left), static_cast<float>(cap.rc.bottom - cap.rc.top),
                capR);
            if (cap.prominent) {
                Gdiplus::SolidBrush pbr(UiGlass::ToGdip(pal.accentBlue));
                g.FillPath(&pbr, &cp);
            } else {
                Gdiplus::SolidBrush fbr(UiGlass::ToGdip(pal.contentCard));
                g.FillPath(&fbr, &cp);
                Gdiplus::Pen bpen(UiGlass::ToGdip(st->glassSettings.IsHighContrast() ? pal.borderStrong : pal.borderSubtle), 1.0f);
                g.DrawPath(&bpen, &cp);
            }
        }

        // Crisp 100% vector SF-Symbol-style icons, ink swatches, and labels
        for (std::size_t i = 0; i < st->buttons.size() && i < st->buttonRects.size(); ++i) {
            const auto& b = st->buttons[i];
            if (!b.visible || b.zone == ToolbarZone::StatusZoom) continue;
            const RECT& br = st->buttonRects[i];
            if (br.right <= br.left || br.bottom <= br.top) continue;
            const bool checked = IsToolbarButtonChecked(st, b.id);
            const bool hovered = (static_cast<int>(i) == st->hoveredButton);

            if (b.isSwatch) {
                const float cx = static_cast<float>(br.left + br.right) * 0.5f;
                const float cy = static_cast<float>(br.top + br.bottom) * 0.5f;
                const float rad = static_cast<float>(S(6));
                Gdiplus::SolidBrush swBr(Gdiplus::Color(255, GetRValue(b.swatchColor), GetGValue(b.swatchColor), GetBValue(b.swatchColor)));
                g.FillEllipse(&swBr, cx - rad, cy - rad, rad * 2.0f, rad * 2.0f);
                if (checked) {
                    Gdiplus::Pen ringP(UiGlass::ToGdip(pal.accentBlue), 1.8f);
                    g.DrawEllipse(&ringP, cx - rad - 2.2f, cy - rad - 2.2f, (rad + 2.2f) * 2.0f, (rad + 2.2f) * 2.0f);
                } else {
                    Gdiplus::Pen ringP(UiGlass::ToGdip(pal.borderSubtle), 1.0f);
                    g.DrawEllipse(&ringP, cx - rad, cy - rad, rad * 2.0f, rad * 2.0f);
                }
                continue;
            }

            if (!b.accent && (checked || hovered)) {
                Gdiplus::GraphicsPath ip;
                UiGlass::AddRoundPath(ip, static_cast<float>(br.left), static_cast<float>(br.top),
                    static_cast<float>(br.right - br.left), static_cast<float>(br.bottom - br.top), static_cast<float>(S(7)));
                Gdiplus::SolidBrush ib(UiGlass::ToGdip(checked ? pal.glassPillSelected : pal.glassPillHover));
                g.FillPath(&ib, &ip);
                if (checked) {
                    Gdiplus::Pen ipen(UiGlass::ToGdip(pal.accentBlue, st->glassSettings.IsHighContrast() ? 240 : 125), 1.0f);
                    g.DrawPath(&ipen, &ip);
                }
            }

            const UiGlass::Rgba8 fgRgba = b.accent
                ? UiGlass::Rgba8{ 255, 255, 255, 255 }
                : (checked ? pal.accentBlue : (hovered ? pal.labelPrimary : pal.labelSecondary));

            const float cy = static_cast<float>(br.top + br.bottom) * 0.5f;
            if (b.hasIcon && !b.hasLabel) {
                const float cx = static_cast<float>(br.left + br.right) * 0.5f;
                UiGlass::DrawVectorIconGdiPlus(g, b.icon, cx, cy, static_cast<float>(S(15)), UiGlass::ToGdip(fgRgba), 1.55f);
            } else if (b.hasIcon && b.hasLabel) {
                UiGlass::DrawVectorIconGdiPlus(g, b.icon, static_cast<float>(br.left + S(13)), cy, static_cast<float>(S(13)), UiGlass::ToGdip(fgRgba), 1.5f);
                SelectObject(mem, (b.accent || checked) && st->hUiBoldFont ? st->hUiBoldFont : (st->hUiSmallFont ? st->hUiSmallFont : st->hUiFont));
                SetTextColor(mem, fgRgba.ToColorRef());
                RECT tr{ br.left + S(23), br.top, br.right - S(5), br.bottom };
                DrawTextW(mem, b.label, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            } else if (b.hasLabel) {
                SelectObject(mem, (b.accent || checked) && st->hUiBoldFont ? st->hUiBoldFont : st->hUiFont);
                SetTextColor(mem, fgRgba.ToColorRef());
                RECT tr = br;
                DrawTextW(mem, b.label, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            }
        }

        // Optional Document Tabs Strip
        if (tabStripH > 0 && !st->docTabRects.empty()) {
            for (std::size_t ti = 0; ti < st->docTabRects.size() && ti < st->tabs.size(); ++ti) {
                const RECT& tr = st->docTabRects[ti];
                const bool isAct = (ti == st->activeTabIdx);
                Gdiplus::GraphicsPath tp;
                UiGlass::AddRoundPath(tp, static_cast<float>(tr.left), static_cast<float>(tr.top),
                    static_cast<float>(tr.right - tr.left), static_cast<float>(tr.bottom - tr.top), static_cast<float>(S(6)));
                Gdiplus::SolidBrush tbr(UiGlass::ToGdip(isAct ? pal.accentBlue : pal.contentCard));
                g.FillPath(&tbr, &tp);
                Gdiplus::Pen tpn(UiGlass::ToGdip(isAct ? pal.accentBlue : pal.borderSubtle), 1.0f);
                g.DrawPath(&tpn, &tp);
                SelectObject(mem, isAct && st->hUiBoldFont ? st->hUiBoldFont : (st->hUiSmallFont ? st->hUiSmallFont : st->hUiFont));
                SetTextColor(mem, isAct ? RGB(255, 255, 255) : pal.labelPrimary.ToColorRef());
                RECT textRc{ tr.left + S(8), tr.top, tr.right - S(8), tr.bottom };
                const std::wstring tabTitle = Utf8ToWide(st->tabs[ti].title.empty() ? ("Cuaderno " + std::to_string(ti + 1)) : st->tabs[ti].title);
                DrawTextW(mem, tabTitle.c_str(), -1, &textRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            }
        }

        // Optional Search Action Buttons + HIG rounded input chrome
        if (st->searchVisible && st->hwndSearchEdit) {
            RECT seRc{};
            GetWindowRect(st->hwndSearchEdit, &seRc);
            MapWindowPoints(HWND_DESKTOP, st->hwndMain, reinterpret_cast<LPPOINT>(&seRc), 2);
            RECT frameRc{ seRc.left - S(6), seRc.top - S(3), seRc.right + S(6), seRc.bottom + S(3) };
            {
                Gdiplus::GraphicsPath sp;
                UiGlass::AddRoundPath(sp, static_cast<float>(frameRc.left), static_cast<float>(frameRc.top),
                    static_cast<float>(frameRc.right - frameRc.left), static_cast<float>(frameRc.bottom - frameRc.top), static_cast<float>(S(6)));
                Gdiplus::SolidBrush sbr(UiGlass::ToGdip(pal.contentCard));
                g.FillPath(&sbr, &sp);
                Gdiplus::Pen spn(UiGlass::ToGdip(pal.borderStrong), 1.0f);
                g.DrawPath(&spn, &sp);
            }
            RECT bFind{ seRc.right + S(10), topChromeH + tabStripH + S(7), seRc.right + S(52), topChromeH + tabStripH + S(31) };
            RECT bRepl{ seRc.right + S(58), topChromeH + tabStripH + S(7), seRc.right + S(108), topChromeH + tabStripH + S(31) };
            auto drawMini = [&](const RECT& r, const wchar_t* t) {
                Gdiplus::GraphicsPath p;
                UiGlass::AddRoundPath(p, static_cast<float>(r.left), static_cast<float>(r.top),
                    static_cast<float>(r.right - r.left), static_cast<float>(r.bottom - r.top), static_cast<float>(S(6)));
                Gdiplus::SolidBrush br(UiGlass::ToGdip(pal.contentCard));
                g.FillPath(&br, &p);
                Gdiplus::Pen pn(UiGlass::ToGdip(pal.borderSubtle), 1.0f);
                g.DrawPath(&pn, &p);
                SelectObject(mem, st->hUiSmallFont ? st->hUiSmallFont : st->hUiFont);
                SetTextColor(mem, pal.labelPrimary.ToColorRef());
                RECT tx = r;
                DrawTextW(mem, t, -1, &tx, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            };
            drawMini(bFind, L"Ir");
            drawMini(bRepl, L"Reemp.");
        }
    }

    // Bottom Minimal Interactive Status Strip (dedicated persistent strip buffer)
    const int botYOff = h - botStatusH;
    {
        Gdiplus::Graphics gb(memBot);
        gb.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        SetBkMode(memBot, TRANSPARENT);
        Gdiplus::Pen sepPenB(UiGlass::ToGdip(pal.separator), 1.0f);

        Gdiplus::SolidBrush stBr(UiGlass::ToGdip(pal.sidebarBg));
        gb.FillRectangle(&stBr, 0, 0, w, botStatusH);
        gb.DrawLine(&sepPenB, 0.0f, 0.0f, static_cast<float>(w), 0.0f);

        // Interactive status micro-pills on the right (before zoom stepper)
        st->statusHits.clear();
        int rightCursor = w - S(120);
        const int pillY0 = S(4);
        const int pillY1 = botStatusH - S(4);
        SelectObject(memBot, st->hUiSmallFont ? st->hUiSmallFont : st->hUiFont);
        const std::uint8_t pillTintA = st->glassSettings.IsHighContrast() ? 16u : (st->glassSettings.IsDark() ? 46u : 20u);

        auto drawStatusPill = [&](const std::wstring& txt, WORD cmd, UiGlass::Rgba8 accent, bool tinted) {
            SIZE tsz{};
            GetTextExtentPoint32W(memBot, txt.c_str(), static_cast<int>(txt.size()), &tsz);
            const int pw = tsz.cx + S(16);
            if (rightCursor - pw < S(260)) return;
            RECT prLocal{ rightCursor - pw, pillY0, rightCursor, pillY1 };
            RECT prClient{ prLocal.left, prLocal.top + botYOff, prLocal.right, prLocal.bottom + botYOff };
            st->statusHits.push_back({ prClient, cmd, -1 });
            Gdiplus::GraphicsPath pp;
            UiGlass::AddRoundPath(pp, static_cast<float>(prLocal.left), static_cast<float>(prLocal.top),
                static_cast<float>(prLocal.right - prLocal.left), static_cast<float>(prLocal.bottom - prLocal.top), static_cast<float>(S(6)));
            Gdiplus::SolidBrush pb(tinted
                ? UiGlass::ToGdip(accent, pillTintA)
                : UiGlass::ToGdip(pal.contentCard));
            gb.FillPath(&pb, &pp);
            Gdiplus::Pen pn(UiGlass::ToGdip(tinted ? accent : pal.borderSubtle,
                tinted ? (st->glassSettings.IsHighContrast() ? 225 : 135) : 255), 1.0f);
            gb.DrawPath(&pn, &pp);
            SetTextColor(memBot, tinted ? accent.ToColorRef() : pal.labelSecondary.ToColorRef());
            DrawTextW(memBot, txt.c_str(), -1, &prLocal, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            rightCursor = prLocal.left - S(6);
        };

        drawStatusPill(L"Ctrl+K", CMD_COMMAND_PALETTE, pal.accentBlue, false);
        drawStatusPill(L"Fotos (Alt+F)", CMD_QUICK_PHOTO_TRAY, pal.accentTeal, false);
        {
            const bool calcOpen = st->parity.Sesion().calcQuickPanel.IsVisible();
            drawStatusPill(calcOpen ? L"Casio: Abierta" : L"Casio (Alt+C)", CMD_TOGGLE_CALC_PANEL, pal.accentBlue, calcOpen);
        }
        const bool isSwGpu = !st->renderer.IsHardwareAccelerationEnabled();
        drawStatusPill(isSwGpu ? L"Software D2D" : L"GPU HW", CMD_TOGGLE_GPU_ACCEL, isSwGpu ? pal.accentGreen : pal.accentOrange, true);
        {
            const auto* actP = st->aiVault.FindProvider(st->aiVault.ActiveProviderId());
            const std::wstring aiTxt = (st->aiVault.IsEnabled() && actP)
                ? Utf8ToWide("IA: " + actP->displayNameUtf8.substr(0, 14))
                : L"IA: Local";
            drawStatusPill(aiTxt, CMD_AI_PROVIDERS_VAULT, pal.accentPurple, st->aiVault.IsEnabled());
        }
        {
            const std::wstring layTxt = L"Capa #" + std::to_wstring(st->doc.ActiveLayerId());
            drawStatusPill(layTxt, CMD_LAYERS_MANAGER, pal.accentIndigo, false);
        }

        std::wostringstream status;
        status << (st->doc.Mode() == DocumentMode::InfiniteCanvas ? L"Lienzo Infinito" : L"PDF Paginado");
        if (st->doc.Mode() == DocumentMode::InfiniteCanvas) {
            status << L"  \u00B7  " << st->doc.CanvasQuadtreeSize() << L" objetos";
        } else {
            status << L"  \u00B7  P\u00E1g. " << (st->activePageIndex + 1) << L"/" << (std::max<std::size_t>)(1u, st->doc.Pages().size());
        }
        status << L"  \u00B7  " << Utf8ToWide(st->statusBannerUtf8);

        SetTextColor(memBot, pal.labelSecondary.ToColorRef());
        RECT stTxt{ S(14), S(2), (std::max)(S(120), rightCursor - S(8)), botStatusH - S(2) };
        const std::wstring sStr = status.str();
        DrawTextW(memBot, sStr.c_str(), static_cast<int>(sStr.size()), &stTxt, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

        // Bottom-right zoom stepper pill (- 100% +)
        const std::wstring zStr = std::to_wstring(static_cast<int>(std::lround(st->camera.zoom * 100.0))) + L"%";
        for (std::size_t i = 0; i < st->buttons.size() && i < st->buttonRects.size(); ++i) {
            const auto& b = st->buttons[i];
            if (b.zone != ToolbarZone::StatusZoom) continue;
            RECT br = st->buttonRects[i];
            br.top -= botYOff;
            br.bottom -= botYOff;
            const bool hov = (static_cast<int>(i) == st->hoveredButton);
            Gdiplus::GraphicsPath zp;
            UiGlass::AddRoundPath(zp, static_cast<float>(br.left), static_cast<float>(br.top),
                static_cast<float>(br.right - br.left), static_cast<float>(br.bottom - br.top), static_cast<float>(S(6)));
            Gdiplus::SolidBrush zb(UiGlass::ToGdip(hov ? pal.glassPillHover : pal.contentCard));
            gb.FillPath(&zb, &zp);
            Gdiplus::Pen zpen(UiGlass::ToGdip(pal.borderSubtle), 1.0f);
            gb.DrawPath(&zpen, &zp);
            if (b.id == CMD_ZOOM_RESET) {
                SetTextColor(memBot, pal.labelPrimary.ToColorRef());
                RECT tr = br;
                DrawTextW(memBot, zStr.c_str(), -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            } else {
                UiGlass::DrawVectorIconGdiPlus(gb, b.icon,
                    static_cast<float>(br.left + br.right) * 0.5f,
                    static_cast<float>(br.top + br.bottom) * 0.5f,
                    static_cast<float>(S(11)), UiGlass::ToGdip(pal.labelPrimary), 1.5f);
            }
        }
    }

    BitBlt(hdc, 0, 0, w, topTotalH, mem, 0, 0, SRCCOPY);
    BitBlt(hdc, 0, botYOff, w, botStatusH, memBot, 0, 0, SRCCOPY);
    if (sideRail) {
        const bool allowSidebars = (w >= S(840)) && !st->focusMode;
        const int sideW = (allowSidebars && st->sidebarVisible) ? S(kSidebarWidth) : 0;
        const int inspW = (allowSidebars && st->inspectorVisible) ? S(kInspectorWidth) : 0;
        const int railW = S(44);
        const int railX = (st->uiPrefs.toolbarOrientation == 1) ? sideW : (w - inspW - railW);
        BitBlt(hdc, railX, topTotalH, railW, (std::max)(1, h - topTotalH - botStatusH), mem, railX, topTotalH, SRCCOPY);
    }

    // Discreet minimalist right-edge 4-Casio toggle handle (0% GPU/CPU when panel hidden)
    if (st->calcEdgeTabRc.right > st->calcEdgeTabRc.left) {
        const int stripX = st->calcEdgeTabRc.left;
        const int stripW = st->calcEdgeTabRc.right - st->calcEdgeTabRc.left;
        const int stripH = (std::max)(1, h - topTotalH - botStatusH);
        Gdiplus::Graphics ge(hdc);
        ge.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        Gdiplus::SolidBrush stripBg(UiGlass::ToGdip(pal.sidebarBg));
        ge.FillRectangle(&stripBg, stripX, topTotalH, stripW, stripH);
        Gdiplus::Pen sep(UiGlass::ToGdip(pal.separator), 1.0f);
        ge.DrawLine(&sep, static_cast<float>(stripX), static_cast<float>(topTotalH),
            static_cast<float>(stripX), static_cast<float>(topTotalH + stripH));

        const RECT& tr = st->calcEdgeTabRc;
        Gdiplus::GraphicsPath pill;
        UiGlass::AddRoundPath(pill, static_cast<float>(tr.left + 2), static_cast<float>(tr.top),
            static_cast<float>(stripW - 4), static_cast<float>(tr.bottom - tr.top), static_cast<float>(S(6)));
        Gdiplus::SolidBrush cardBr(UiGlass::ToGdip(pal.contentCard));
        ge.FillPath(&cardBr, &pill);
        Gdiplus::Pen cardPen(UiGlass::ToGdip(pal.borderSubtle), 1.0f);
        ge.DrawPath(&cardPen, &pill);

        const float cx = static_cast<float>(tr.left + tr.right) * 0.5f;
        const float cy = static_cast<float>(tr.top + tr.bottom) * 0.5f;
        UiGlass::DrawVectorIconGdiPlus(ge, UiGlass::IconId::Calculator, cx, cy - static_cast<float>(S(14)),
            static_cast<float>(S(12)), UiGlass::ToGdip(pal.accentBlue), 1.45f);
        // Subtle 3-bar grip indicator underneath vector icon
        Gdiplus::Pen gripPen(UiGlass::ToGdip(pal.labelTertiary), 1.2f);
        for (int gi = 0; gi < 3; ++gi) {
            const float gy = cy + static_cast<float>(S(6 + gi * 5));
            ge.DrawLine(&gripPen, cx - 4.0f, gy, cx + 4.0f, gy);
        }
    }
}

void SyncVitralCompositorHwMode(StudioAppState* st, bool enableHw) {
    if (!st) return;
    st->parity.Sesion().hardwareGpuEnabled = enableHw;
    if (!enableHw) {
        st->vitralWetInkEnabled = false;
        if (st->vitralCompositor.IsAttached()) {
            st->vitralCompositor.Shutdown();
        }
        return;
    }
    if (!st->hwndViewport) return;
    RECT rc{};
    GetClientRect(st->hwndViewport, &rc);
    const int vw = (std::max)(64, static_cast<int>(rc.right - rc.left));
    const int vh = (std::max)(64, static_cast<int>(rc.bottom - rc.top));
    if (!st->vitralCompositor.IsAttached()) {
        std::string err;
        st->vitralWetInkEnabled = st->vitralCompositor.AttachHwnd(st->hwndViewport, vw, vh, true, &err);
    } else {
        st->vitralCompositor.Resize(vw, vh);
        st->vitralWetInkEnabled = true;
    }
}

LRESULT CALLBACK CalcPanelWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    return RealCasioCalcPanelWndProc(hwnd, msg, wp, lp);
}

// ---------------- Quick Camera & 7-10 Recent Photos Tray Modal (1-Click Insert) ----------------

struct QuickPhotoTrayState {
    StudioAppState* ownerSt = nullptr;
    std::vector<DocStudio::WhiteboardGeometry::QuickPhotoCandidate> items;
    bool cleanWhiteboard = false;
    std::string infoBannerUtf8 = "Haz clic en cualquiera de las fotos recientes para insertarla al instante.";
    int selectedIndex = -1;
    bool browseFileRequested = false;

    struct Hit { RECT rc{}; int kind = 0; int index = -1; }; // kind: 1=Camera, 2=WifiQR, 3=Refresh, 4=ToggleClean, 5=Browse, 6=PhotoCard
    std::vector<Hit> hits;
};

static void RefreshQuickPhotoTrayItems(QuickPhotoTrayState* qs) {
    if (!qs || !qs->ownerSt) return;
    if (qs->ownerSt->airDropServer.IsRunning()) {
        auto adFresh = qs->ownerSt->airDropServer.DrainReceivedPhotosForQuickTray();
        for (auto& p : adFresh) qs->ownerSt->cachedWifiPhotos.push_back(std::move(p));
    }
    if (qs->ownerSt->whiteboardInbox.IsRunning()) {
        auto fresh = qs->ownerSt->whiteboardInbox.DrainReceivedPhotos();
        for (auto& p : fresh) qs->ownerSt->cachedWifiPhotos.push_back(std::move(p));
    }
    if (qs->ownerSt->cachedWifiPhotos.size() > 10u) {
        qs->ownerSt->cachedWifiPhotos.erase(
            qs->ownerSt->cachedWifiPhotos.begin(),
            qs->ownerSt->cachedWifiPhotos.begin() + static_cast<std::ptrdiff_t>(qs->ownerSt->cachedWifiPhotos.size() - 10u));
    }
    qs->items = DocStudio::WhiteboardGeometry::ScanRecentPhotosForQuickTray(
        10u,
        qs->ownerSt->cachedWifiPhotos.empty() ? nullptr : &qs->ownerSt->cachedWifiPhotos,
        nullptr,
        160);
}

LRESULT CALLBACK QuickPhotoTrayWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* qs = reinterpret_cast<QuickPhotoTrayState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
    case WM_CREATE: {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        qs = reinterpret_cast<QuickPhotoTrayState*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(qs));
        if (qs && qs->ownerSt) {
            UiGlass::ApplyGoldenGateWindowFrame(hwnd, qs->ownerSt->glassSettings.IsDark(),
                qs->ownerSt->glassSettings.reduceTransparency || qs->ownerSt->glassSettings.IsHighContrast());
        }
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_KEYDOWN:
        if (wp == VK_ESCAPE) {
            DestroyWindow(hwnd);
            return 0;
        }
        break;
    case WM_LBUTTONDOWN: {
        if (!qs || !qs->ownerSt) break;
        const POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        for (const auto& h : qs->hits) {
            if (!PtInRect(&h.rc, pt)) continue;
            if (h.kind == 1) {
                // Launch native Windows Camera app
                ShellExecuteW(hwnd, L"open", L"ms-camera:", nullptr, nullptr, SW_SHOWNORMAL);
                qs->infoBannerUtf8 = "C\xC3\xA1mara abierta. Toma la foto y pulsa Actualizar para verla primero en la lista.";
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (h.kind == 2) {
                // Start local Wi-Fi Quick Inbox on LAN for iPhone photo push
                std::string tok, err;
                std::uint16_t boundPort = 0;
                if (!qs->ownerSt->whiteboardInbox.IsRunning()) {
                    qs->ownerSt->whiteboardInbox.Start(0, tok, boundPort, &err, true);
                }
                if (qs->ownerSt->whiteboardInbox.IsRunning()) {
                    const std::string url = qs->ownerSt->whiteboardInbox.PairingQrPayloadUtf8();
                    CanvasManip::CopyTextToClipboardWin32(hwnd, url);
                    qs->infoBannerUtf8 = "Buz\xC3\xB3n Wi-Fi activo (copiado al portapapeles): " + url;
                } else {
                    qs->infoBannerUtf8 = "No se pudo iniciar buz\xC3\xB3n Wi-Fi: " + err;
                }
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (h.kind == 3) {
                RefreshQuickPhotoTrayItems(qs);
                qs->infoBannerUtf8 = "Lista actualizada (" + std::to_string(qs->items.size()) + " fotos recientes).";
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (h.kind == 4) {
                qs->cleanWhiteboard = !qs->cleanWhiteboard;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (h.kind == 5) {
                qs->browseFileRequested = true;
                DestroyWindow(hwnd);
                return 0;
            }
            if (h.kind == 7) {
                std::uint16_t adPort = 0;
                std::string err;
                if (!qs->ownerSt->airDropServer.IsRunning()) {
                    // Loopback only: Windows lacks native 802.11 AWDL; never expose unauthenticated LAN port
                    qs->ownerSt->airDropServer.Start(8770u, false, adPort, &err);
                } else {
                    adPort = qs->ownerSt->airDropServer.Port();
                }
                if (qs->ownerSt->airDropServer.IsRunning()) {
                    qs->infoBannerUtf8 = "Experimental (solo loopback ::1:" + std::to_string(adPort) +
                        "): Windows no tiene driver AWDL nativo para AirDrop directo desde iPhone; usa 'Seleccionar archivo' o la bandeja local.";
                } else {
                    qs->infoBannerUtf8 = "Receptor local no disponible: " + err;
                }
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (h.kind == 6 && h.index >= 0 && static_cast<std::size_t>(h.index) < qs->items.size()) {
                qs->selectedIndex = h.index;
                DestroyWindow(hwnd);
                return 0;
            }
        }
        return 0;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        if (qs && qs->ownerSt) {
            StudioAppState* st = qs->ownerSt;
            RECT rc{};
            GetClientRect(hwnd, &rc);
            const int w = (std::max)(1, static_cast<int>(rc.right - rc.left));
            const int h = (std::max)(1, static_cast<int>(rc.bottom - rc.top));
            const UINT dpi = st->currentDpi;
            auto S = [&](int px) { return DpiSc(px, dpi); };

            HDC mem = CreateCompatibleDC(hdc);
            HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
            HGDIOBJ old = SelectObject(mem, bmp);
            Gdiplus::Graphics g(mem);
            g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            SetBkMode(mem, TRANSPARENT);

            const UiGlass::GlassPalette pal = UiGlass::GetPalette(st->glassSettings);
            Gdiplus::SolidBrush bg(UiGlass::ToGdip(pal.sidebarBg));
            g.FillRectangle(&bg, 0, 0, w, h);

            qs->hits.clear();
            const int pad = S(16);
            int y = S(14);

            // Top Action Row (Camera, AirDrop Windows, Wi-Fi iPhone, Refresh, Clean Whiteboard toggle, Browse)
            struct TopBtn { const wchar_t* label; int kind; int width; bool accent; };
            const bool adOn = st->airDropServer.IsRunning();
            const TopBtn btns[6] = {
                { L"Abrir C\u00E1mara", 1, 102, true },
                { adOn ? L"AirDrop ::1 (Exp.)" : L"AirDrop (Exp.)", 7, 114, false },
                { L"Wi-Fi (iPhone)", 2, 104, false },
                { L"Actualizar", 3, 76, false },
                { qs->cleanWhiteboard ? L"Pizarra: S\u00ED" : L"Pizarra: No", 4, 86, qs->cleanWhiteboard },
                { L"Explorar...", 5, 76, false }
            };
            int bx = pad;
            const int bh = S(30);
            SelectObject(mem, st->hUiSmallFont ? st->hUiSmallFont : st->hUiFont);
            for (const auto& tb : btns) {
                const int bw = S(tb.width);
                RECT br{ bx, y, bx + bw, y + bh };
                qs->hits.push_back({ br, tb.kind, -1 });
                Gdiplus::GraphicsPath p;
                UiGlass::AddRoundPath(p, static_cast<float>(br.left), static_cast<float>(br.top),
                    static_cast<float>(bw), static_cast<float>(bh), static_cast<float>(S(7)));
                Gdiplus::SolidBrush fbr(UiGlass::ToGdip(tb.accent ? pal.accentBlue : pal.contentCard));
                g.FillPath(&fbr, &p);
                Gdiplus::Pen pn(UiGlass::ToGdip(tb.accent ? pal.accentBlue : pal.borderSubtle), 1.0f);
                g.DrawPath(&pn, &p);
                SetTextColor(mem, tb.accent ? RGB(255, 255, 255) : pal.labelPrimary.ToColorRef());
                DrawTextW(mem, tb.label, -1, &br, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                bx += bw + S(8);
            }
            y += bh + S(10);

            // Info banner line
            SetTextColor(mem, pal.labelSecondary.ToColorRef());
            RECT infoRc{ pad, y, w - pad, y + S(20) };
            const std::wstring infoW = Utf8ToWide(qs->infoBannerUtf8);
            DrawTextW(mem, infoW.c_str(), -1, &infoRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            y += S(26);

            // 2x5 Recent Photo Thumbnail Grid (up to 10 newest photos)
            const int cols = 5;
            const int rows = 2;
            const int gap = S(10);
            const int cardW = (std::max)(S(90), (w - pad * 2 - gap * (cols - 1)) / cols);
            const int cardH = (std::max)(S(110), (h - y - pad - gap * (rows - 1)) / rows);

            if (qs->items.empty()) {
                RECT emptyRc{ pad, y + S(32), w - pad, y + S(96) };
                SelectObject(mem, st->hUiFont);
                SetTextColor(mem, pal.labelSecondary.ToColorRef());
                DrawTextW(mem, L"No se encontraron fotos recientes en C\u00E1mara, Capturas, Im\u00E1genes ni Descargas.\nUsa Abrir C\u00E1mara, Recibir Wi-Fi (iPhone) o Explorar.", -1, &emptyRc, DT_CENTER | DT_WORDBREAK);
            } else {
                for (std::size_t i = 0; i < qs->items.size() && i < 10u; ++i) {
                    const int r = static_cast<int>(i / static_cast<std::size_t>(cols));
                    const int c = static_cast<int>(i % static_cast<std::size_t>(cols));
                    const int cx = pad + c * (cardW + gap);
                    const int cy = y + r * (cardH + gap);
                    RECT cr{ cx, cy, cx + cardW, cy + cardH };
                    qs->hits.push_back({ cr, 6, static_cast<int>(i) });

                    Gdiplus::GraphicsPath cp;
                    UiGlass::AddRoundPath(cp, static_cast<float>(cr.left), static_cast<float>(cr.top),
                        static_cast<float>(cardW), static_cast<float>(cardH), static_cast<float>(S(8)));
                    Gdiplus::SolidBrush cbr(UiGlass::ToGdip(pal.contentCard));
                    g.FillPath(&cbr, &cp);
                    Gdiplus::Pen cpn(UiGlass::ToGdip(pal.borderSubtle), 1.0f);
                    g.DrawPath(&cpn, &cp);

                    const auto& item = qs->items[i];
                    const int imgPad = S(6);
                    const int thumbAreaW = cardW - imgPad * 2;
                    const int thumbAreaH = cardH - S(34);
                    if (item.thumbnailBgra.Valid() && thumbAreaW > 8 && thumbAreaH > 8) {
                        const double sx = static_cast<double>(thumbAreaW) / static_cast<double>(item.thumbnailBgra.width);
                        const double sy = static_cast<double>(thumbAreaH) / static_cast<double>(item.thumbnailBgra.height);
                        const double sc = (std::min)(sx, sy);
                        const int dw = (std::max)(1, static_cast<int>(std::lround(item.thumbnailBgra.width * sc)));
                        const int dh = (std::max)(1, static_cast<int>(std::lround(item.thumbnailBgra.height * sc)));
                        const int dx = cx + imgPad + (thumbAreaW - dw) / 2;
                        const int dy = cy + imgPad + (thumbAreaH - dh) / 2;

                        BITMAPINFO bmi{};
                        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
                        bmi.bmiHeader.biWidth = item.thumbnailBgra.width;
                        bmi.bmiHeader.biHeight = -item.thumbnailBgra.height;
                        bmi.bmiHeader.biPlanes = 1;
                        bmi.bmiHeader.biBitCount = 32;
                        bmi.bmiHeader.biCompression = BI_RGB;
                        SetStretchBltMode(mem, HALFTONE);
                        StretchDIBits(mem, dx, dy, dw, dh,
                            0, 0, item.thumbnailBgra.width, item.thumbnailBgra.height,
                            item.thumbnailBgra.pixels.data(), &bmi, DIB_RGB_COLORS, SRCCOPY);
                    }

                    SelectObject(mem, st->hUiSmallFont ? st->hUiSmallFont : st->hUiFont);
                    SetTextColor(mem, pal.labelPrimary.ToColorRef());
                    RECT nameRc{ cx + S(6), cy + cardH - S(26), cx + cardW - S(6), cy + cardH - S(12) };
                    const std::wstring fnW = Utf8ToWide(item.filenameUtf8);
                    DrawTextW(mem, fnW.c_str(), -1, &nameRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

                    SetTextColor(mem, pal.labelTertiary.ToColorRef());
                    RECT srcRc{ cx + S(6), cy + cardH - S(14), cx + cardW - S(6), cy + cardH - S(2) };
                    const std::wstring srcW = Utf8ToWide(item.sourceLabelUtf8);
                    DrawTextW(mem, srcW.c_str(), -1, &srcRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
                }
            }

            BitBlt(hdc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
            SelectObject(mem, old);
            DeleteObject(bmp);
            DeleteDC(mem);
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void RunQuickPhotoTrayDialog(StudioAppState* st, const wchar_t* captureOutPathW) {
    if (!st || !st->hwndMain) return;
    QuickPhotoTrayState qs{};
    qs.ownerSt = st;
    RefreshQuickPhotoTrayItems(&qs);

    RECT ownerRc{};
    GetWindowRect(st->hwndMain, &ownerRc);
    const UINT dpi = st->currentDpi;
    const int w = DpiSc(760, dpi);
    const int h = DpiSc(440, dpi);
    const int x = (ownerRc.left + ownerRc.right - w) / 2;
    const int y = (ownerRc.top + ownerRc.bottom - h) / 2;

    const bool captureOnly = (captureOutPathW != nullptr && captureOutPathW[0] != L'\0');
    if (!captureOnly) EnableWindow(st->hwndMain, FALSE);
    HWND dlg = CreateWindowExW(
        WS_EX_DLGMODALFRAME,
        kQuickPhotoClassName,
        L"C\u00E1mara y fotos recientes \u2014 CuadernU",
        WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
        x, y, w, h,
        st->hwndMain, nullptr, GetModuleHandleW(nullptr), &qs);

    if (captureOnly) {
        if (dlg && IsWindow(dlg)) {
            RedrawWindow(dlg, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);
            CaptureWindowToPng(dlg, captureOutPathW);
            DestroyWindow(dlg);
        }
        return;
    }

    MSG msg{};
    while (IsWindow(dlg) && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    EnableWindow(st->hwndMain, TRUE);
    SetForegroundWindow(st->hwndMain);

    if (qs.browseFileRequested) {
        ExecuteToolbarCommand(st, CMD_INSERT_IMAGE);
        return;
    }
    if (qs.selectedIndex >= 0 && static_cast<std::size_t>(qs.selectedIndex) < qs.items.size()) {
        double px = 64.0, py = 72.0;
        NextCardPlacement(st, px, py);
        const std::uint64_t oid = DocStudio::WhiteboardGeometry::InsertQuickPhotoToDocument(
            st->doc, st->cmdStack, CurrentTarget(st),
            qs.items[static_cast<std::size_t>(qs.selectedIndex)],
            qs.cleanWhiteboard, { px, py });
        if (oid != 0) {
            st->selectedObjectId = oid;
            st->selectedIsCanvas = CurrentTarget(st).isCanvas;
            st->selectedPageIndex = CurrentTarget(st).pageIndex;
            st->statusBannerUtf8 = "Foto insertada: " + qs.items[static_cast<std::size_t>(qs.selectedIndex)].filenameUtf8;
            AppendWalMutation(st, "insert_quick_photo");
            UpdateWindowTitle(st);
            InvalidateViews(st);
        }
    }
}

} // namespace DocStudio::App
