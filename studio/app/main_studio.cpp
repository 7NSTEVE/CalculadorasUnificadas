#include "studio_app_state.hpp"
#include "studio_win32_ui_builder.hpp"

#pragma comment(linker,"\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

namespace DocStudio::App {

bool OpenDocumentFile(StudioAppState* st, const std::wstring& path, std::string* outErr) {
    const std::wstring ext = GetFileExtLower(path);
    // Estos formatos reemplazan el documento abierto (imágenes y videos se insertan en él).
    const bool replacesDocument = ext == L".cudoc" || ext == L".pdf" || ext == L".docx" || ext == L".pptx" ||
                                  ext == L".goodnotes" || ext == L".note" || ext == L".one" || ext == L".onepkg" ||
                                  ext == L".tinta";
    if (replacesDocument && !ConfirmUnsavedChanges(st, L"abrir otro documento")) {
        if (outErr) outErr->clear();
        st->statusBannerUtf8 = "Se mantuvo el documento actual";
        InvalidateViews(st);
        return false;
    }
    const std::string pathUtf8 = WideToUtf8(path);

    if (ext == L".goodnotes" || ext == L".note" || ext == L".one" || ext == L".onepkg" || ext == L".tinta") {
        DocumentModel migrated;
        Interop::MigrationResult migRes{};
        if (!Interop::NotebookMigrationEngine::ImportAndMigrateFile(path, migrated, migRes)) {
            if (outErr) *outErr = migRes.errorUtf8;
            st->statusBannerUtf8 = "Error de migraci\xC3\xB3n: " + migRes.errorUtf8;
            return false;
        }
        st->doc = std::move(migrated);
        if (!migRes.primaryAudioWavBytes.empty()) {
            st->audioSession.LoadFromWavBytes(migRes.primaryAudioWavBytes.data(), migRes.primaryAudioWavBytes.size());
        }
        st->cmdStack.Clear();
        st->pageCache.InvalidateAll(++st->asyncGen);
        st->currentDocPath.clear();
        CenterCameraOnPage(st, 0);
        st->statusBannerUtf8 = "Migrado desde " + migRes.report.formatLabelUtf8 + " (" +
            std::to_string(migRes.report.pageCount) + " p\xC3\xA1g., " +
            std::to_string(migRes.report.editableStrokeCount) + " trazos editables)";
    } else if (ext == L".pdf") {
        PdfDocument pdf;
        std::string err;
        if (!pdf.LoadFromFile(path, &err)) {
            if (outErr) *outErr = err;
            st->statusBannerUtf8 = "Error PDF: " + err;
            return false;
        }
        if (!pdf.PopulateDocumentModel(st->doc, pathUtf8, &err)) {
            if (outErr) *outErr = err;
            return false;
        }
        st->cmdStack.Clear();
        st->pageCache.InvalidateAll(++st->asyncGen);
        st->currentDocPath.clear();
        st->activePdfSourcePathUtf8 = pathUtf8;
        st->doc.SetTitle(WideToUtf8(std::filesystem::path(path).stem().wstring()));
        CenterCameraOnPage(st, static_cast<std::size_t>((std::max)(0, st->initialPage1Based - 1)));
        st->initialPage1Based = 1;
        st->statusBannerUtf8 = "PDF abierto: " + std::to_string(st->doc.Pages().size()) + " p\xC3\xA1ginas";
    } else if (ext == L".cudoc") {
        bool usedBak = false;
        std::string err;
        std::size_t replayed = 0;
        const std::wstring walPath = path + L"-wal";
        bool loadedOk = false;
        if (std::filesystem::exists(walPath)) {
            loadedOk = CudocWal::RecoverDocument(path, walPath, st->doc, &replayed, &err);
        }
        if (!loadedOk) {
            loadedOk = CudocStorage::LoadFromFileWithRecovery(path, st->doc, &usedBak, &err);
        }
        if (!loadedOk) {
            if (outErr) *outErr = err;
            st->statusBannerUtf8 = "Error .cudoc: " + err;
            return false;
        }
        st->cmdStack.Clear();
        st->pageCache.InvalidateAll(++st->asyncGen);
        st->currentDocPath = path;
        {
            DocumentExtensionBundle extB = BuildExtensionBundle(st);
            StudioProfileStore::UnpackExtensionsFromDocument(st->doc, extB);
            st->docYamlFrontmatterUtf8 = extB.yamlFrontmatterUtf8;
            st->docProperties = extB.properties;
            st->docAliasesUtf8 = extB.aliasesUtf8;
            st->docTagsUtf8 = extB.tagsUtf8;
            if (!extB.customCssUtf8.empty()) st->uiPrefs.customCssSnippetUtf8 = extB.customCssUtf8;
            st->activeDbViewCycle = std::clamp(extB.activeDbViewKind, 0, 8);
            if (!st->showExperimental && Experimental::IsExperimentalDbView(st->activeDbViewCycle)) st->activeDbViewCycle = 0;
        }
        st->contentViews.UpsertFromDocument(st->doc, pathUtf8);
        CenterCameraOnPage(st, 0);
        st->statusBannerUtf8 = (replayed > 0)
            ? ("Recuperado con WAL (" + std::to_string(replayed) + " deltas)")
            : (usedBak ? "Recuperado desde respaldo .bak" : ".cudoc cargado");
        TryLoadPersistentUndo(st);
    } else if (ext == L".docx") {
        std::string err;
        if (!OpenXmlInterop::ImportFromDocxFile(path, st->doc, &err)) {
            if (outErr) *outErr = err;
            st->statusBannerUtf8 = "Error .docx: " + err;
            return false;
        }
        st->cmdStack.Clear();
        st->pageCache.InvalidateAll(++st->asyncGen);
        st->currentDocPath.clear();
        CenterCameraOnPage(st, 0);
        st->statusBannerUtf8 = "Word .docx importado";
    } else if (ext == L".pptx") {
        std::string err;
        if (!OpenXmlInterop::ImportFromPptxFile(path, st->doc, &err)) {
            if (outErr) *outErr = err;
            st->statusBannerUtf8 = "Error .pptx: " + err;
            return false;
        }
        st->cmdStack.Clear();
        st->pageCache.InvalidateAll(++st->asyncGen);
        st->currentDocPath.clear();
        CenterCameraOnPage(st, 0);
        st->statusBannerUtf8 = "PowerPoint .pptx importado";
    } else if (ext == L".png" || ext == L".jpg" || ext == L".jpeg" || ext == L".bmp" ||
               ext == L".tif" || ext == L".tiff" || ext == L".webp" || ext == L".svg" || ext == L".gif") {
        HANDLE hf = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (hf == INVALID_HANDLE_VALUE) return false;
        LARGE_INTEGER li{};
        GetFileSizeEx(hf, &li);
        std::vector<std::uint8_t> bytes(static_cast<std::size_t>((std::min<LONGLONG>)(li.QuadPart, 64ll * 1024ll * 1024ll)));
        DWORD rd = 0;
        ReadFile(hf, bytes.data(), static_cast<DWORD>(bytes.size()), &rd, nullptr);
        CloseHandle(hf);
        bytes.resize(rd);

        ImageProc::RgbaImage dec{};
        std::vector<std::uint8_t> pngOut;
        int pxW = 480, pxH = 320;
        if (ImageProc::DecodeImageBytesWic(bytes.data(), bytes.size(), dec) && dec.Valid()) {
            pxW = dec.width;
            pxH = dec.height;
            // Preserve raw multi-frame GIF bytes so WIC animates all frames live in Direct2D (NT-EDIT-031)
            if (ext == L".gif") pngOut = std::move(bytes);
            else if (!ImageProc::EncodeRgbaToPngWic(dec, pngOut)) pngOut = std::move(bytes);
        } else {
            pngOut = std::move(bytes);
        }

        AnnotationObject img;
        img.kind = ObjectKind::Image;
        img.layerId = st->doc.ActiveLayerId();
        if (ext == L".gif") {
            int fCnt = 0;
            std::vector<int> delays;
            if (D2DRenderer::InspectGifMetadataWic(pngOut, fCnt, delays) && fCnt > 1) {
                img.gifFrameCount = fCnt;
                int sumD = 0;
                for (int d : delays) sumD += d;
                img.gifAvgDelayMs = delays.empty() ? 100 : (sumD / static_cast<int>(delays.size()));
            }
        }
        img.pngBytes = std::move(pngOut);
        img.imagePixelW = pxW;
        img.imagePixelH = pxH;
        const double dispW = std::clamp(static_cast<double>(pxW) * 0.65, 120.0, 480.0);
        const double dispH = dispW * (static_cast<double>(pxH) / (std::max)(1, pxW));
        img.bounds = { 48.0, 48.0, dispW, dispH };
        if (st->doc.Mode() == DocumentMode::InfiniteCanvas) {
            st->cmdStack.Execute(st->doc, std::make_unique<AddObjectCommand>(ObjectTarget{ true, 0 }, std::move(img)));
        } else {
            st->cmdStack.Execute(st->doc, std::make_unique<AddObjectCommand>(ObjectTarget{ false, st->activePageIndex }, std::move(img)));
        }
        st->statusBannerUtf8 = (ext == L".gif" && img.gifFrameCount > 1)
            ? ("GIF animado insertado (" + std::to_string(img.gifFrameCount) + " cuadros, " + std::to_string(pxW) + "x" + std::to_string(pxH) + ")")
            : ("Imagen insertada (" + std::to_string(pxW) + "x" + std::to_string(pxH) + ")");
    } else if (ext == L".mp4" || ext == L".wmv" || ext == L".mkv" || ext == L".avi" || ext == L".webm") {
        RasterImageBgra32 posterBgra;
        std::vector<std::uint8_t> posterPng;
        std::uint64_t durMs = 0;
        int vw = 640, vh = 360;
        std::string vErr;
        ExtractVideoPosterAndMetadata(path, posterBgra, posterPng, durMs, vw, vh, &vErr);
        std::vector<std::uint8_t> vbytes;
        std::error_code ec;
        const auto fsz = std::filesystem::file_size(std::filesystem::path(path), ec);
        std::string vKey;
        if (!ec && fsz > 0 && fsz <= 16ull * 1024ull * 1024ull) {
            std::ifstream ifs(path, std::ios::binary);
            if (ifs.is_open()) {
                vbytes.resize(static_cast<std::size_t>(fsz));
                ifs.read(reinterpret_cast<char*>(vbytes.data()), static_cast<std::streamsize>(fsz));
                vKey = st->doc.RegisterAsset(vbytes);
            }
        }
        double x = 80.0, y = 80.0;
        NextCardPlacement(st, x, y);
        const double aspect = (vw > 0 && vh > 0) ? (static_cast<double>(vh) / static_cast<double>(vw)) : 0.5625;
        const double dw = 360.0;
        const double dh = std::clamp(dw * aspect, 160.0, 320.0);
        AnnotationObject vid{};
        vid.kind = ObjectKind::VideoClip;
        vid.layerId = st->doc.ActiveLayerId();
        vid.bounds = { x, y, dw, dh };
        vid.captionUtf8 = WideToUtf8(std::filesystem::path(path).filename().wstring());
        vid.videoSourcePathUtf8 = pathUtf8;
        vid.videoAssetKey = vKey;
        vid.videoDurationMs = durMs;
        vid.videoPosterPngBytes = std::move(posterPng);
        vid.imagePixelW = vw;
        vid.imagePixelH = vh;
        st->cmdStack.Execute(st->doc, std::make_unique<AddObjectCommand>(CurrentTarget(st), std::move(vid)));
        st->statusBannerUtf8 = "Video insertado (" + std::to_string(durMs / 1000) + " s, doble clic para reproducir)";
    } else {
        if (outErr) *outErr = "Extensi\xC3\xB3n de archivo no soportada.";
        return false;
    }

    if (replacesDocument) {
        // Recién abierto = nada que guardar todavía (un PDF recién abierto salía como modificado).
        // El .cudoc ya llega limpio, salvo si el registro WAL recuperó cambios: esos se respetan.
        if (ext != L".cudoc") st->cmdStack.MarkClean(st->doc);
        DiscardSessionDraft(st);
    }

    LayoutMainChildren(st);
    UpdateWindowTitle(st);
    InvalidateViews(st);
    SyncDynamicTimers(st);
    return true;
}

LRESULT CALLBACK MainWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    StudioAppState* st = reinterpret_cast<StudioAppState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
    case WM_CREATE: {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        st = reinterpret_cast<StudioAppState*>(cs->lpCreateParams);
        st->hwndMain = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
        if (HMODULE hUser32 = GetModuleHandleW(L"user32.dll")) {
            using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
            if (auto pGetDpi = reinterpret_cast<GetDpiForWindowFn>(GetProcAddress(hUser32, "GetDpiForWindow"))) {
                const UINT wndDpi = pGetDpi(hwnd);
                if (wndDpi >= 72) st->currentDpi = wndDpi;
            }
        }
        RebuildScaledUiFonts(st);
        UiGlass::ApplyWindowsNativeMicaBackdrop(hwnd, st->glassSettings.IsDark(), st->glassSettings.reduceTransparency);
        RebuildToolbarButtons(st);

        st->hwndSearchEdit = CreateWindowExW(0, L"EDIT", L"",
            WS_CHILD | ES_AUTOHSCROLL, 740, kTopChromeH + 10, 180, 18, hwnd,
            reinterpret_cast<HMENU>(CMD_SEARCH_EDIT), cs->hInstance, nullptr);
        SendMessageW(st->hwndSearchEdit, WM_SETFONT, reinterpret_cast<WPARAM>(st->hUiFont), TRUE);
        SendMessageW(st->hwndSearchEdit, EM_SETCUEBANNER, FALSE, reinterpret_cast<LPARAM>(L"Buscar texto... (Ctrl+F)"));

        st->hwndSidebar = CreateWindowW(kSidebarClassName, L"", WS_CHILD | WS_VISIBLE,
            0, kTopChromeH, kSidebarWidth, 500, hwnd, nullptr, cs->hInstance, st);
        st->hwndInspector = CreateWindowW(kInspectorClassName, L"", WS_CHILD,
            900, kTopChromeH, kInspectorWidth, 500, hwnd, nullptr, cs->hInstance, st);
        st->hwndCalcPanel = CreateWindowW(kCalcPanelClassName, L"", WS_CHILD,
            900, kTopChromeH, kCalcPanelWidth, 500, hwnd, nullptr, cs->hInstance, st);
        st->hwndViewport = CreateWindowW(kViewportClassName, L"", WS_CHILD | WS_VISIBLE,
            kSidebarWidth, kTopChromeH, 800, 500, hwnd, nullptr, cs->hInstance, st);

        st->renderer.AttachHwnd(st->hwndViewport, 800, 500);
        LoadStudioProfileAtStartup(st);
        if (st->cliShowCalcPanel) {
            st->parity.Sesion().calcQuickPanel.Show();
        }
        if (st->renderer.IsHardwareAccelerationEnabled()) {
            SyncVitralCompositorHwMode(st, true);
        }
        RebuildScaledUiFonts(st);
        st->vitralShell = std::make_unique<Vitral::Ui::VitralShell>(st->parity);
        if (st->vitralShell) {
            const auto vMode = st->glassSettings.IsHighContrast()
                ? Vitral::Ui::ThemeMode::AltoContrasteAAA
                : (st->glassSettings.IsDark() ? Vitral::Ui::ThemeMode::OscuroCalibrado : Vitral::Ui::ThemeMode::PorcelanaClaro);
            st->vitralShell->SetTheme(vMode, st->glassSettings.reduceTransparency);
            st->vitralShell->SetDpiScale(static_cast<float>(st->currentDpi) / 96.0f);
            RECT crc{};
            GetClientRect(hwnd, &crc);
            const float dpiS = static_cast<float>((std::max)(96u, st->currentDpi)) / 96.0f;
            st->vitralShell->Layout(
                (std::max)(640.0f, static_cast<float>(crc.right - crc.left) / dpiS),
                (std::max)(400.0f, static_cast<float>(crc.bottom - crc.top) / dpiS));
        }
        DragAcceptFiles(hwnd, TRUE);
        StartCasioInboxWatcher(st); // Sleeping Win32 directory notification watcher (0.0% idle CPU; zero polling!)
        SyncDynamicTimers(st);
        LayoutMainChildren(st);
        CenterCameraOnPage(st, 0);
        UpdateWindowTitle(st);
        if (!IsAutomationRun(st)) {
            PruneOldDrafts();
            PostMessageW(hwnd, WM_APP_DRAFT_RECOVERY, 0, 0); // ya con la ventana a la vista
        }
        return 0;
    }
    case WM_APP_DRAFT_RECOVERY:
        if (st) OfferDraftsFromPreviousSession(st);
        return 0;
    case WM_APP_MCP_DISPATCH: {
        std::unique_ptr<std::shared_ptr<Mcp::GuiDispatchTask>> holder(
            reinterpret_cast<std::shared_ptr<Mcp::GuiDispatchTask>*>(lp));
        if (holder && *holder) {
            auto& task = **holder;
            try {
                task.response = HandleMcpGuiDispatch(st, task.request);
            } catch (const std::exception& ex) {
                task.response = nlohmann::json{ { "ok", false }, { "error", ex.what() } };
            } catch (...) {
                task.response = nlohmann::json{ { "ok", false }, { "error", "Excepcion desconocida en WM_APP_MCP_DISPATCH." } };
            }
            task.done.store(true, std::memory_order_release);
            if (task.doneEvent) SetEvent(task.doneEvent);
        }
        return 0;
    }
    case WM_CLOSE:
        // Antes la ventana se cerraba sin preguntar y un documento nuevo se perdía entero.
        if (st && !ConfirmUnsavedChanges(st, L"cerrar CuadernU")) return 0;
        if (st) {
            KeepInactiveTabsAsDrafts(st);
            DiscardSessionDraft(st);
        }
        DestroyWindow(hwnd);
        return 0;
    case WM_QUERYENDSESSION:
        // Windows se apaga o reinicia: no se puede preguntar. Queda una copia que CuadernU
        // ofrece abrir la próxima vez.
        if (st && !IsAutomationRun(st)) {
            CommitInlineTextEdit(st, true);
            AutosaveSessionDraft(st);
            KeepInactiveTabsAsDrafts(st);
        }
        return TRUE;
    case WM_GETOBJECT: {
        if (st && st->vitralShell && st->vitralShell->Root() && static_cast<LONG>(lp) == UiaRootObjectId) {
            auto* rootProv = new Vitral::Ui::VitralUiaNodeProvider(st->vitralShell.get(), st->vitralShell->Root(), hwnd, nullptr);
            const LRESULT lr = UiaReturnRawElementProvider(hwnd, wp, lp, static_cast<IRawElementProviderSimple*>(rootProv));
            rootProv->Release();
            return lr;
        }
        break;
    }
    case WM_SYSKEYDOWN: {
        if (st && ((GetKeyState(VK_MENU) & 0x8000) != 0)) {
            if (wp == 'C') {
                ExecuteToolbarCommand(st, CMD_TOGGLE_CALC_PANEL);
                return 0;
            }
            if (wp == 'F') {
                ExecuteToolbarCommand(st, CMD_QUICK_PHOTO_TRAY);
                return 0;
            }
            if (wp >= '1' && wp <= '4') {
                ExecuteToolbarCommand(st, static_cast<WORD>(CMD_CALC_SELECT_570LAX + (wp - '1')));
                return 0;
            }
        }
        break;
    }
    case WM_SIZE:
        if (st) {
            if (wp == SIZE_MINIMIZED) {
                st->isMinimized = true;
                st->videoPlayer.Pause();
                if (st->replayActive) {
                    st->replayActive = false;
                    KillTimer(hwnd, kTimerIdReplay);
                    st->audioSession.StopAudioPlayback();
                }
                if (st->activeHtmlObjectId != 0) {
                    st->htmlHost.SuspendAll();
                    st->activeHtmlObjectId = 0;
                }
                SyncDynamicTimers(st);
                TrimApplicationMemoryNow(st, true);
                return 0;
            }
            if (st->isMinimized) {
                st->isMinimized = false;
                SyncDynamicTimers(st);
            }
            LayoutMainChildren(st);
            if (st->vitralShell) {
                const float dpiS = static_cast<float>((std::max)(96u, st->currentDpi)) / 96.0f;
                st->vitralShell->Layout(
                    (std::max)(640.0f, static_cast<float>(LOWORD(lp)) / dpiS),
                    (std::max)(400.0f, static_cast<float>(HIWORD(lp)) / dpiS));
            }
        }
        return 0;
    case WM_SETTINGCHANGE:
    case WM_THEMECHANGED:
        if (st) {
            UiGlass::ApplyWindowsNativeMicaBackdrop(hwnd, st->glassSettings.IsDark(), st->glassSettings.reduceTransparency);
            if (st->vitralShell) {
                const auto vMode = st->glassSettings.IsHighContrast()
                    ? Vitral::Ui::ThemeMode::AltoContrasteAAA
                    : (st->glassSettings.IsDark() ? Vitral::Ui::ThemeMode::OscuroCalibrado : Vitral::Ui::ThemeMode::PorcelanaClaro);
                st->vitralShell->SetTheme(vMode, st->glassSettings.reduceTransparency);
            }
            InvalidateViews(st);
        }
        return 0;
    case WM_DPICHANGED: {
        if (!st) break;
        const UINT newDpi = HIWORD(wp) ? HIWORD(wp) : (LOWORD(wp) ? LOWORD(wp) : 96u);
        if (newDpi >= 72) {
            st->currentDpi = newDpi;
            st->dpiCycleTransitions++;
            RebuildScaledUiFonts(st);
            if (st->vitralShell) st->vitralShell->SetDpiScale(static_cast<float>(newDpi) / 96.0f);
        }
        const RECT* suggested = reinterpret_cast<const RECT*>(lp);
        if (suggested) {
            SetWindowPos(hwnd, nullptr, suggested->left, suggested->top,
                suggested->right - suggested->left, suggested->bottom - suggested->top,
                SWP_NOZORDER | SWP_NOACTIVATE);
        }
        LayoutMainChildren(st);
        InvalidateViews(st);
        return 0;
    }
    case WM_DROPFILES: {
        if (!st) break;
        HDROP hDrop = reinterpret_cast<HDROP>(wp);
        wchar_t path[4096]{};
        if (DragQueryFileW(hDrop, 0, path, 4096) > 0) {
            const std::wstring ext = GetFileExtLower(path);
            const bool isPrintoutExt = (ext == L".pdf" || ext == L".docx" || ext == L".pptx" ||
                                        ext == L".xlsx" || ext == L".doc" || ext == L".ppt" ||
                                        ext == L".xls" || ext == L".csv");
            if (isPrintoutExt && st->doc.Mode() == DocumentMode::InfiniteCanvas) {
                POINT dpt{ 120, 120 };
                DragQueryPoint(hDrop, &dpt);
                const DocPoint wpt = st->camera.ScreenToWorld(dpt.x, dpt.y);
                DragFinish(hDrop);
                if (GuiDialogs::RunInsertPrintoutDialog(
                        st->hwndMain, st->doc, st->cmdStack, st->activePageIndex, wpt, st->statusBannerUtf8, path)) {
                    st->pageCache.InvalidateAll(++st->asyncGen);
                    LayoutMainChildren(st);
                    UpdateWindowTitle(st);
                    InvalidateViews(st);
                }
                return 0;
            }
            OpenDocumentFile(st, path);
        }
        DragFinish(hDrop);
        return 0;
    }
    case WM_MOUSEMOVE: {
        if (!st) break;
        const POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        if (st->draggingOpacitySlider && st->appearancePopoverOpen) {
            UpdateAppearanceFromPoint(st, pt, true);
            return 0;
        }
        int hit = -1;
        for (std::size_t i = 0; i < st->buttonRects.size() && i < st->buttons.size(); ++i) {
            if (st->buttons[i].visible && PtInRect(&st->buttonRects[i], pt)) { hit = static_cast<int>(i); break; }
        }
        if (hit != st->hoveredButton) {
            st->hoveredButton = hit;
            InvalidateRibbonOnly(st);
            InvalidateStatusOnly(st);
        }
        return 0;
    }
    case WM_CTLCOLOREDIT: {
        if (st && reinterpret_cast<HWND>(lp) == st->hwndSearchEdit) {
            const UiGlass::GlassPalette pal = UiGlass::GetPalette(st->glassSettings);
            HDC hdcE = reinterpret_cast<HDC>(wp);
            SetTextColor(hdcE, pal.labelPrimary.ToColorRef());
            SetBkColor(hdcE, pal.contentCard.ToColorRef());
            if (st->hSearchBgBrush) DeleteObject(st->hSearchBgBrush);
            st->hSearchBgBrush = CreateSolidBrush(pal.contentCard.ToColorRef());
            return reinterpret_cast<LRESULT>(st->hSearchBgBrush);
        }
        break;
    }
    case WM_CAPTURECHANGED: {
        if (st) {
            st->draggingOpacitySlider = false;
        }
        return 0;
    }
    case WM_LBUTTONUP: {
        if (st && st->draggingOpacitySlider) {
            st->draggingOpacitySlider = false;
            ReleaseCapture();
            return 0;
        }
        break;
    }
    case WM_LBUTTONDOWN: {
        if (!st) break;
        const POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        if (st->appearancePopoverOpen && PtInRect(&st->appearancePopoverRc, pt)) {
            if (pt.x >= st->opacityTrackRc.left - 8 && pt.x <= st->opacityTrackRc.right + 8 &&
                pt.y >= st->opacityTrackRc.top - 6 && pt.y <= st->opacityTrackRc.bottom + 6) {
                st->draggingOpacitySlider = true;
                SetCapture(hwnd);
            }
            UpdateAppearanceFromPoint(st, pt, false);
            return 0;
        }
        for (std::size_t ti = 0; ti < st->docTabRects.size() && ti < st->tabs.size(); ++ti) {
            if (PtInRect(&st->docTabRects[ti], pt)) {
                SwitchToDocTab(st, ti);
                return 0;
            }
        }
        for (std::size_t i = 0; i < st->buttonRects.size() && i < st->buttons.size(); ++i) {
            if (st->buttons[i].visible && PtInRect(&st->buttonRects[i], pt)) {
                if (st->buttons[i].id != CMD_TOGGLE_APPEARANCE) st->appearancePopoverOpen = false;
                ExecuteToolbarCommand(st, st->buttons[i].id);
                return 0;
            }
        }
        for (const auto& sh : st->statusHits) {
            if (sh.cmdId != 0 && PtInRect(&sh.rc, pt)) {
                st->appearancePopoverOpen = false;
                ExecuteToolbarCommand(st, sh.cmdId);
                return 0;
            }
        }
        if (st->calcEdgeTabRc.right > st->calcEdgeTabRc.left && PtInRect(&st->calcEdgeTabRc, pt)) {
            st->appearancePopoverOpen = false;
            ExecuteToolbarCommand(st, CMD_TOGGLE_CALC_PANEL);
            return 0;
        }
        if (st->appearancePopoverOpen) {
            st->appearancePopoverOpen = false;
            InvalidateViews(st);
        }
        if (st->searchVisible && st->hwndSearchEdit) {
            RECT seRc{};
            GetWindowRect(st->hwndSearchEdit, &seRc);
            MapWindowPoints(HWND_DESKTOP, hwnd, reinterpret_cast<LPPOINT>(&seRc), 2);
            const int topC = DpiSc(kTopChromeH, st->currentDpi) + (st->tabs.size() > 1 ? DpiSc(28, st->currentDpi) : 0);
            RECT bFind{ seRc.right + DpiSc(10, st->currentDpi), topC + DpiSc(7, st->currentDpi),
                        seRc.right + DpiSc(52, st->currentDpi), topC + DpiSc(31, st->currentDpi) };
            RECT bRepl{ seRc.right + DpiSc(58, st->currentDpi), topC + DpiSc(7, st->currentDpi),
                        seRc.right + DpiSc(108, st->currentDpi), topC + DpiSc(31, st->currentDpi) };
            if (PtInRect(&bFind, pt)) { ExecuteToolbarCommand(st, CMD_SEARCH_NEXT); return 0; }
            if (PtInRect(&bRepl, pt)) { ExecuteToolbarCommand(st, CMD_REPLACE_TEXT); return 0; }
        }
        return 0;
    }
    case WM_KEYDOWN: {
        if (!st) break;
        const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
        const bool inSearchEdit = (st->hwndSearchEdit && GetFocus() == st->hwndSearchEdit);
        const bool inInlineEdit = (st->hwndInlineEdit && GetFocus() == st->hwndInlineEdit);
        if (wp == VK_ESCAPE && inInlineEdit) { CommitInlineTextEdit(st, false); return 0; }
        if (wp == VK_ESCAPE && (st->appearancePopoverOpen || st->graphOverlayVisible || st->dbPanelVisible || st->commentsPanelVisible || st->readingViewMode)) {
            st->appearancePopoverOpen = false;
            st->graphOverlayVisible = false;
            st->dbPanelVisible = false;
            st->commentsPanelVisible = false;
            st->readingViewMode = false;
            InvalidateViews(st);
            return 0;
        }
        // Custom user-configured KeymapProfile shortcut dispatch (F-257)
        if (!inSearchEdit && !inInlineEdit) {
            std::string pressed;
            if (ctrl) pressed += "Ctrl+";
            if (shift) pressed += "Shift+";
            if ((GetKeyState(VK_MENU) & 0x8000) != 0) pressed += "Alt+";
            if (wp >= 'A' && wp <= 'Z') pressed.push_back(static_cast<char>(wp));
            else if (wp >= '0' && wp <= '9') pressed.push_back(static_cast<char>(wp));
            else if (wp == VK_F11) pressed += "F11";
            else if (wp == VK_OEM_PLUS) pressed += "=";
            else if (wp == VK_OEM_MINUS) pressed += "-";
            if (!pressed.empty()) {
                for (const auto& kv : st->keymapProfile.actionToShortcut) {
                    if (kv.second != pressed) continue;
                    WORD mapped = 0;
                    if (kv.first == "view.command_palette") mapped = CMD_COMMAND_PALETTE;
                    else if (kv.first == "view.focus_mode") mapped = CMD_FOCUS_MODE;
                    else if (kv.first == "tool.hand") mapped = CMD_TOOL_HAND;
                    else if (kv.first == "tool.pen") mapped = CMD_TOOL_PEN;
                    else if (kv.first == "tool.highlighter") mapped = CMD_TOOL_HL;
                    else if (kv.first == "tool.eraser") mapped = CMD_TOOL_ERASER;
                    else if (kv.first == "tool.lasso") mapped = CMD_TOOL_LASSO;
                    else if (kv.first == "tool.laser") mapped = CMD_TOOL_LASER;
                    else if (kv.first == "tool.textbox") mapped = CMD_TOOL_TEXT;
                    else if (kv.first == "tool.shape_rect") mapped = CMD_TOOL_RECT;
                    else if (kv.first == "tool.shape_arrow") mapped = CMD_TOOL_ARROW;
                    else if (kv.first == "stem.math_block") mapped = CMD_ADD_FORMULA;
                    else if (kv.first == "stem.circuit_block") mapped = CMD_ADD_CIRCUIT;
                    else if (kv.first == "stem.plot_block") mapped = CMD_ADD_PLOT;
                    else if (kv.first == "study.flashcards") mapped = CMD_STUDY_DECK;
                    else if (kv.first == "study.audio_record") mapped = CMD_AUDIO_REC;
                    else if (kv.first == "view.zoom_in") mapped = CMD_ZOOM_IN;
                    else if (kv.first == "view.zoom_out") mapped = CMD_ZOOM_OUT;
                    else if (kv.first == "view.zoom_fit") mapped = CMD_ZOOM_RESET;
                    if (mapped != 0) {
                        ExecuteToolbarCommand(st, mapped);
                        return 0;
                    }
                }
            }
        }
        if (ctrl && wp == 'S') { ExecuteToolbarCommand(st, CMD_SAVE_CUDOC); return 0; }
        if (ctrl && wp == 'O') { ExecuteToolbarCommand(st, CMD_OPEN); return 0; }
        if (ctrl && !inSearchEdit && !inInlineEdit && wp == 'Z') { ExecuteToolbarCommand(st, CMD_UNDO); return 0; }
        if (ctrl && !inSearchEdit && !inInlineEdit && wp == 'Y') { ExecuteToolbarCommand(st, CMD_REDO); return 0; }
        if (ctrl && !inSearchEdit && !inInlineEdit && wp == 'V') { ExecuteToolbarCommand(st, CMD_CLIPBOARD_PASTE); return 0; }
        if (ctrl && !inSearchEdit && !inInlineEdit && wp == 'X') { ExecuteToolbarCommand(st, CMD_CLIPBOARD_CUT); return 0; }
        if (ctrl && !inSearchEdit && !inInlineEdit && wp == 'C') {
            if (shift || (st->selectedObjectId == 0 && st->lassoSelectedIds.empty() && st->hasLastSnipRegion)) {
                ExecuteToolbarCommand(st, CMD_SNIP_REGION_AS_IMAGE);
            } else {
                ExecuteToolbarCommand(st, CMD_CLIPBOARD_COPY);
            }
            return 0;
        }
        if (ctrl && !inSearchEdit && !inInlineEdit && wp == 'G') { ExecuteToolbarCommand(st, shift ? CMD_UNGROUP_OBJECTS : CMD_GROUP_OBJECTS); return 0; }
        if (ctrl && !inSearchEdit && !inInlineEdit && wp == 'D') { ExecuteToolbarCommand(st, CMD_DUPLICATE_OBJECTS); return 0; }
        if (ctrl && shift && wp == 'T') { ExecuteToolbarCommand(st, CMD_ACADEMIC_SYNC_TEC); return 0; }
        if (ctrl && shift && wp == 'H') { ExecuteToolbarCommand(st, CMD_ACADEMIC_SOLVE_SCHEDULE); return 0; }
        if (ctrl && wp == 'T') { ExecuteToolbarCommand(st, CMD_NEW_TAB); return 0; }
        if (ctrl && wp == VK_TAB) { ExecuteToolbarCommand(st, CMD_NEXT_TAB); return 0; }
        if (ctrl && shift && wp == 'N') { ExecuteToolbarCommand(st, CMD_QUICK_NOTE); return 0; }
        if (ctrl && !inSearchEdit && !inInlineEdit && wp == 'B') { ExecuteToolbarCommand(st, CMD_TEXT_BOLD); return 0; }
        if (ctrl && !inSearchEdit && !inInlineEdit && wp == 'I') { ExecuteToolbarCommand(st, CMD_TEXT_ITALIC); return 0; }
        if (ctrl && !inSearchEdit && !inInlineEdit && wp == 'U') { ExecuteToolbarCommand(st, CMD_TEXT_UNDERLINE); return 0; }
        if (ctrl && wp == 'F') {
            if (!st->searchVisible) ExecuteToolbarCommand(st, CMD_TOGGLE_SEARCH);
            else if (st->hwndSearchEdit) SetFocus(st->hwndSearchEdit);
            return 0;
        }
        if (ctrl && wp == 'P') { ExecuteToolbarCommand(st, CMD_PRINT); return 0; }
        if (ctrl && !inSearchEdit && !inInlineEdit && wp == 'K') { ExecuteToolbarCommand(st, CMD_COMMAND_PALETTE); return 0; }
        if (wp == VK_F3) { ExecuteToolbarCommand(st, CMD_SEARCH_NEXT); return 0; }
        if (!inSearchEdit && !inInlineEdit && (wp == VK_DELETE || wp == VK_BACK)) {
            if (!st->lassoSelectedIds.empty()) {
                st->cmdStack.Execute(st->doc, std::make_unique<BatchEraseObjectsCommand>(
                    ObjectTarget{ st->selectedIsCanvas, st->selectedPageIndex }, st->lassoSelectedIds));
                st->lassoSelectedIds.clear();
                st->selectedObjectId = 0;
                st->statusBannerUtf8 = "Selecci\xC3\xB3n Lazo eliminada";
                UpdateWindowTitle(st);
                InvalidateViews(st);
                return 0;
            }
            if (st->selectedObjectId != 0) {
                st->cmdStack.Execute(st->doc, std::make_unique<RemoveObjectCommand>(
                    ObjectTarget{ st->selectedIsCanvas, st->selectedPageIndex }, st->selectedObjectId));
                st->selectedObjectId = 0;
                st->statusBannerUtf8 = "Objeto eliminado";
                UpdateWindowTitle(st);
                InvalidateViews(st);
                return 0;
            }
        }
        break;
    }
    case WM_TIMER: {
        if (!st) break;
        if (wp == kTimerIdDraftAutosave) {
            AutosaveSessionDraft(st);
            return 0;
        }
        if (wp == kTimerIdGif) {
            st->animationTick++;
            InvalidateViewportOnly(st);
            return 0;
        }
        if (wp == kTimerIdPomodoro) {
            if (st->studyTimerRunning) {
                const ULONGLONG nowMs = GetTickCount64();
                if (st->lastStudyClockMs == 0) {
                    st->lastStudyClockMs = nowMs;
                } else if (nowMs >= st->lastStudyClockMs + 1000ull) {
                    const ULONGLONG elapsedSec = (nowMs - st->lastStudyClockMs) / 1000ull;
                    st->uiPrefs.totalStudySeconds += elapsedSec;
                    st->lastStudyClockMs += elapsedSec * 1000ull;
                }
            }
            if (st->pomodoro.running) {
                std::uint64_t addedPomoSec = 0;
                bool phaseChanged = false;
                if (st->pomodoro.Tick(GetTickCount64(), addedPomoSec, &phaseChanged)) {
                    st->uiPrefs.totalStudySeconds += addedPomoSec;
                    if (phaseChanged) {
                        st->statusBannerUtf8 = st->pomodoro.inBreakPhase
                            ? ("Pomodoro completado (#" + std::to_string(st->pomodoro.completedCycles) + ") \xE2\x80\x94 tiempo de pausa")
                            : "Pausa finalizada \xE2\x80\x94 nuevo bloque de foco";
                        if (st->pomodoro.inBreakPhase && st->focusMode) {
                            st->focusMode = false;
                            LayoutMainChildren(st);
                        }
                    }
                    InvalidateViewportOnly(st);
                    InvalidateStatusOnly(st);
                }
            }
            SyncDynamicTimers(st);
            return 0;
        }
        if (wp == kTimerIdVideo) {
            bool anyPlaying = false;
            if (st->videoPlayer.IsPlaying()) {
                anyPlaying = true;
                if (st->videoPlayer.TickAndDecodeFrame()) {
                    InvalidateViewportOnly(st);
                }
                if (!st->videoPlayer.IsPlaying()) {
                    st->statusBannerUtf8 = "Reproducci\xC3\xB3n de video finalizada";
                    InvalidateViewportOnly(st);
                    InvalidateStatusOnly(st);
                }
            }
            auto& yt = st->parity.Sesion().youtubeSession;
            if (yt.IsPlaying()) {
                anyPlaying = true;
                if (yt.TickMediaDecode()) {
                    if (st->hwndInspector && IsWindowVisible(st->hwndInspector)) {
                        InvalidateRect(st->hwndInspector, nullptr, FALSE);
                    }
                }
                if (!yt.IsPlaying()) {
                    st->statusBannerUtf8 = "Reproducci\xC3\xB3n de video de estudio finalizada";
                    if (st->hwndInspector && IsWindowVisible(st->hwndInspector)) {
                        InvalidateRect(st->hwndInspector, nullptr, FALSE);
                    }
                    InvalidateStatusOnly(st);
                }
            }
            if (!anyPlaying || (!st->videoPlayer.IsPlaying() && !yt.IsPlaying())) {
                SyncDynamicTimers(st);
            }
            return 0;
        }
        if (wp == kTimerIdAutoSync) {
            if (st->uiPrefs.autoSyncEnabled && !st->uiPrefs.autoSyncFolderUtf8.empty()) {
                if (st->uiPrefs.autoSyncEncrypted && st->autoSyncPassphraseUtf8.empty()) {
                    KillTimer(hwnd, kTimerIdAutoSync);
                    st->timerSyncActive = false;
                    st->statusBannerUtf8 = "Reanude la sincronizaci\xC3\xB3n cifrada con su frase de cifrado";
                    InvalidateRect(hwnd, nullptr, FALSE);
                    return 0;
                }
                SelectiveSyncFilter flt{};
                flt.encryptPassphraseUtf8 = st->autoSyncPassphraseUtf8;
                const auto rep = LocalFirstSyncEngine::SynchronizeDirectories(
                    StudioProfileStore::DefaultProfileRootDir(),
                    Utf8ToWide(st->uiPrefs.autoSyncFolderUtf8),
                    FolderSyncMode::MergeLossless, flt);
                if (!rep.ok) {
                    st->statusBannerUtf8 = rep.diagnosticUtf8;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
            } else {
                SyncDynamicTimers(st);
            }
            return 0;
        }
        if (wp == kTimerIdReplay && st->replayActive) {
            if (st->audioSession.IsPlaying() && st->audioSession.DurationMs() > 0) {
                st->replayCursorMs = st->audioSession.GetHardwarePlaybackCursorMs();
            } else {
                st->replayCursorMs += 45;
                st->audioSession.AdvancePlaybackMs(45);
            }
            if (st->replayCursorMs >= st->replayMaxMs) {
                st->replayActive = false;
                KillTimer(hwnd, kTimerIdReplay);
                st->audioSession.StopAudioPlayback();
                st->statusBannerUtf8 = "Ink Replay completado";
            } else {
                st->statusBannerUtf8 = "Ink Replay: " + std::to_string(st->replayCursorMs) + " / " + std::to_string(st->replayMaxMs) + " ms";
            }
            InvalidateViewportOnly(st);
            InvalidateStatusOnly(st);
            return 0;
        }
        break;
    }
    case WM_APP_CASIO_INBOX_READY:
        if (st) PollCasioIpcInbox(st);
        return 0;
    case WM_APP_HTML_SNAPSHOT_READY: {
        std::unique_ptr<HtmlSnapshotPayload> payload(reinterpret_cast<HtmlSnapshotPayload*>(lp));
        if (st && payload && !payload->pngBytes.empty()) {
            const ObjectTarget tgt{ payload->isCanvas, payload->pageIndex };
            if (AnnotationObject* obj = CanvasManip::FindObjectMut(st->doc, tgt, payload->objectId)) {
                if (obj->kind == ObjectKind::HtmlEmbed) {
                    obj->htmlSnapshotPngBytes = std::move(payload->pngBytes);
                    st->doc.BumpRevision();
                    InvalidateViewportOnly(st);
                }
            }
        }
        return 0;
    }
    case WM_APP_ASYNC_JOB_DONE: {
        std::unique_ptr<AsyncJobUiCallbackPayload> payload(reinterpret_cast<AsyncJobUiCallbackPayload*>(lp));
        if (st && payload && payload->applyOnUiThread) {
            payload->applyOnUiThread();
        }
        return 0;
    }
    case WM_APP_ASYNC_PAGE_READY:
        if (st) InvalidateViews(st);
        return 0;
    case WM_APP_TAKE_SCREENSHOT: {
        if (st && st->testDpiCycleCli) {
            RECT origRc{};
            GetWindowRect(hwnd, &origRc);
            const int origW = (std::max)(800, static_cast<int>(origRc.right - origRc.left));
            const int origH = (std::max)(600, static_cast<int>(origRc.bottom - origRc.top));
            struct DpiStep { UINT dpi; int w; int h; };
            const DpiStep steps[3] = {
                { 144u, origW + 120, origH + 80 },
                { 192u, origW + 240, origH + 140 },
                { 96u,  origW,       origH }
            };
            bool ok = true;
            for (const auto& step : steps) {
                RECT sug{ origRc.left, origRc.top, origRc.left + step.w, origRc.top + step.h };
                SendMessageW(hwnd, WM_DPICHANGED, MAKEWPARAM(step.dpi, step.dpi), reinterpret_cast<LPARAM>(&sug));
                if (st->currentDpi != step.dpi) ok = false;
                RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
                if (st->hwndSidebar && IsWindowVisible(st->hwndSidebar)) RedrawWindow(st->hwndSidebar, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
                if (st->hwndInspector && IsWindowVisible(st->hwndInspector)) RedrawWindow(st->hwndInspector, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
                if (st->hwndViewport && IsWindowVisible(st->hwndViewport)) RedrawWindow(st->hwndViewport, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
            }
            if (!ok || st->dpiCycleTransitions < 3 || st->currentDpi != 96u || !st->hUiFont || !st->hUiBoldFont) {
                DestroyWindow(hwnd);
                PostQuitMessage(2);
                return 0;
            }
            if (st->showcaseMediaCli && st->hwndViewport) {
                RECT vpRc{};
                GetClientRect(st->hwndViewport, &vpRc);
                const double zx = (static_cast<double>((std::max)(360L, vpRc.right - vpRc.left)) - 44.0) / 832.0;
                const double zy = (static_cast<double>((std::max)(280L, vpRc.bottom - vpRc.top)) - 40.0) / 530.0;
                st->camera.zoom = std::clamp((std::min)(zx, zy), 0.65, 1.35);
            }
        }
        if (st && !st->screenshotOutPath.empty()) {
            auto ensureThumb = [&](std::size_t p) {
                if (p >= st->doc.Pages().size()) return;
                const auto& pg = st->doc.Pages()[p];
                if (!pg.hasPdfSource || pg.sourcePdfPathUtf8.empty()) return;
                const PageCacheKey tkey = PageRenderCache::MakeKey(pg, 160);
                RasterImageBgra32 img;
                if (st->pageCache.TryGet(tkey, img)) return;
                NormalizedCropRect c = pg.crop;
                c.Clamp();
                if (WinRtPdfRenderer::RenderPageToBgra32(Utf8ToWide(pg.sourcePdfPathUtf8), pg.sourcePageIndex0,
                        tkey.widthBucketPx, tkey.rotationDeg, c, img, nullptr, nullptr)) {
                    st->pageCache.PutDirect(tkey, img);
                }
            };
            const std::size_t topCount = (std::min<std::size_t>)(st->doc.Pages().size(), 7u);
            for (std::size_t p = 0; p < topCount; ++p) ensureThumb(p);
            const std::size_t firstThumb = st->activePageIndex > 2 ? st->activePageIndex - 2 : 0;
            const std::size_t endThumb = (std::min)(st->doc.Pages().size(), firstThumb + 6);
            for (std::size_t p = firstThumb; p < endThumb; ++p) ensureThumb(p);
            if (st->hwndSidebar && IsWindowVisible(st->hwndSidebar)) RedrawWindow(st->hwndSidebar, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
            if (st->hwndInspector && IsWindowVisible(st->hwndInspector)) RedrawWindow(st->hwndInspector, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
            CaptureStudioCombinedToPng(st, st->screenshotOutPath);
            if (st->smokeTestMode || !st->screenshotOutPath.empty()) PostMessageW(hwnd, WM_CLOSE, 0, 0);
        } else if (st && st->smokeTestMode) {
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
        }
        return 0;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        if (st) PaintRibbonAndStatus(st, hdc);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_DESTROY:
        KillTimer(hwnd, kTimerIdReplay);
        KillTimer(hwnd, kTimerIdGif);
        KillTimer(hwnd, kTimerIdPomodoro);
        KillTimer(hwnd, kTimerIdVideo);
        KillTimer(hwnd, kTimerIdAutoSync);
        KillTimer(hwnd, kTimerIdDraftAutosave);
        if (st) {
            if (st->mcpShutdownEvent) {
                SetEvent(st->mcpShutdownEvent);
            }
            if (st->mcpPipeServer) {
                st->mcpPipeServer->Stop();
                st->mcpPipeServer.reset();
            }
            if (st->mcpShutdownEvent) {
                CloseHandle(st->mcpShutdownEvent);
                st->mcpShutdownEvent = nullptr;
            }
            st->parity.Sesion().trabajos.DetenerYEsperar();
            StopCasioInboxWatcher(st);
            st->videoPlayer.Stop();
            st->tutorPanel.Close();
            st->htmlHost.Shutdown();
            CommitInlineTextEdit(st, true);
            st->speechSynth.Shutdown();
            st->airDropServer.Stop();
            st->whiteboardInbox.Stop();
            st->lanServer.Stop();
            PersistStudioProfileNow(st);
            if (st->audioSession.IsContinuousRecording()) st->audioSession.StopContinuousMicRecording();
            st->audioSession.StopAudioPlayback();
            st->projectorWnd.Close();
            st->pageCache.Shutdown();
            WinRtPdfRenderer::ClearOpenDocumentCache();
            st->vitralCompositor.Shutdown();
            st->vitralWetInkEnabled = false;
            st->renderer.DiscardDeviceResources();
            if (st->hUiFont)      { DeleteObject(st->hUiFont);      st->hUiFont = nullptr; }
            if (st->hUiBoldFont)  { DeleteObject(st->hUiBoldFont);  st->hUiBoldFont = nullptr; }
            if (st->hUiSmallFont) { DeleteObject(st->hUiSmallFont); st->hUiSmallFont = nullptr; }
            if (st->hUiTitleFont) { DeleteObject(st->hUiTitleFont); st->hUiTitleFont = nullptr; }
            if (st->hSearchBgBrush) { DeleteObject(st->hSearchBgBrush); st->hSearchBgBrush = nullptr; }
            if (st->hTopBufBmp) { DeleteObject(st->hTopBufBmp); st->hTopBufBmp = nullptr; }
            if (st->hTopBufDc)  { DeleteDC(st->hTopBufDc);      st->hTopBufDc = nullptr; }
            if (st->hBotBufBmp) { DeleteObject(st->hBotBufBmp); st->hBotBufBmp = nullptr; }
            if (st->hBotBufDc)  { DeleteDC(st->hBotBufDc);      st->hBotBufDc = nullptr; }
        }
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void ParseCliArgs(StudioAppState* st, std::wstring& outOpenPath, std::string& outMode) {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return;
    for (int i = 1; i < argc; ++i) {
        const std::wstring arg = argv[i];
        if (arg == L"--open" && i + 1 < argc) {
            outOpenPath = argv[++i];
        } else if (arg == L"--profile-dir" && i + 1 < argc) {
            ++i;
        } else if (arg == L"--page" && i + 1 < argc) {
            st->initialPage1Based = (std::max)(1, _wtoi(argv[++i]));
        } else if (arg == L"--mode" && i + 1 < argc) {
            const std::wstring m = argv[++i];
            if (m == L"canvas") outMode = "canvas";
            else if (m == L"pdf" || m == L"paginated") outMode = "pdf";
        } else if (arg == L"--background-gui") {
            st->backgroundStealth = true;
            st->noProfileWrite = true;
        } else if (arg == L"--mcp-pipe" && i + 1 < argc) {
            st->mcpPipeNameUtf8 = WideToUtf8(argv[++i]);
        } else if (arg == L"--no-profile-write") {
            st->noProfileWrite = true;
        } else if (arg == L"--width" && i + 1 < argc) {
            st->cliWinWidth = std::clamp(_wtoi(argv[++i]), 480, 3840);
        } else if (arg == L"--height" && i + 1 < argc) {
            st->cliWinHeight = std::clamp(_wtoi(argv[++i]), 360, 2160);
        } else if (arg == L"--calc-card" && i + 1 < argc) {
            st->cliCalcCardSpec = WideToUtf8(argv[++i]);
        } else if (arg == L"--calc-panel") {
            st->cliShowCalcPanel = true;
        } else if (arg == L"--showcase-stem") {
            st->showcaseStemCli = true;
            outMode = "canvas";
        } else if (arg == L"--showcase-media") {
            st->showcaseMediaCli = true;
            outMode = "canvas";
        } else if (arg == L"--screenshot-out" && i + 1 < argc) {
            st->screenshotOutPath = argv[++i];
        } else if (arg == L"--smoke-test") {
            st->smokeTestMode = true;
        } else if (arg == L"--test-dpi-cycle") {
            st->testDpiCycleCli = true;
            st->smokeTestMode = true;
        } else if (arg == L"--theme" && i + 1 < argc) {
            const std::wstring t = argv[++i];
            if (t == L"dark") {
                st->glassSettings.mode = UiGlass::AppearanceMode::Dark;
                st->glassSettings.increaseContrast = false;
                st->glassSettings.reduceTransparency = false;
            } else if (t == L"high-contrast" || t == L"hc") {
                st->glassSettings.mode = UiGlass::AppearanceMode::HighContrast;
                st->glassSettings.increaseContrast = true;
                st->glassSettings.reduceTransparency = true;
            } else {
                st->glassSettings.mode = UiGlass::AppearanceMode::Light;
                st->glassSettings.increaseContrast = false;
                st->glassSettings.reduceTransparency = false;
            }
        } else if (arg == L"--glass-opacity" && i + 1 < argc) {
            st->glassSettings.userOpacitySlider = std::clamp(static_cast<float>(_wtof(argv[++i])), 0.0f, 1.0f);
            st->glassSettings.reduceTransparency = false;
        } else if (arg == L"--inspector" && i + 1 < argc) {
            const std::wstring tab = argv[++i];
            if (tab == L"ink") { st->inspectorVisible = true; st->inspectorTab = 0; }
            else if (tab == L"vault") { st->inspectorVisible = true; st->inspectorTab = 1; }
            else if (tab == L"stem") { st->inspectorVisible = true; st->inspectorTab = 2; }
            else if (tab == L"ai") { st->inspectorVisible = true; st->inspectorTab = 3; }
            else if (tab == L"a11y") { st->inspectorVisible = true; st->inspectorTab = 4; }
            else if (tab == L"layers" || tab == L"academic") { st->inspectorVisible = true; st->inspectorTab = 5; }
            else if (tab == L"off") { st->inspectorVisible = false; }
        } else if (arg == L"--appearance-popover") {
            st->appearancePopoverOpen = true;
        } else if (arg == L"--search-open") {
            st->searchVisible = true;
        } else if (arg == L"--tec-digital-preview" && i + 1 < argc) {
            st->cliTecPreviewSection = std::clamp(_wtoi(argv[++i]), 0, 6);
        } else if (arg == L"--tec-subview" && i + 1 < argc) {
            st->cliTecPreviewSubView = std::clamp(_wtoi(argv[++i]), 0, 4);
        } else if (arg == L"--tec-inner-tab" && i + 1 < argc) {
            st->cliTecPreviewInnerTab = std::clamp(_wtoi(argv[++i]), 0, 9);
        }
    }
    LocalFree(argv);
}

std::vector<std::uint8_t> BuildShowcaseAnimatedGifBytes() {
    std::vector<std::uint8_t> out;
    Microsoft::WRL::ComPtr<IWICImagingFactory> fac;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&fac)))) return out;
    Microsoft::WRL::ComPtr<IStream> memStream;
    if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &memStream))) return out;
    Microsoft::WRL::ComPtr<IWICBitmapEncoder> enc;
    if (FAILED(fac->CreateEncoder(GUID_ContainerFormatGif, nullptr, &enc))) return out;
    if (FAILED(enc->Initialize(memStream.Get(), WICBitmapEncoderNoCache))) return out;

    const UINT gw = 160, gh = 110;
    for (int f = 0; f < 2; ++f) {
        std::vector<std::uint8_t> px(static_cast<std::size_t>(gw) * gh * 4u);
        for (UINT y = 0; y < gh; ++y) {
            for (UINT x = 0; x < gw; ++x) {
                const double wave = std::sin(static_cast<double>(x) * 0.08 + f * 1.4) * 28.0 + gh * 0.5;
                const bool onWave = std::abs(static_cast<double>(y) - wave) < 5.0;
                const std::size_t idx = (static_cast<std::size_t>(y) * gw + x) * 4u;
                px[idx + 0] = onWave ? (f == 0 ? 250 : 120) : 42;
                px[idx + 1] = onWave ? (f == 0 ? 185 : 235) : 28;
                px[idx + 2] = onWave ? (f == 0 ? 56  : 90)  : 20;
                px[idx + 3] = 255;
            }
        }
        Microsoft::WRL::ComPtr<IWICBitmap> srcBmp;
        if (FAILED(fac->CreateBitmapFromMemory(gw, gh, GUID_WICPixelFormat32bppBGRA, gw * 4u, static_cast<UINT>(px.size()), px.data(), &srcBmp))) return out;
        Microsoft::WRL::ComPtr<IWICPalette> pal;
        if (FAILED(fac->CreatePalette(&pal))) return out;
        if (FAILED(pal->InitializeFromBitmap(srcBmp.Get(), 256, FALSE))) return out;
        Microsoft::WRL::ComPtr<IWICFormatConverter> conv;
        if (FAILED(fac->CreateFormatConverter(&conv))) return out;
        if (FAILED(conv->Initialize(srcBmp.Get(), GUID_WICPixelFormat8bppIndexed, WICBitmapDitherTypeNone, pal.Get(), 0.0, WICBitmapPaletteTypeCustom))) return out;

        Microsoft::WRL::ComPtr<IWICBitmapFrameEncode> frame;
        if (FAILED(enc->CreateNewFrame(&frame, nullptr))) return out;
        if (FAILED(frame->Initialize(nullptr))) return out;
        frame->SetSize(gw, gh);
        WICPixelFormatGUID pf = GUID_WICPixelFormat8bppIndexed;
        frame->SetPixelFormat(&pf);
        frame->SetPalette(pal.Get());
        Microsoft::WRL::ComPtr<IWICMetadataQueryWriter> mw;
        if (SUCCEEDED(frame->GetMetadataQueryWriter(&mw)) && mw) {
            PROPVARIANT pv{};
            PropVariantInit(&pv);
            pv.vt = VT_UI2;
            pv.uiVal = 20; // 200 ms real GIF frame delay
            mw->SetMetadataByName(L"/grctlext/Delay", &pv);
            PropVariantClear(&pv);
        }
        if (FAILED(frame->WriteSource(conv.Get(), nullptr))) return out;
        if (FAILED(frame->Commit())) return out;
    }
    if (FAILED(enc->Commit())) return out;
    HGLOBAL hMem = nullptr;
    if (SUCCEEDED(GetHGlobalFromStream(memStream.Get(), &hMem)) && hMem) {
        const SIZE_T sz = GlobalSize(hMem);
        if (const void* ptr = GlobalLock(hMem)) {
            out.assign(static_cast<const std::uint8_t*>(ptr), static_cast<const std::uint8_t*>(ptr) + sz);
            GlobalUnlock(hMem);
        }
    }
    return out;
}

void PopulateMediaShowcaseScene(StudioAppState* st) {
    if (!st) return;
    st->doc.ResetToBlank(DocumentMode::InfiniteCanvas);
    st->doc.SetCanvasBackground(PaperPattern::Dots);
    st->doc.SetTitle("Multimedia Enriquecida \xC2\xB7 CuadernU");

    // 1. Interactive LinkCard (top-left)
    {
        AnnotationObject lk{};
        lk.kind = ObjectKind::LinkCard;
        lk.layerId = st->doc.ActiveLayerId();
        lk.bounds = { 36.0, 32.0, 360.0, 92.0 };
        lk.linkTitleUtf8 = "Calculadora Gr\xC3\xA1""fica Desmos (Interactiva)";
        lk.linkUrlUtf8 = "https://www.desmos.com/calculator";
        lk.linkDescriptionUtf8 = "Abrir simulador de funciones 2D/3D (esquema https:// verificado)";
        lk.linkTargetPageIndex = -1;
        st->doc.AddCanvasObject(std::move(lk));
    }

    // 2. Real multi-frame animated GIF89a (bottom-left)
    {
        std::vector<std::uint8_t> gifBytes = BuildShowcaseAnimatedGifBytes();
        AnnotationObject gif{};
        gif.kind = ObjectKind::Image;
        gif.layerId = st->doc.ActiveLayerId();
        gif.bounds = { 36.0, 148.0, 360.0, 232.0 };
        gif.captionUtf8 = "Onda Arm\xC3\xB3nica (GIF89a \xC2\xB7 Delay 200ms)";
        gif.gifFrameCount = 2;
        gif.gifAvgDelayMs = 200;
        gif.imagePixelW = 160;
        gif.imagePixelH = 110;
        gif.pngBytes = std::move(gifBytes);
        st->doc.AddCanvasObject(std::move(gif));
    }

    // 3. Real Media Foundation VideoClip with synthesized MP4 & extracted poster (top-right)
    {
        wchar_t tmp[MAX_PATH]{};
        GetTempPathW(MAX_PATH, tmp);
        const std::wstring mp4Path = (std::filesystem::path(tmp) / L"CuadernU_showcase_demo.mp4").wstring();
        std::string vErr;
        WriteSyntheticTestVideoFile(mp4Path, 320, 180, 15, 22, &vErr);
        RasterImageBgra32 posterBgra;
        std::vector<std::uint8_t> posterPng;
        std::uint64_t durMs = 1500;
        int vw = 320, vh = 180;
        ExtractVideoPosterAndMetadata(mp4Path, posterBgra, posterPng, durMs, vw, vh, &vErr);

        AnnotationObject vid{};
        vid.kind = ObjectKind::VideoClip;
        vid.layerId = st->doc.ActiveLayerId();
        vid.bounds = { 424.0, 32.0, 380.0, 214.0 };
        vid.captionUtf8 = "Experimento Osciloscopio RC";
        vid.videoSourcePathUtf8 = WideToUtf8(mp4Path);
        vid.videoDurationMs = durMs;
        vid.videoPosterPngBytes = std::move(posterPng);
        vid.imagePixelW = vw;
        vid.imagePixelH = vh;
        st->doc.AddCanvasObject(std::move(vid));
    }

    // 4. Real HtmlEmbed block (bottom-right, offline sandboxed + pre-rendered frozen PNG preview)
    {
        std::vector<std::uint8_t> htmlSnapPng;
        {
            const UINT sw = 360, sh = 196;
            std::vector<std::uint8_t> bgra(static_cast<std::size_t>(sw) * sh * 4u);
            for (UINT y = 0; y < sh; ++y) {
                for (UINT x = 0; x < sw; ++x) {
                    const bool grid = ((x % 36u == 0u) || (y % 32u == 0u));
                    const bool axis = (y == sh / 2u) || (x == 28u);
                    const double t = static_cast<double>(x - 28) / 28.0;
                    const double w1 = sh * 0.5 - std::sin(t * 1.15) * 56.0;
                    const double w2 = sh * 0.5 - std::cos(t * 0.65) * 34.0;
                    const bool on1 = (x >= 28u && x < sw - 14u && std::abs(static_cast<double>(y) - w1) < 2.6);
                    const bool on2 = (x >= 28u && x < sw - 14u && std::abs(static_cast<double>(y) - w2) < 2.0);
                    const std::size_t idx = (static_cast<std::size_t>(y) * sw + x) * 4u;
                    if (on1) { bgra[idx + 0] = 246; bgra[idx + 1] = 178; bgra[idx + 2] = 46; }       // Cyan-blue curve
                    else if (on2) { bgra[idx + 0] = 148; bgra[idx + 1] = 224; bgra[idx + 2] = 74; } // Emerald curve
                    else if (axis) { bgra[idx + 0] = 108; bgra[idx + 1] = 122; bgra[idx + 2] = 148; }
                    else if (grid) { bgra[idx + 0] = 44; bgra[idx + 1] = 50; bgra[idx + 2] = 64; }
                    else { bgra[idx + 0] = 26; bgra[idx + 1] = 30; bgra[idx + 2] = 40; }
                    bgra[idx + 3] = 255;
                }
            }
            Microsoft::WRL::ComPtr<IWICImagingFactory> fac;
            Microsoft::WRL::ComPtr<IStream> ms;
            Microsoft::WRL::ComPtr<IWICBitmapEncoder> enc;
            Microsoft::WRL::ComPtr<IWICBitmapFrameEncode> frm;
            if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&fac))) &&
                SUCCEEDED(CreateStreamOnHGlobal(nullptr, TRUE, &ms)) &&
                SUCCEEDED(fac->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc)) &&
                SUCCEEDED(enc->Initialize(ms.Get(), WICBitmapEncoderNoCache)) &&
                SUCCEEDED(enc->CreateNewFrame(&frm, nullptr)) &&
                SUCCEEDED(frm->Initialize(nullptr)) &&
                SUCCEEDED(frm->SetSize(sw, sh))) {
                WICPixelFormatGUID pf = GUID_WICPixelFormat32bppBGRA;
                if (SUCCEEDED(frm->SetPixelFormat(&pf)) &&
                    SUCCEEDED(frm->WritePixels(sh, sw * 4u, static_cast<UINT>(bgra.size()), bgra.data())) &&
                    SUCCEEDED(frm->Commit()) && SUCCEEDED(enc->Commit())) {
                    STATSTG stg{};
                    if (SUCCEEDED(ms->Stat(&stg, STATFLAG_NONAME)) && stg.cbSize.QuadPart > 0) {
                        htmlSnapPng.resize(static_cast<std::size_t>(stg.cbSize.QuadPart));
                        LARGE_INTEGER z{}; ms->Seek(z, STREAM_SEEK_SET, nullptr);
                        ULONG got = 0; ms->Read(htmlSnapPng.data(), static_cast<ULONG>(htmlSnapPng.size()), &got);
                        htmlSnapPng.resize(got);
                    }
                }
            }
        }
        AnnotationObject html{};
        html.kind = ObjectKind::HtmlEmbed;
        html.layerId = st->doc.ActiveLayerId();
        html.bounds = { 424.0, 268.0, 380.0, 226.0 };
        html.htmlTitleUtf8 = "Simulaci\xC3\xB3n HTML5 Canvas \xC2\xB7 Onda Senoidal";
        html.htmlSourceUtf8 = ClosureDialogs::DefaultAnimatedWaveHtmlTemplate();
        html.htmlSnapshotPngBytes = std::move(htmlSnapPng);
        html.htmlAllowNetwork = false;
        html.htmlInteractive = false;
        st->doc.AddCanvasObject(std::move(html));
    }

    // 5. TextBox with safe clickable inline URLs (underlined WCAG AA/AAA blue + Ctrl+Click)
    {
        AnnotationObject note{};
        note.kind = ObjectKind::TextBox;
        note.layerId = st->doc.ActiveLayerId();
        note.bounds = { 36.0, 396.0, 360.0, 96.0 };
        note.textUtf8 = "Enlaces clicables en texto (Ctrl+Clic):\nGuia: https://www.desmos.com/calculator\nClase: https://www.youtube.com/watch?v=fNk_zzaMoSs";
        note.strokeColor = DocColor::RGBA(24, 30, 42, 255);
        note.fillColor = DocColor::RGBA(248, 250, 254, 245);
        note.fontSizePt = 11.5;
        st->doc.AddCanvasObject(std::move(note));
    }

    RECT vpRc{};
    if (st->hwndViewport) GetClientRect(st->hwndViewport, &vpRc);
    const double vpW = static_cast<double>((std::max)(400L, vpRc.right - vpRc.left));
    const double vpH = static_cast<double>((std::max)(300L, vpRc.bottom - vpRc.top));
    const double zx = (vpW - 44.0) / 832.0;
    const double zy = (vpH - 40.0) / 530.0;
    st->camera.zoom = std::clamp((std::min)(zx, zy), 0.65, 2.0);
    st->camera.panX = -16.0;
    st->camera.panY = -12.0;
    st->statusBannerUtf8 = "Multimedia en Lienzo: Enlace + GIF animado + Video nativo + HTML5 interactivo (0% GPU)";
}

} // namespace DocStudio::App

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int nCmdShow) {
    using namespace DocStudio::App;
    if (HMODULE hUser32 = GetModuleHandleW(L"user32.dll")) {
        using SetDpiCtxFn = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
        auto pSetDpiCtx = reinterpret_cast<SetDpiCtxFn>(GetProcAddress(hUser32, "SetProcessDpiAwarenessContext"));
        if (!pSetDpiCtx || !pSetDpiCtx(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)) {
            SetProcessDPIAware();
        }
    } else {
        SetProcessDPIAware();
    }
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    RoInitialize(RO_INIT_SINGLETHREADED);

    ULONG_PTR gdiplusToken = 0;
    Gdiplus::GdiplusStartupInput gdiplusIn{};
    Gdiplus::GdiplusStartup(&gdiplusToken, &gdiplusIn, nullptr);

    // Unified CuadernU Native MCP Server CLI Modes (--mcp-stdio / --mcp-http / --gn-status)
    {
        int preArgc = 0;
        LPWSTR* preArgv = CommandLineToArgvW(GetCommandLineW(), &preArgc);
        bool runMcpStdio = false;
        bool runMcpHttp = false;
        bool runGnStatus = false;
        Mcp::McpServerOptions mcpOpts{};
        if (preArgv) {
            for (int i = 1; i < preArgc; ++i) {
                const std::wstring a = preArgv[i];
                if (a == L"--mcp-stdio") runMcpStdio = true;
                else if (a == L"--mcp-http") runMcpHttp = true;
                else if (a == L"--gn-status") runGnStatus = true;
                else if (a == L"--profile-dir" && i + 1 < preArgc) mcpOpts.profileDirW = preArgv[++i];
                else if (a == L"--sandbox") mcpOpts.sandboxMode = true;
                else if (a == L"--readonly-tec") mcpOpts.readonlyTec = true;
                else if (a == L"--no-profile-write") mcpOpts.noProfileWrite = true;
                else if (a == L"--port" && i + 1 < preArgc) {
                    mcpOpts.httpPort = static_cast<std::uint16_t>(std::clamp(_wtoi(preArgv[++i]), 1024, 65535));
                }
            }
            LocalFree(preArgv);
        }
        if (runMcpStdio || runMcpHttp || runGnStatus) {
            if (!mcpOpts.profileDirW.empty()) {
                StudioProfileStore::SetProfileRootOverride(mcpOpts.profileDirW);
                UiGlass::glassSettingsIniOverride =
                    (std::filesystem::path(StudioProfileStore::DefaultProfileRootDir()) / L"translucent_settings.ini").wstring();
            }
            int rc = 0;
            {
                Mcp::McpServer server(std::move(mcpOpts));
                if (StudioProfileStore::HasProfileRootOverride()) {
                    UiGlass::glassSettingsIniOverride =
                        (std::filesystem::path(server.Context().EffectiveProfileRootW()) / L"translucent_settings.ini").wstring();
                }
                if (runMcpStdio) {
                    rc = server.RunStdio();
                } else if (runMcpHttp) {
                    std::string bearer = Mcp::McpGuiPipeServer::ReadAuthTokenFromStdinPipe();
                    if (bearer.empty()) {
                        bearer = Mcp::GenerateTokenHex192();
                        std::cerr << "CuadernU MCP HTTP bearer token (ephemeral): " << bearer << "\n" << std::flush;
                    }
                    const std::uint16_t port = server.Context().Options().httpPort ? server.Context().Options().httpPort : 38417;
                    rc = server.RunHttp(port, bearer);
                } else {
                    const std::string statusResp = server.HandleJsonRpcLine(
                        R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"cuadernu_notebook_status","arguments":{}}})");
                    std::cout << statusResp << "\n" << std::flush;
                }
            }
            if (gdiplusToken) Gdiplus::GdiplusShutdown(gdiplusToken);
            RoUninitialize();
            CoUninitialize();
            return rc;
        }
    }

    INITCOMMONCONTROLSEX icc{ sizeof(icc), ICC_WIN95_CLASSES };
    InitCommonControlsEx(&icc);

    auto registerCls = [&](const wchar_t* name, WNDPROC proc, HCURSOR cur, bool withDblClk = false, bool withIcon = false) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.style = withDblClk ? CS_DBLCLKS : 0;
        wc.lpfnWndProc = proc;
        wc.hInstance = hInst;
        wc.hCursor = cur;
        if (withIcon) {
            wc.hIcon = LoadIconW(hInst, MAKEINTRESOURCEW(101));
            wc.hIconSm = static_cast<HICON>(LoadImageW(hInst, MAKEINTRESOURCEW(101), IMAGE_ICON, 16, 16, LR_DEFAULTCOLOR));
        }
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
        wc.lpszClassName = name;
        RegisterClassExW(&wc);
    };
    registerCls(kMainClassName, MainWndProc, LoadCursorW(nullptr, IDC_ARROW), false, true);
    registerCls(kViewportClassName, ViewportWndProc, LoadCursorW(nullptr, IDC_CROSS), true, false);
    registerCls(kSidebarClassName, SidebarWndProc, LoadCursorW(nullptr, IDC_ARROW));
    registerCls(kInspectorClassName, InspectorWndProc, LoadCursorW(nullptr, IDC_ARROW));
    registerCls(kCalcPanelClassName, CalcPanelWndProc, LoadCursorW(nullptr, IDC_ARROW));
    registerCls(kQuickPhotoClassName, QuickPhotoTrayWndProc, LoadCursorW(nullptr, IDC_ARROW));
    registerCls(kPromptClassName, PromptWndProc, LoadCursorW(nullptr, IDC_ARROW));

    {
        auto st = std::make_unique<StudioAppState>();
        st->flexcilOverlay.SetPopupNoteVisible(false);
        st->flexcilOverlay.SetGestureModeActive(false);
        // Collect UTF-8 CLI args for unified cross-platform workflow dispatch
        std::vector<std::string> cliArgsUtf8;
        {
            int argcW = 0;
            LPWSTR* argvW = CommandLineToArgvW(GetCommandLineW(), &argcW);
            if (argvW) {
                for (int i = 1; i < argcW; ++i) {
                    cliArgsUtf8.push_back(WideToUtf8(argvW[i]));
                }
                LocalFree(argvW);
            }
        }
        const CliDispatch::StudioCliOptions cliOpts = CliDispatch::ParseArgsUtf8(cliArgsUtf8);
        if (cliOpts.invalidProfileDir ||
            (!cliOpts.profileDirUtf8.empty() &&
             !StudioProfileStore::SetProfileRootOverride(Utf8ToWide(cliOpts.profileDirUtf8)))) {
            OutputDebugStringW(L"CuadernU: --profile-dir requiere una ruta absoluta de directorio accesible.\n");
            st.reset();
            if (gdiplusToken) Gdiplus::GdiplusShutdown(gdiplusToken);
            RoUninitialize();
            CoUninitialize();
            return 2;
        }
        if (!cliOpts.profileDirUtf8.empty()) {
            UiGlass::glassSettingsIniOverride =
                (std::filesystem::path(StudioProfileStore::DefaultProfileRootDir()) / L"translucent_settings.ini").wstring();
        }
        UiGlass::LoadGlassSettings(st->glassSettings);

        std::wstring initialOpen;
        std::string initialMode;
        ParseCliArgs(st.get(), initialOpen, initialMode);

        // Execute extended batch/workflow/academic/audio/crypto/LAN CLI commands first
        if (cliOpts.HasAnyExtendedWorkflow() ||
            (!cliOpts.openPathUtf8.empty() && !cliOpts.decryptPassUtf8.empty())) {
            const auto disp = CliDispatch::ExecuteWorkflow(cliOpts, st->doc, st->audioSession);
            if (!disp.statusBannerUtf8.empty()) {
                st->statusBannerUtf8 = disp.statusBannerUtf8;
            }
            if (disp.exitImmediately) {
                st.reset();
                if (gdiplusToken) Gdiplus::GdiplusShutdown(gdiplusToken);
                RoUninitialize();
                CoUninitialize();
                return disp.exitCode;
            }
        }

        if (initialMode == "canvas" && st->doc.Mode() != DocumentMode::InfiniteCanvas) {
            st->doc.ResetToBlank(DocumentMode::InfiniteCanvas);
            st->doc.SetCanvasBackground(PaperPattern::Grid);
            st->doc.SetTitle("Lienzo Infinito");
        }

        UINT sysDpi = 96u;
        if (HMODULE hU32 = GetModuleHandleW(L"user32.dll")) {
            using GetDpiSysFn = UINT(WINAPI*)();
            if (auto fn = reinterpret_cast<GetDpiSysFn>(GetProcAddress(hU32, "GetDpiForSystem"))) {
                const UINT d = fn();
                if (d >= 72u && d <= 480u) sysDpi = d;
            }
        }
        RECT workArea{ 0, 0, 1920, 1080 };
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0);
        const int maxW = (std::max)(800, static_cast<int>((workArea.right - workArea.left) * 94 / 100));
        const int maxH = (std::max)(600, static_cast<int>((workArea.bottom - workArea.top) * 92 / 100));
        const int defW = (std::min)(maxW, DpiSc(1380, sysDpi));
        const int defH = (std::min)(maxH, DpiSc(860, sysDpi));
        const int winW = st->cliWinWidth > 0 ? st->cliWinWidth : (cliOpts.hasExplicitWindowSize ? cliOpts.windowW : defW);
        const int winH = st->cliWinHeight > 0 ? st->cliWinHeight : (cliOpts.hasExplicitWindowSize ? cliOpts.windowH : defH);
        if (st->backgroundStealth) {
            WebView2HtmlHost::SetUsePidIsolatedCache(true);
        }
        const DWORD mainExStyle = st->backgroundStealth ? (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE) : 0u;
        HWND hwnd = CreateWindowExW(mainExStyle, kMainClassName, L"CuadernU \u2014 Calculadora Unificada",
            WS_OVERLAPPEDWINDOW,
            st->backgroundStealth ? 64 : CW_USEDEFAULT,
            st->backgroundStealth ? 64 : CW_USEDEFAULT,
            winW, winH,
            nullptr, nullptr, hInst, st.get());
        if (!hwnd) {
            st.reset();
            if (gdiplusToken) Gdiplus::GdiplusShutdown(gdiplusToken);
            RoUninitialize();
            CoUninitialize();
            return 1;
        }
        if (st->backgroundStealth) {
            if (HMODULE hDwm = LoadLibraryW(L"dwmapi.dll")) {
                using DwmSetAttrFn = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);
                if (auto fn = reinterpret_cast<DwmSetAttrFn>(GetProcAddress(hDwm, "DwmSetWindowAttribute"))) {
                    BOOL cloak = TRUE;
                    fn(hwnd, 13 /*DWMWA_CLOAK*/, &cloak, sizeof(cloak));
                }
                FreeLibrary(hDwm);
            }
        }

        if (cliOpts.simulateGpuReset) {
            st->renderer.DiscardDeviceResources();
            st->renderer.AttachHwnd(st->hwndViewport, (std::max)(200, winW - kSidebarWidth), (std::max)(200, winH - kTopChromeH - kBottomStatusH));
        }

        if (!initialOpen.empty() && !cliOpts.HasAnyExtendedWorkflow()) {
            const std::wstring openExt = GetFileExtLower(initialOpen);
            if (openExt != L".png" && openExt != L".jpg" && openExt != L".jpeg" && cliOpts.decryptPassUtf8.empty()) {
                OpenDocumentFile(st.get(), initialOpen);
            }
        }
        if (initialMode == "canvas" && cliOpts.insertPrintoutPathUtf8.empty()) {
            if (st->doc.Mode() != DocumentMode::InfiniteCanvas) {
                ExecuteToolbarCommand(st.get(), CMD_MODE_CANVAS);
            }
            st->camera.zoom = 1.0;
            st->camera.panX = -48.0;
            st->camera.panY = -48.0;
        }

        if (st->showcaseMediaCli) {
            PopulateMediaShowcaseScene(st.get());
        } else if (st->showcaseStemCli) {
            AppActions::PopulateStemShowcaseScene(st->doc, st->cmdStack);
            st->minimapVisible = true;
            st->rulerState.visible = true;
            st->rulerState.centerX = 610.0;
            st->rulerState.centerY = 294.0;
            st->rulerState.angleDeg = -8.0;
            st->rulerState.lengthPt = 250.0;
            RECT vpRc{};
            if (st->hwndViewport) GetClientRect(st->hwndViewport, &vpRc);
            const double availVw = static_cast<double>((std::max)(480L, vpRc.right - vpRc.left));
            const double availVh = static_cast<double>((std::max)(360L, vpRc.bottom - vpRc.top));
            const double zx = (availVw - 40.0) / 920.0;
            const double zy = (availVh - 40.0) / 620.0;
            st->camera.zoom = std::clamp((std::min)(zx, zy), 0.65, 2.0);
            st->camera.panX = -16.0;
            st->camera.panY = -12.0;
        } else if (!st->cliCalcCardSpec.empty() && !cliOpts.calcBridgeSync) {
            ApplyCliCalcCardSpec(st.get());
        } else if (st->doc.Mode() == DocumentMode::InfiniteCanvas && st->doc.CanvasObjects().empty() && initialOpen.empty()) {
            // Seed crisp sample ink & geometry in Infinite Canvas smoke/launch when empty
            AnnotationObject box;
            box.kind = ObjectKind::Shape;
            box.shapeKind = ShapeKind::Rectangle;
            box.bounds = { 80.0, 80.0, 260.0, 120.0 };
            box.strokeColor = DocColor::RGBA(0, 122, 255, 255);
            box.fillColor = DocColor::RGBA(232, 242, 255, 255);
            st->doc.AddCanvasObject(std::move(box));

            AnnotationObject tb;
            tb.kind = ObjectKind::TextBox;
            tb.bounds = { 96.0, 102.0, 228.0, 80.0 };
            tb.textUtf8 = "Lienzo Infinito listo\nZoom y pan ilimitados";
            tb.strokeColor = DocColor::RGBA(20, 26, 36, 255);
            tb.fontSizePt = 15.0;
            st->doc.AddCanvasObject(std::move(tb));
        }

        LayoutMainChildren(st.get());
        if (!cliOpts.searchQueryUtf8.empty()) {
            st->searchVisible = true;
            LayoutMainChildren(st.get());
            if (st->hwndSearchEdit) {
                SetWindowTextW(st->hwndSearchEdit, Utf8ToWide(cliOpts.searchQueryUtf8).c_str());
            }
            st->lastSearchQueryUtf8.clear();
            ExecuteToolbarCommand(st.get(), CMD_SEARCH_NEXT);
            if (cliOpts.searchMatchIndex1Based > 1 && !st->searchMatches.empty()) {
                const std::size_t targetIdx = (std::min)(
                    static_cast<std::size_t>(cliOpts.searchMatchIndex1Based - 1),
                    st->searchMatches.size() - 1);
                while (st->activeSearchIdx != targetIdx) {
                    ExecuteToolbarCommand(st.get(), CMD_SEARCH_NEXT);
                }
            }
            // If we have an active canvas match and screenshotOutPath is requested, add a live annotation over the sheet
            if (!st->screenshotOutPath.empty() && !st->searchMatches.empty() && st->searchMatches[st->activeSearchIdx].onCanvas) {
                const auto& m = st->searchMatches[st->activeSearchIdx];
                // Translucent yellow highlighter stroke right under the matched region
                AnnotationObject hl{};
                hl.kind = ObjectKind::InkStroke;
                hl.layerId = st->doc.ActiveLayerId();
                hl.isHighlighter = true;
                hl.penStyle = InkPenStyle::Highlighter;
                hl.strokeColor = DocColor::RGBA(250, 204, 21, 110);
                hl.strokeWidth = 14.0;
                hl.inkPoints = {
                    { m.worldBox.x, m.worldBox.Bottom() + 18.0, 0.7f, 0, 0, 10 },
                    { m.worldBox.x + 190.0, m.worldBox.Bottom() + 18.0, 0.7f, 0, 0, 30 }
                };
                hl.RecomputeBounds();
                st->doc.AddCanvasObject(std::move(hl));

                // Red ink underline + arrow annotation pointing to the searched concept
                AnnotationObject ink{};
                ink.kind = ObjectKind::InkStroke;
                ink.layerId = st->doc.ActiveLayerId();
                ink.strokeColor = DocColor::RGBA(220, 38, 38, 245);
                ink.strokeWidth = 2.6;
                ink.inkPoints = {
                    { m.worldBox.x - 4.0, m.worldBox.Bottom() + 3.0, 0.75f, 0, 0, 40 },
                    { m.worldBox.x + (std::min)(220.0, m.worldBox.w + 20.0), m.worldBox.Bottom() + 3.0, 0.85f, 0, 0, 75 }
                };
                ink.RecomputeBounds();
                st->doc.AddCanvasObject(std::move(ink));

                // 2D Natural Math margin note + live circular/lasso cutout snippet pasted next to the printed page
                if (const auto* card = st->doc.FindCanvasObject(m.objectId)) {
                    AppActions::AddFormulaNodeAction(
                        st->doc, st->cmdStack, ObjectTarget{ true, 0 },
                        card->bounds.Right() + 14.0, m.worldBox.y - 36.0,
                        "dy_dt = 45 * (3 - 2)^8 / (2*3 + 1)^4", "", st->statusBannerUtf8);

                    const DocRect snipRect{
                        m.worldBox.x - 12.0,
                        m.worldBox.y - 6.0,
                        236.0,
                        78.0
                    };
                    std::vector<DocPoint> circlePoly;
                    circlePoly.reserve(36);
                    const double cx = snipRect.x + snipRect.w * 0.5;
                    const double cy = snipRect.y + snipRect.h * 0.5;
                    const double rx = snipRect.w * 0.48;
                    const double ry = snipRect.h * 0.47;
                    for (int k = 0; k < 36; ++k) {
                        const double a = (2.0 * 3.14159265358979323846 * k) / 36.0;
                        circlePoly.push_back({ cx + rx * std::cos(a), cy + ry * std::sin(a) });
                    }
                    if (SnipWorldRegionAsImage(st.get(), snipRect, &circlePoly)) {
                        st->lastContextWorldPt = { card->bounds.Right() + 14.0, m.worldBox.y + 72.0 };
                        st->hasLastContextWorldPt = true;
                        ExecuteToolbarCommand(st.get(), CMD_CLIPBOARD_PASTE);
                    }

                    st->statusBannerUtf8 = "Coincidencia " + std::to_string(st->activeSearchIdx + 1) + "/" +
                        std::to_string(st->searchMatches.size()) +
                        " en Lienzo Infinito \xC2\xB7 \"" + cliOpts.searchQueryUtf8 + "\" + Recorte circular pegado";
                }
            }
        }
        ShowWindow(hwnd, (st->backgroundStealth || st->smokeTestMode || st->cliTecPreviewSection >= 0) ? SW_SHOWNOACTIVATE : nCmdShow);
        UpdateWindow(hwnd);

        // Start user-DACL Named Pipe IPC server for MCP GUI control (Plane 2A stealth + Plane 2B live desktop)
        if (st->backgroundStealth || (!st->smokeTestMode && st->screenshotOutPath.empty() && st->cliTecPreviewSection < 0)) {
            st->mcpPipeServer = std::make_unique<Mcp::McpGuiPipeServer>();
            std::string authTok;
            std::string pipeName;
            std::wstring regRoot;
            std::string modeLbl;
            if (st->backgroundStealth) {
                authTok = Mcp::McpGuiPipeServer::ReadAuthTokenFromStdinPipe();
                if (authTok.empty()) authTok = Mcp::GenerateTokenHex192();
                pipeName = st->mcpPipeNameUtf8.empty()
                    ? ("CuadernU_Bg_" + std::to_string(GetCurrentProcessId()))
                    : st->mcpPipeNameUtf8;
                modeLbl = "stealth_background";
            } else {
                authTok = Mcp::GenerateTokenHex192();
                pipeName = "CuadernU_Control_" + std::to_string(GetCurrentProcessId());
                regRoot = StudioProfileStore::DefaultProfileRootDir();
                modeLbl = "live_desktop";
            }
            HWND targetHwnd = hwnd;
            st->mcpShutdownEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            HANDLE shutdownEv = st->mcpShutdownEvent;
            st->mcpPipeServer->Start(
                pipeName,
                authTok,
                [targetHwnd, shutdownEv](const nlohmann::json& req) -> nlohmann::json {
                    if (!IsWindow(targetHwnd) || (shutdownEv && WaitForSingleObject(shutdownEv, 0) == WAIT_OBJECT_0)) {
                        return nlohmann::json{ { "ok", false }, { "error", "Ventana cerrada." } };
                    }
                    auto task = std::make_shared<Mcp::GuiDispatchTask>();
                    task->request = req;
                    HANDLE ev = CreateEventW(nullptr, TRUE, FALSE, nullptr);
                    if (!ev) {
                        return nlohmann::json{ { "ok", false }, { "error", "CreateEventW fallo." } };
                    }
                    task->doneEvent = ev;
                    auto* holder = new std::shared_ptr<Mcp::GuiDispatchTask>(task);
                    if (!PostMessageW(targetHwnd, WM_APP_MCP_DISPATCH, 0, reinterpret_cast<LPARAM>(holder))) {
                        delete holder;
                        return nlohmann::json{ { "ok", false }, { "error", "PostMessageW fallo." } };
                    }
                    HANDLE waits[2] = { ev, shutdownEv };
                    const DWORD nWaits = shutdownEv ? 2u : 1u;
                    int reqWaitMs = 0;
                    if (req.contains("wait_ready_ms") && req["wait_ready_ms"].is_number_integer()) {
                        reqWaitMs = req["wait_ready_ms"].get<int>();
                    } else if (req.contains("params") && req["params"].is_object() &&
                               req["params"].contains("wait_ready_ms") && req["params"]["wait_ready_ms"].is_number_integer()) {
                        reqWaitMs = req["params"]["wait_ready_ms"].get<int>();
                    }
                    const DWORD uiWaitMs = static_cast<DWORD>(std::clamp(reqWaitMs + 25000, 55000, 120000));
                    const DWORD waitRc = WaitForMultipleObjects(nWaits, waits, FALSE, uiWaitMs);
                    nlohmann::json outResp;
                    if (waitRc == WAIT_OBJECT_0 && task->done.load(std::memory_order_acquire)) {
                        outResp = task->response;
                    } else if (waitRc == WAIT_OBJECT_0 + 1) {
                        outResp = nlohmann::json{ { "ok", false }, { "error", "Instancia GUI cerrandose." } };
                    } else {
                        outResp = nlohmann::json{ { "ok", false }, { "error", "Timeout esperando al hilo UI de CuadernU." } };
                    }
                    return outResp;
                },
                regRoot,
                modeLbl,
                nullptr);
        }

