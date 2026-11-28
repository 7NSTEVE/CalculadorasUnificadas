#include "studio_app_state.hpp"

namespace DocStudio::App {

bool PointHitsAnnotation(const AnnotationObject& obj, double lx, double ly, double tolWorld) {
    if (!obj.bounds.Contains(lx, ly, tolWorld)) return false;
    if (obj.kind == ObjectKind::InkStroke && !obj.inkPoints.empty()) {
        for (const auto& pt : obj.inkPoints) {
            if (std::hypot(pt.x - lx, pt.y - ly) <= (tolWorld + obj.strokeWidth)) return true;
        }
        return false;
    }
    return true;
}

std::vector<std::uint64_t> CollectHits(
    StudioAppState* st,
    bool isCanvas,
    std::size_t pageIdx,
    double lx,
    double ly,
    double tol,
    bool includeLockedInPlace)
{
    std::vector<std::uint64_t> hits;
    if (isCanvas) {
        const auto candidates = st->doc.QueryCanvasRect({ lx - tol, ly - tol, tol * 2.0, tol * 2.0 });
        for (std::uint64_t id : candidates) {
            if (const auto* o = st->doc.FindCanvasObject(id)) {
                if (o->lockedInPlace && !includeLockedInPlace) continue;
                if (PointHitsAnnotation(*o, lx, ly, tol)) hits.push_back(id);
            }
        }
    } else if (pageIdx < st->doc.Pages().size()) {
        for (const auto& o : st->doc.Pages()[pageIdx].objects) {
            if (o.lockedInPlace && !includeLockedInPlace) continue;
            if (PointHitsAnnotation(o, lx, ly, tol)) hits.push_back(o.id);
        }
    }
    return hits;
}


// ---------------- Viewport WndProc ----------------

LRESULT CALLBACK ViewportWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    StudioAppState* st = reinterpret_cast<StudioAppState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));

    auto extractPointerWorld = [&](LPARAM lParam, float& outPressure, DocPoint& outScreen) {
        outPressure = 0.55f;
        outScreen = { static_cast<double>(GET_X_LPARAM(lParam)), static_cast<double>(GET_Y_LPARAM(lParam)) };
    };

    switch (msg) {
    case WM_CREATE: {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        st = reinterpret_cast<StudioAppState*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_SIZE:
        if (st) {
            st->renderer.Resize(LOWORD(lp), HIWORD(lp));
            if (st->vitralCompositor.IsAttached()) {
                st->vitralCompositor.Resize(LOWORD(lp), HIWORD(lp));
            }
        }
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdcVp = BeginPaint(hwnd, &ps);
        if (st) {
            RECT rc{};
            GetClientRect(hwnd, &rc);
            const int vw = (std::max)(1, static_cast<int>(rc.right - rc.left));
            const int vh = (std::max)(1, static_cast<int>(rc.bottom - rc.top));
            ViewportOverlayState ov{};
            PopulateViewportOverlay(st, ov);

            // Live material translúcido 2.0 floating Appearance Popover composited INSIDE Direct2D
            // (refracts real D2D scene pixels with zero GDI-over-swapchain flicker!)
            RasterImageBgra32 popPatch;
            if (st->appearancePopoverOpen && hdcVp) {
                RECT vpInMain{};
                GetWindowRect(hwnd, &vpInMain);
                MapWindowPoints(HWND_DESKTOP, st->hwndMain, reinterpret_cast<LPPOINT>(&vpInMain), 2);
                RECT popLocal = st->appearancePopoverRc;
                OffsetRect(&popLocal, -vpInMain.left, -vpInMain.top);
                RECT trkLocal = st->opacityTrackRc;
                OffsetRect(&trkLocal, -vpInMain.left, -vpInMain.top);

                const int padX = 12;
                const int padY = 14;
                const int capL = (std::max)(0, static_cast<int>(popLocal.left) - padX);
                const int capT = (std::max)(0, static_cast<int>(popLocal.top) - padY);
                const int capR = (std::min)(vw, static_cast<int>(popLocal.right) + padX);
                const int capB = (std::min)(vh, static_cast<int>(popLocal.bottom) + padY);
                const int pw = capR - capL;
                const int ph = capB - capT;
                if (pw > 16 && ph > 16) {
                    RasterImageBgra32 sceneBg;
                    if (st->renderer.RenderHwndViewportToOffscreen(st->doc, st->camera, vw, vh, &st->pageCache, sceneBg, &ov) &&
                        sceneBg.Valid()) {
                        BITMAPINFO bmi{};
                        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
                        bmi.bmiHeader.biWidth = pw;
                        bmi.bmiHeader.biHeight = -ph;
                        bmi.bmiHeader.biPlanes = 1;
                        bmi.bmiHeader.biBitCount = 32;
                        bmi.bmiHeader.biCompression = BI_RGB;
                        void* bits = nullptr;
                        HDC memDc = CreateCompatibleDC(hdcVp);
                        HBITMAP hDib = memDc ? CreateDIBSection(hdcVp, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0) : nullptr;
                        if (memDc && hDib && bits) {
                            HGDIOBJ oldB = SelectObject(memDc, hDib);
                            auto* dst = static_cast<std::uint8_t*>(bits);
                            for (int y = 0; y < ph; ++y) {
                                const std::uint8_t* sRow = sceneBg.pixels.data() +
                                    (static_cast<std::size_t>(capT + y) * static_cast<std::size_t>(vw) + static_cast<std::size_t>(capL)) * 4u;
                                std::memcpy(dst + static_cast<std::size_t>(y) * static_cast<std::size_t>(pw) * 4u, sRow, static_cast<std::size_t>(pw) * 4u);
                            }
                            const RECT savedPop = st->appearancePopoverRc;
                            const RECT savedTrk = st->opacityTrackRc;
                            st->appearancePopoverRc = { popLocal.left - capL, popLocal.top - capT, popLocal.right - capL, popLocal.bottom - capT };
                            st->opacityTrackRc      = { trkLocal.left - capL, trkLocal.top - capT, trkLocal.right - capL, trkLocal.bottom - capT };
                            PaintAppearancePopoverOnHdc(st, memDc, pw, ph);
                            GdiFlush();
                            st->appearancePopoverRc = savedPop;
                            st->opacityTrackRc = savedTrk;

                            popPatch.width = pw;
                            popPatch.height = ph;
                            popPatch.pixels.resize(static_cast<std::size_t>(pw) * static_cast<std::size_t>(ph) * 4u);
                            std::memcpy(popPatch.pixels.data(), bits, popPatch.pixels.size());
                            for (std::size_t k = 3; k < popPatch.pixels.size(); k += 4) popPatch.pixels[k] = 255;

                            ov.floatingOverlayBgra = &popPatch;
                            ov.floatingOverlayScreenRect = {
                                static_cast<double>(capL), static_cast<double>(capT),
                                static_cast<double>(pw), static_cast<double>(ph)
                            };
                            SelectObject(memDc, oldB);
                        }
                        if (hDib) DeleteObject(hDib);
                        if (memDc) DeleteDC(memDc);
                    }
                }
            }

            // Split View (Horizontal side-by-side or Vertical top/bottom) composited smoothly via Direct2D offscreen pass (F-066, F-067, GN-UI-092)
            RasterImageBgra32 splitPatch;
            if (st->splitViewActive && !st->appearancePopoverOpen && vw > 240 && vh > 120) {
                ViewportOverlayState sov = ov;
                sov.floatingOverlayBgra = nullptr;
                sov.showSelectionHandles = false;
                if (st->splitViewVertical) {
                    const int halfH = vh / 2;
                    const int botH = vh - halfH;
                    if (st->renderer.RenderHwndViewportToOffscreen(st->doc, st->splitCamera, vw, botH, &st->pageCache, splitPatch, &sov) &&
                        splitPatch.Valid()) {
                        // Subtle 2px horizontal splitter line on top edge of bottom split pane
                        for (int y = 0; y < 2 && y < botH; ++y) {
                            for (int x = 0; x < vw; ++x) {
                                std::uint8_t* p = &splitPatch.pixels[(static_cast<std::size_t>(y) * vw + x) * 4u];
                                p[0] = 225; p[1] = 175; p[2] = 130; p[3] = 255;
                            }
                        }
                        ov.floatingOverlayBgra = &splitPatch;
                        ov.floatingOverlayScreenRect = { 0.0, static_cast<double>(halfH), static_cast<double>(vw), static_cast<double>(botH) };
                    }
                } else {
                    const int halfW = vw / 2;
                    const int rightW = vw - halfW;
                    if (st->renderer.RenderHwndViewportToOffscreen(st->doc, st->splitCamera, rightW, vh, &st->pageCache, splitPatch, &sov) &&
                        splitPatch.Valid()) {
                        // Subtle 2px vertical splitter line on left edge of right split pane
                        for (int y = 0; y < vh; ++y) {
                            for (int x = 0; x < 2 && x < rightW; ++x) {
                                std::uint8_t* p = &splitPatch.pixels[(static_cast<std::size_t>(y) * rightW + x) * 4u];
                                p[0] = 225; p[1] = 175; p[2] = 130; p[3] = 255;
                            }
                        }
                        ov.floatingOverlayBgra = &splitPatch;
                        ov.floatingOverlayScreenRect = { static_cast<double>(halfW), 0.0, static_cast<double>(rightW), static_cast<double>(vh) };
                    }
                }
            }

            HWND mainH = st->hwndMain;
            st->renderer.RenderViewport(
                st->doc, st->camera,
                vw, vh,
                &st->pageCache,
                st->asyncGen,
                [mainH]() { if (IsWindow(mainH)) PostMessageW(mainH, WM_APP_ASYNC_PAGE_READY, 0, 0); },
                &ov);
            SyncDynamicTimers(st);
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_COMMAND: {
        if (st && LOWORD(wp) == CMD_INLINE_EDIT_CTRL && HIWORD(wp) == EN_KILLFOCUS) {
            CommitInlineTextEdit(st, true);
            return 0;
        }
        break;
    }
    case WM_LBUTTONDBLCLK: {
        if (!st) break;
        if (IsDocumentLockedForEdit(st)) return 0;
        CommitInlineTextEdit(st, true);
        const DocPoint wpWorld = st->camera.ScreenToWorld(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
        bool isCanvas = (st->doc.Mode() == DocumentMode::InfiniteCanvas);
        std::size_t pgIdx = st->activePageIndex;
        double lx = wpWorld.x, ly = wpWorld.y;
        if (!isCanvas && !st->doc.Layout().HitTestWorldPoint(wpWorld.x, wpWorld.y, pgIdx, lx, ly)) return 0;
        const double tol = std::clamp(8.0 / (std::max)(0.25, st->camera.zoom), 3.0, 18.0);
        const auto hits = CollectHits(st, isCanvas, pgIdx, lx, ly, tol);
        if (hits.empty()) return 0;
        const ObjectTarget tgt{ isCanvas, pgIdx };
        const AnnotationObject* obj = CanvasManip::FindObjectConst(st->doc, tgt, hits.back());
        if (!obj) return 0;
        st->selectedObjectId = obj->id;
        st->selectedIsCanvas = isCanvas;
        st->selectedPageIndex = pgIdx;
        if (obj->kind == ObjectKind::TextBox) {
            BeginInlineTextEdit(st, tgt, *obj);
        } else if (obj->kind == ObjectKind::MathBlock) {
            std::wstring exprW = Utf8ToWide(obj->formulaExprUtf8);
            if (ShowTextPrompt(st->hwndMain, L"Editar F\u00F3rmula 2D", L"Expresi\u00F3n:", exprW) && !exprW.empty()) {
                AnnotationObject before = *obj;
                AnnotationObject after = *obj;
                after.formulaExprUtf8 = WideToUtf8(exprW);
                const auto ev = Cas::EvaluateExpression(after.formulaExprUtf8);
                if (ev.ok) after.evaluatedResultUtf8 = ev.formattedResultUtf8;
                const std::string exprAfter = after.formulaExprUtf8;
                st->cmdStack.Execute(st->doc, std::make_unique<ModifyObjectCommand>(tgt, std::move(before), std::move(after)));
                // Live reactive math variable cascade when editing "var = number" (AP-MATH-056)
                const auto eqPos = exprAfter.find('=');
                if (eqPos != std::string::npos && eqPos > 0) {
                    std::string lhs = exprAfter.substr(0, eqPos);
                    std::string rhs = exprAfter.substr(eqPos + 1);
                    while (!lhs.empty() && lhs.front() == ' ') lhs.erase(lhs.begin());
                    while (!lhs.empty() && lhs.back() == ' ') lhs.pop_back();
                    while (!rhs.empty() && rhs.front() == ' ') rhs.erase(rhs.begin());
                    char* endPtr = nullptr;
                    const double numVal = std::strtod(rhs.c_str(), &endPtr);
                    if (!lhs.empty() && std::isalpha(static_cast<unsigned char>(lhs.front())) && endPtr && endPtr != rhs.c_str()) {
                        MathChem::ReactiveMathChemistryEngine::UpdateDeclaredVariableAndRecompute(st->doc, st->cmdStack, tgt, lhs, numVal);
                    }
                }
                st->statusBannerUtf8 = "F\xC3\xB3rmula recalculada";
                UpdateWindowTitle(st);
                InvalidateViews(st);
            }
        } else if (obj->kind == ObjectKind::InkStroke) {
            // El doble clic sobre la tinta ya no convierte la página entera (revisión del 27-nov-2026)
            st->statusBannerUtf8 = "Para pasar tu letra a texto, selecci\xC3\xB3nala con el lazo y usa \xC2\xAB"
                                   "Convertir escritura a texto\xC2\xBB";
            InvalidateViews(st);
        } else if (obj->kind == ObjectKind::TableBlock) {
            ExecuteToolbarCommand(st, CMD_ADD_TABLE);
        } else if (obj->kind == ObjectKind::CircuitBlock) {
            std::wstring netW = Utf8ToWide(obj->circuitNetlistUtf8);
            for (wchar_t& ch : netW) if (ch == L'\n') ch = L';';
            if (ShowTextPrompt(st->hwndMain, L"Editar Circuito SPICE/MNA", L"Netlist (separado por ';'):", netW) && !netW.empty()) {
                std::string net = WideToUtf8(netW);
                for (char& ch : net) if (ch == ';') ch = '\n';
                std::vector<Circuit::CircuitComponent> comps;
                std::string perr;
                AnnotationObject before = *obj;
                AnnotationObject after = *obj;
                after.circuitNetlistUtf8 = net;
                if (Circuit::ParseNetlistText(net, comps, &perr)) {
                    const auto sol = Circuit::SolveMnaCircuit(comps, 0.0);
                    after.evaluatedResultUtf8 = sol.ok ? sol.summaryUtf8 : sol.errorUtf8;
                }
                st->cmdStack.Execute(st->doc, std::make_unique<ModifyObjectCommand>(tgt, std::move(before), std::move(after)));
                st->statusBannerUtf8 = "Circuito recalculado";
                UpdateWindowTitle(st);
                InvalidateViews(st);
            }
            } else if (obj->kind == ObjectKind::AudioClip) {
                const std::string audioKey = !obj->audioAssetKey.empty() ? obj->audioAssetKey : obj->assetKey;
                if (!audioKey.empty()) {
                    if (const auto* bytes = st->doc.FindAsset(audioKey)) {
                        st->audioSession.LoadFromWavBytes(bytes->data(), bytes->size());
                    }
                }
                ExecuteToolbarCommand(st, CMD_REPLAY_TOGGLE);
            } else if (obj->kind == ObjectKind::PdfCard) {
                ExecuteToolbarCommand(st, CMD_EDIT_SHEET_CONTENT);
            } else if (obj->kind == ObjectKind::LinkCard) {
                if (obj->linkTargetPageIndex >= 0 && static_cast<std::size_t>(obj->linkTargetPageIndex) < st->doc.Pages().size()) {
                    st->doc.SetMode(DocumentMode::PaginatedPdf);
                    CenterCameraOnPage(st, static_cast<std::size_t>(obj->linkTargetPageIndex));
                    st->statusBannerUtf8 = "Navegado a p\xC3\xA1gina " + std::to_string(obj->linkTargetPageIndex + 1);
                    LayoutMainChildren(st);
                    InvalidateViews(st);
                } else if (IsSafeExternalLinkUrl(obj->linkUrlUtf8)) {
                    ShellExecuteW(st->hwndMain, L"open", Utf8ToWide(obj->linkUrlUtf8).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                    st->statusBannerUtf8 = "Enlace abierto: " + ExtractUrlDomainUtf8(obj->linkUrlUtf8);
                    InvalidateStatusOnly(st);
                } else {
                    st->statusBannerUtf8 = "Enlace bloqueado por seguridad (solo http/https/mailto)";
                    InvalidateStatusOnly(st);
                }
            } else if (obj->kind == ObjectKind::VideoClip) {
                ExecuteToolbarCommand(st, CMD_MEDIA_PLAY_PAUSE);
            } else if (obj->kind == ObjectKind::HtmlEmbed) {
                ExecuteToolbarCommand(st, CMD_HTML_FREEZE_RESUME);
            } else if (IsAnimatedGifObject(st->doc, *obj)) {
                ExecuteToolbarCommand(st, CMD_MEDIA_PLAY_PAUSE);
            }
        return 0;
    }
    case WM_KEYDOWN:
    case WM_KEYUP: {
        if (st && st->hwndMain) {
            return SendMessageW(st->hwndMain, msg, wp, lp);
        }
        break;
    }
    case WM_POINTERCAPTURECHANGED:
    case WM_POINTERLEAVE: {
        if (st && (st->invertedTempEraser || st->barrelTempLasso)) {
            st->activeTool = st->savedToolBeforeStylusMod;
            st->invertedTempEraser = false;
            st->barrelTempLasso = false;
        }
        return 0;
    }
    case WM_CAPTURECHANGED: {
        if (st) {
            // Roll back any active interactive transform drag cleanly so lost focus never leaves partial mutations
            if (st->transformDrag.active && !st->transformDrag.beforeSnapshots.empty()) {
                for (std::size_t i = 0; i < st->transformDrag.objectIds.size() && i < st->transformDrag.beforeSnapshots.size(); ++i) {
                    if (AnnotationObject* m = CanvasManip::FindObjectMut(st->doc, st->transformDrag.target, st->transformDrag.objectIds[i])) {
                        *m = st->transformDrag.beforeSnapshots[i];
                    }
                }
                st->doc.BumpRevision();
                InvalidateViews(st);
            }
            if (st->invertedTempEraser || st->barrelTempLasso) {
                st->activeTool = st->savedToolBeforeStylusMod;
                st->invertedTempEraser = false;
                st->barrelTempLasso = false;
            }
            st->draggingOpacitySlider = false;
            st->panning = false;
            st->splitPanning = false;
            st->drawing = false;
            st->transformDrag.active = false;
            st->pdfSelectingText = false;
            st->laserPointer.active = false;
        }
        return 0;
    }
    case WM_MOUSEWHEEL: {
        if (!st) break;
        const int delta = GET_WHEEL_DELTA_WPARAM(wp);
        const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0 || st->doc.Mode() == DocumentMode::InfiniteCanvas;
        POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        ScreenToClient(hwnd, &pt);
        RECT rc{};
        GetClientRect(hwnd, &rc);
        const bool onSplitSecondary = st->splitViewActive && (st->splitViewVertical ? (pt.y > (rc.bottom / 2)) : (pt.x > (rc.right / 2)));
        Camera2D& activeCam = onSplitSecondary ? st->splitCamera : st->camera;
        if (ctrl) {
            const double factor = (delta > 0) ? 1.12 : 0.89;
            const double anchorX = (onSplitSecondary && !st->splitViewVertical) ? (pt.x - rc.right / 2) : pt.x;
            const double anchorY = (onSplitSecondary && st->splitViewVertical) ? (pt.y - rc.bottom / 2) : pt.y;
            activeCam.ZoomByFactorAtAnchor(anchorX, anchorY, factor);
        } else {
            activeCam.panY -= (static_cast<double>(delta) / WHEEL_DELTA) * (72.0 / (std::max)(0.2, activeCam.zoom));
            if (!onSplitSecondary) RefreshActivePageFromCamera(st);
        }
        InvalidateViews(st);
        return 0;
    }
    case WM_RBUTTONDOWN:
    case WM_MBUTTONDOWN: {
        if (!st) break;
        CommitInlineTextEdit(st, true);
        RECT vrc{};
        GetClientRect(hwnd, &vrc);
        st->panning = true;
        st->splitPanning = (st->splitViewActive && (st->splitViewVertical ? (GET_Y_LPARAM(lp) > (vrc.bottom / 2)) : (GET_X_LPARAM(lp) > (vrc.right / 2))));
        st->rbuttonMoved = false;
        st->rbuttonDownPt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        st->lastPanPt = st->rbuttonDownPt;
        SetCapture(hwnd);
        return 0;
    }
    case WM_RBUTTONUP:
    case WM_MBUTTONUP: {
        if (st && st->panning) {
            st->panning = false;
            st->splitPanning = false;
            ReleaseCapture();
            if (msg == WM_RBUTTONUP && !st->rbuttonMoved) {
                // Auto-select object under right-click cursor so context menu immediately exposes object actions
                const DocPoint wpWorld = st->camera.ScreenToWorld(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
                st->lastContextWorldPt = wpWorld;
                st->hasLastContextWorldPt = true;
                const bool isCanvas = (st->doc.Mode() == DocumentMode::InfiniteCanvas);
                std::size_t pgIdx = st->activePageIndex;
                double lx = wpWorld.x, ly = wpWorld.y;
                const bool hitPage = isCanvas || st->doc.Layout().HitTestWorldPoint(wpWorld.x, wpWorld.y, pgIdx, lx, ly);
                if (hitPage) {
                    const double tol = std::clamp(8.0 / (std::max)(0.25, st->camera.zoom), 3.0, 18.0);
                    auto hits = CollectHits(st, isCanvas, pgIdx, lx, ly, tol, false);
                    if (hits.empty()) {
                        hits = CollectHits(st, isCanvas, pgIdx, lx, ly, tol, true);
                    }
                    if (!hits.empty()) {
                        st->selectedObjectId = hits.back();
                        st->selectedIsCanvas = isCanvas;
                        st->selectedPageIndex = pgIdx;
                        InvalidateViews(st);
                    }
                }
                HMENU cm = CreatePopupMenu();
                if (st->selectedObjectId != 0 || !st->lassoSelectedIds.empty()) {
                    AppendMenuW(cm, MF_STRING, CMD_CLIPBOARD_CUT,   L"Cortar (Ctrl+X)");
                    AppendMenuW(cm, MF_STRING, CMD_CLIPBOARD_COPY,  L"Copiar (Ctrl+C)");
                }
                if (st->hasLastSnipRegion || st->selectedObjectId != 0 || !st->lassoSelectedIds.empty()) {
                    AppendMenuW(cm, MF_STRING, CMD_SNIP_REGION_AS_IMAGE, L"Copiar recorte de regi\u00F3n como imagen (Ctrl+Shift+C)");
                }
                AppendMenuW(cm, MF_STRING, CMD_CLIPBOARD_PASTE, L"Pegar (Ctrl+V)");
                AppendMenuW(cm, MF_STRING, CMD_INSERT_PRINTOUT, L"Insertar copia impresa (PDF / Word / PowerPoint / Excel)...");
                HMENU hInsMedia = CreatePopupMenu();
                AppendMenuW(hInsMedia, MF_STRING, CMD_INSERT_LINK_CARD,  L"Insertar enlace interactivo...");
                AppendMenuW(hInsMedia, MF_STRING, CMD_INSERT_GIF,        L"Insertar GIF animado...");
                AppendMenuW(hInsMedia, MF_STRING, CMD_INSERT_VIDEO_CLIP, L"Insertar video reproducible...");
                AppendMenuW(hInsMedia, MF_STRING, CMD_INSERT_HTML_EMBED, L"Insertar bloque HTML animado...");
                AppendMenuW(cm, MF_POPUP, reinterpret_cast<UINT_PTR>(hInsMedia), L"Insertar multimedia");
                if (isCanvas) {
                    AppendMenuW(cm, MF_STRING, CMD_ADJUST_SHEET_SPACING,  L"Espacio personalizado entre hojas...");
                    AppendMenuW(cm, MF_STRING, CMD_INSERT_VERTICAL_SPACE, L"Insertar / quitar espacio vertical desde aqu\u00ED...");
                }
                if (st->selectedObjectId != 0 || !st->lassoSelectedIds.empty()) {
                    const ObjectTarget selTgt{ st->selectedIsCanvas, st->selectedPageIndex };
                    const auto* selObj = CanvasManip::FindObjectConst(st->doc, selTgt, st->selectedObjectId);
                    const bool isLocked = selObj && selObj->lockedInPlace;
                    if (selObj && selObj->kind == ObjectKind::VideoClip) {
                        AppendMenuW(cm, MF_SEPARATOR, 0, nullptr);
                        const bool isPlayingThis = st->videoPlayer.IsPlaying() && st->videoPlayer.ActiveObjectId() == selObj->id;
                        AppendMenuW(cm, MF_STRING, CMD_MEDIA_PLAY_PAUSE, isPlayingThis ? L"Pausar video" : L"Reproducir video");
                        AppendMenuW(cm, MF_STRING, CMD_MEDIA_CAPTURE_FRAME, L"Capturar fotograma como imagen anotable");
                    } else if (selObj && selObj->kind == ObjectKind::HtmlEmbed) {
                        AppendMenuW(cm, MF_SEPARATOR, 0, nullptr);
                        const bool isLive = (st->activeHtmlObjectId == selObj->id);
                        AppendMenuW(cm, MF_STRING, CMD_HTML_FREEZE_RESUME, isLive ? L"Congelar HTML (suspender 0% GPU)" : L"Activar HTML interactivo en vivo");
                        AppendMenuW(cm, MF_STRING, CMD_MEDIA_CAPTURE_FRAME, L"Capturar vista HTML como imagen");
                    } else if (selObj && IsAnimatedGifObject(st->doc, *selObj)) {
                        AppendMenuW(cm, MF_SEPARATOR, 0, nullptr);
                        AppendMenuW(cm, MF_STRING, CMD_MEDIA_PLAY_PAUSE, selObj->gifPaused ? L"Reanudar GIF animado" : L"Pausar GIF animado (0% CPU)");
                    } else if (selObj && selObj->kind == ObjectKind::LinkCard && IsSafeExternalLinkUrl(selObj->linkUrlUtf8)) {
                        st->lastContextInlineUrlUtf8 = selObj->linkUrlUtf8;
                        AppendMenuW(cm, MF_SEPARATOR, 0, nullptr);
                        AppendMenuW(cm, MF_STRING, CMD_GEMINI_NOTEBOOK_SEND_URL, L"Enviar enlace a Gemini Notebook...");
                    } else if (selObj && selObj->kind == ObjectKind::TextBox) {
                        InlineUrlSpan hitUrl{};
                        bool foundUrl = st->renderer.HitTestTextBoxInlineUrl(
                            *selObj, lx, ly, st->camera.zoom, st->uiPrefs.accessibility.dyslexiaFriendlyMode, hitUrl);
                        if (!foundUrl) {
                            const auto allUrls = ExtractSafeInlineUrls(selObj->textUtf8);
                            if (!allUrls.empty()) { hitUrl = allUrls.front(); foundUrl = true; }
                        }
                        if (foundUrl && IsSafeExternalLinkUrl(hitUrl.normalizedUrlUtf8)) {
                            st->lastContextInlineUrlUtf8 = hitUrl.normalizedUrlUtf8;
                            AppendMenuW(cm, MF_SEPARATOR, 0, nullptr);
                            const std::wstring openLbl = L"Abrir enlace (" + Utf8ToWide(ExtractUrlDomainUtf8(hitUrl.normalizedUrlUtf8)) + L")";
                            AppendMenuW(cm, MF_STRING, 61999, openLbl.c_str());
                            AppendMenuW(cm, MF_STRING, CMD_TEXTBOX_URL_TO_LINKCARD, L"Convertir enlace en tarjeta interactiva");
                            AppendMenuW(cm, MF_STRING, CMD_GEMINI_NOTEBOOK_SEND_URL, L"Enviar enlace a Gemini Notebook...");
                        }
                    }
                    AppendMenuW(cm, MF_SEPARATOR, 0, nullptr);
                    AppendMenuW(cm, MF_STRING, CMD_TOGGLE_LOCK_IN_PLACE,
                        isLocked ? L"Desfijar copia impresa del fondo (para arrastrar/mover)" : L"Fijar copia impresa al fondo");
                    AppendMenuW(cm, MF_STRING, CMD_EDIT_SHEET_CONTENT,  L"Editar hoja / Extraer texto editable...");
                    AppendMenuW(cm, MF_STRING, CMD_SEARCH_IN_THIS_SHEET, L"Buscar en esta hoja...");
                    AppendMenuW(cm, MF_SEPARATOR, 0, nullptr);
                    AppendMenuW(cm, MF_STRING, CMD_DUPLICATE_OBJECTS, L"Duplicar (Ctrl+D)");
                    AppendMenuW(cm, MF_STRING, CMD_GROUP_OBJECTS,     L"Agrupar (Ctrl+G)");
                    AppendMenuW(cm, MF_STRING, CMD_UNGROUP_OBJECTS,   L"Desagrupar");
                    AppendMenuW(cm, MF_SEPARATOR, 0, nullptr);
                    AppendMenuW(cm, MF_STRING, CMD_COPY_STROKE_STYLE, L"Copiar estilo al l\u00E1piz");
                    AppendMenuW(cm, MF_STRING, CMD_RESTYLE_INK,       L"Enderezar / Estilizar tinta");
                    AppendMenuW(cm, MF_STRING, CMD_HTR_TO_TEXT,       L"Escritura -> Texto editable");
                    AppendMenuW(cm, MF_STRING, CMD_HTR_TO_MATH,       L"Escritura -> expresi\u00F3n en una l\u00EDnea");
                    AppendMenuW(cm, MF_SEPARATOR, 0, nullptr);
                    AppendMenuW(cm, MF_STRING, CMD_IMG_ENHANCE_WHITEBOARD, L"Imagen: Mejorar pizarra");
                    AppendMenuW(cm, MF_STRING, CMD_IMG_ROTATE_90,          L"Imagen: Rotar +90\u00B0");
                    AppendMenuW(cm, MF_STRING, CMD_TEXT_BOLD,              L"Texto: Negrita (Ctrl+B)");
                    AppendMenuW(cm, MF_STRING, CMD_TEXT_ITALIC,            L"Texto: Cursiva (Ctrl+I)");
                    AppendMenuW(cm, MF_STRING, CMD_TEXT_UNDERLINE,         L"Texto: Subrayado (Ctrl+U)");
                    AppendMenuW(cm, MF_STRING, CMD_TEXT_BULLET_LIST,       L"Texto: Vi\u00F1""etas (\u2022)");
                    AppendMenuW(cm, MF_STRING, CMD_TEXT_CHECKBOX_TOGGLE,   L"Texto: Casilla (\u2610 / \u2611)");
                }
                POINT spt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
                ClientToScreen(hwnd, &spt);
                const UINT cmd = TrackStudioPopupMenu(st, cm, spt, false);
                DestroyMenu(cm);
                if (cmd == 61999 && IsSafeExternalLinkUrl(st->lastContextInlineUrlUtf8)) {
                    ShellExecuteW(st->hwndMain, L"open", Utf8ToWide(st->lastContextInlineUrlUtf8).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                    st->statusBannerUtf8 = "Enlace abierto: " + ExtractUrlDomainUtf8(st->lastContextInlineUrlUtf8);
                    InvalidateStatusOnly(st);
                } else if (cmd != 0) {
                    ExecuteToolbarCommand(st, static_cast<WORD>(cmd));
                }
            }
        }
        return 0;
    }
    case WM_SETCURSOR: {
        if (st && LOWORD(lp) == HTCLIENT) {
            const bool ctrlDown = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
            if (ctrlDown || st->readingViewMode) {
                POINT pt{};
                if (GetCursorPos(&pt) && ScreenToClient(hwnd, &pt)) {
                    const DocPoint wpWorld = st->camera.ScreenToWorld(pt.x, pt.y);
                    const bool isCanvas = (st->doc.Mode() == DocumentMode::InfiniteCanvas);
                    std::size_t pgIdx = st->activePageIndex;
                    double lx = wpWorld.x, ly = wpWorld.y;
                    if (isCanvas || st->doc.Layout().HitTestWorldPoint(wpWorld.x, wpWorld.y, pgIdx, lx, ly)) {
                        const auto hits = CollectHits(st, isCanvas, pgIdx, lx, ly, 4.0, true);
                        for (auto it = hits.rbegin(); it != hits.rend(); ++it) {
                            const auto* o = CanvasManip::FindObjectConst(st->doc, ObjectTarget{ isCanvas, pgIdx }, *it);
                            if (!o) continue;
                            if (o->kind == ObjectKind::LinkCard) {
                                SetCursor(LoadCursorW(nullptr, IDC_HAND));
                                return TRUE;
                            }
                            if (o->kind == ObjectKind::TextBox) {
                                InlineUrlSpan sp{};
                                if (st->renderer.HitTestTextBoxInlineUrl(*o, lx, ly, st->camera.zoom,
                                        st->uiPrefs.accessibility.dyslexiaFriendlyMode, sp)) {
                                    SetCursor(LoadCursorW(nullptr, IDC_HAND));
                                    return TRUE;
                                }
                            }
                        }
                    }
                }
            }
        }
        break;
    }
    case WM_POINTERDOWN:
    case WM_LBUTTONDOWN: {
        if (!st) break;
        CommitInlineTextEdit(st, true);
        if (st->appearancePopoverOpen) {
            POINT ptMain{};
            if (msg == WM_POINTERDOWN) {
                POINTER_INFO piPop{};
                if (GetPointerInfo(GET_POINTERID_WPARAM(wp), &piPop)) {
                    ptMain = piPop.ptPixelLocation;
                    ScreenToClient(st->hwndMain, &ptMain);
                }
            } else {
                ptMain = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
                MapWindowPoints(hwnd, st->hwndMain, &ptMain, 1);
            }
            if (PtInRect(&st->appearancePopoverRc, ptMain)) {
                if (ptMain.x >= st->opacityTrackRc.left - 8 && ptMain.x <= st->opacityTrackRc.right + 8 &&
                    ptMain.y >= st->opacityTrackRc.top - 6 && ptMain.y <= st->opacityTrackRc.bottom + 6) {
                    st->draggingOpacitySlider = true;
                    SetCapture(hwnd);
                }
                UpdateAppearanceFromPoint(st, ptMain, false);
                return 0;
            }
            st->appearancePopoverOpen = false;
            InvalidateViews(st);
        }
        SetFocus(hwnd);
        float pressure = 0.55f;
        float tiltX = 0.0f;
        float tiltY = 0.0f;
        DocPoint sp{};
        if (msg == WM_POINTERDOWN) {
            const UINT32 pid = GET_POINTERID_WPARAM(wp);
            POINTER_INFO pi{};
            if (GetPointerInfo(pid, &pi)) {
                // Strict Palm Rejection (F-036): ignore touch while pen is active/recent
                if (pi.pointerType == PT_TOUCH && (GetTickCount64() - st->lastPenInputTickMs) < 1200ull) {
                    return 0;
                }
                POINT pt = pi.ptPixelLocation;
                ScreenToClient(hwnd, &pt);
                sp = { static_cast<double>(pt.x), static_cast<double>(pt.y) };
                POINTER_PEN_INFO pen{};
                if (pi.pointerType == PT_PEN && GetPointerPenInfo(pid, &pen)) {
                    st->lastPenInputTickMs = GetTickCount64();
                    pressure = std::clamp(static_cast<float>(pen.pressure) / 1024.0f, 0.1f, 1.0f);
                    tiltX = static_cast<float>(pen.tiltX);
                    tiltY = static_cast<float>(pen.tiltY);
                    // Inverted stylus eraser (F-037) & Barrel button temporary Lasso (F-038)
                    if ((pen.penFlags & PEN_FLAG_INVERTED) || (pen.penFlags & PEN_FLAG_ERASER)) {
                        if (!st->invertedTempEraser) {
                            st->savedToolBeforeStylusMod = st->activeTool;
                            st->activeTool = ToolKind::Eraser;
                            st->invertedTempEraser = true;
                        }
                    } else if (pen.penFlags & PEN_FLAG_BARREL) {
                        if (!st->barrelTempLasso) {
                            st->savedToolBeforeStylusMod = st->activeTool;
                            st->activeTool = ToolKind::Lasso;
                            st->barrelTempLasso = true;
                        }
                    }
                }
            }
        } else {
            extractPointerWorld(lp, pressure, sp);
        }

        if (st->uiPrefs.accessibility.readingRulerEnabled && std::abs(st->readingRulerCursorY - sp.y) >= 1.5) {
            st->readingRulerCursorY = sp.y;
            if (!st->drawing && !st->panning && !st->transformDrag.active) {
                InvalidateRect(hwnd, nullptr, FALSE);
            }
        }

        // Doble toque sobre la letra: ya no convierte la página entera (revisión del 27-nov-2026).
        // Bastaba escribir «:» (dos toques en menos de medio segundo) para perder la tinta de toda
        // la página. Para convertir se selecciona con el lazo y se usa «Convertir escritura a texto».

        // Interactive Direct2D Overlay Hit-Testing (Graph, Database 9-Views, Flexcil Citations, Audio Scrubber, Comment Pins, Zoom Box)
        RECT vpRc{};
        GetClientRect(hwnd, &vpRc);
        const int vw = static_cast<int>(vpRc.right - vpRc.left);
        const int vh = static_cast<int>(vpRc.bottom - vpRc.top);

        // A. Clickable Knowledge Graph Overlay
        if (st->graphOverlayVisible) {
            const DocRect gr = OverlayGeometry::GraphPanelRect(vw, vh);
            if (gr.Contains(sp.x, sp.y)) {
                // Header buttons: [Local/Global] and [Filtrar]
                if (sp.y >= gr.y + 8.0 && sp.y <= gr.y + 30.0) {
                    if (sp.x >= gr.Right() - 160.0 && sp.x <= gr.Right() - 88.0) {
                        st->graphLocalMode = !st->graphLocalMode;
                        std::string centerTitle;
                        for (const auto& nd : st->activeGraphView.nodes) {
                            if (nd.isCenter && !nd.labelUtf8.empty()) { centerTitle = nd.labelUtf8; break; }
                        }
                        if (centerTitle.empty()) {
                            const auto activeNotes = st->knowledgeVault.ActiveNotes();
                            if (!activeNotes.empty()) centerTitle = activeNotes.front().titleUtf8;
                        }
                        st->activeGraphView = (st->graphLocalMode && !centerTitle.empty())
                            ? st->knowledgeVault.BuildLocalGraph(centerTitle, 1, st->graphFilter)
                            : st->knowledgeVault.BuildGlobalGraph(st->graphFilter);
                        KnowledgeVault::ComputeGraphLayout2D(st->activeGraphView, 60, 800.0, 560.0);
                        st->statusBannerUtf8 = st->graphLocalMode ? "Grafo Local activado" : "Grafo Global activado";
                        InvalidateViews(st);
                        return 0;
                    }
                    if (sp.x >= gr.Right() - 82.0 && sp.x <= gr.Right() - 14.0) {
                        ExecuteToolbarCommand(st, CMD_GRAPH_LOCAL_FILTER);
                        return 0;
                    }
                }
                const double padX = 36.0, padTop = 44.0, padBot = 28.0;
                const double sx = (gr.w - padX * 2.0) / 800.0;
                const double sy = (gr.h - padTop - padBot) / 560.0;
                for (auto& nd : st->activeGraphView.nodes) {
                    const double nx = gr.x + padX + nd.x * sx;
                    const double ny = gr.y + padTop + nd.y * sy;
                    if (std::hypot(sp.x - nx, sp.y - ny) <= 14.0) {
                        const std::string clickedId = nd.idUtf8;
                        const std::string clickedLabel = nd.labelUtf8;
                        const int clickedDeg = nd.degree;
                        for (auto& n2 : st->activeGraphView.nodes) n2.isCenter = (n2.idUtf8 == clickedId);
                        if (st->graphLocalMode && !clickedLabel.empty()) {
                            st->activeGraphView = st->knowledgeVault.BuildLocalGraph(clickedLabel, 1, st->graphFilter);
                            KnowledgeVault::ComputeGraphLayout2D(st->activeGraphView, 60, 800.0, 560.0);
                        }
                        if (const auto* note = st->knowledgeVault.FindNoteById(clickedId)) {
                            st->cachedReadingTextUtf8 = note->bodyMarkdownUtf8;
                            st->statusBannerUtf8 = "Nodo de grafo seleccionado: " + note->titleUtf8 + " (" + std::to_string(clickedDeg) + " enlaces)";
                        } else {
                            st->statusBannerUtf8 = "Nodo seleccionado: " + clickedLabel;
                        }
                        InvalidateViews(st);
                        return 0;
                    }
                }
                return 0;
            }
            st->graphOverlayVisible = false;
            InvalidateViews(st);
            return 0;
        }

        // B. Clickable Structured Database 9-View Panel
        if (st->dbPanelVisible) {
            const DocRect dr = OverlayGeometry::DatabasePanelRect(vw, vh);
            if (dr.Contains(sp.x, sp.y)) {
                // Header action buttons: [Editar BD] [Formulario] [Accion]
                if (sp.y >= dr.y + 10.0 && sp.y <= dr.y + 32.0) {
                    for (int ai = 0; ai < 3; ++ai) {
                        const double bx0 = dr.Right() - 246.0 + ai * 78.0;
                        if (sp.x >= bx0 && sp.x <= bx0 + 72.0) {
                            const WORD actCmd = (ai == 0) ? CMD_DB_EDITOR_MGR
                                              : ((ai == 1) ? CMD_DB_SUBMIT_FORM : CMD_DB_ACTION_BUTTON);
                            ExecuteToolbarCommand(st, actCmd);
                            return 0;
                        }
                    }
                }
                const double tabY0 = dr.y + 38.0, tabY1 = dr.y + 64.0;
                if (sp.y >= tabY0 && sp.y <= tabY1 && sp.x >= dr.x + 18.0 && sp.x <= dr.Right() - 18.0) {
                    const double tabW = (dr.w - 36.0) / 9.0;
                    const int ti = std::clamp(static_cast<int>((sp.x - (dr.x + 18.0)) / (std::max)(1.0, tabW)), 0, 8);
                    if (!st->showExperimental && Experimental::IsExperimentalDbView(ti)) {
                        st->statusBannerUtf8 = "Vista experimental escondida: todav\xC3\xAD""a dibuja las fechas o las tarjetas mal";
                        InvalidateViews(st);
                        return 0;
                    }
                    st->activeDbViewCycle = ti;
                    st->statusBannerUtf8 = "Vista de Base de Datos cambiada (#" + std::to_string(ti + 1) + ")";
                    InvalidateViews(st);
                    return 0;
                }
                // Kanban click: advance first matching card status & trigger AutomationRuleEngine
                if (st->activeDbViewCycle == 3 && !st->activeDatabase.Records().empty()) {
                    std::string statusCol;
                    for (const auto& c : st->activeDatabase.Columns()) {
                        if (c.type == DbColumnType::Status) { statusCol = c.idUtf8; break; }
                    }
                    if (!statusCol.empty()) {
                        const auto& rec = st->activeDatabase.Records().front();
                        std::string curVal = "Pendiente";
                        if (auto it = rec.cells.find(statusCol); it != rec.cells.end()) curVal = it->second.textUtf8;
                        const std::string nextVal = (curVal == "Pendiente") ? "En curso" : ((curVal == "En curso") ? "Completado" : "Pendiente");
                        st->activeDatabase.MoveKanbanCard(rec.recordIdUtf8, statusCol, nextVal);
                        const std::size_t fired = st->automations.TriggerEvent(
                            AutomationTriggerKind::OnPropertyChanged, st->activeDatabase, rec.recordIdUtf8, statusCol, nextVal);
                        st->statusBannerUtf8 = "Kanban: '" + rec.titleUtf8 + "' -> " + nextVal +
                            (fired == 0 ? "" : (" (" + std::to_string(fired) + " regla(s) ejecutada(s))"));
                        InvalidateViews(st);
                        return 0;
                    }
                }
                return 0;
            }
            st->dbPanelVisible = false;
            InvalidateViews(st);
            return 0;
        }

        // C. Clickable Flexcil Pop-up Study Note (Gesture pill & Citation jump cards)
        if (st->flexcilOverlay.IsPopupNoteVisible()) {
            const DocRect pr = OverlayGeometry::FlexcilPopupPanelRect(vw, vh);
            if (pr.Contains(sp.x, sp.y)) {
                if (sp.x >= pr.Right() - 116.0 && sp.y <= pr.y + 36.0) {
                    ExecuteToolbarCommand(st, CMD_FLEXCIL_GESTURE_MODE);
                    return 0;
                }
                const auto& studyDoc = st->flexcilOverlay.StudyNoteDocument();
                if (!studyDoc.Pages().empty()) {
                    const int cardIdx = static_cast<int>((sp.y - (pr.y + 50.0)) / 66.0);
                    if (cardIdx >= 0 && static_cast<std::size_t>(cardIdx) < studyDoc.Pages()[0].objects.size()) {
                        const auto objId = studyDoc.Pages()[0].objects[static_cast<std::size_t>(cardIdx)].id;
                        const auto target = st->flexcilOverlay.JumpFromStudyNoteObjectToSourcePdf(objId);
                        if (target.valid && target.sourcePage0 < st->doc.Pages().size()) {
                            st->doc.SetMode(DocumentMode::PaginatedPdf);
                            CenterCameraOnPage(st, target.sourcePage0);
                            st->statusBannerUtf8 = "Saltado a cita de estudio en p\xC3\xA1gina " + std::to_string(target.sourcePage0 + 1);
                            InvalidateViews(st);
                        }
                    }
                }
                return 0;
            }
        }

        // D. Clickable Audio Timeline Scrubber Bar
        if ((st->audioTimelineVisible || st->audioSession.IsContinuousRecording() || st->audioSession.IsPlaying()) && !st->zoomWritingBox.active) {
            const DocRect ab = OverlayGeometry::AudioTimelineBarRect(vw, vh);
            if (ab.Contains(sp.x, sp.y)) {
                const double wfL = ab.x + 172.0, wfR = ab.Right() - 16.0;
                if (sp.x >= wfL && sp.x <= wfR && st->audioSession.DurationMs() > 0) {
                    const double ratio = std::clamp((sp.x - wfL) / (std::max)(1.0, wfR - wfL), 0.0, 1.0);
                    const std::uint64_t seekMs = static_cast<std::uint64_t>(ratio * static_cast<double>(st->audioSession.DurationMs()));
                    st->audioSession.SeekMs(seekMs);
                    st->replayCursorMs = seekMs;
                    st->statusBannerUtf8 = "L\xC3\xADnea de audio posicionada en " + std::to_string(seekMs / 1000) + " s";
                    InvalidateViews(st);
                }
                return 0;
            }
        }

        // E. Clickable Anchored Comment Pins
        if (!st->commentThreads.AllThreads().empty() && st->doc.Mode() == DocumentMode::PaginatedPdf) {
            for (const auto& th : st->commentThreads.AllThreads()) {
                if (th.resolved || th.pageIndex0 >= st->doc.Pages().size()) continue;
                if (const auto* pl = st->doc.Layout().PlacementAt(th.pageIndex0)) {
                    const DocRect pw = pl->WorldRect();
                    const DocPoint pScr = st->camera.WorldToScreen(
                        pw.x + std::clamp(th.anchorRect.x, 12.0, (std::max)(24.0, pw.w - 16.0)),
                        pw.y + std::clamp(th.anchorRect.y, 12.0, (std::max)(24.0, pw.h - 16.0)));
                    if (std::hypot(sp.x - pScr.x, sp.y - pScr.y) <= 13.0) {
                        st->selectedCommentThreadId = th.threadId;
                        st->commentsPanelVisible = true;
                        st->statusBannerUtf8 = "Hilo de comentario #" + std::to_string(th.threadId) + " seleccionado";
                        InvalidateViews(st);
                        return 0;
                    }
                }
            }
        }

        // F. Zoom Writing Box Magnified Bottom Dock Input (GN-INK-024 / NT-INK-019)
        if (st->zoomWritingBox.active && st->doc.Mode() == DocumentMode::PaginatedPdf && !st->doc.Pages().empty()) {
            const DocRect dock = OverlayGeometry::ZoomBoxDockRect(vw, vh);
            if (dock.Contains(sp.x, sp.y)) {
                if (IsDocumentLockedForEdit(st)) return 0;
                const double waL = dock.x + 12.0, waT = dock.y + 26.0;
                const double waW = (std::max)(1.0, dock.w - 24.0), waH = (std::max)(1.0, dock.h - 36.0);
                const double rx = std::clamp((sp.x - waL) / waW, 0.0, 1.0);
                const double ry = std::clamp((sp.y - waT) / waH, 0.0, 1.0);
                const double plx = st->zoomWritingBox.pageTargetRect.x + rx * st->zoomWritingBox.pageTargetRect.w;
                const double ply = st->zoomWritingBox.pageTargetRect.y + ry * st->zoomWritingBox.pageTargetRect.h;

                st->drawingInZoomBox = true;
                st->drawing = true;
                st->draftIsCanvas = false;
                st->draftPageIdx = (std::min)(st->activePageIndex, st->doc.Pages().size() - 1);
                st->draftObj = AnnotationObject{};
                st->draftObj.kind = ObjectKind::InkStroke;
                st->draftObj.layerId = st->doc.ActiveLayerId();
                st->draftObj.strokeColor = st->penColor;
                st->draftObj.strokeWidth = st->penWidth;
                st->draftObj.penStyle = st->penStyle;
                st->draftObj.opacity = st->penOpacity;
                const std::uint64_t relMs = CurrentStrokeRelMs(st);
                st->draftObj.inkStartTimeMs = relMs;
                st->draftObj.inkEndTimeMs = relMs;
                st->draftObj.inkPoints.push_back({ plx, ply, pressure, tiltX, tiltY, relMs });
                SetCapture(hwnd);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
        }

        const DocPoint wpWorld = st->camera.ScreenToWorld(sp.x, sp.y);
        bool isCanvas = (st->doc.Mode() == DocumentMode::InfiniteCanvas);
        std::size_t pgIdx = st->activePageIndex;
        double lx = wpWorld.x, ly = wpWorld.y;
        bool insidePage = isCanvas;
        if (!isCanvas) {
            // Check collapsed page header banner click first (F-055)
            for (std::size_t pi = 0; pi < st->doc.Layout().PageCount(); ++pi) {
                const auto* pl = st->doc.Layout().PlacementAt(pi);
                if (pl && pl->collapsedHeader && pl->WorldRect().Contains(wpWorld.x, wpWorld.y)) {
                    st->doc.ToggleCollapsedRange(static_cast<int>(pl->pageIndex), static_cast<int>(pl->collapsedEndPage0));
                    st->statusBannerUtf8 = "Rango de p\xC3\xA1ginas expandido";
                    UpdateWindowTitle(st);
                    InvalidateViews(st);
                    return 0;
                }
            }
            insidePage = st->doc.Layout().HitTestWorldPoint(wpWorld.x, wpWorld.y, pgIdx, lx, ly);
            if (insidePage) st->activePageIndex = pgIdx;
        }

        const bool spacePan = (GetKeyState(VK_SPACE) & 0x8000) != 0;
        if (st->activeTool == ToolKind::Hand && !spacePan && insidePage) {
            const ObjectTarget tgt{ isCanvas, pgIdx };
            double originX = 0.0, originY = 0.0;
            if (!isCanvas) {
                if (const auto* pl = st->doc.Layout().PlacementAt(pgIdx)) {
                    const DocRect wr = pl->WorldRect();
                    originX = wr.x; originY = wr.y;
                    // 1. Clickable InkLink badge navigation (F-132)
                    if (const InkLink* lk = CanvasManip::HitTestInkLink(st->doc, pgIdx, { lx, ly }, wr.w, wr.h)) {
                        if (lk->targetIsCanvas) {
                            st->doc.SetMode(DocumentMode::InfiniteCanvas);
                            if (const auto* tObj = st->doc.FindCanvasObject(lk->targetObjectId)) {
                                st->selectedObjectId = tObj->id;
                                st->camera.panX = tObj->bounds.x - 100.0;
                                st->camera.panY = tObj->bounds.y - 80.0;
                            }
                        } else if (lk->targetPageIndex0 >= 0 && static_cast<std::size_t>(lk->targetPageIndex0) < st->doc.Pages().size()) {
                            st->doc.SetMode(DocumentMode::PaginatedPdf);
                            CenterCameraOnPage(st, static_cast<std::size_t>(lk->targetPageIndex0));
                        }
                        st->statusBannerUtf8 = "Navegado a enlace: " + lk->labelUtf8;
                        LayoutMainChildren(st);
                        InvalidateViews(st);
                        return 0;
                    }
                    // 2. Clickable PDF hyperlink (F-082) — strict allow-list security guard
                    if (const PdfLinkRect* plk = CanvasManip::HitTestPdfLink(st->doc.Pages()[pgIdx], { lx, ly }, wr.w, wr.h)) {
                        if (!plk->uriUtf8.empty()) {
                            if (IsSafeExternalLinkUrl(plk->uriUtf8)) {
                                ShellExecuteW(st->hwndMain, L"open", Utf8ToWide(plk->uriUtf8).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                                st->statusBannerUtf8 = "Enlace abierto: " + ExtractUrlDomainUtf8(plk->uriUtf8);
                            } else {
                                st->statusBannerUtf8 = "Enlace PDF bloqueado por seguridad (solo http/https/mailto)";
                            }
                        } else if (plk->targetPage0 >= 0 && static_cast<std::size_t>(plk->targetPage0) < st->doc.Pages().size()) {
                            CenterCameraOnPage(st, static_cast<std::size_t>(plk->targetPage0));
                            st->statusBannerUtf8 = "Ir a p\xC3\xA1gina " + std::to_string(plk->targetPage0 + 1);
                        }
                        InvalidateViews(st);
                        return 0;
                    }
                    // 3. Interactive AcroForm field (F-084)
                    const int ffIdx = CanvasManip::HitTestFormField(st->doc.Pages()[pgIdx], { lx, ly }, wr.w, wr.h);
                    if (ffIdx >= 0) {
                        auto& ff = st->doc.MutablePages()[pgIdx].formFields[static_cast<std::size_t>(ffIdx)];
                        if (!ff.readOnly) {
                            if (ff.fieldTypeUtf8 == "Btn") {
                                ff.checked = !ff.checked;
                                st->doc.BumpRevision();
                                st->statusBannerUtf8 = "Casilla '" + ff.nameUtf8 + "' actualizada";
                            } else {
                                std::wstring vW = Utf8ToWide(ff.valueUtf8);
                                if (ShowTextPrompt(st->hwndMain, L"Campo de Formulario PDF", Utf8ToWide(ff.nameUtf8).c_str(), vW)) {
                                    ff.valueUtf8 = WideToUtf8(vW);
                                    st->doc.BumpRevision();
                                    st->statusBannerUtf8 = "Campo '" + ff.nameUtf8 + "' guardado";
                                }
                            }
                            InvalidateViews(st);
                            return 0;
                        }
                    }
                }
            }

            // 4. Hit-test 8 resize handles + rotation stalk on currently selected object (F-026, F-103)
            if (st->selectedObjectId != 0 && st->selectedIsCanvas == isCanvas && (isCanvas || st->selectedPageIndex == pgIdx)) {
                if (const auto* selObj = CanvasManip::FindObjectConst(st->doc, tgt, st->selectedObjectId)) {
                    if (!selObj->lockedInPlace) {
                    const auto hKind = CanvasManip::HitTestSelectionHandles(
                        selObj->bounds, originX, originY, st->camera,
                        static_cast<int>(std::lround(sp.x)), static_cast<int>(std::lround(sp.y)));
                    if (hKind != CanvasManip::HandleKind::None && hKind != CanvasManip::HandleKind::Body) {
                        if (IsDocumentLockedForEdit(st)) return 0;
                        st->transformDrag = CanvasManip::ActiveTransformDrag{};
                        st->transformDrag.active = true;
                        st->transformDrag.handle = hKind;
                        st->transformDrag.target = tgt;
                        st->transformDrag.objectIds = { selObj->id };
                        st->transformDrag.beforeSnapshots = { *selObj };
                        st->transformDrag.startWorld = { lx, ly };
                        st->transformDrag.initialBounds = selObj->bounds;
                        const double cx = selObj->bounds.x + selObj->bounds.w * 0.5;
                        const double cy = selObj->bounds.y + selObj->bounds.h * 0.5;
                        st->transformDrag.initialAngleRad = std::atan2(ly - cy, lx - cx);
                        st->transformDrag.initialRotDeg = selObj->rotationDeg;
                        st->panMoved = false;
                        st->panStartPt = { static_cast<LONG>(sp.x), static_cast<LONG>(sp.y) };
                        SetCapture(hwnd);
                        return 0;
                    }
                    }
                }
            }

            // 5. Direct object hit -> Drag-to-move, Multi-lasso drag, 3D surface rotation (F-237), or Audio Seek (F-156)
            // Holding Alt with Hand tool (or clicking an already-selected PdfCard) allows dragging even a pinned sheet directly
            const double tol = std::clamp(8.0 / (std::max)(0.25, st->camera.zoom), 3.0, 18.0);
            const bool altHeld = (GetKeyState(VK_MENU) & 0x8000) != 0;
            auto hits = CollectHits(st, isCanvas, pgIdx, lx, ly, tol, altHeld);
            if (hits.empty() && st->selectedObjectId != 0) {
                // If user already selected a sheet via right-click and now drags it with Hand tool
                auto lockedHits = CollectHits(st, isCanvas, pgIdx, lx, ly, tol, true);
                if (!lockedHits.empty() && lockedHits.back() == st->selectedObjectId) {
                    const auto* selO = CanvasManip::FindObjectConst(st->doc, tgt, st->selectedObjectId);
                    if (selO && (!selO->lockedInPlace || altHeld)) {
                        hits = std::move(lockedHits);
                    }
                }
            }
            const bool shiftHeld = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
            if (!hits.empty()) {
                const std::uint64_t hitId = hits.back();
                const auto* hitObj = CanvasManip::FindObjectConst(st->doc, tgt, hitId);
                if (hitObj && shiftHeld && (hitObj->kind == ObjectKind::AudioClip || (hitObj->kind == ObjectKind::InkStroke && hitObj->inkStartTimeMs > 0))) {
                    st->audioSession.SeekMs(hitObj->inkStartTimeMs);
                    if (st->audioSession.DurationMs() > 0) {
                        st->audioSession.StartAudioPlayback(hitObj->inkStartTimeMs);
                    }
                    st->replayCursorMs = hitObj->inkStartTimeMs;
                    st->statusBannerUtf8 = "Audio posicionado en " + std::to_string(hitObj->inkStartTimeMs / 1000) + " s";
                    InvalidateViews(st);
                    return 0;
                }

                // Expand selection with group or existing multi-lasso selection
                std::vector<std::uint64_t> dragIds;
                const bool inLasso = std::find(st->lassoSelectedIds.begin(), st->lassoSelectedIds.end(), hitId) != st->lassoSelectedIds.end();
                if (inLasso && st->lassoSelectedIds.size() > 1) {
                    dragIds = st->lassoSelectedIds;
                } else {
                    dragIds = { hitId };
                    CanvasManip::ExpandSelectionWithGroupIds(st->doc, tgt, dragIds);
                    // When dragging a printed PdfCard sheet, automatically carry along any ink strokes / annotations drawn on top of it
                    if (hitObj && hitObj->kind == ObjectKind::PdfCard && tgt.isCanvas) {
                        for (const auto& o : st->doc.CanvasObjects()) {
                            if (o.id == hitId || o.kind == ObjectKind::PdfCard) continue;
                            const DocPoint c{ o.bounds.x + o.bounds.w * 0.5, o.bounds.y + o.bounds.h * 0.5 };
                            if (o.anchorObjectId == hitId || hitObj->bounds.Contains(c.x, c.y, 4.0)) {
                                if (std::find(dragIds.begin(), dragIds.end(), o.id) == dragIds.end()) {
                                    dragIds.push_back(o.id);
                                }
                            }
                        }
                    }
                    st->lassoSelectedIds = (dragIds.size() > 1) ? dragIds : std::vector<std::uint64_t>{};
                }
                st->selectedObjectId = hitId;
                st->selectedIsCanvas = isCanvas;
                st->selectedPageIndex = pgIdx;
                if (IsDocumentLockedForEdit(st)) {
                    InvalidateViews(st);
                    return 0;
                }

                st->transformDrag = CanvasManip::ActiveTransformDrag{};
                st->transformDrag.active = true;
                st->transformDrag.handle = CanvasManip::HandleKind::Body;
                st->transformDrag.target = tgt;
                st->transformDrag.objectIds = dragIds;
                st->transformDrag.startWorld = { lx, ly };
                for (std::uint64_t id : dragIds) {
                    if (const auto* o = CanvasManip::FindObjectConst(st->doc, tgt, id)) {
                        st->transformDrag.beforeSnapshots.push_back(*o);
                    }
                }
                // Also capture any magnetic connectors attached to moved objects so Ctrl+Z restores them cleanly
                const auto& scopeObjs = tgt.isCanvas ? st->doc.CanvasObjects() : st->doc.Pages()[tgt.pageIndex].objects;
                for (const auto& o : scopeObjs) {
                    if (o.kind == ObjectKind::Shape && o.shapeKind == ShapeKind::Connector) {
                        const bool attached =
                            std::find(dragIds.begin(), dragIds.end(), o.connectorFromId) != dragIds.end() ||
                            std::find(dragIds.begin(), dragIds.end(), o.connectorToId) != dragIds.end();
                        if (attached && std::find(st->transformDrag.objectIds.begin(), st->transformDrag.objectIds.end(), o.id) == st->transformDrag.objectIds.end()) {
                            st->transformDrag.objectIds.push_back(o.id);
                            st->transformDrag.beforeSnapshots.push_back(o);
                        }
                    }
                }
                if (hitObj && CanvasManip::IsPlot3DObject(*hitObj) && (shiftHeld || dragIds.size() == 1)) {
                    // Drag inside center of 3D surface rotates yaw/pitch interactively; edge moves box
                    const bool nearEdge = (lx - hitObj->bounds.x < 22.0) || (hitObj->bounds.Right() - lx < 22.0) ||
                                          (ly - hitObj->bounds.y < 28.0) || (hitObj->bounds.Bottom() - ly < 22.0);
                    if (shiftHeld || !nearEdge) {
                        st->transformDrag.is3DRotateDrag = true;
                        try {
                            auto j = nlohmann::json::parse(hitObj->plotConfigUtf8);
                            st->transformDrag.startYawDeg = j.value("yawDeg", 42.0);
                            st->transformDrag.startPitchDeg = j.value("pitchDeg", 28.0);
                        } catch (...) {}
                    }
                }
                st->panMoved = false;
                st->panStartPt = { static_cast<LONG>(sp.x), static_cast<LONG>(sp.y) };
                SetCapture(hwnd);
                InvalidateViews(st);
                return 0;
            }

            // 6. Shift-drag on PDF page selects PDF text (F-075, F-076)
            if (!isCanvas && shiftHeld) {
                st->pdfSelectingText = true;
                st->pdfSelPage = pgIdx;
                st->pdfSelAnchorLocal = { lx, ly };
                st->pdfSelRectLocal = { lx, ly, 1.0, 1.0 };
                SetCapture(hwnd);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
        }

        if (st->activeTool == ToolKind::Hand || spacePan) {
            RECT vrc{};
            GetClientRect(hwnd, &vrc);
            st->panning = true;
            st->splitPanning = (st->splitViewActive && (st->splitViewVertical ? (sp.y > static_cast<double>(vrc.bottom / 2)) : (sp.x > static_cast<double>(vrc.right / 2))));
            st->panMoved = false;
            st->panStartPt = { static_cast<LONG>(sp.x), static_cast<LONG>(sp.y) };
            st->lastPanPt = st->panStartPt;
            SetCapture(hwnd);
            return 0;
        }

        if (st->activeTool == ToolKind::Laser) {
            st->drawing = true;
            st->laserPointer.active = true;
            st->laserPointer.worldX = wpWorld.x;
            st->laserPointer.worldY = wpWorld.y;
            st->laserPointer.trail.clear();
            st->laserPointer.trail.push_back(wpWorld);
            SetCapture(hwnd);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }

        if (!insidePage) return 0;
        if (IsDocumentLockedForEdit(st)) return 0;

        if (st->activeTool == ToolKind::Eraser) {
            const ObjectTarget erTarget{ isCanvas, pgIdx };
            const double erRad = 11.0 / (std::max)(0.4, st->camera.zoom);
            const auto rawHits = CollectHits(st, isCanvas, pgIdx, lx, ly, erRad);
            const auto hits = InkEngine::FilterHitsByEraserMode(st->doc, erTarget, rawHits, st->eraserFilterMode, true);
            if (!hits.empty()) {
                if (st->eraserActionMode == EraserActionMode::PartialPixel) {
                    bool anySplit = false;
                    for (std::uint64_t hid : hits) {
                        const auto* o = CanvasManip::FindObjectConst(st->doc, erTarget, hid);
                        if (!o) continue;
                        if (o->kind == ObjectKind::InkStroke) {
                            std::vector<AnnotationObject> splits;
                            if (InkEngine::EraseStrokePartial(*o, { lx, ly }, erRad, splits)) {
                                st->cmdStack.Execute(st->doc, std::make_unique<ReplaceStrokeWithSplitsCommand>(erTarget, *o, std::move(splits)));
                                anySplit = true;
                            }
                        } else {
                            st->cmdStack.Execute(st->doc, std::make_unique<RemoveObjectCommand>(erTarget, hid));
                            anySplit = true;
                        }
                    }
                    if (anySplit) {
                        st->statusBannerUtf8 = "Borrado parcial aplicado";
                        AppendWalMutation(st, "erase_partial");
                    }
                } else {
                    st->cmdStack.Execute(st->doc, std::make_unique<BatchEraseObjectsCommand>(erTarget, hits));
                    AppendWalMutation(st, "erase_whole");
                }
                UpdateWindowTitle(st);
                InvalidateViews(st);
            }
            st->drawing = true;
            st->draftIsCanvas = isCanvas;
            st->draftPageIdx = pgIdx;
            SetCapture(hwnd);
            return 0;
        }

        if (st->activeTool == ToolKind::TextBox) {
            std::wstring text = L"";
            if (ShowTextPrompt(st->hwndMain, L"Insertar Cuadro de Texto", L"Contenido:", text) && !text.empty()) {
                AnnotationObject tb;
                tb.kind = ObjectKind::TextBox;
                tb.layerId = st->doc.ActiveLayerId();
                tb.bounds = { lx, ly, 240.0, 80.0 };
                tb.textUtf8 = WideToUtf8(text);
                tb.strokeColor = st->penColor;
                tb.fontSizePt = 14.0;
                st->cmdStack.Execute(st->doc, std::make_unique<AddObjectCommand>(ObjectTarget{ isCanvas, pgIdx }, std::move(tb)));
                AppendWalMutation(st, "add_textbox");
                UpdateWindowTitle(st);
                InvalidateViews(st);
            }
            return 0;
        }

        if (st->snapToGrid && st->activeTool != ToolKind::Lasso && st->activeTool != ToolKind::Crop) {
            const PaperPattern pat = isCanvas ? st->doc.CanvasBackground() : st->doc.Pages()[pgIdx].background;
            const DocPoint sn = InkEngine::SnapPointToGrid({ lx, ly }, pat, 24.0);
            lx = sn.x; ly = sn.y;
        }

        st->drawing = true;
        st->draftIsCanvas = isCanvas;
        st->draftPageIdx = pgIdx;
        st->draftAnchorWorld = { lx, ly };
        st->hasDraftCrop = false;
        st->draftObj = AnnotationObject{};
        st->draftObj.layerId = st->doc.ActiveLayerId();
        st->draftObj.strokeColor = st->penColor;
        st->draftObj.strokeWidth = (st->activeTool == ToolKind::Highlighter) ? 14.0 : st->penWidth;
        st->draftObj.isHighlighter = (st->activeTool == ToolKind::Highlighter);
        st->draftObj.penStyle = st->penStyle;
        st->draftObj.opacity = st->penOpacity;

        if (st->activeTool == ToolKind::Pen || st->activeTool == ToolKind::Highlighter || st->activeTool == ToolKind::Lasso) {
            st->draftObj.kind = ObjectKind::InkStroke;
            st->hasPredictedTip = false;
            if (st->activeTool == ToolKind::Lasso) {
                st->draftObj.strokeColor = DocColor::RGBA(37, 99, 235, 220);
                st->draftObj.strokeWidth = 2.0;
            } else if (st->rulerState.visible) {
                const DocPoint snapped = InkEngine::ProjectPointOntoRuler({ lx, ly }, st->rulerState);
                lx = snapped.x;
                ly = snapped.y;
            }
            const std::uint64_t relMs = CurrentStrokeRelMs(st);
            st->draftObj.inkStartTimeMs = relMs;
            st->draftObj.inkEndTimeMs = relMs;
            st->draftObj.inkPoints.push_back({ lx, ly, pressure, tiltX, tiltY, relMs });
        } else if (st->activeTool == ToolKind::ShapeRect) {
            st->draftObj.kind = ObjectKind::Shape;
            st->draftObj.shapeKind = ShapeKind::Rectangle;
            st->draftObj.bounds = { lx, ly, 1.0, 1.0 };
        } else if (st->activeTool == ToolKind::ShapeArrow) {
            st->draftObj.kind = ObjectKind::Shape;
            st->draftObj.shapeKind = ShapeKind::Arrow;
            st->draftObj.shapeStart = { lx, ly };
            st->draftObj.shapeEnd = { lx, ly };
        } else if (st->activeTool == ToolKind::Crop) {
            st->hasDraftCrop = true;
            st->draftCropPageLocal = { lx, ly, 1.0, 1.0 };
        }

        SetCapture(hwnd);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_POINTERUPDATE:
    case WM_MOUSEMOVE: {
        if (!st) break;
        if (msg == WM_MOUSEMOVE && st->draggingOpacitySlider && st->appearancePopoverOpen) {
            POINT ptMain{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            MapWindowPoints(hwnd, st->hwndMain, &ptMain, 1);
            UpdateAppearanceFromPoint(st, ptMain, true);
            return 0;
        }
        float pressure = 0.55f;
        float tiltX = 0.0f;
        float tiltY = 0.0f;
        DocPoint sp{};
        if (msg == WM_POINTERUPDATE) {
            const UINT32 pid = GET_POINTERID_WPARAM(wp);
            POINTER_INFO pi{};
            if (GetPointerInfo(pid, &pi)) {
                if (pi.pointerType == PT_TOUCH && (GetTickCount64() - st->lastPenInputTickMs) < 1200ull) {
                    return 0;
                }
                POINT pt = pi.ptPixelLocation;
                ScreenToClient(hwnd, &pt);
                sp = { static_cast<double>(pt.x), static_cast<double>(pt.y) };
                POINTER_PEN_INFO pen{};
                if (pi.pointerType == PT_PEN && GetPointerPenInfo(pid, &pen)) {
                    st->lastPenInputTickMs = GetTickCount64();
                    pressure = std::clamp(static_cast<float>(pen.pressure) / 1024.0f, 0.1f, 1.0f);
                    tiltX = static_cast<float>(pen.tiltX);
                    tiltY = static_cast<float>(pen.tiltY);
                }
            }
        } else {
            extractPointerWorld(lp, pressure, sp);
        }

        if (st->uiPrefs.accessibility.readingRulerEnabled && std::abs(st->readingRulerCursorY - sp.y) >= 1.5) {
            st->readingRulerCursorY = sp.y;
            if (!st->drawing && !st->panning && !st->transformDrag.active) {
                InvalidateRect(hwnd, nullptr, FALSE);
            }
        }

        if (st->transformDrag.active) {
            if (std::hypot(sp.x - st->panStartPt.x, sp.y - st->panStartPt.y) > 3.0) st->panMoved = true;
        const DocPoint wpWorld = st->camera.ScreenToWorld(sp.x, sp.y);
            double lx = wpWorld.x, ly = wpWorld.y;
            if (!st->transformDrag.target.isCanvas) {
                if (const auto* pl = st->doc.Layout().PlacementAt(st->transformDrag.target.pageIndex)) {
                    const DocRect wr = pl->WorldRect();
                    lx -= wr.x; ly -= wr.y;
                }
            }
            const double dx = lx - st->transformDrag.startWorld.x;
            const double dy = ly - st->transformDrag.startWorld.y;

            if (st->transformDrag.is3DRotateDrag && !st->transformDrag.objectIds.empty()) {
                if (AnnotationObject* obj = CanvasManip::FindObjectMut(st->doc, st->transformDrag.target, st->transformDrag.objectIds[0])) {
                    CanvasManip::UpdatePlot3DRotation(*obj, st->transformDrag.startYawDeg + dx * 0.75, st->transformDrag.startPitchDeg - dy * 0.55);
                    st->doc.BumpRevision();
                }
            } else if (st->transformDrag.handle == CanvasManip::HandleKind::Body) {
                for (std::size_t i = 0; i < st->transformDrag.objectIds.size() && i < st->transformDrag.beforeSnapshots.size(); ++i) {
                    const auto& snap = st->transformDrag.beforeSnapshots[i];
                    if (snap.kind == ObjectKind::Shape && snap.shapeKind == ShapeKind::Connector) continue;
                    if (AnnotationObject* obj = CanvasManip::FindObjectMut(st->doc, st->transformDrag.target, st->transformDrag.objectIds[i])) {
                        *obj = snap;
                        CanvasManip::TranslateAnnotationObject(*obj, dx, dy);
                        InkEngine::UpdateMagneticConnectors(st->doc, st->transformDrag.target, obj->id);
                    }
                }
                st->doc.BumpRevision();
            } else if (st->transformDrag.handle == CanvasManip::HandleKind::Rotate && !st->transformDrag.objectIds.empty()) {
                if (AnnotationObject* obj = CanvasManip::FindObjectMut(st->doc, st->transformDrag.target, st->transformDrag.objectIds[0])) {
                    const double cx = st->transformDrag.initialBounds.x + st->transformDrag.initialBounds.w * 0.5;
                    const double cy = st->transformDrag.initialBounds.y + st->transformDrag.initialBounds.h * 0.5;
                    const double ang = std::atan2(ly - cy, lx - cx);
                    const double deltaDeg = (ang - st->transformDrag.initialAngleRad) * (180.0 / 3.14159265358979323846);
                    obj->rotationDeg = std::fmod(st->transformDrag.initialRotDeg + deltaDeg + 3600.0, 360.0);
                    st->doc.BumpRevision();
                }
            } else if (!st->transformDrag.objectIds.empty() && !st->transformDrag.beforeSnapshots.empty()) {
                if (AnnotationObject* obj = CanvasManip::FindObjectMut(st->doc, st->transformDrag.target, st->transformDrag.objectIds[0])) {
                    const DocRect nb = CanvasManip::ComputeResizedBounds(st->transformDrag.handle, st->transformDrag.initialBounds, dx, dy);
                    CanvasManip::ResizeAnnotationObject(*obj, st->transformDrag.beforeSnapshots[0], nb);
                    InkEngine::UpdateMagneticConnectors(st->doc, st->transformDrag.target, obj->id);
                    st->doc.BumpRevision();
                }
            }
            InvalidateViews(st);
            return 0;
        }

        if (st->pdfSelectingText) {
        const DocPoint wpWorld = st->camera.ScreenToWorld(sp.x, sp.y);
            if (const auto* pl = st->doc.Layout().PlacementAt(st->pdfSelPage)) {
                const DocRect wr = pl->WorldRect();
                const double lx = wpWorld.x - wr.x;
                const double ly = wpWorld.y - wr.y;
                st->pdfSelRectLocal = DocRect::FromMinMax(
                    (std::min)(st->pdfSelAnchorLocal.x, lx), (std::min)(st->pdfSelAnchorLocal.y, ly),
                    (std::max)(st->pdfSelAnchorLocal.x, lx), (std::max)(st->pdfSelAnchorLocal.y, ly));
            }
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }

        if (st->panning) {
            if (std::hypot(sp.x - st->panStartPt.x, sp.y - st->panStartPt.y) > 3.5) {
                st->panMoved = true;
            }
            if (std::hypot(sp.x - st->rbuttonDownPt.x, sp.y - st->rbuttonDownPt.y) > 4.0) {
                st->rbuttonMoved = true;
            }
            const double dx = sp.x - st->lastPanPt.x;
            const double dy = sp.y - st->lastPanPt.y;
            Camera2D& panCam = st->splitPanning ? st->splitCamera : st->camera;
            panCam.panX -= dx / panCam.zoom;
            panCam.panY -= dy / panCam.zoom;
            st->lastPanPt = { static_cast<LONG>(sp.x), static_cast<LONG>(sp.y) };
            if (!st->splitPanning) RefreshActivePageFromCamera(st);
            InvalidateViews(st);
            return 0;
        }

        if (!st->drawing) {
            // Hover Link Preview Card (OB-LINK-045) over Graph nodes or TextBoxes containing [[wikilinks]]
            bool foundHover = false;
            std::string hTitle, hExcerpt;
            if (st->graphOverlayVisible) {
                RECT vpRc{};
                GetClientRect(hwnd, &vpRc);
                const DocRect gr = OverlayGeometry::GraphPanelRect(
                    static_cast<int>(vpRc.right - vpRc.left), static_cast<int>(vpRc.bottom - vpRc.top));
                if (gr.Contains(sp.x, sp.y)) {
                    const double padX = 36.0, padTop = 44.0, padBot = 28.0;
                    const double sx = (gr.w - padX * 2.0) / 800.0;
                    const double sy = (gr.h - padTop - padBot) / 560.0;
                    for (const auto& nd : st->activeGraphView.nodes) {
                        const double nx = gr.x + padX + nd.x * sx;
                        const double ny = gr.y + padTop + nd.y * sy;
                        if (std::hypot(sp.x - nx, sp.y - ny) <= 13.0) {
                            const auto prev = st->knowledgeVault.ResolveLinkPreview(nd.labelUtf8);
                            if (prev.found) {
                                foundHover = true;
                                hTitle = prev.targetTitleUtf8;
                                hExcerpt = prev.previewExcerptUtf8;
                            }
                            break;
                        }
                    }
                }
            } else if (!st->dbPanelVisible && !st->readingViewMode && st->knowledgeVault.TotalNoteCount(false) > 0) {
                const DocPoint wpHover = st->camera.ScreenToWorld(sp.x, sp.y);
                const bool isCanvas = (st->doc.Mode() == DocumentMode::InfiniteCanvas);
                std::size_t hPg = st->activePageIndex;
                double hlx = wpHover.x, hly = wpHover.y;
                const bool onPg = isCanvas || st->doc.Layout().HitTestWorldPoint(wpHover.x, wpHover.y, hPg, hlx, hly);
                if (onPg) {
                    const auto hits = CollectHits(st, isCanvas, hPg, hlx, hly, 6.0);
                    if (!hits.empty()) {
                        if (const auto* ho = CanvasManip::FindObjectConst(st->doc, ObjectTarget{ isCanvas, hPg }, hits.back())) {
                            if (ho->kind == ObjectKind::TextBox) {
                                const auto p0 = ho->textUtf8.find("[[");
                                const auto p1 = (p0 != std::string::npos) ? ho->textUtf8.find("]]", p0 + 2) : std::string::npos;
                                if (p0 != std::string::npos && p1 != std::string::npos && p1 > p0 + 2) {
                                    const std::string targetLink = ho->textUtf8.substr(p0 + 2, p1 - (p0 + 2));
                                    const auto prev = st->knowledgeVault.ResolveLinkPreview(targetLink);
                                    if (prev.found) {
                                        foundHover = true;
                                        hTitle = prev.targetTitleUtf8;
                                        hExcerpt = prev.previewExcerptUtf8;
                                    }
                                }
                            }
                        }
                    }
                }
            }
            if (foundHover != st->hasHoverPreview || (foundHover && (hTitle != st->hoverPreviewTitleUtf8 ||
                    std::hypot(sp.x - st->hoverPreviewScreenPt.x, sp.y - st->hoverPreviewScreenPt.y) > 12.0))) {
                st->hasHoverPreview = foundHover;
                st->hoverPreviewScreenPt = sp;
                st->hoverPreviewTitleUtf8 = std::move(hTitle);
                st->hoverPreviewExcerptUtf8 = std::move(hExcerpt);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }

        if (st->drawingInZoomBox && st->zoomWritingBox.active) {
            RECT vpRc{};
            GetClientRect(hwnd, &vpRc);
            const DocRect dock = OverlayGeometry::ZoomBoxDockRect(
                static_cast<int>(vpRc.right - vpRc.left), static_cast<int>(vpRc.bottom - vpRc.top));
            const double waL = dock.x + 12.0, waT = dock.y + 26.0;
            const double waW = (std::max)(1.0, dock.w - 24.0), waH = (std::max)(1.0, dock.h - 36.0);
            const double rx = std::clamp((sp.x - waL) / waW, 0.0, 1.0);
            const double ry = std::clamp((sp.y - waT) / waH, 0.0, 1.0);
            const double plx = st->zoomWritingBox.pageTargetRect.x + rx * st->zoomWritingBox.pageTargetRect.w;
            const double ply = st->zoomWritingBox.pageTargetRect.y + ry * st->zoomWritingBox.pageTargetRect.h;
            if (st->draftObj.inkPoints.empty() ||
                std::hypot(plx - st->draftObj.inkPoints.back().x, ply - st->draftObj.inkPoints.back().y) >= 0.6) {
                const std::uint64_t relMs = CurrentStrokeRelMs(st);
                st->draftObj.inkEndTimeMs = relMs;
                st->draftObj.inkPoints.push_back({ plx, ply, pressure, tiltX, tiltY, relMs });
            }
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        const DocPoint wpWorld = st->camera.ScreenToWorld(sp.x, sp.y);
        if (st->activeTool == ToolKind::Laser) {
            st->laserPointer.active = true;
            st->laserPointer.worldX = wpWorld.x;
            st->laserPointer.worldY = wpWorld.y;
            st->laserPointer.trail.push_back(wpWorld);
            if (st->laserPointer.trail.size() > 28) {
                st->laserPointer.trail.erase(st->laserPointer.trail.begin());
            }
            InvalidateViews(st);
            return 0;
        }

        double lx = wpWorld.x, ly = wpWorld.y;
        if (!st->draftIsCanvas) {
            if (const auto* pl = st->doc.Layout().PlacementAt(st->draftPageIdx)) {
                const DocRect wr = pl->WorldRect();
                lx = wpWorld.x - wr.x;
                ly = wpWorld.y - wr.y;
            }
        }

        // Continuous erasing on drag (both WholeStroke & PartialPixel modes)
        if (st->activeTool == ToolKind::Eraser) {
            const ObjectTarget erTarget{ st->draftIsCanvas, st->draftPageIdx };
            const double erRad = 11.0 / (std::max)(0.4, st->camera.zoom);
            const auto rawHits = CollectHits(st, st->draftIsCanvas, st->draftPageIdx, lx, ly, erRad);
            const auto hits = InkEngine::FilterHitsByEraserMode(st->doc, erTarget, rawHits, st->eraserFilterMode, true);
            if (!hits.empty()) {
                if (st->eraserActionMode == EraserActionMode::PartialPixel) {
                    for (std::uint64_t hid : hits) {
                        const auto* o = CanvasManip::FindObjectConst(st->doc, erTarget, hid);
                        if (!o) continue;
                        if (o->kind == ObjectKind::InkStroke) {
                            std::vector<AnnotationObject> splits;
                            if (InkEngine::EraseStrokePartial(*o, { lx, ly }, erRad, splits)) {
                                st->cmdStack.Execute(st->doc, std::make_unique<ReplaceStrokeWithSplitsCommand>(erTarget, *o, std::move(splits)));
                            }
                        } else {
                            st->cmdStack.Execute(st->doc, std::make_unique<RemoveObjectCommand>(erTarget, hid));
                        }
                    }
                } else {
                    st->cmdStack.Execute(st->doc, std::make_unique<BatchEraseObjectsCommand>(erTarget, hits));
                }
                InvalidateViews(st);
            }
            return 0;
        }

        if (st->draftObj.kind == ObjectKind::InkStroke) {
            if (st->hasPredictedTip && st->draftObj.inkPoints.size() >= 2) {
                st->draftObj.inkPoints.pop_back();
                st->hasPredictedTip = false;
            }

            auto appendLocalSample = [&](double sxLocal, double syLocal, float pr, float tx, float ty) {
                if (st->activeTool != ToolKind::Lasso) {
                    if (st->rulerState.visible) {
                        const DocPoint snapped = InkEngine::ProjectPointOntoRuler({ sxLocal, syLocal }, st->rulerState);
                        sxLocal = snapped.x;
                        syLocal = snapped.y;
                    } else if (st->snapToGrid) {
                        const PaperPattern pat = st->draftIsCanvas ? st->doc.CanvasBackground() : st->doc.Pages()[st->draftPageIdx].background;
                        const DocPoint sn = InkEngine::SnapPointToGrid({ sxLocal, syLocal }, pat, 24.0);
                        sxLocal = sn.x;
                        syLocal = sn.y;
                    }
                }
                if (!st->draftObj.inkPoints.empty()) {
                    const auto& prev = st->draftObj.inkPoints.back();
                    if (std::hypot(sxLocal - prev.x, syLocal - prev.y) >= 1.1) {
                        const std::uint64_t relMs = CurrentStrokeRelMs(st);
                        st->draftObj.inkEndTimeMs = relMs;
                        st->draftObj.inkPoints.push_back({ sxLocal, syLocal, pr, tx, ty, relMs });
                    }
                }
            };

            bool ingestedCoalesced = false;
            if (msg == WM_POINTERUPDATE) {
                const UINT32 pid = GET_POINTERID_WPARAM(wp);
                POINTER_INFO pi{};
                if (GetPointerInfo(pid, &pi) && pi.historyCount > 1) {
                    UINT32 count = (std::min<UINT32>)(pi.historyCount, 64u);
                    if (pi.pointerType == PT_PEN) {
                        std::vector<POINTER_PEN_INFO> penHist(count);
                        if (GetPointerPenInfoHistory(pid, &count, penHist.data()) && count > 0) {
                            for (int hi = static_cast<int>(count) - 1; hi >= 0; --hi) {
                                POINT hpt = penHist[static_cast<std::size_t>(hi)].pointerInfo.ptPixelLocation;
                                ScreenToClient(hwnd, &hpt);
                                const DocPoint hw = st->camera.ScreenToWorld(hpt.x, hpt.y);
                                double hlx = hw.x, hly = hw.y;
                                if (!st->draftIsCanvas) {
                                    if (const auto* pl = st->doc.Layout().PlacementAt(st->draftPageIdx)) {
                                        const DocRect wr = pl->WorldRect();
                                        hlx -= wr.x; hly -= wr.y;
                                    }
                                }
                                const float hPr = std::clamp(static_cast<float>(penHist[static_cast<std::size_t>(hi)].pressure) / 1024.0f, 0.1f, 1.0f);
                                appendLocalSample(hlx, hly, hPr,
                                    static_cast<float>(penHist[static_cast<std::size_t>(hi)].tiltX),
                                    static_cast<float>(penHist[static_cast<std::size_t>(hi)].tiltY));
                            }
                            ingestedCoalesced = true;
                        }
                    } else {
                        std::vector<POINTER_INFO> ptHist(count);
                        if (GetPointerInfoHistory(pid, &count, ptHist.data()) && count > 0) {
                            for (int hi = static_cast<int>(count) - 1; hi >= 0; --hi) {
                                POINT hpt = ptHist[static_cast<std::size_t>(hi)].ptPixelLocation;
                                ScreenToClient(hwnd, &hpt);
                                const DocPoint hw = st->camera.ScreenToWorld(hpt.x, hpt.y);
                                double hlx = hw.x, hly = hw.y;
                                if (!st->draftIsCanvas) {
                                    if (const auto* pl = st->doc.Layout().PlacementAt(st->draftPageIdx)) {
                                        const DocRect wr = pl->WorldRect();
                                        hlx -= wr.x; hly -= wr.y;
                                    }
                                }
                                appendLocalSample(hlx, hly, pressure, 0.0f, 0.0f);
                            }
                            ingestedCoalesced = true;
                        }
                    }
                }
            }
            if (!ingestedCoalesced) {
                appendLocalSample(lx, ly, pressure, tiltX, tiltY);
            }

            if (st->activeTool != ToolKind::Lasso && !st->rulerState.visible && !st->snapToGrid && st->draftObj.inkPoints.size() >= 3) {
                InkPoint pred{};
                if (InkEngine::PredictNextInkPoint(st->draftObj.inkPoints, pred, 12.0) &&
                    std::hypot(pred.x - st->draftObj.inkPoints.back().x, pred.y - st->draftObj.inkPoints.back().y) >= 0.4) {
                    st->draftObj.inkPoints.push_back(pred);
                    st->hasPredictedTip = true;
                }
            }
            if (st->vitralWetInkEnabled && st->vitralCompositor.IsAttached() && st->activeTool != ToolKind::Lasso) {
                const InkPoint* tipPtr = (st->hasPredictedTip && !st->draftObj.inkPoints.empty())
                    ? &st->draftObj.inkPoints.back()
                    : nullptr;
                st->vitralCompositor.PresentWetInkStroke(st->draftObj, st->camera, tipPtr, nullptr);
            }
        } else if (st->hasDraftCrop) {
            st->draftCropPageLocal = DocRect::FromMinMax(
                (std::min)(st->draftAnchorWorld.x, lx), (std::min)(st->draftAnchorWorld.y, ly),
                (std::max)(st->draftAnchorWorld.x, lx), (std::max)(st->draftAnchorWorld.y, ly));
        } else if (st->draftObj.shapeKind == ShapeKind::Rectangle) {
            st->draftObj.bounds = DocRect::FromMinMax(
                (std::min)(st->draftAnchorWorld.x, lx), (std::min)(st->draftAnchorWorld.y, ly),
                (std::max)(st->draftAnchorWorld.x, lx), (std::max)(st->draftAnchorWorld.y, ly));
        } else if (st->draftObj.shapeKind == ShapeKind::Arrow) {
            st->draftObj.shapeEnd = { lx, ly };
        }
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_POINTERUP:
    case WM_LBUTTONUP: {
        if (!st) break;
        auto restoreStylusTempTool = [&]() {
            if (st->invertedTempEraser || st->barrelTempLasso) {
                st->activeTool = st->savedToolBeforeStylusMod;
                st->invertedTempEraser = false;
                st->barrelTempLasso = false;
            }
        };
        if (msg == WM_LBUTTONUP && st->draggingOpacitySlider) {
            st->draggingOpacitySlider = false;
            ReleaseCapture();
            return 0;
        }
        if (st->transformDrag.active) {
            st->transformDrag.active = false;
            ReleaseCapture();
            if (st->panMoved && !st->transformDrag.beforeSnapshots.empty()) {
                // Commit undoable batch transform snapshot!
                std::vector<AnnotationObject> afterSnaps;
                for (std::uint64_t id : st->transformDrag.objectIds) {
                    if (const auto* cur = CanvasManip::FindObjectConst(st->doc, st->transformDrag.target, id)) {
                        afterSnaps.push_back(*cur);
                    }
                }
                if (afterSnaps.size() == st->transformDrag.beforeSnapshots.size()) {
                    // Restore pre-drag state cleanly so CommandStack::Execute records proper before->after
                    for (std::size_t i = 0; i < st->transformDrag.objectIds.size(); ++i) {
                        if (AnnotationObject* m = CanvasManip::FindObjectMut(st->doc, st->transformDrag.target, st->transformDrag.objectIds[i])) {
                            *m = st->transformDrag.beforeSnapshots[i];
                        }
                    }
                    st->cmdStack.Execute(st->doc, std::make_unique<BatchModifyObjectsCommand>(
                        st->transformDrag.target,
                        std::move(st->transformDrag.beforeSnapshots),
                        std::move(afterSnaps),
                        st->transformDrag.is3DRotateDrag ? "Rotar 3D" : "Transformar objeto"));
                    AppendWalMutation(st, "transform_obj");
                }
            } else if (!st->panMoved && st->selectedObjectId != 0) {
                if (auto* selObj = CanvasManip::FindObjectMut(st->doc, st->transformDrag.target, st->selectedObjectId)) {
                    const double clickLx = st->transformDrag.startWorld.x;
                    const double clickLy = st->transformDrag.startWorld.y;
                    if (selObj->kind == ObjectKind::VideoClip) {
                        const double barTop = selObj->bounds.Bottom() - (std::min)(28.0, selObj->bounds.h * 0.25);
                        const double trackPadL = 11.0 / (std::max)(0.25, st->camera.zoom);
                        const double trackPadR = 93.0 / (std::max)(0.25, st->camera.zoom);
                        const double trackX0 = selObj->bounds.x + trackPadL;
                        const double trackX1 = (std::max)(trackX0 + 8.0, selObj->bounds.Right() - trackPadR);
                        const std::uint64_t durMs = (st->videoPlayer.ActiveObjectId() == selObj->id && st->videoPlayer.DurationMs() > 0)
                            ? st->videoPlayer.DurationMs() : selObj->videoDurationMs;
                        if (clickLy >= barTop && durMs > 0) {
                            const double frac = std::clamp((clickLx - trackX0) / (trackX1 - trackX0), 0.0, 1.0);
                            const std::uint64_t seekMs = static_cast<std::uint64_t>(frac * static_cast<double>(durMs));
                            selObj->videoPositionMs = seekMs;
                            if (st->videoPlayer.ActiveObjectId() == selObj->id) {
                                st->videoPlayer.SeekMs(seekMs);
                            }
                        } else if ((GetKeyState(VK_CONTROL) & 0x8000) != 0) {
                            ExecuteToolbarCommand(st, CMD_MEDIA_PLAY_PAUSE);
                        }
                    } else if (selObj->kind == ObjectKind::HtmlEmbed && st->activeHtmlObjectId == selObj->id) {
                        const double hdrBot = selObj->bounds.y + (std::min)(28.0, selObj->bounds.h * 0.24);
                        if (clickLy <= hdrBot) {
                            ExecuteToolbarCommand(st, CMD_HTML_FREEZE_RESUME);
                        }
                    } else if (selObj->kind == ObjectKind::LinkCard && ((GetKeyState(VK_CONTROL) & 0x8000) != 0 || st->readingViewMode)) {
                        if (selObj->linkTargetPageIndex >= 0 && static_cast<std::size_t>(selObj->linkTargetPageIndex) < st->doc.Pages().size()) {
                            st->doc.SetMode(DocumentMode::PaginatedPdf);
                            CenterCameraOnPage(st, static_cast<std::size_t>(selObj->linkTargetPageIndex));
                            LayoutMainChildren(st);
                        } else if (IsSafeExternalLinkUrl(selObj->linkUrlUtf8)) {
                            ShellExecuteW(st->hwndMain, L"open", Utf8ToWide(selObj->linkUrlUtf8).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                            st->statusBannerUtf8 = "Enlace abierto: " + ExtractUrlDomainUtf8(selObj->linkUrlUtf8);
                        }
                    } else if (selObj->kind == ObjectKind::TextBox && ((GetKeyState(VK_CONTROL) & 0x8000) != 0 || st->readingViewMode)) {
                        InlineUrlSpan hitUrl{};
                        if (st->renderer.HitTestTextBoxInlineUrl(*selObj, clickLx, clickLy, st->camera.zoom,
                                st->uiPrefs.accessibility.dyslexiaFriendlyMode, hitUrl) &&
                            IsSafeExternalLinkUrl(hitUrl.normalizedUrlUtf8)) {
                            ShellExecuteW(st->hwndMain, L"open", Utf8ToWide(hitUrl.normalizedUrlUtf8).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                            st->statusBannerUtf8 = "Enlace abierto desde texto: " + ExtractUrlDomainUtf8(hitUrl.normalizedUrlUtf8);
                        }
                    } else {
                        AppActions::ToggleStudyTapeIfHit(
                            st->doc, st->cmdStack, st->transformDrag.target,
                            st->selectedObjectId, st->statusBannerUtf8);
                    }
                }
            }
            UpdateWindowTitle(st);
            InvalidateViews(st);
            restoreStylusTempTool();
            return 0;
        }
        if (st->pdfSelectingText) {
            st->pdfSelectingText = false;
            ReleaseCapture();
            if (st->pdfSelPage < st->doc.Pages().size() && !st->pdfSelRectLocal.Empty()) {
                const auto& pg = st->doc.Pages()[st->pdfSelPage];
                std::vector<DocRect> quads;
                const std::string extracted = CanvasManip::ExtractPdfTextInRect(
                    pg, st->pdfSelRectLocal, pg.EffectiveWidthPt(), pg.EffectiveHeightPt(), &quads);
                if (!extracted.empty()) {
                    st->lastSelectedPdfTextUtf8 = extracted;
                    CanvasManip::CopyTextToClipboardWin32(st->hwndMain, extracted);
                    // Also record semantic QuadPoints highlight when selection covers >= 12pt
                    if (st->pdfSelRectLocal.w >= 12.0 && !quads.empty()) {
                        AnnotationObject hl{};
                        hl.kind = ObjectKind::Shape;
                        hl.shapeKind = ShapeKind::Rectangle;
                        hl.layerId = st->doc.ActiveLayerId();
                        hl.bounds = st->pdfSelRectLocal;
                        hl.fillColor = DocColor::RGBA(253, 224, 71, 95);
                        hl.strokeColor = DocColor::RGBA(234, 179, 8, 120);
                        hl.strokeWidth = 0.8;
                        hl.isHighlighter = true;
                        hl.textUtf8 = extracted;
                        hl.pdfQuadPointsNorm = quads;
                        st->cmdStack.Execute(st->doc, std::make_unique<AddObjectCommand>(ObjectTarget{ false, st->pdfSelPage }, std::move(hl)));
                    }
                    st->statusBannerUtf8 = "Texto PDF copiado y resaltado (QuadPoints): \"" + extracted.substr(0, 48) + "\"";
                }
            }
            st->pdfSelRectLocal = {};
            InvalidateViews(st);
            restoreStylusTempTool();
            return 0;
        }
        if (st->panning) {
            st->panning = false;
            st->splitPanning = false;
            ReleaseCapture();
            if (!st->panMoved && st->activeTool == ToolKind::Hand) {
                st->selectedObjectId = 0;
                st->lassoSelectedIds.clear();
                UpdateWindowTitle(st);
                InvalidateViews(st);
            }
            restoreStylusTempTool();
            return 0;
        }
        if (!st->drawing) { restoreStylusTempTool(); return 0; }
        st->drawing = false;
        const bool wasZoomBoxStroke = st->drawingInZoomBox;
        st->drawingInZoomBox = false;
        ReleaseCapture();

        if (st->activeTool == ToolKind::Eraser) {
            UpdateWindowTitle(st);
            InvalidateViews(st);
            restoreStylusTempTool();
            return 0;
        }

        if (st->activeTool == ToolKind::Laser) {
            st->laserPointer.active = false;
            InvalidateViews(st);
            restoreStylusTempTool();
            return 0;
        }

        if (st->hasDraftCrop) {
            const bool shiftHeld = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
            if (!st->draftIsCanvas && shiftHeld && st->draftPageIdx < st->doc.Pages().size()) {
                // Shift + Crop on paginated page: legacy full-page margin crop
                const auto& pg = st->doc.Pages()[st->draftPageIdx];
                const double pw = (std::max)(1.0, pg.EffectiveWidthPt());
                const double ph = (std::max)(1.0, pg.EffectiveHeightPt());
                if (st->draftCropPageLocal.w >= 24.0 && st->draftCropPageLocal.h >= 24.0) {
                    NormalizedCropRect nc{
                        pg.crop.left + (st->draftCropPageLocal.x / pw) * (pg.crop.right - pg.crop.left),
                        pg.crop.top + (st->draftCropPageLocal.y / ph) * (pg.crop.bottom - pg.crop.top),
                        pg.crop.left + (st->draftCropPageLocal.Right() / pw) * (pg.crop.right - pg.crop.left),
                        pg.crop.top + (st->draftCropPageLocal.Bottom() / ph) * (pg.crop.bottom - pg.crop.top)
                    };
                    nc.Clamp();
                    st->cmdStack.Execute(st->doc, std::make_unique<CropPageCommand>(st->draftPageIdx, nc));
                }
            } else if (st->draftCropPageLocal.w >= 14.0 && st->draftCropPageLocal.h >= 14.0) {
                double ox = 0.0, oy = 0.0;
                if (!st->draftIsCanvas) {
                    if (const auto* pl = st->doc.Layout().PlacementAt(st->draftPageIdx)) {
                        ox = pl->WorldRect().x;
                        oy = pl->WorldRect().y;
                    }
                }
                const DocRect worldRect{
                    ox + st->draftCropPageLocal.x,
                    oy + st->draftCropPageLocal.y,
                    st->draftCropPageLocal.w,
                    st->draftCropPageLocal.h
                };
                st->lastSnipRectWorld = worldRect;
                st->lastSnipPolyWorld.clear();
                st->hasLastSnipRegion = true;
                SnipWorldRegionAsImage(st, worldRect, nullptr);
            }
            st->hasDraftCrop = false;
        } else if (st->draftObj.kind == ObjectKind::InkStroke) {
            if (st->vitralWetInkEnabled && st->vitralCompositor.IsAttached()) {
                st->vitralCompositor.EndWetInkStroke(nullptr);
            }
            if (st->hasPredictedTip && st->draftObj.inkPoints.size() >= 2) {
                st->draftObj.inkPoints.pop_back();
                st->hasPredictedTip = false;
            }
            const bool isLasso = (st->activeTool == ToolKind::Lasso);
            // «Mantener para ajustar» de verdad: tiempo que el lápiz quedó quieto antes de levantarse.
            // Solo se guarda un punto nuevo cuando el lápiz se mueve, así que el último punto marca
            // el último movimiento.
            const std::uint64_t nowRelMs = CurrentStrokeRelMs(st);
            const std::uint64_t lastMoveMs = st->draftObj.inkPoints.empty() ? nowRelMs : st->draftObj.inkPoints.back().timestampMs;
            const std::uint64_t heldStillMs = (nowRelMs > lastMoveMs) ? (nowRelMs - lastMoveMs) : 0ull;
            const bool snapThisStroke = InkEngine::ShouldSnapHeldShape(st->snapShapes, heldStillMs);
            // Flexcil Live Gesture Mode interception (L-capture / Box-capture / Underline / Bracket)
            if (!wasZoomBoxStroke && !isLasso && !st->draftIsCanvas &&
                st->flexcilOverlay.IsGestureModeActive() && st->draftObj.inkPoints.size() >= 4) {
                FlexcilGestureResult gres{};
                std::uint64_t noteObjId = 0, linkId = 0;
                if (st->flexcilOverlay.ApplyGestureStrokeOnDocument(
                        st->doc, st->activePdfSourcePathUtf8, st->draftPageIdx,
                        st->draftObj.inkPoints, &gres, &noteObjId, &linkId)) {
                    st->flexcilOverlay.SetPopupNoteVisible(true);
                    st->statusBannerUtf8 = "Gesto Flexcil capturado y citado en Nota de estudio (p\xC3\xA1g. " +
                        std::to_string(st->draftPageIdx + 1) + ")";
                    restoreStylusTempTool();
                    UpdateWindowTitle(st);
                    InvalidateViews(st);
                    return 0;
                }
            }
            std::vector<DocPoint> lassoPolyWorld;
            DocRect lassoWorldRect{};
            if (isLasso && st->draftObj.inkPoints.size() >= 3) {
                double ox = 0.0, oy = 0.0;
                if (!st->draftIsCanvas) {
                    if (const auto* pl = st->doc.Layout().PlacementAt(st->draftPageIdx)) {
                        ox = pl->WorldRect().x;
                        oy = pl->WorldRect().y;
                    }
                }
                double minX = 1e18, minY = 1e18, maxX = -1e18, maxY = -1e18;
                lassoPolyWorld.reserve(st->draftObj.inkPoints.size());
                for (const auto& pt : st->draftObj.inkPoints) {
                    const double wx = ox + pt.x;
                    const double wy = oy + pt.y;
                    lassoPolyWorld.push_back({ wx, wy });
                    minX = (std::min)(minX, wx);
                    minY = (std::min)(minY, wy);
                    maxX = (std::max)(maxX, wx);
                    maxY = (std::max)(maxY, wy);
                }
                lassoWorldRect = DocRect::FromMinMax(minX, minY, maxX, maxY);
            }
            AppActions::HandleStrokeCompletedAction(
                st->doc,
                st->cmdStack,
                ObjectTarget{ st->draftIsCanvas, st->draftPageIdx },
                st->draftObj,
                isLasso,
                snapThisStroke,
                st->penStabilization,
                st->lassoSelectedIds,
                st->selectedObjectId,
                st->statusBannerUtf8,
                st->scribbleEraseEnabled);
            st->selectedIsCanvas = st->draftIsCanvas;
            st->selectedPageIndex = st->draftPageIdx;
            if (wasZoomBoxStroke && st->zoomWritingBox.active && !st->draftObj.inkPoints.empty()) {
                if (SmartScriptReflowEngine::UpdateZoomWritingBoxOnStroke(st->zoomWritingBox, st->draftObj.inkPoints)) {
                    st->statusBannerUtf8 = "Caja de Zoom: auto-avance aplicado (avances=" +
                        std::to_string(st->zoomWritingBox.autoAdvanceCount) + ", saltos=" +
                        std::to_string(st->zoomWritingBox.lineWrapCount) + ")";
                }
            }
            if (isLasso && lassoWorldRect.w >= 14.0 && lassoWorldRect.h >= 14.0) {
                st->lastSnipRectWorld = lassoWorldRect;
                st->lastSnipPolyWorld = std::move(lassoPolyWorld);
                st->hasLastSnipRegion = true;
                // When user circles part of a printed document where no separate unlocked objects were enclosed
                // (or holds Shift while lassoing), automatically copy the circular/freehand cutout as an image!
                if (st->lassoSelectedIds.empty() || ((GetKeyState(VK_SHIFT) & 0x8000) != 0)) {
                    SnipWorldRegionAsImage(st, st->lastSnipRectWorld, &st->lastSnipPolyWorld);
                }
            }
            AppendWalMutation(st, "add_ink");
        } else {
            st->draftObj.RecomputeBounds();
            if (!st->draftObj.bounds.Empty()) {
                st->cmdStack.Execute(st->doc, std::make_unique<AddObjectCommand>(
                    ObjectTarget{ st->draftIsCanvas, st->draftPageIdx }, std::move(st->draftObj)));
                st->selectedIsCanvas = st->draftIsCanvas;
                st->selectedPageIndex = st->draftPageIdx;
                st->selectedObjectId = AppActions::LastInsertedId(st->doc, ObjectTarget{ st->draftIsCanvas, st->draftPageIdx });
                AppendWalMutation(st, "add_shape");
            }
        }
        restoreStylusTempTool();
        UpdateWindowTitle(st);
        InvalidateViews(st);
        return 0;
    }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// ---------------- Flat Zero-GPU guías de interfaz Appearance & Performance Popover ----------------


} // namespace DocStudio::App