#if defined(DOC_STUDIO_HAS_ACADEMIC)
        if (st->cliTecPreviewSection >= 0) {
            if (!st->tecStore) {
                st->tecStore = std::make_unique<DocStudio::TecDigital::TecAcademicStore>();
                st->tecStore->LoadSnapshotFromDisk(nullptr);
                st->tecStore->TryRestoreVaultSession();
            }
            const auto sec = static_cast<DocStudio::TecDigitalUi::HubSection>(st->cliTecPreviewSection);
            const wchar_t* shotW = st->screenshotOutPath.empty() ? nullptr : st->screenshotOutPath.c_str();
            DocStudio::TecDigitalUi::RunTecDigitalCenterDialog(
                hwnd,
                st->doc,
                *st->tecStore,
                sec,
                st->statusBannerUtf8,
                nullptr,
                st->cliTecPreviewSubView,
                nullptr,
                nullptr,
                nullptr,
                &st->glassSettings,
                shotW,
                st->cliTecPreviewInnerTab);
            if (shotW != nullptr) {
                DestroyWindow(hwnd);
                st.reset();
                if (gdiplusToken) Gdiplus::GdiplusShutdown(gdiplusToken);
                RoUninitialize();
                CoUninitialize();
                return 0;
            }
        }
#endif

        if (!st->screenshotOutPath.empty() || st->smokeTestMode) {
            PostMessageW(hwnd, WM_APP_TAKE_SCREENSHOT, 0, 0);
        }

        MSG msg{};
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        const int exitCode = (msg.message == WM_QUIT) ? static_cast<int>(msg.wParam) : 0;
        st.reset();
        if (gdiplusToken) Gdiplus::GdiplusShutdown(gdiplusToken);
        RoUninitialize();
        CoUninitialize();
        return exitCode;
    }

    if (gdiplusToken) Gdiplus::GdiplusShutdown(gdiplusToken);
    RoUninitialize();
    CoUninitialize();
    return 0;
}
