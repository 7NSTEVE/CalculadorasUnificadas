#include "studio_app_state.hpp"
#include "studio_win32_ui_builder.hpp"

namespace DocStudio::App {

namespace {
void TrackRegistryMenuAndDispatch(StudioAppState* st, const std::string& menuId, POINT pt, bool alignRight) {
    std::unordered_map<UINT, std::string> dynMap;
    HMENU hm = BuildWin32MenuFromRegistry(st, menuId, &dynMap);
    const UINT chosen = TrackStudioPopupMenu(st, hm, pt, alignRight);
    DestroyMenu(hm);
    if (chosen == 0) return;
    if (auto it = dynMap.find(chosen); it != dynMap.end()) {
        SyncGuiToParity(st);
        const auto actor = CuadernU::Core::IdentidadAgente::UsuarioLocal(true);
        CuadernU::Core::ContextoComando ctx{ st->parity.Sesion(), &st->parity.Ajustes(), actor };
        const auto res = st->parity.Comandos().Ejecutar(it->second, ctx, nlohmann::json::object());
        SyncParityToGui(st);
        if (!res.mensaje.empty()) st->statusBannerUtf8 = res.mensaje;
        UpdateWindowTitle(st);
        InvalidateViews(st);
        return;
    }
    ExecuteToolbarCommand(st, static_cast<WORD>(chosen));
}

void PostUiJobCallback(HWND hwnd, std::function<void()> fn) {
    if (!hwnd || !IsWindow(hwnd)) return;
    auto* payload = new AsyncJobUiCallbackPayload{ std::move(fn) };
    if (!PostMessageW(hwnd, WM_APP_ASYNC_JOB_DONE, 0, reinterpret_cast<LPARAM>(payload))) {
        delete payload;
    }
}

// Ejecuta un comando del registro único con el mismo código que usan MCP y los agentes. La ventana
// y el registro comparten documento, pila de deshacer, cámara, página activa y búsqueda
// (st->doc, st->cmdStack, st->camera... son referencias a la sesión), así que el efecto se ve en
// pantalla. Devuelve false si el id no está en el registro.
bool RunSharedRegistryCommand(StudioAppState* st, WORD id) {
    const auto* desc = st->parity.Comandos().BuscarPorLegacyId(id);
    if (!desc) return false;
    SyncGuiToParity(st);
    const auto actor = CuadernU::Core::IdentidadAgente::UsuarioLocal(true);
    CuadernU::Core::ContextoComando ctx{ st->parity.Sesion(), &st->parity.Ajustes(), actor };
    const auto res = st->parity.Comandos().Ejecutar(desc->id, ctx, nlohmann::json::object());
    SyncParityToGui(st);
    if (res.requiereInterfaz) {
        // Que no dañe ni mienta: si el comando necesita algo que esta ventana todavía no ofrece, se dice.
        st->statusBannerUtf8 = "\xC2\xAB" + desc->nombreEs + "\xC2\xBB todav\xC3\xAD""a no funciona en esta ventana.";
    } else if (!res.mensaje.empty()) {
        st->statusBannerUtf8 = res.mensaje;
    }
    return true;
}

// Lleva la vista al principio de una página sin cambiar el zoom (modo páginas).
void ScrollToPageKeepingZoom(StudioAppState* st, std::size_t pageIdx) {
    if (st->doc.Mode() != DocumentMode::PaginatedPdf || st->doc.Pages().empty()) return;
    const std::size_t idx = (std::min)(pageIdx, st->doc.Pages().size() - 1u);
    if (const auto* pl = st->doc.Layout().PlacementAt(idx)) {
        st->camera.panY = pl->topWorld - 16.0;
    }
}
} // namespace

void ExecuteToolbarCommand(StudioAppState* st, WORD id) {
    if (!st) return;
    // Que no dañe ni mienta: lo experimental no se ejecuta mientras está escondido (también por atajo)
    if (!st->showExperimental) {
        if (const auto* exp = Experimental::Find(id)) {
            st->statusBannerUtf8 = std::string("Funci\xC3\xB3n experimental escondida: ") + exp->reasonUtf8 +
                ". Para usarla igual, activa \xC2\xAB""Mostrar funciones experimentales\xC2\xBB en el men\xC3\xBA de tinta.";
            InvalidateViews(st);
            return;
        }
    }
    switch (id) {
    case CMD_OPEN: {
        static constexpr COMDLG_FILTERSPEC kFilters[] = {
            { L"Todos compatibles (*.cudoc;*.pdf;*.goodnotes;*.note;*.one;*.onepkg;*.tinta;*.docx;*.pptx;*.png;*.gif;*.svg)",
              L"*.cudoc;*.pdf;*.goodnotes;*.note;*.one;*.onepkg;*.tinta;*.docx;*.pptx;*.png;*.jpg;*.jpeg;*.gif;*.bmp;*.tif;*.tiff;*.webp;*.svg" },
            { L"Cuadernos CuadernU (*.cudoc;*.tinta)", L"*.cudoc;*.tinta" },
            { L"Goodnotes / Notability / OneNote (*.goodnotes;*.note;*.one;*.onepkg)", L"*.goodnotes;*.note;*.one;*.onepkg" },
            { L"Documentos PDF / Office (*.pdf;*.docx;*.pptx)", L"*.pdf;*.docx;*.pptx" }
        };
        std::vector<std::wstring> paths;
        if (ShowOpenDialog(st->hwndMain, L"Abrir en CuadernU", kFilters, 4, paths, false)) {
            std::string err;
            if (!OpenDocumentFile(st, paths[0], &err) && !err.empty()) { // vacío = la persona eligió «Cancelar»
                MessageBoxW(st->hwndMain, Utf8ToWide(err).c_str(), L"Error al abrir", MB_ICONERROR);
            }
        }
        break;
    }
    case CMD_OPEN_DRAFTS: {
        static constexpr COMDLG_FILTERSPEC kFilters[] = { { L"Borradores de CuadernU (*.cudoc)", L"*.cudoc" } };
        std::vector<std::wstring> paths;
        const std::wstring draftsDir = DraftsDirectory().wstring();
        if (ShowOpenDialog(st->hwndMain, L"Recuperar un borrador", kFilters, 1, paths, false, draftsDir.c_str())) {
            OpenDraftAsUnsaved(st, paths[0]);
        }
        break;
    }
    case CMD_SAVE_CUDOC: {
        std::wstring savePath = st->currentDocPath;
        if (savePath.empty()) {
            static constexpr COMDLG_FILTERSPEC kFilters[] = { { L"Cuaderno CuadernU (*.cudoc)", L"*.cudoc" } };
            if (!ShowSaveDialog(st->hwndMain, L"Guardar cuaderno CuadernU (.cudoc)", kFilters, 1, L"cudoc", L"cuaderno.cudoc", savePath)) break;
        }
        StudioProfileStore::PackExtensionsIntoDocument(st->doc, BuildExtensionBundle(st));
        std::string err;
        if (CudocStorage::SaveToFile(savePath, st->doc, &err)) {
            st->currentDocPath = savePath;
            st->cmdStack.MarkClean(st->doc);
            DiscardSessionDraft(st); // ya está a salvo en su archivo
            SavePersistentUndoAndTruncateWal(st);
            st->contentViews.UpsertFromDocument(st->doc, WideToUtf8(savePath));
            PersistStudioProfileNow(st);
            st->statusBannerUtf8 = "Guardado at\xC3\xB3micamente (.cudoc + extensiones + perfil)";
            UpdateWindowTitle(st);
        } else {
            MessageBoxW(st->hwndMain, Utf8ToWide(err).c_str(), L"Error al guardar", MB_ICONERROR);
        }
        break;
    }
    case CMD_EXPORT_PDF: {
        static constexpr COMDLG_FILTERSPEC kFilters[] = { { L"Archivo PDF (*.pdf)", L"*.pdf" } };
        std::wstring outPath;
        if (!ShowSaveDialog(st->hwndMain, L"Exportar PDF", kFilters, 1, L"pdf", L"exportado.pdf", outPath)) break;
        std::string err;
        bool ok = false;
        if (st->doc.Mode() == DocumentMode::InfiniteCanvas) {
            CanvasPdfExportOptions opts;
            opts.paginated = true;
            ok = PdfWriter::ExportInfiniteCanvasToFile(st->doc, opts, outPath, &err);
        } else {
            ok = PdfWriter::ExportDocumentToFile(st->doc, outPath, &err);
        }
        st->statusBannerUtf8 = ok ? "PDF exportado correctamente" : ("Error PDF: " + err);
        if (!ok) MessageBoxW(st->hwndMain, Utf8ToWide(err).c_str(), L"Error exportando PDF", MB_ICONERROR);
        break;
    }
    case CMD_MERGE_PDF: {
        static constexpr COMDLG_FILTERSPEC kFilters[] = { { L"Archivos PDF (*.pdf)", L"*.pdf" } };
        std::vector<std::wstring> inputs;
        if (!ShowOpenDialog(st->hwndMain, L"Seleccionar PDFs para combinar", kFilters, 1, inputs, true) || inputs.size() < 2) break;
        std::wstring outPath;
        if (!ShowSaveDialog(st->hwndMain, L"Guardar PDF combinado", kFilters, 1, L"pdf", L"combinado.pdf", outPath)) break;
        std::string err;
        if (PdfWriter::MergePdfFiles(inputs, outPath, &err)) {
            OpenDocumentFile(st, outPath);
            st->statusBannerUtf8 = "PDFs combinados (" + std::to_string(inputs.size()) + " archivos)";
        } else {
            MessageBoxW(st->hwndMain, Utf8ToWide(err).c_str(), L"Error combinando PDF", MB_ICONERROR);
        }
        break;
    }
    case CMD_SPLIT_PDF: {
        std::wstring rangeStr = L"1-" + std::to_wstring((std::max<std::size_t>)(1u, st->doc.Pages().size()));
        if (!ShowTextPrompt(st->hwndMain, L"Dividir / Extraer P\u00E1ginas", L"P\u00E1ginas (ej. 1-3, 5):", rangeStr)) break;
        std::vector<std::size_t> picked;
        std::wstringstream wss(rangeStr);
        std::wstring part;
        while (std::getline(wss, part, L',')) {
            const auto dash = part.find(L'-');
            if (dash != std::wstring::npos) {
                const int a = _wtoi(part.substr(0, dash).c_str());
                const int b = _wtoi(part.substr(dash + 1).c_str());
                for (int p = (std::max)(1, a); p <= b && p <= static_cast<int>(st->doc.Pages().size()); ++p) {
                    picked.push_back(static_cast<std::size_t>(p - 1));
                }
            } else {
                const int p = _wtoi(part.c_str());
                if (p >= 1 && p <= static_cast<int>(st->doc.Pages().size())) picked.push_back(static_cast<std::size_t>(p - 1));
            }
        }
        if (picked.empty()) break;
        static constexpr COMDLG_FILTERSPEC kFilters[] = { { L"Archivo PDF (*.pdf)", L"*.pdf" } };
        std::wstring outPath;
        if (!ShowSaveDialog(st->hwndMain, L"Guardar PDF dividido", kFilters, 1, L"pdf", L"extraccion.pdf", outPath)) break;
        DocumentModel subset;
        subset.ResetToBlank(DocumentMode::PaginatedPdf);
        subset.MutablePages().clear();
        for (std::size_t idx : picked) subset.MutablePages().push_back(st->doc.Pages()[idx]);
        subset.RebuildLayout();
        std::string err;
        if (PdfWriter::ExportDocumentToFile(subset, outPath, &err)) {
            st->statusBannerUtf8 = "Extra\xC3\xAD" "das " + std::to_string(picked.size()) + " p\xC3\xA1ginas";
        } else {
            MessageBoxW(st->hwndMain, Utf8ToWide(err).c_str(), L"Error dividiendo PDF", MB_ICONERROR);
        }
        break;
    }
    case CMD_SIGN_PDF: {
        std::wstring signer = L"Usuario Calculadora Unificada";
        std::wstring reason = L"Revisado y aprobado";
        if (!ShowTextPrompt(st->hwndMain, L"Firma Digital PKCS#7 (SHA-256)", L"Firmante:", signer, L"Motivo:", &reason)) break;
        static constexpr COMDLG_FILTERSPEC kFilters[] = { { L"PDF Firmado (*.pdf)", L"*.pdf" } };
        std::wstring outPath;
        if (!ShowSaveDialog(st->hwndMain, L"Guardar PDF firmado", kFilters, 1, L"pdf", L"firmado.pdf", outPath)) break;
        PdfSignatureOptions sopts;
        sopts.signerNameUtf8 = WideToUtf8(signer);
        sopts.reasonUtf8 = WideToUtf8(reason);
        sopts.addVisualStamp = true;
        sopts.visualPageIndex0 = st->activePageIndex;
        std::string err;
        if (PdfSigner::ExportAndSignDocument(st->doc, sopts, outPath, L"", L"", &err)) {
            st->statusBannerUtf8 = "PDF firmado criptogr\xC3\xA1" "ficamente (PKCS#7 SHA-256)";
            MessageBoxW(st->hwndMain, L"Documento firmado con PKCS#7 detached SHA-256.\nPuede verificarlo con el bot\u00F3n 'Verificar'.", L"Firma exitosa", MB_ICONINFORMATION);
        } else {
            MessageBoxW(st->hwndMain, Utf8ToWide(err).c_str(), L"Error firmando PDF", MB_ICONERROR);
        }
        break;
    }
    case CMD_VERIFY_SIG: {
        static constexpr COMDLG_FILTERSPEC kFilters[] = { { L"Archivo PDF (*.pdf)", L"*.pdf" } };
        std::vector<std::wstring> paths;
        if (!ShowOpenDialog(st->hwndMain, L"Seleccionar PDF a verificar", kFilters, 1, paths, false)) break;
        const auto vres = PdfSigner::VerifyPdfFile(paths[0]);
        const UINT icon = (vres.hasSignature && vres.byteRangeValid && vres.cryptographicValid) ? MB_ICONINFORMATION : MB_ICONWARNING;
        std::wstring msg = L"Firmante: " + Utf8ToWide(vres.signerSubjectUtf8.empty() ? "-" : vres.signerSubjectUtf8) +
            L"\nByteRange \u00EDntegro: " + (vres.byteRangeValid ? L"S\u00CD" : L"NO") +
            L"\nFirma criptogr\u00E1fica: " + (vres.cryptographicValid ? L"V\u00C1LIDA" : L"INV\u00C1LIDA") +
            L"\nCadena de sistema: " + (vres.trustedBySystemRoot ? L"De confianza" : L"Autofirmada / no ra\u00EDz") +
            L"\n\n" + Utf8ToWide(vres.diagnosticUtf8);
        MessageBoxW(st->hwndMain, msg.c_str(), L"Verificaci\u00F3n PKCS#7", icon);
        break;
    }
    case CMD_RUN_OCR: {
        if (st->doc.Pages().empty()) break;
        const std::size_t idx = (std::min)(st->activePageIndex, st->doc.Pages().size() - 1);
        RasterImageBgra32 img;
        if (!st->renderer.RenderPageOffscreen(st->doc, idx, 1400, &st->pageCache, img)) {
            st->statusBannerUtf8 = "No se pudo rasterizar p\xC3\xA1gina para OCR";
            break;
        }
        st->statusBannerUtf8 = "Ejecutando OCR sin conexi\xC3\xB3n en segundo plano...";
        HWND hwndTarget = st->hwndMain;
        st->parity.Sesion().trabajos.Enviar(
            "OCR pagina " + std::to_string(idx + 1), "ocr",
            [st, hwndTarget, idx, img = std::move(img)](const CuadernU::Core::ContextoEjecucionTrabajo& jctx) -> CuadernU::Core::ResultadoTrabajo {
                if (jctx.Cancelado()) return { false, true, "OCR cancelado", "", {} };
                const OcrOutput ocr = WinRtOcrAdapter::RecognizeBgra32(img.width, img.height, img.pixels.data());
                if (jctx.Cancelado()) return { false, true, "OCR cancelado", "", {} };
                PostUiJobCallback(hwndTarget, [st, idx, ocr]() {
                    if (idx < st->doc.Pages().size() && ocr.engineAvailable && !ocr.fullTextUtf8.empty()) {
                        st->doc.MutablePages()[idx].ocrTextUtf8 = ocr.fullTextUtf8;
                        st->doc.BumpRevision();
                        st->statusBannerUtf8 = "OCR completado (" + ocr.languageTagUtf8 + "): " + std::to_string(ocr.words.size()) + " palabras";
                    } else {
                        st->statusBannerUtf8 = ocr.errorUtf8.empty() ? "Sin texto detectado en esta p\xC3\xA1gina." : ocr.errorUtf8;
                    }
                    InvalidateViews(st);
                });
                return { ocr.engineAvailable, false, "OCR completado", ocr.errorUtf8, { { "palabras", ocr.words.size() } } };
            });
        break;
    }
    case CMD_INTEROP_MENU: {
        POINT pt{ 540, 34 };
        for (std::size_t i = 0; i < st->buttons.size() && i < st->buttonRects.size(); ++i) {
            if (st->buttons[i].id == CMD_INTEROP_MENU) { pt = { st->buttonRects[i].left, st->buttonRects[i].bottom }; break; }
        }
        ClientToScreen(st->hwndMain, &pt);
        TrackRegistryMenuAndDispatch(st, "menu.interop", pt, false);
        return;
    }
    case CMD_EXPORT_DOCX:
    case CMD_EXPORT_PPTX: {
        const bool isDocx = (id == CMD_EXPORT_DOCX);
        const COMDLG_FILTERSPEC spec = isDocx
            ? COMDLG_FILTERSPEC{ L"Word (*.docx)", L"*.docx" }
            : COMDLG_FILTERSPEC{ L"PowerPoint (*.pptx)", L"*.pptx" };
        std::wstring outPath;
        if (!ShowSaveDialog(st->hwndMain, isDocx ? L"Exportar Word .docx" : L"Exportar PowerPoint .pptx", &spec, 1,
            isDocx ? L"docx" : L"pptx", isDocx ? L"documento.docx" : L"presentacion.pptx", outPath)) break;

        std::vector<std::vector<std::uint8_t>> snaps;
        const std::size_t maxSnapPages = (std::min<std::size_t>)(st->doc.Pages().size(), 12u);
        for (std::size_t p = 0; p < maxSnapPages; ++p) {
            RasterImageBgra32 img;
            std::vector<std::uint8_t> png;
            if (st->renderer.RenderPageOffscreen(st->doc, p, 900, &st->pageCache, img) &&
                WinRtPdfRenderer::EncodeBgra32ToPngBytes(img, png)) {
                snaps.push_back(std::move(png));
            } else {
                snaps.push_back({});
            }
        }
        std::string err;
        const bool ok = isDocx
            ? OpenXmlInterop::ExportToDocxFile(st->doc, outPath, snaps, &err)
            : OpenXmlInterop::ExportToPptxFile(st->doc, outPath, snaps, &err);
        st->statusBannerUtf8 = ok ? "Exportaci\xC3\xB3n OpenXML completada" : err;
        if (!ok) MessageBoxW(st->hwndMain, Utf8ToWide(err).c_str(), L"Error OpenXML", MB_ICONERROR);
        break;
    }
    case CMD_IMPORT_DOCX:
    case CMD_IMPORT_PPTX: {
        const bool isDocx = (id == CMD_IMPORT_DOCX);
        const COMDLG_FILTERSPEC spec = isDocx
            ? COMDLG_FILTERSPEC{ L"Word (*.docx)", L"*.docx" }
            : COMDLG_FILTERSPEC{ L"PowerPoint (*.pptx)", L"*.pptx" };
        std::vector<std::wstring> paths;
        if (ShowOpenDialog(st->hwndMain, L"Importar Office", &spec, 1, paths, false)) {
            OpenDocumentFile(st, paths[0]);
        }
        break;
    }
    case CMD_PRINT: {
        PRINTDLGW pd{};
        pd.lStructSize = sizeof(pd);
        pd.hwndOwner = st->hwndMain;
        pd.Flags = PD_RETURNDC | PD_USEDEVMODECOPIESANDCOLLATE | PD_NOSELECTION;
        pd.nMinPage = 1;
        pd.nMaxPage = static_cast<WORD>((std::max<std::size_t>)(1u, st->doc.Pages().size()));
        pd.nFromPage = 1;
        pd.nToPage = pd.nMaxPage;
        if (!PrintDlgW(&pd) || !pd.hDC) break;

        DOCINFOW di{};
        di.cbSize = sizeof(di);
        di.lpszDocName = L"CuadernU";
        if (StartDocW(pd.hDC, &di) > 0) {
            const int dpiW = GetDeviceCaps(pd.hDC, HORZRES);
            const int dpiH = GetDeviceCaps(pd.hDC, VERTRES);
            const std::size_t pStart = (pd.Flags & PD_PAGENUMS) ? (pd.nFromPage - 1) : 0;
            const std::size_t pEnd = (pd.Flags & PD_PAGENUMS) ? (std::min<std::size_t>)(pd.nToPage, st->doc.Pages().size()) : st->doc.Pages().size();
            for (std::size_t p = pStart; p < pEnd; ++p) {
                RasterImageBgra32 img;
                if (!st->renderer.RenderPageOffscreen(st->doc, p, 1600, &st->pageCache, img)) continue;
                if (StartPage(pd.hDC) > 0) {
                    BITMAPINFO bmi{};
                    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
                    bmi.bmiHeader.biWidth = img.width;
                    bmi.bmiHeader.biHeight = -img.height;
                    bmi.bmiHeader.biPlanes = 1;
                    bmi.bmiHeader.biBitCount = 32;
                    bmi.bmiHeader.biCompression = BI_RGB;
                    const double scale = (std::min)(static_cast<double>(dpiW) / img.width, static_cast<double>(dpiH) / img.height);
                    const int dstW = static_cast<int>(img.width * scale);
                    const int dstH = static_cast<int>(img.height * scale);
                    const int dstX = (dpiW - dstW) / 2;
                    const int dstY = (dpiH - dstH) / 2;
                    StretchDIBits(pd.hDC, dstX, dstY, dstW, dstH, 0, 0, img.width, img.height,
                        img.pixels.data(), &bmi, DIB_RGB_COLORS, SRCCOPY);
                    EndPage(pd.hDC);
                }
            }
            EndDoc(pd.hDC);
        }
        DeleteDC(pd.hDC);
        st->statusBannerUtf8 = "Trabajo de impresi\xC3\xB3n enviado";
        break;
    }
    case CMD_MODE_PDF:
        st->doc.SetMode(DocumentMode::PaginatedPdf);
        st->doc.RebuildLayout();
        CenterCameraOnPage(st, st->activePageIndex);
        LayoutMainChildren(st);
        break;
    case CMD_MODE_CANVAS:
        st->doc.SetMode(DocumentMode::InfiniteCanvas);
        st->camera.panX = -50.0;
        st->camera.panY = -50.0;
        st->camera.zoom = 1.0;
        LayoutMainChildren(st);
        break;
    case CMD_TOOL_HAND:   st->activeTool = ToolKind::Hand; break;
    case CMD_TOOL_PEN:    st->activeTool = ToolKind::Pen; break;
    case CMD_TOOL_HL:     st->activeTool = ToolKind::Highlighter; break;
    case CMD_TOOL_ERASER: st->activeTool = ToolKind::Eraser; break;
    case CMD_TOOL_LASSO:  st->activeTool = ToolKind::Lasso; st->statusBannerUtf8 = "Lazo activo: dibuje un bucle para seleccionar objetos"; break;
    case CMD_TOOL_LASER:  st->activeTool = ToolKind::Laser; st->statusBannerUtf8 = "Puntero l\xC3\xA1ser activo (arrastre para se\xC3\xB1" "alar en vivo)"; break;
    case CMD_TOOL_RECT:   st->activeTool = ToolKind::ShapeRect; break;
    case CMD_TOOL_ARROW:  st->activeTool = ToolKind::ShapeArrow; break;
    case CMD_TOOL_TEXT:   st->activeTool = ToolKind::TextBox; break;
    case CMD_TOOL_CROP:   st->activeTool = ToolKind::Crop; break;
    case CMD_TOGGLE_SNAP:
        st->snapShapes = !st->snapShapes;
        st->uiPrefs.snapShapesEnabled = st->snapShapes;
        PersistStudioProfileNow(st);
        st->statusBannerUtf8 = st->snapShapes
            ? "Formas activadas: mant\xC3\xA9n el l\xC3\xA1piz quieto medio segundo al final del trazo para convertirlo en figura"
            : "Formas desactivadas: lo que escribes se queda como lo escribiste";
        break;
    case CMD_TOGGLE_SCRIBBLE_ERASE:
        st->scribbleEraseEnabled = !st->scribbleEraseEnabled;
        st->uiPrefs.scribbleEraseEnabled = st->scribbleEraseEnabled;
        PersistStudioProfileNow(st);
        st->statusBannerUtf8 = st->scribbleEraseEnabled
            ? "Tachar para borrar activado: un garabato encima borra la tinta (nunca im\xC3\xA1genes ni p\xC3\xA1ginas)"
            : "Tachar para borrar desactivado";
        break;
    case CMD_TOGGLE_EXPERIMENTAL:
        st->showExperimental = !st->showExperimental;
        st->uiPrefs.showExperimentalFeatures = st->showExperimental;
        PersistStudioProfileNow(st);
        RefreshExperimentalVisibility(st);
        st->statusBannerUtf8 = st->showExperimental
            ? "Funciones experimentales visibles: algunas son simuladas o pueden cambiar lo escrito"
            : "Funciones experimentales escondidas";
        InvalidateViews(st);
        break;
    case CMD_STEM_MENU: {
        POINT pt{ 600, 34 };
        for (std::size_t i = 0; i < st->buttons.size() && i < st->buttonRects.size(); ++i) {
            if (st->buttons[i].id == CMD_STEM_MENU) { pt = { st->buttonRects[i].left, st->buttonRects[i].bottom }; break; }
        }
        ClientToScreen(st->hwndMain, &pt);
        TrackRegistryMenuAndDispatch(st, "menu.stem", pt, false);
        return;
    }
    case CMD_STUDY_MENU: {
        POINT pt{ 670, 34 };
        for (std::size_t i = 0; i < st->buttons.size() && i < st->buttonRects.size(); ++i) {
            if (st->buttons[i].id == CMD_STUDY_MENU) { pt = { st->buttonRects[i].left, st->buttonRects[i].bottom }; break; }
        }
        ClientToScreen(st->hwndMain, &pt);
        TrackRegistryMenuAndDispatch(st, "menu.estudio", pt, false);
        return;
    }
    case CMD_ADD_FORMULA: {
        if (IsDocumentLockedForEdit(st)) break;
        std::wstring expr = L"V_out = 4.7 kOhm * 2 mA | V";
        if (!ShowTextPrompt(st->hwndMain, L"F\u00F3rmula #varsub / Unidades", L"Expresi\u00F3n (soporta unidades, |, fasores r\u2220\u03B8\u00B0):", expr) || expr.empty()) break;
        double x = 80.0, y = 80.0;
        NextCardPlacement(st, x, y);
        const ObjectTarget tgt = CurrentTarget(st);
        const std::uint64_t newObjId = AppActions::AddFormulaNodeAction(st->doc, st->cmdStack, tgt, x, y, WideToUtf8(expr), "", st->statusBannerUtf8);
        if (newObjId != 0) { st->selectedObjectId = newObjId; st->selectedIsCanvas = tgt.isCanvas; st->selectedPageIndex = tgt.pageIndex; }
        break;
    }
    case CMD_CHECK_STEP: {
        std::wstring prevW = L"(x + 2)^2";
        std::wstring nextW = L"x^2 + 4*x + 4";
        if (!ShowTextPrompt(st->hwndMain, L"Verificar Paso Algebraico", L"Paso anterior:", prevW, L"Paso actual:", &nextW)) break;
        double x = 80.0, y = 80.0;
        NextCardPlacement(st, x, y);
        const ObjectTarget tgt = CurrentTarget(st);
        const std::uint64_t newObjId = AppActions::AddFormulaNodeAction(st->doc, st->cmdStack, tgt, x, y, WideToUtf8(nextW), WideToUtf8(prevW), st->statusBannerUtf8);
        if (newObjId != 0) { st->selectedObjectId = newObjId; st->selectedIsCanvas = tgt.isCanvas; st->selectedPageIndex = tgt.pageIndex; }
        break;
    }
    case CMD_ADD_CIRCUIT: {
        std::wstring netW = L"V1 1 0 12; R1 1 2 1000; R2 2 0 2000";
        std::wstring freqW = L"0";
        if (!ShowTextPrompt(st->hwndMain, L"Resolver Circuito MNA", L"Netlist (separar l\u00EDneas con ';', R C L V I OPAMP):", netW, L"Frecuencia Hz (0 = DC):", &freqW)) break;
        std::string netUtf8 = WideToUtf8(netW);
        for (char& ch : netUtf8) { if (ch == ';') ch = '\n'; }
        const double freqHz = _wtof(freqW.c_str());
        double x = 80.0, y = 80.0;
        NextCardPlacement(st, x, y);
        const ObjectTarget tgt = CurrentTarget(st);
        const std::uint64_t newObjId = AppActions::AddCircuitNodeAction(st->doc, st->cmdStack, tgt, x, y, netUtf8, freqHz, st->statusBannerUtf8);
        if (newObjId != 0) { st->selectedObjectId = newObjId; st->selectedIsCanvas = tgt.isCanvas; st->selectedPageIndex = tgt.pageIndex; }
        break;
    }
    case CMD_ADD_KMAP: {
        std::wstring varsW = L"4";
        std::wstring minsW = L"0,1,4,5,12,13";
        if (!ShowTextPrompt(st->hwndMain, L"Mapa de Karnaugh (Quine-McCluskey)", L"N\u00FAmero de variables (2..4):", varsW, L"Minit\u00E9rminos (ej. 0,1,4,5):", &minsW)) break;
        const int nv = std::clamp(_wtoi(varsW.c_str()), 2, 4);
        double x = 80.0, y = 80.0;
        NextCardPlacement(st, x, y);
        const ObjectTarget tgt = CurrentTarget(st);
        const std::uint64_t newObjId = AppActions::AddKMapNodeAction(st->doc, st->cmdStack, tgt, x, y, nv, WideToUtf8(minsW), st->statusBannerUtf8);
        if (newObjId != 0) { st->selectedObjectId = newObjId; st->selectedIsCanvas = tgt.isCanvas; st->selectedPageIndex = tgt.pageIndex; }
        break;
    }
    case CMD_ADD_PLOT: {
        std::wstring exprW = L"sin(x) + 0.25*x";
        std::wstring rngW = L"-6.28, 6.28";
        if (!ShowTextPrompt(st->hwndMain, L"Gr\u00E1fico 2D / Regresi\u00F3n CSV", L"Expresi\u00F3n f(x) o puntos x,y separados por ';':", exprW, L"Rango xMin, xMax:", &rngW)) break;
        std::string exprUtf8 = WideToUtf8(exprW);
        for (char& ch : exprUtf8) { if (ch == ';') ch = '\n'; }
        double xMin = -6.28, xMax = 6.28;
        const std::string rngUtf8 = WideToUtf8(rngW);
        if (const auto comma = rngUtf8.find(','); comma != std::string::npos) {
            try {
                xMin = std::stod(rngUtf8.substr(0, comma));
                xMax = std::stod(rngUtf8.substr(comma + 1));
            } catch (...) {}
        }
        double x = 80.0, y = 80.0;
        NextCardPlacement(st, x, y);
        const ObjectTarget tgt = CurrentTarget(st);
        const std::uint64_t newObjId = AppActions::AddPlotNodeAction(st->doc, st->cmdStack, tgt, x, y, exprUtf8, xMin, xMax, st->statusBannerUtf8);
        if (newObjId != 0) { st->selectedObjectId = newObjId; st->selectedIsCanvas = tgt.isCanvas; st->selectedPageIndex = tgt.pageIndex; }
        break;
    }
    case CMD_ADD_CALC_CARD: {
        std::wstring modelW = L"fx-991CW";
        std::wstring exprW = L"4.7 kOhm * 2 mA | V";
        if (!ShowTextPrompt(st->hwndMain, L"Tarjeta CASIO Interactiva", L"Modelo CASIO:", modelW, L"Teclas|Expresi\u00F3n o C\u00E1lculo:", &exprW)) break;
        CalcBridge::CalcStepRecord rec{};
        rec.modelIdUtf8 = WideToUtf8(modelW);
        const std::string raw = WideToUtf8(exprW);
        if (const auto bar = raw.find('|'); bar != std::string::npos && raw.find('=') == std::string::npos && raw.find(" | ") == std::string::npos) {
            rec.keySeqUtf8 = raw.substr(0, bar);
            rec.expressionUtf8 = raw.substr(bar + 1);
        } else {
            rec.keySeqUtf8 = "[CALC]";
            rec.expressionUtf8 = raw;
        }
        double x = 80.0, y = 80.0;
        NextCardPlacement(st, x, y);
        const ObjectTarget tgt = CurrentTarget(st);
        const std::uint64_t newObjId = AppActions::AddCalcCardAction(st->doc, st->cmdStack, tgt, x, y, rec, st->statusBannerUtf8);
        if (newObjId != 0) { st->selectedObjectId = newObjId; st->selectedIsCanvas = tgt.isCanvas; st->selectedPageIndex = tgt.pageIndex; }
        break;
    }
    case CMD_EXPORT_CIRCUIT: {
        const ObjectTarget tgt = CurrentTarget(st);
        const AnnotationObject* cObj = nullptr;
        if (st->selectedObjectId != 0) {
            cObj = tgt.isCanvas ? st->doc.FindCanvasObject(st->selectedObjectId) : st->doc.FindPageObjectMutable(tgt.pageIndex, st->selectedObjectId);
            if (cObj && cObj->kind != ObjectKind::CircuitBlock) cObj = nullptr;
        }
        if (!cObj && (tgt.isCanvas || tgt.pageIndex < st->doc.Pages().size())) {
            const auto& vec = tgt.isCanvas ? st->doc.CanvasObjects() : st->doc.Pages()[tgt.pageIndex].objects;
            for (auto it = vec.rbegin(); it != vec.rend(); ++it) {
                if (it->kind == ObjectKind::CircuitBlock) { cObj = &(*it); break; }
            }
        }
        if (!cObj) {
            st->statusBannerUtf8 = "Inserte o seleccione primero un Circuito MNA.";
            break;
        }
        std::vector<Circuit::CircuitComponent> comps;
        std::string parseErr;
        if (!Circuit::ParseNetlistText(cObj->circuitNetlistUtf8, comps, &parseErr)) {
            st->statusBannerUtf8 = parseErr;
            break;
        }
        const auto sol = Circuit::SolveMnaCircuit(comps, 0.0);
        static constexpr COMDLG_FILTERSPEC kFilters[] = {
            { L"Esquema SVG (*.svg)", L"*.svg" },
            { L"CAD DXF (*.dxf)", L"*.dxf" },
            { L"Netlist KiCad (*.net)", L"*.net" }
        };
        std::wstring outPath;
        if (!ShowSaveDialog(st->hwndMain, L"Exportar Circuito CAD", kFilters, 3, L"svg", L"circuito.svg", outPath)) break;
        const std::wstring ext = GetFileExtLower(outPath);
        std::string payload;
        if (ext == L".dxf") payload = Circuit::ExportCircuitToDxf(comps, sol.ok ? &sol : nullptr);
        else if (ext == L".net" || ext == L".cir") payload = Circuit::ExportCircuitToKiCadNetlist(comps, st->doc.Title());
        else payload = Circuit::ExportCircuitToSvg(comps, sol.ok ? &sol : nullptr);
        std::ofstream ofs(std::filesystem::path(outPath), std::ios::binary | std::ios::trunc);
        if (ofs) {
            ofs.write(payload.data(), static_cast<std::streamsize>(payload.size()));
            st->statusBannerUtf8 = "Circuito exportado (" + std::to_string(payload.size()) + " bytes)";
        } else {
            st->statusBannerUtf8 = "Error escribiendo archivo de circuito";
        }
        break;
    }
    case CMD_LAYER_ADD: {
        std::wstring nameW = L"Capa de Notas";
        if (!ShowTextPrompt(st->hwndMain, L"Nueva Capa", L"Nombre de la capa:", nameW) || nameW.empty()) break;
        const std::string layerName = WideToUtf8(nameW);
        st->cmdStack.Execute(st->doc, std::make_unique<AddLayerCommand>(layerName, true, false, true, 1.0, true));
        st->statusBannerUtf8 = "Capa activa: " + layerName;
        break;
    }
    case CMD_LAYER_NEXT: {
        const auto& layers = st->doc.Layers();
        if (layers.empty()) break;
        std::size_t idx = 0;
        for (std::size_t i = 0; i < layers.size(); ++i) {
            if (layers[i].id == st->doc.ActiveLayerId()) { idx = (i + 1) % layers.size(); break; }
        }
        st->cmdStack.Execute(st->doc, std::make_unique<SetActiveLayerCommand>(layers[idx].id));
        st->statusBannerUtf8 = "Capa activa: " + layers[idx].nameUtf8 +
            (layers[idx].visible ? " [Vis]" : " [Oculta]") + (layers[idx].locked ? " [Bloq]" : "");
        break;
    }
    case CMD_LAYER_TOGGLE_VIS: {
        const LayerModel* cur = st->doc.FindLayer(st->doc.ActiveLayerId());
        if (!cur) break;
        LayerModel next = *cur;
        next.visible = !cur->visible;
        st->cmdStack.Execute(st->doc, std::make_unique<ModifyLayerPropertiesCommand>(cur->id, next));
        st->statusBannerUtf8 = "Capa '" + next.nameUtf8 + "' ahora " + (next.visible ? "visible" : "oculta");
        break;
    }
    case CMD_LAYER_TOGGLE_LOCK: {
        const LayerModel* cur = st->doc.FindLayer(st->doc.ActiveLayerId());
        if (!cur) break;
        LayerModel next = *cur;
        next.locked = !cur->locked;
        st->cmdStack.Execute(st->doc, std::make_unique<ModifyLayerPropertiesCommand>(cur->id, next));
        st->statusBannerUtf8 = "Capa '" + next.nameUtf8 + "' ahora " + (next.locked ? "bloqueada" : "desbloqueada");
        break;
    }
    case CMD_ADD_TAPE: {
        std::wstring capW = L"F\u00F3rmula Impedancia RLC";
        std::wstring ansW = L"Z = R + j*(w*L - 1/(w*C))";
        if (!ShowTextPrompt(st->hwndMain, L"Insertar Study Tape", L"Etiqueta visible:", capW, L"Contenido oculto:", &ansW)) break;
        double x = 80.0, y = 80.0;
        NextCardPlacement(st, x, y);
        const ObjectTarget tgt = CurrentTarget(st);
        const std::uint64_t newObjId = AppActions::AddStudyTapeAction(st->doc, st->cmdStack, tgt, x, y, WideToUtf8(capW), WideToUtf8(ansW), st->statusBannerUtf8);
        if (newObjId != 0) { st->selectedObjectId = newObjId; st->selectedIsCanvas = tgt.isCanvas; st->selectedPageIndex = tgt.pageIndex; }
        break;
    }
    case CMD_ANCHOR_INK: {
        const ObjectTarget tgt = CurrentTarget(st);
        if (!tgt.isCanvas && tgt.pageIndex >= st->doc.Pages().size()) break;
        const auto& vec = tgt.isCanvas ? st->doc.CanvasObjects() : st->doc.Pages()[tgt.pageIndex].objects;
        std::uint64_t parentId = 0;
        for (const auto& o : vec) {
            if (o.kind != ObjectKind::InkStroke && o.id != st->selectedObjectId) parentId = o.id;
        }
        if (parentId == 0) {
            st->statusBannerUtf8 = "Se requiere un objeto destino (tarjeta/imagen/PDF) para anclar tinta";
            break;
        }
        int anchoredCount = 0;
        std::vector<std::uint64_t> ids = st->lassoSelectedIds;
        if (ids.empty() && st->selectedObjectId != 0) ids.push_back(st->selectedObjectId);
        for (std::uint64_t oid : ids) {
            if (oid == parentId) continue;
            AnnotationObject* obj = tgt.isCanvas ? st->doc.FindCanvasObjectMutable(oid) : st->doc.FindPageObjectMutable(tgt.pageIndex, oid);
            if (!obj) continue;
            AnnotationObject before = *obj;
            AnnotationObject after = before;
            after.anchorObjectId = parentId;
            if (st->cmdStack.Execute(st->doc, std::make_unique<ModifyObjectCommand>(tgt, std::move(before), std::move(after)))) {
                ++anchoredCount;
            }
        }
        st->statusBannerUtf8 = anchoredCount > 0
            ? (std::to_string(anchoredCount) + " trazo(s) anclado(s) al objeto #" + std::to_string(parentId))
            : "Seleccione o encierre con Lazo un trazo para anclar";
        break;
    }
    case CMD_ADD_INKLINK: {
        InkLink link{};
        link.sourceDocPathUtf8 = st->activePdfSourcePathUtf8;
        link.sourcePageIndex0 = static_cast<int>(st->activePageIndex);
        link.sourceRectNorm = { 0.1, 0.1, 0.9, 0.4 };
        link.targetIsCanvas = true;
        link.targetPageIndex0 = 0;
        link.targetObjectId = st->selectedObjectId;
        link.labelUtf8 = "PDF P\xC3\xA1g " + std::to_string(st->activePageIndex + 1) + " <-> Lienzo";
        const std::uint64_t lid = st->doc.AddInkLink(std::move(link));
        st->statusBannerUtf8 = "InkLink #" + std::to_string(lid) + " creado (" + std::to_string(st->doc.InkLinks().size()) + " enlaces)";
        break;
    }
    case CMD_TOGGLE_COLLAPSE: {
        if (st->doc.Pages().size() < 2) {
            st->statusBannerUtf8 = "Colapso de rango requiere al menos 2 p\xC3\xA1ginas";
            break;
        }
        const int s0 = static_cast<int>(st->activePageIndex);
        const int e0 = (std::min)(static_cast<int>(st->doc.Pages().size()) - 1, s0 + 1);
        st->doc.ToggleCollapsedRange(s0, e0);
        st->statusBannerUtf8 = st->doc.IsPageCollapsed(s0)
            ? ("Rango P\xC3\xA1g " + std::to_string(s0 + 1) + "-" + std::to_string(e0 + 1) + " colapsado")
            : ("Rango P\xC3\xA1g " + std::to_string(s0 + 1) + "-" + std::to_string(e0 + 1) + " expandido");
        break;
    }
    case CMD_STUDY_DECK: {
        // Merge freshly harvested cards WITHOUT wiping existing SM-2 repetition/interval/ease history!
        const StudyDeck harvested = StudySetManager::BuildDeckFromDocument(st->doc, st->doc.Title());
        if (st->activeDeck.titleUtf8.empty()) st->activeDeck.titleUtf8 = harvested.titleUtf8;
        for (const auto& hc : harvested.cards) {
            bool exists = false;
            for (const auto& ex : st->activeDeck.cards) {
                if (ex.questionUtf8 == hc.questionUtf8 && ex.answerUtf8 == hc.answerUtf8) { exists = true; break; }
            }
            if (!exists) st->activeDeck.cards.push_back(hc);
        }
        if (st->activeDeck.cards.empty()) {
            st->statusBannerUtf8 = "No hay tarjetas StudyTape/Math/CASIO en este documento";
            MessageBoxW(st->hwndMain, L"Agregue una Study Tape, F\u00F3rmula #varsub o Tarjeta CASIO (o importe CSV/TSV) para repasar Flashcards SM-2.", L"Study Set SM-2", MB_ICONINFORMATION);
            break;
        }
        if (st->activeDeckCursor >= st->activeDeck.cards.size()) st->activeDeckCursor = 0;
        auto& card = st->activeDeck.cards[st->activeDeckCursor];
        std::wstring qScore = L"5";
        const std::uint64_t nowSec = static_cast<std::uint64_t>(std::time(nullptr));
        const std::size_t dueCnt = StudySetManager::CountDueCards(st->activeDeck, nowSec);
        const std::wstring promptTxt = Utf8ToWide(
            "Pendientes hoy: " + std::to_string(dueCnt) + "/" + std::to_string(st->activeDeck.cards.size()) +
            "\nPregunta: " + card.questionUtf8 + "\nRespuesta: " + card.answerUtf8 +
            "\nCalificaci\xC3\xB3n SM-2 (0=Olvid\xC3\xB3 .. 5=Perfecto):");
        if (ShowTextPrompt(st->hwndMain, L"Flashcards SM-2 (Historial Persistente)", promptTxt.c_str(), qScore)) {
            const int q = std::clamp(_wtoi(qScore.c_str()), 0, 5);
            StudySetManager::ReviewCardSm2(card, q, nowSec);
            st->doc.BumpRevision();
            st->statusBannerUtf8 = "SM-2 tarjeta " + std::to_string(st->activeDeckCursor + 1) + "/" +
                std::to_string(st->activeDeck.cards.size()) + ": rep #" + std::to_string(card.repetitions) +
                ", pr\xC3\xB3ximo en " + std::to_string(card.intervalDays) + " d\xC3\xAD" "a(s)";
            st->activeDeckCursor = (st->activeDeckCursor + 1) % st->activeDeck.cards.size();
        }
        break;
    }
    case CMD_FTS_SEARCH: {
        st->ftsIndex.IndexDocument("active", st->doc);
        std::wstring qW = L"ohm";
        if (!ShowTextPrompt(st->hwndMain, L"B\u00FAsqueda Unicode Vault FTS", L"T\u00E9rmino a buscar:", qW) || qW.empty()) break;
        const auto hits = st->ftsIndex.Query(WideToUtf8(qW), 24);
        if (hits.empty()) {
            st->statusBannerUtf8 = "FTS (" + std::to_string(st->ftsIndex.VocabularySize()) + " t\xC3\xA9rminos): 0 coincidencias";
        } else {
            if (hits.front().objectId != 0) st->selectedObjectId = hits.front().objectId;
            if (const auto* cObj = (hits.front().objectId != 0) ? st->doc.FindCanvasObject(hits.front().objectId) : nullptr) {
                if (st->doc.Mode() != DocumentMode::InfiniteCanvas) {
                    st->doc.SetMode(DocumentMode::InfiniteCanvas);
                    LayoutMainChildren(st);
                }
                st->selectedIsCanvas = true;
                CenterCameraOnWorldRect(st, cObj->bounds);
            } else if (st->doc.Mode() == DocumentMode::PaginatedPdf && hits.front().pageIndex < st->doc.Pages().size()) {
                st->selectedIsCanvas = false;
                st->selectedPageIndex = hits.front().pageIndex;
                CenterCameraOnPage(st, hits.front().pageIndex);
            }
            st->statusBannerUtf8 = "FTS " + std::to_string(hits.size()) + " resultado(s): " + hits.front().snippetUtf8;
        }
        break;
    }
    case CMD_REPLAY_TOGGLE: {
        if (st->replayActive) {
            st->replayActive = false;
            KillTimer(st->hwndMain, 701);
            st->audioSession.StopAudioPlayback();
            st->statusBannerUtf8 = "Ink Replay + Audio detenido";
        } else {
            const auto range = InkEngine::ComputeReplayTimelineRange(st->doc, CurrentTarget(st));
            const std::uint64_t audioDur = st->audioSession.DurationMs();
            st->replayMaxMs = (std::max)(range.second, audioDur);
            if (st->replayMaxMs < 100) st->replayMaxMs = 1500;
            st->replayCursorMs = range.first;
            st->replayActive = true;
            st->audioSession.SeekMs(st->replayCursorMs);
            if (audioDur > 0) {
                std::string playErr;
                st->audioSession.StartAudioPlayback(st->replayCursorMs, &playErr);
            } else {
                st->audioSession.SetPlaying(true);
            }
            SetTimer(st->hwndMain, 701, 45, nullptr);
            st->statusBannerUtf8 = "Ink Replay reproduciendo (0 / " + std::to_string(st->replayMaxMs) + " ms)";
        }
        break;
    }
    case CMD_AUDIO_REC: {
        if (st->audioSession.IsContinuousRecording()) {
            const auto rep = st->audioSession.StopContinuousMicRecording();
            std::vector<std::uint8_t> wav;
            if (st->audioSession.ExportWavBytes(wav) && !wav.empty()) {
                // Embed playable AudioClip widget on current canvas/page
                double x = 80.0, y = 80.0;
                NextCardPlacement(st, x, y);
                AnnotationObject clip{};
                clip.kind = ObjectKind::AudioClip;
                clip.layerId = st->doc.ActiveLayerId();
                clip.bounds = { x, y, 270.0, 56.0 };
                clip.captionUtf8 = "Audio (" + std::to_string(st->audioSession.DurationMs() / 1000) + " s)";
                clip.textUtf8 = rep.statusNoteUtf8;
                clip.inkStartTimeMs = 0;
                clip.inkEndTimeMs = st->audioSession.DurationMs();
                const std::string audioKey = st->doc.RegisterAsset(wav);
                clip.assetKey = audioKey;
                clip.audioAssetKey = audioKey;
                st->cmdStack.Execute(st->doc, std::make_unique<AddObjectCommand>(CurrentTarget(st), std::move(clip)));
                st->statusBannerUtf8 = rep.statusNoteUtf8 + " — clic en tarjeta o Replay para reproducir";
            } else {
                st->statusBannerUtf8 = rep.statusNoteUtf8;
            }
        } else {
            st->strokeOriginEpochMs = static_cast<std::uint64_t>(
                std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now().time_since_epoch()).count());
            std::string recErr;
            if (st->audioSession.StartContinuousMicRecording(16000, &recErr)) {
                st->statusBannerUtf8 = "Grabando audio continuo (Win32 waveIn) — escribe mientras hablas; pulsa de nuevo para detener";
            } else {
                st->statusBannerUtf8 = "No se pudo iniciar micr\xC3\xB3" "fono: " + recErr;
            }
        }
        break;
    }
    case CMD_TOGGLE_STAB:
        if (st->penStabilization < 0.25) st->penStabilization = 0.45;
        else if (st->penStabilization < 0.70) st->penStabilization = 0.85;
        else st->penStabilization = 0.15;
        st->statusBannerUtf8 = "Estabilizaci\xC3\xB3n de tinta: " + std::to_string(static_cast<int>(std::lround(st->penStabilization * 100.0))) + "%";
        break;
    case CMD_PRESENTER_MODE:
        st->presenterMode = !st->presenterMode;
        if (st->presenterMode) st->activeTool = ToolKind::Laser;
        st->statusBannerUtf8 = st->presenterMode
            ? "Modo Presentador + Puntero L\xC3\xA1ser ACTIVADO"
            : "Modo Presentador desactivado";
        break;
    case CMD_ADD_PLOT_3D: {
        std::wstring exprW = L"sin(x^2 + y^2)";
        std::wstring domW = L"-2.5, 2.5";
        if (!ShowTextPrompt(st->hwndMain, L"Superficie 3D z = f(x, y) [CVD]", L"Expresi\u00F3n z = f(x, y):", exprW, L"Dominio min, max (ej. -2.5, 2.5):", &domW) || exprW.empty()) break;
        double dMin = -2.5, dMax = 2.5;
        const std::string domUtf8 = WideToUtf8(domW);
        if (const auto comma = domUtf8.find(','); comma != std::string::npos) {
            try {
                dMin = std::stod(domUtf8.substr(0, comma));
                dMax = std::stod(domUtf8.substr(comma + 1));
            } catch (...) {}
        }
        double x = 80.0, y = 80.0;
        NextCardPlacement(st, x, y);
        const ObjectTarget tgt = CurrentTarget(st);
        const std::uint64_t newObjId = AppActions::AddSurface3DPlotNodeAction(
            st->doc, st->cmdStack, tgt, x, y, WideToUtf8(exprW), dMin, dMax, dMin, dMax, st->statusBannerUtf8);
        if (newObjId != 0) { st->selectedObjectId = newObjId; st->selectedIsCanvas = tgt.isCanvas; st->selectedPageIndex = tgt.pageIndex; }
        break;
    }
    case CMD_ADD_MATRIX_SEL: {
        std::wstring inW = L"2*x + y = 7; x - y = 2";
        if (!ShowTextPrompt(st->hwndMain, L"Matriz o Sistema Lineal (SEL)", L"Ej: 2*x + y = 7; x - y = 2  \u00F3  det([[2,1],[1,3]]):", inW) || inW.empty()) break;
        double x = 80.0, y = 80.0;
        NextCardPlacement(st, x, y);
        const ObjectTarget tgt = CurrentTarget(st);
        const std::uint64_t newObjId = AppActions::AddMatrixOrLinearSystemAction(
            st->doc, st->cmdStack, tgt, x, y, WideToUtf8(inW), st->statusBannerUtf8);
        if (newObjId != 0) { st->selectedObjectId = newObjId; st->selectedIsCanvas = tgt.isCanvas; st->selectedPageIndex = tgt.pageIndex; }
        break;
    }
    case CMD_ADD_TRANSIENT_LAPLACE: {
        std::wstring netW = L"V1 1 0 10; D1 1 2; R1 2 0 1k; C1 2 0 2.2u";
        std::wstring cfgW = L"35, 60, 2";
        if (!ShowTextPrompt(st->hwndMain, L"Osciloscopio MNA Transitorio + Laplace (s)",
            L"Netlist (R, C, L, V, I, OPAMP, D):", netW, L"Duraci\u00F3n_ms, Frecuencia_Hz, Nodo_sonda:", &cfgW) || netW.empty()) break;
        std::string netUtf8 = WideToUtf8(netW);
        for (char& ch : netUtf8) { if (ch == ';') ch = '\n'; }
        double durMs = 35.0, fHz = 60.0;
        int probeN = 2;
        {
            std::string cUtf8 = WideToUtf8(cfgW);
            for (char& ch : cUtf8) { if (ch == ',') ch = ' '; }
            std::istringstream iss(cUtf8);
            iss >> durMs >> fHz >> probeN;
        }
        double x = 80.0, y = 80.0;
        NextCardPlacement(st, x, y);
        const ObjectTarget tgt = CurrentTarget(st);
        const std::uint64_t newObjId = AppActions::AddTransientLaplaceCircuitAction(
            st->doc, st->cmdStack, tgt, x, y, netUtf8, durMs, fHz, probeN, st->statusBannerUtf8);
        if (newObjId != 0) { st->selectedObjectId = newObjId; st->selectedIsCanvas = tgt.isCanvas; st->selectedPageIndex = tgt.pageIndex; }
        break;
    }
    case CMD_CYCLE_MATH_SUBMODE:
        AppActions::CycleSelectedMathSubModeAction(
            st->doc, st->cmdStack, CurrentTarget(st), st->selectedObjectId, st->statusBannerUtf8);
        break;
    case CMD_PARAM_SLIDER: {
        std::wstring varW = L"k";
        std::wstring valW = L"2.0, 0.2, 5.0";
        if (!ShowTextPrompt(st->hwndMain, L"Slider de Par\u00E1metro Reactivo",
            L"Variable (ej. k, R_load, F):", varW, L"ValorActual, M\u00EDn, M\u00E1x [Unidad]:", &valW) || varW.empty()) break;
        double curV = 2.0, minV = 0.2, maxV = 5.0;
        std::string unitSuf;
        {
            std::string s = WideToUtf8(valW);
            for (char& ch : s) { if (ch == ',') ch = ' '; }
            std::istringstream iss(s);
            iss >> curV >> minV >> maxV >> unitSuf;
        }
        AppActions::UpdateParameterSliderAction(
            st->doc, st->cmdStack, CurrentTarget(st), WideToUtf8(varW), curV, minV, maxV, unitSuf, st->statusBannerUtf8);
        break;
    }
    case CMD_OCR_CONFIRM_FORMULA: {
        // Confirmation Card workflow before converting OCR/handwriting to executable formula (Superando p.12 / F-046)
        std::string seedCandidate = "P_tot = 3 bar + 100 psi";
        if (st->doc.Mode() == DocumentMode::PaginatedPdf && st->activePageIndex < st->doc.Pages().size()) {
            const auto& ocr = st->doc.Pages()[st->activePageIndex].ocrTextUtf8;
            if (!ocr.empty()) {
                const auto nl = ocr.find('\n');
                seedCandidate = ocr.substr(0, nl == std::string::npos ? 80 : (std::min<std::size_t>)(80, nl));
            }
        }
        std::wstring candW = Utf8ToWide(seedCandidate);
        if (!ShowTextPrompt(st->hwndMain, L"Tarjeta de Confirmaci\u00F3n OCR -> F\u00F3rmula",
            L"Verifique o edite la expresi\u00F3n reconocida antes de ejecutar:", candW) || candW.empty()) {
            st->statusBannerUtf8 = "Conversi\xC3\xB3n OCR cancelada (trazo original intacto)";
            break;
        }
        double x = 80.0, y = 80.0;
        NextCardPlacement(st, x, y);
        const ObjectTarget tgt = CurrentTarget(st);
        const std::uint64_t newObjId = AppActions::AddFormulaNodeAction(
            st->doc, st->cmdStack, tgt, x, y, WideToUtf8(candW), "", st->statusBannerUtf8);
        if (newObjId != 0) { st->selectedObjectId = newObjId; st->selectedIsCanvas = tgt.isCanvas; st->selectedPageIndex = tgt.pageIndex; }
        break;
    }
    case CMD_EXPORT_LAB_HTML: {
        static constexpr COMDLG_FILTERSPEC kFilters[] = {
            { L"Memoria de C\u00E1lculo HTML5 (*.html)", L"*.html" },
            { L"Informe Markdown (*.md)", L"*.md" }
        };
        std::wstring outPath;
        if (!ShowSaveDialog(st->hwndMain, L"Exportar Memoria de C\u00E1lculo / Informe de Laboratorio",
            kFilters, 2, L"html", L"memoria_calculo_stem.html", outPath)) break;
        const std::wstring ext = GetFileExtLower(outPath);
        const std::string payload = (ext == L".md")
            ? Bridge::ExportCalculationReportMarkdown(st->doc)
            : Bridge::ExportCalculationReportHtml(st->doc);
        std::ofstream ofs(std::filesystem::path(outPath), std::ios::binary | std::ios::trunc);
        if (ofs) {
            ofs.write(payload.data(), static_cast<std::streamsize>(payload.size()));
            st->statusBannerUtf8 = "Memoria de c\xC3\xA1" "lculo exportada (" + std::to_string(payload.size()) + " bytes)";
        } else {
            st->statusBannerUtf8 = "No se pudo guardar el informe";
        }
        break;
    }
    case CMD_TOGGLE_MINIMAP:
        st->minimapVisible = !st->minimapVisible;
        st->statusBannerUtf8 = st->minimapVisible ? "Minimapa activado" : "Minimapa oculto";
        break;
    case CMD_TOGGLE_RULER:
        if (!st->rulerState.visible) {
            RECT rc{};
            GetClientRect(st->hwndViewport, &rc);
            const DocPoint cWorld = st->camera.ScreenToWorld((rc.right - rc.left) * 0.5, (rc.bottom - rc.top) * 0.55);
            st->rulerState.centerX = cWorld.x;
            st->rulerState.centerY = cWorld.y;
            st->rulerState.angleDeg = 0.0;
            st->rulerState.visible = true;
        } else if (st->rulerState.angleDeg < 165.0) {
            st->rulerState.angleDeg += 15.0;
        } else {
            st->rulerState.visible = false;
            st->rulerState.angleDeg = 0.0;
        }
        st->statusBannerUtf8 = st->rulerState.visible
            ? ("Regla graduada activa (" + std::to_string(static_cast<int>(st->rulerState.angleDeg)) + "\xC2\xB0)")
            : "Regla graduada oculta";
        break;
    case CMD_CYCLE_ERASER_FILTER:
        if (st->eraserFilterMode == EraserFilterMode::All) {
            st->eraserFilterMode = EraserFilterMode::HighlighterOnly;
            st->statusBannerUtf8 = "Borrador Selectivo: SOLO RESALTADOR (protege tinta y f\xC3\xB3rmulas)";
        } else if (st->eraserFilterMode == EraserFilterMode::HighlighterOnly) {
            st->eraserFilterMode = EraserFilterMode::InkOnly;
            st->statusBannerUtf8 = "Borrador Selectivo: SOLO TINTA";
        } else {
            st->eraserFilterMode = EraserFilterMode::All;
            st->statusBannerUtf8 = "Borrador Selectivo: TODO";
        }
        st->activeTool = ToolKind::Eraser;
        break;
    case CMD_CLEAR_HIGHLIGHTS:
        AppActions::ClearItemsByFilterAction(
            st->doc, st->cmdStack, CurrentTarget(st), EraserFilterMode::HighlighterOnly, st->statusBannerUtf8);
        break;
    case CMD_TAG_OBJECT_BOARD: {
        if (st->selectedObjectId != 0) {
            std::wstring tagW = L"examen";
            if (ShowTextPrompt(st->hwndMain, L"Etiquetar Objeto (#tag)", L"Etiqueta (ej. examen, importante, duda):", tagW) && !tagW.empty()) {
                AppActions::AssignTagToObjectAction(
                    st->doc, st->cmdStack, CurrentTarget(st), st->selectedObjectId, WideToUtf8(tagW), st->statusBannerUtf8);
            }
        }
        const std::string board = AppActions::FormatTagSummaryBoardUtf8(st->doc);
        MessageBoxW(st->hwndMain, Utf8ToWide(board).c_str(), L"Tablero Resumen de Etiquetas (#tags)", MB_ICONINFORMATION);
        break;
    }
    case CMD_FOCUS_MODE:
        st->focusMode = !st->focusMode;
        LayoutMainChildren(st);
        st->statusBannerUtf8 = st->focusMode
            ? "Modo Concentraci\xC3\xB3n activado (panel lateral oculto)"
            : "Modo Concentraci\xC3\xB3n desactivado";
        break;
    case CMD_CASIO_REVERSE_KEYS: {
        std::wstring exprW = L"2*x + y = 7; x - y = 2";
        std::wstring modW = L"fx-991CW";
        if (!ShowTextPrompt(st->hwndMain, L"Puente Lienzo -> Teclas CASIO",
            L"Ecuaci\u00F3n, Matriz [[...]], SEL o Fasor:", exprW, L"Modelo (fx-991CW / fx-991LAX):", &modW) || exprW.empty()) break;
        double x = 80.0, y = 80.0;
        NextCardPlacement(st, x, y);
        const ObjectTarget tgt = CurrentTarget(st);
        const std::uint64_t newObjId = AppActions::AddCasioReverseBridgeAction(
            st->doc, st->cmdStack, tgt, x, y, WideToUtf8(exprW), WideToUtf8(modW), st->statusBannerUtf8);
        if (newObjId != 0) { st->selectedObjectId = newObjId; st->selectedIsCanvas = tgt.isCanvas; st->selectedPageIndex = tgt.pageIndex; }
        break;
    }
    case CMD_ADD_PHASOR_DIAG: {
        std::wstring phW = L"V_s = 120 @ 0 V; I_s = 40 @ -36.87 A; V_L = 96 @ 53.13 V";
        if (!ShowTextPrompt(st->hwndMain, L"Generador de Diagrama Fasorial",
            L"Fasores separados por ';' (ej. V = 120 @ 0 V; I = 40 @ -36.87 A):", phW) || phW.empty()) break;
        double x = 80.0, y = 80.0;
        NextCardPlacement(st, x, y);
        const ObjectTarget tgt = CurrentTarget(st);
        const std::uint64_t newObjId = AppActions::AddPhasorDiagramNodeAction(
            st->doc, st->cmdStack, tgt, x, y, WideToUtf8(phW), st->statusBannerUtf8);
        if (newObjId != 0) { st->selectedObjectId = newObjId; st->selectedIsCanvas = tgt.isCanvas; st->selectedPageIndex = tgt.pageIndex; }
        break;
    }
    case CMD_ADD_BODE_PLOT: {
        std::wstring netW = L"V1 1 0 1; R1 1 2 1k; C1 2 0 1u";
        std::wstring rngW = L"2, 10, 100000";
        if (!ShowTextPrompt(st->hwndMain, L"Diagrama de Bode Semilogar\u00EDtmico",
            L"Netlist AC (separado por ';'):", netW, L"NodoSalida, fMin_Hz, fMax_Hz:", &rngW) || netW.empty()) break;
        std::string netUtf8 = WideToUtf8(netW);
        for (char& ch : netUtf8) { if (ch == ';') ch = '\n'; }
        int outN = 2;
        double f0 = 10.0, f1 = 100000.0;
        {
            std::string r = WideToUtf8(rngW);
            for (char& ch : r) { if (ch == ',') ch = ' '; }
            std::istringstream iss(r);
            iss >> outN >> f0 >> f1;
        }
        double x = 80.0, y = 80.0;
        NextCardPlacement(st, x, y);
        const ObjectTarget tgt = CurrentTarget(st);
        const std::uint64_t newObjId = AppActions::AddBodePlotNodeAction(
            st->doc, st->cmdStack, tgt, x, y, netUtf8, outN, f0, f1, st->statusBannerUtf8);
        if (newObjId != 0) { st->selectedObjectId = newObjId; st->selectedIsCanvas = tgt.isCanvas; st->selectedPageIndex = tgt.pageIndex; }
        break;
    }
    case CMD_VAR_INSPECTOR: {
        const std::string rep = AppActions::FormatVariableInspectorUtf8(st->doc);
        MessageBoxW(st->hwndMain, Utf8ToWide(rep).c_str(), L"Inspector F\u00EDsico de Variables y Unidades SI", MB_ICONINFORMATION);
        break;
    }
    case CMD_TEACHER_PRIVATE_LAYER:
        st->cmdStack.Execute(st->doc, std::make_unique<AddLayerCommand>("Notas privadas", true, false, false, 0.9, true)); st->statusBannerUtf8 = "Capa privada agregada (deshacer disponible)";
        break;
    case CMD_FILE_MENU: {
        POINT pt{ DpiSc(54, st->currentDpi), DpiSc(kTopChromeH, st->currentDpi) };
        ClientToScreen(st->hwndMain, &pt);
        TrackRegistryMenuAndDispatch(st, "menu.archivo", pt, false);
        return;
    }
    case CMD_TOGGLE_SIDEBAR:
        st->focusMode = false;
        st->sidebarVisible = !st->sidebarVisible;
        LayoutMainChildren(st);
        break;
    case CMD_TOGGLE_INSPECTOR:
        st->focusMode = false;
        st->inspectorVisible = !st->inspectorVisible;
        LayoutMainChildren(st);
        break;
    case CMD_TOGGLE_ACADEMIC:
        st->focusMode = false;
        if (st->inspectorVisible && st->inspectorTab == 5) {
            st->inspectorVisible = false;
        } else {
            st->inspectorTab = 5;
            st->inspectorScrollY = 0;
            st->inspectorVisible = true;
        }
        LayoutMainChildren(st);
        break;
    case CMD_TOGGLE_SEARCH:
        st->searchVisible = !st->searchVisible;
        LayoutMainChildren(st);
        if (st->searchVisible && st->hwndSearchEdit) SetFocus(st->hwndSearchEdit);
        break;

    // Casos que se perdieron al separar main_studio.cpp en la Fase 1 (commit 54e1a94): desde entonces
    // Deshacer, Rehacer, Zoom, páginas, papel, insertar imagen y buscar no hacían nada en la ventana.
    case CMD_UNDO:
    case CMD_REDO:
    case CMD_ROTATE_PAGE:
    case CMD_DEL_PAGE:
    case CMD_PAPER_NEXT:
        if (IsDocumentLockedForEdit(st) && id != CMD_UNDO && id != CMD_REDO) break;
        RunSharedRegistryCommand(st, id);
        break;
    case CMD_ADD_PAGE:
    case CMD_PAGE_UP:
    case CMD_PAGE_DOWN:
        if (id == CMD_ADD_PAGE && IsDocumentLockedForEdit(st)) break;
        if (RunSharedRegistryCommand(st, id)) ScrollToPageKeepingZoom(st, st->activePageIndex);
        break;
    case CMD_ZOOM_IN:
    case CMD_ZOOM_OUT:
    case CMD_ZOOM_RESET: {
        // En la ventana el zoom se hace alrededor del centro de la vista, no del origen del mundo.
        RECT rc{};
        GetClientRect(st->hwndViewport, &rc);
        const double cx = (rc.right - rc.left) * 0.5;
        const double cy = (rc.bottom - rc.top) * 0.5;
        const double factor = (id == CMD_ZOOM_IN) ? 1.18
            : (id == CMD_ZOOM_OUT) ? (1.0 / 1.18)
            : (1.0 / (std::max)(0.01, st->camera.zoom));
        st->camera.ZoomByFactorAtAnchor(cx, cy, factor);
        char zoomTxt[32]{};
        std::snprintf(zoomTxt, sizeof(zoomTxt), "Zoom %.0f %%", st->camera.zoom * 100.0);
        st->statusBannerUtf8 = zoomTxt;
        break;
    }
    case CMD_INSERT_IMAGE: {
        if (IsDocumentLockedForEdit(st)) break;
        double x = 80.0, y = 80.0;
        NextCardPlacement(st, x, y);
        if (GuiDialogs::RunMultiFormatImageImport(st->hwndMain, st->doc, st->cmdStack, CurrentTarget(st), x, y, st->statusBannerUtf8)) {
            AppendWalMutation(st, "add_image");
        }
        break;
    }
    case CMD_SEARCH_NEXT: {
        wchar_t qbuf[256]{};
        if (st->hwndSearchEdit) GetWindowTextW(st->hwndSearchEdit, qbuf, 256);
        const std::string qUtf8 = WideToUtf8(qbuf);
        if (qUtf8.empty()) {
            st->searchMatches.clear();
            st->lastSearchQueryUtf8.clear();
            st->statusBannerUtf8 = "Escribe qu\xC3\xA9 buscar.";
            break;
        }
        const bool isNewQuery = (qUtf8 != st->lastSearchQueryUtf8 || st->searchMatches.empty());
        if (isNewQuery) {
            st->searchMatches = st->doc.SearchText(qUtf8, false, true);
            st->lastSearchQueryUtf8 = qUtf8;
            st->activeSearchIdx = 0;
        }
        if (st->searchMatches.empty()) {
            st->statusBannerUtf8 = "Sin resultados para: " + qUtf8;
            break;
        }
        if (!isNewQuery) {
            st->activeSearchIdx = (st->activeSearchIdx + 1) % st->searchMatches.size();
        }
        const auto& m = st->searchMatches[st->activeSearchIdx];
        if (m.onCanvas) {
            if (st->doc.Mode() != DocumentMode::InfiniteCanvas) {
                st->doc.SetMode(DocumentMode::InfiniteCanvas);
                LayoutMainChildren(st);
            }
            if (m.objectId != 0) {
                st->selectedObjectId = m.objectId;
                st->selectedIsCanvas = true;
            }
            CenterCameraOnWorldRect(st, m.worldBox);
        } else {
            if (st->doc.Mode() != DocumentMode::PaginatedPdf) {
                st->doc.SetMode(DocumentMode::PaginatedPdf);
                LayoutMainChildren(st);
            }
            if (m.objectId != 0) {
                st->selectedObjectId = m.objectId;
                st->selectedIsCanvas = false;
                st->selectedPageIndex = m.pageIndex;
            }
            CenterCameraOnPage(st, m.pageIndex);
        }
        st->statusBannerUtf8 = "Coincidencia " + std::to_string(st->activeSearchIdx + 1) + "/" +
            std::to_string(st->searchMatches.size()) + " (" +
            (m.onCanvas ? std::string("Lienzo infinito") : ("P\xC3\xA1g. " + std::to_string(m.pageIndex + 1))) + ")";
        break;
    }
    case CMD_TOGGLE_APPEARANCE:
        st->appearancePopoverOpen = !st->appearancePopoverOpen;
        break;
    case CMD_MORE_OVERFLOW: {
        RECT rc{};
        GetClientRect(st->hwndMain, &rc);
        POINT pt{ rc.right - DpiSc(16, st->currentDpi), DpiSc(kTopChromeH, st->currentDpi) };
        ClientToScreen(st->hwndMain, &pt);
        TrackRegistryMenuAndDispatch(st, "menu.mas", pt, true);
        return;
    }
    case CMD_ACADEMIC_SYNC_TEC:
    case CMD_ACADEMIC_SOLVE_SCHEDULE:
    case CMD_ACADEMIC_SEARCH_MATERIALS:
    case CMD_ACADEMIC_MALLA_TEC:
    case CMD_ACADEMIC_NOTAS_TEC:
    case CMD_ACADEMIC_CALENDAR_TEC:
    case CMD_ACADEMIC_EVALS_TEC:
    case CMD_ACADEMIC_PLAGIO_TEC: {
#if defined(DOC_STUDIO_HAS_ACADEMIC)
        if (!st->tecStore) {
            st->tecStore = std::make_unique<DocStudio::TecDigital::TecAcademicStore>();
            st->tecStore->LoadSnapshotFromDisk(nullptr);
            st->tecStore->TryRestoreVaultSession();
        }
        auto section = DocStudio::TecDigitalUi::HubSection::Resumen;
        int subView = 0;
        if (id == CMD_ACADEMIC_SOLVE_SCHEDULE) {
            section = DocStudio::TecDigitalUi::HubSection::HorariosVivo;
        } else if (id == CMD_ACADEMIC_SEARCH_MATERIALS) {
            section = DocStudio::TecDigitalUi::HubSection::BibliotecaOffline;
        } else if (id == CMD_ACADEMIC_MALLA_TEC) {
            section = DocStudio::TecDigitalUi::HubSection::ExpedienteYMalla;
            subView = 1;
        } else if (id == CMD_ACADEMIC_NOTAS_TEC) {
            section = DocStudio::TecDigitalUi::HubSection::ExpedienteYMalla;
            subView = 0;
        } else if (id == CMD_ACADEMIC_CALENDAR_TEC) {
            section = DocStudio::TecDigitalUi::HubSection::Calendario;
        } else if (id == CMD_ACADEMIC_EVALS_TEC) {
            section = DocStudio::TecDigitalUi::HubSection::Cursos;
            subView = 2;
        } else if (id == CMD_ACADEMIC_PLAGIO_TEC) {
            section = DocStudio::TecDigitalUi::HubSection::TramitesYPerfil;
            subView = 0;
        }

        DocStudio::TecDigitalUi::SendCourseToGeminiFn sendGeminiFn = nullptr;
#ifdef DOC_STUDIO_HAS_GEMINI_NOTEBOOK
        sendGeminiFn = [st](const academic::tec_digital::CommunityInfo& course,
                            const academic::tec_digital::CourseOverviewSnapshot* overview,
                            const std::vector<academic::tec_digital::FileRecord>& downloadedFiles,
                            std::string& outMsg) -> bool {
            if (!st->gnStoreLoaded) {
                st->gnStore.LoadAll(nullptr);
                st->gnStoreLoaded = true;
            }
            const auto cands = DocStudio::TecDigital::TecAcademicStore::BuildGeminiNotebookCandidatesForCourse(
                course, overview, downloadedFiles, st->tecStore->OfflineFilesRootUtf8());
            if (cands.empty()) {
                outMsg = "Sincronice archivos o portada del curso antes de enviar a Gemini Notebook.";
                return false;
            }
            const std::string nbKey = "tec:" + (course.slug.empty() ? course.name : course.slug);
            const std::string nbTitle = "TEC · " + (course.name.empty() ? course.slug : course.name);
            const auto plan = st->gnStore.ComputeIncrementalSyncPlan(nbKey, nbTitle, cands);
            if (st->gnStore.Tokens().HasAnyCredential()) {
                GeminiNotebook::GeminiNotebookRestClient client(st->gnStore);
                const auto sum = client.ExecuteSyncPlan(plan);
                outMsg = sum.ok
                    ? ("Gemini Notebook: " + std::to_string(sum.uploadedCount + sum.versionedCount) +
                       " fuente(s) enviada(s), " + std::to_string(sum.skippedCount) + " sin cambios.")
                    : ("Gemini Notebook: " + sum.errorUtf8);
                return sum.ok;
            }
            outMsg = "Plan preparado (" + std::to_string(cands.size()) +
                     " fuentes). Conecte su cuenta en Gemini Notebook para sincronizar.";
            GeminiNotebookUi::ShowGeminiNotebookHubDialog(st->hwndMain, st->gnStore, &st->doc, st->statusBannerUtf8);
            return true;
        };
#endif

        auto addSm2Fn = [st](const std::vector<DocStudio::TecDigital::Sm2FlashcardDraft>& drafts) -> std::size_t {
            std::size_t added = 0;
            for (const auto& d : drafts) {
                FlashcardItem item{};
                item.id = static_cast<std::uint64_t>(st->activeDeck.cards.size() + 1);
                item.questionUtf8 = d.frontUtf8;
                item.answerUtf8 = d.backUtf8 + (d.tagUtf8.empty() ? "" : (" [" + d.tagUtf8 + "]"));
                item.easeFactor = 2.5;
                st->activeDeck.cards.push_back(std::move(item));
                ++added;
            }
            return added;
        };

        auto searchActiveDocFn = [st](const std::string& q) -> std::vector<DocStudio::TecDigitalUi::ActiveDocSearchHit> {
            st->ftsIndex.IndexDocument("active", st->doc);
            const auto hits = st->ftsIndex.Query(q);
            std::vector<DocStudio::TecDigitalUi::ActiveDocSearchHit> out;
            for (const auto& h : hits) {
                DocStudio::TecDigitalUi::ActiveDocSearchHit a{};
                a.titleUtf8 = st->doc.Title().empty() ? "Cuaderno activo" : st->doc.Title();
                a.snippetUtf8 = h.snippetUtf8;
                a.pageIndex = h.pageIndex;
                out.push_back(std::move(a));
            }
            return out;
        };

        const bool mutated = DocStudio::TecDigitalUi::RunTecDigitalCenterDialog(
            st->hwndMain,
            st->doc,
            *st->tecStore,
            section,
            st->statusBannerUtf8,
            [st]() {
                st->pageCache.InvalidateAll(++st->asyncGen);
                InvalidateViews(st);
            },
            subView,
            std::move(sendGeminiFn),
            std::move(addSm2Fn),
            std::move(searchActiveDocFn),
            &st->glassSettings);

        const auto snap = st->tecStore->Snapshot();
        st->academicStatusUtf8 = snap.sessionAuthenticated
            ? (std::to_string(snap.communities.size()) + " cursos y comunidades sincronizados")
            : (snap.communities.empty()
                   ? "Conecta tu cuenta para ver cursos y entregas"
                   : (std::to_string(snap.communities.size()) + " cursos guardados sin conexi\xC3\xB3n"));
        if (st->statusBannerUtf8.empty()) {
            st->statusBannerUtf8 = st->academicStatusUtf8;
        }
        if (mutated) {
            st->pageCache.InvalidateAll(++st->asyncGen);
            InvalidateViews(st);
        }
#else
        st->academicStatusUtf8 = "Módulo académico TEC Digital no habilitado en esta compilación";
        st->statusBannerUtf8 = st->academicStatusUtf8;
#endif
        break;
    }
    case CMD_ACADEMIC_MATRICULA_TEC: {
#if defined(DOC_STUDIO_HAS_ACADEMIC)
        DocStudio::MatriculaTecUi::RunMatriculaTecDialog(
            st->hwndMain,
            st->statusBannerUtf8,
            &st->glassSettings);
        InvalidateViews(st);
#else
        st->statusBannerUtf8 = "Módulo Matrícula TEC no habilitado en esta compilación";
#endif
        break;
    }
    case CMD_MIGRATE_NOTEBOOK: {
        // Como «Abrir»: se pregunta ya elegido el archivo, justo antes de reemplazar el documento.
        const auto confirmReplace = [st] { return ConfirmUnsavedChanges(st, L"abrir otro documento"); };
        if (GuiDialogs::RunNotebookMigrationDialog(st->hwndMain, st->doc, st->audioSession, st->vault,
                                                   st->statusBannerUtf8, confirmReplace)) {
            st->cmdStack.Clear();
            st->pageCache.InvalidateAll(++st->asyncGen);
            st->currentDocPath.clear();
            DiscardSessionDraft(st); // era del documento anterior, que ya quedó guardado o con copia
            CenterCameraOnPage(st, 0);
            LayoutMainChildren(st);
        }
        break;
    }
    case CMD_OPEN_VAULT_LIBRARY:
        GuiDialogs::RunVaultLibraryManager(st->hwndMain, st->doc, st->vault, st->ftsIndex, st->currentDocPath, MakePromptAdapter(st), st->statusBannerUtf8);
        break;
    case CMD_SAVE_ENCRYPTED:
        GuiDialogs::RunSecurityOrLanFlow(st->hwndMain, st->doc, 0, MakePasswordPromptAdapter(st), st->statusBannerUtf8);
        break;
    case CMD_OPEN_ENCRYPTED: {
        const auto confirmReplace = [st] { return ConfirmUnsavedChanges(st, L"abrir otro documento"); };
        if (GuiDialogs::RunSecurityOrLanFlow(st->hwndMain, st->doc, 1, MakePasswordPromptAdapter(st),
                                             st->statusBannerUtf8, confirmReplace)) {
            st->cmdStack.Clear();
            st->pageCache.InvalidateAll(++st->asyncGen);
            // Sin esto «Guardar» escribía el cuaderno descifrado, sin cifrar, encima del archivo anterior.
            st->currentDocPath.clear();
            DiscardSessionDraft(st);
            CenterCameraOnPage(st, 0);
            LayoutMainChildren(st);
        }
        break;
    }
    case CMD_VERSION_HISTORY:
        GuiDialogs::RunVersionHistoryOrMerge(st->hwndMain, st->doc, st->versionHistory, st->activePageIndex, false, MakePromptAdapter(st), st->statusBannerUtf8);
        break;
    case CMD_CONFLICT_MERGE:
        GuiDialogs::RunVersionHistoryOrMerge(st->hwndMain, st->doc, st->versionHistory, st->activePageIndex, true, MakePromptAdapter(st), st->statusBannerUtf8);
        st->pageCache.InvalidateAll(++st->asyncGen);
        break;
    case CMD_VIEW_ATTACHMENTS: {
        std::ostringstream os;
        os << "Adjuntos incrustados en el documento (" << st->doc.Attachments().size() << "):\r\n\r\n";
        for (const auto& a : st->doc.Attachments()) {
            os << "  - " << a.filenameUtf8 << " (" << a.mimeTypeUtf8 << ", " << a.sizeBytes << " bytes)\r\n";
        }
        if (st->doc.Attachments().empty()) os << "  (Este documento no contiene archivos adjuntos incrustados.)";
        GuiDialogs::ShowReportDialog(st->hwndMain, L"Adjuntos del Documento", Utf8ToWide(os.str()));
        break;
    }
    case CMD_QUICK_NOTE:
        AddNewDocTab(st, true);
        break;
    case CMD_NEW_TAB:
        AddNewDocTab(st, false);
        break;
    case CMD_NEXT_TAB:
        if (st->tabs.size() > 1) SwitchToDocTab(st, st->activeTabIdx + 1);
        else st->statusBannerUtf8 = "Abra otra pesta\xC3\xB1""a con Ctrl+T o Nota R\xC3\xA1pida";
        break;
    case CMD_TOGGLE_SPREAD:
        st->doc.SetDoublePageSpread(!st->doc.DoublePageSpread());
        st->statusBannerUtf8 = st->doc.DoublePageSpread() ? "Vista Doble P\xC3\xA1gina (Libro) activa" : "Vista P\xC3\xA1gina \xC3\x9Anica activa";
        break;
    case CMD_TOGGLE_SPLIT_VIEW:
        if (st->splitViewActive && !st->splitViewVertical) {
            st->splitViewActive = false;
        } else {
            st->splitViewActive = true;
            st->splitViewVertical = false;
            st->splitCamera = st->camera;
            st->splitCamera.panY += 420.0;
        }
        st->statusBannerUtf8 = st->splitViewActive ? "Vista Dividida Horizontal (lado a lado) activa" : "Vista Dividida cerrada";
        break;
    case CMD_TOGGLE_SPLIT_VERTICAL:
        if (st->splitViewActive && st->splitViewVertical) {
            st->splitViewActive = false;
            st->splitViewVertical = false;
        } else {
            st->splitViewActive = true;
            st->splitViewVertical = true;
            st->splitCamera = st->camera;
            st->splitCamera.panY += 420.0;
        }
        st->statusBannerUtf8 = st->splitViewActive ? "Vista Dividida Vertical (arriba / abajo) activa" : "Vista Dividida cerrada";
        break;
    case CMD_OPEN_PROJECTOR: {
        ViewportOverlayState ov{};
        PopulateViewportOverlay(st, ov);
        if (st->projectorWnd.Open(GetModuleHandleW(nullptr), st->hwndMain, &st->doc, &st->camera, &st->pageCache, &ov)) {
            st->statusBannerUtf8 = "Ventana de Proyector activa (capas privadas ocultas; tecla F para congelar)";
        }
        break;
    }
    case CMD_FREEZE_PROJECTOR:
        if (st->projectorWnd.IsOpen()) {
            st->projectorWnd.SetFrozen(!st->projectorWnd.IsFrozen());
            st->statusBannerUtf8 = st->projectorWnd.IsFrozen() ? "Proyector CONGELADO (puedes editar en privado)" : "Proyector descongelado en vivo";
        } else {
            st->statusBannerUtf8 = "Abra primero la Ventana de Proyector";
        }
        break;
    case CMD_INSERT_PRINTOUT:
    case CMD_IMPORT_PDF_TO_CANVAS: {
        if (IsDocumentLockedForEdit(st)) break;
        double cx = 60.0, cy = 60.0;
        if (st->hasLastContextWorldPt && st->doc.Mode() == DocumentMode::InfiniteCanvas) {
            cx = st->lastContextWorldPt.x;
            cy = st->lastContextWorldPt.y;
            st->hasLastContextWorldPt = false;
            // Avoid overlapping an existing column directly if user right-clicked on top of an existing sheet
            for (const auto& o : st->doc.CanvasObjects()) {
                if (o.kind == ObjectKind::PdfCard && o.bounds.Contains(cx, cy, 4.0)) {
                    cx = o.bounds.Right() + 48.0;
                    cy = o.bounds.y;
                    break;
                }
            }
        } else {
            double maxRight = 0.0;
            bool anyCards = false;
            for (const auto& o : st->doc.CanvasObjects()) {
                if (o.kind == ObjectKind::PdfCard) {
                    maxRight = (std::max)(maxRight, o.bounds.Right());
                    anyCards = true;
                }
            }
            if (anyCards) {
                // Place new document in the next column to the right at the current camera Y
                cx = maxRight + 64.0;
                cy = (std::max)(60.0, st->camera.panY + 40.0);
            }
        }
        if (GuiDialogs::RunInsertPrintoutDialog(
                st->hwndMain, st->doc, st->cmdStack, st->activePageIndex, { cx, cy }, st->statusBannerUtf8)) {
            st->pageCache.InvalidateAll(++st->asyncGen);
            LayoutMainChildren(st);
            UpdateWindowTitle(st);
            InvalidateViews(st);
            AppendWalMutation(st, "insert_printout");
        }
        break;
    }
    case CMD_TOGGLE_LOCK_IN_PLACE: {
        std::vector<std::uint64_t> ids = st->lassoSelectedIds;
        if (ids.empty() && st->selectedObjectId != 0) ids.push_back(st->selectedObjectId);
        if (!ids.empty()) {
            const ObjectTarget tgt{ st->selectedIsCanvas, st->selectedPageIndex };
            std::vector<AnnotationObject> beforeVec, afterVec;
            bool newLockState = false;
            for (std::uint64_t oid : ids) {
                if (const auto* cur = CanvasManip::FindObjectConst(st->doc, tgt, oid)) {
                    beforeVec.push_back(*cur);
                    AnnotationObject after = *cur;
                    after.lockedInPlace = !cur->lockedInPlace;
                    newLockState = after.lockedInPlace;
                    afterVec.push_back(std::move(after));
                }
            }
            if (!beforeVec.empty() &&
                st->cmdStack.Execute(st->doc, std::make_unique<BatchModifyObjectsCommand>(
                    tgt, std::move(beforeVec), std::move(afterVec), "Fijar/Desfijar copia impresa"))) {
                st->statusBannerUtf8 = newLockState
                    ? "Copia impresa fijada al fondo"
                    : "Copia impresa desfijada (lista para seleccionar, arrastrar, mover o editar)";
                AppendWalMutation(st, "lock_in_place");
            }
        }
        break;
    }
    case CMD_ADJUST_SHEET_SPACING: {
        std::wstring vGapW = L"96";
        std::wstring hGapW = L"48";
        if (!ShowTextPrompt(st->hwndMain, L"Espacio personalizado entre hojas",
                L"Espacio vertical entre hoja y hoja (pt):", vGapW,
                L"Espacio horizontal entre columnas (pt):", &hGapW)) {
            break;
        }
        const double rowGap = std::clamp(_wtof(vGapW.c_str()), 0.0, 4000.0);
        const double colGap = std::clamp(_wtof(hGapW.c_str()), 0.0, 4000.0);

        // Collect target PdfCard sheets (if a specific document's card is selected, re-space that document's cards; otherwise all PdfCards)
        std::string filterSource;
        if (st->selectedObjectId != 0) {
            if (const auto* sel = st->doc.FindCanvasObject(st->selectedObjectId)) {
                if (sel->kind == ObjectKind::PdfCard && !sel->printoutSourceNameUtf8.empty()) {
                    filterSource = sel->printoutSourceNameUtf8;
                }
            }
        }
        std::vector<const AnnotationObject*> cards;
        for (const auto& o : st->doc.CanvasObjects()) {
            if (o.kind == ObjectKind::PdfCard) {
                if (filterSource.empty() || o.printoutSourceNameUtf8 == filterSource) {
                    cards.push_back(&o);
                }
            }
        }
        if (cards.size() < 2) {
            st->statusBannerUtf8 = "Se necesitan al menos 2 hojas en el Lienzo Infinito para ajustar el espacio";
            break;
        }
        // Preserve reading order (sort by original row Y, then X, or page index within same source)
        std::sort(cards.begin(), cards.end(), [](const AnnotationObject* a, const AnnotationObject* b) {
            if (std::abs(a->bounds.y - b->bounds.y) > 20.0) return a->bounds.y < b->bounds.y;
            return a->bounds.x < b->bounds.x;
        });

        // Detect number of columns from initial row
        int cols = 1;
        const double firstRowY = cards[0]->bounds.y;
        for (std::size_t i = 1; i < cards.size(); ++i) {
            if (std::abs(cards[i]->bounds.y - firstRowY) <= 20.0) ++cols;
            else break;
        }
        const double originX = cards[0]->bounds.x;
        const double originY = cards[0]->bounds.y;

        std::vector<AnnotationObject> beforeVec;
        std::vector<AnnotationObject> afterVec;
        double curX = originX;
        double curY = originY;
        double rowMaxH = 0.0;
        int colIdx = 0;

        for (const auto* c : cards) {
            const double dx = curX - c->bounds.x;
            const double dy = curY - c->bounds.y;
            if (std::abs(dx) > 1e-3 || std::abs(dy) > 1e-3) {
                beforeVec.push_back(*c);
                AnnotationObject movedCard = *c;
                movedCard.Translate(dx, dy);
                afterVec.push_back(std::move(movedCard));

                // Also shift any ink strokes or notes drawn on or anchored to this sheet
                for (const auto& o : st->doc.CanvasObjects()) {
                    if (o.id == c->id || o.kind == ObjectKind::PdfCard) continue;
                    const DocPoint center{ o.bounds.x + o.bounds.w * 0.5, o.bounds.y + o.bounds.h * 0.5 };
                    if (o.anchorObjectId == c->id || c->bounds.Contains(center.x, center.y, 4.0)) {
                        const bool alreadyAdded = std::any_of(beforeVec.begin(), beforeVec.end(),
                            [&](const AnnotationObject& b) { return b.id == o.id; });
                        if (!alreadyAdded) {
                            beforeVec.push_back(o);
                            AnnotationObject movedAnn = o;
                            movedAnn.Translate(dx, dy);
                            afterVec.push_back(std::move(movedAnn));
                        }
                    }
                }
            }
            rowMaxH = (std::max)(rowMaxH, c->bounds.h);
            ++colIdx;
            if (colIdx >= cols) {
                colIdx = 0;
                curX = originX;
                curY += rowMaxH + rowGap;
                rowMaxH = 0.0;
            } else {
                curX += c->bounds.w + colGap;
            }
        }
        if (!beforeVec.empty()) {
            st->cmdStack.Execute(st->doc, std::make_unique<BatchModifyObjectsCommand>(
                ObjectTarget{ true, 0 }, std::move(beforeVec), std::move(afterVec), "Ajustar espacio entre hojas"));
            AppendWalMutation(st, "adjust_sheet_spacing");
            st->statusBannerUtf8 = "Espacio entre hojas actualizado a " + std::to_string(static_cast<int>(rowGap)) +
                " pt vertical / " + std::to_string(static_cast<int>(colGap)) + " pt horizontal (" +
                std::to_string(cards.size()) + " hojas)";
        }
        break;
    }
    case CMD_INSERT_VERTICAL_SPACE: {
        std::wstring deltaW = L"160";
        if (!ShowTextPrompt(st->hwndMain, L"Insertar / Quitar espacio vertical",
                L"Desplazamiento vertical en puntos (ej. 160 o -80):", deltaW) || deltaW.empty()) {
            break;
        }
        const double dy = std::clamp(_wtof(deltaW.c_str()), -10000.0, 10000.0);
        if (std::abs(dy) < 0.5) break;
        double splitY = st->hasLastContextWorldPt ? st->lastContextWorldPt.y : (st->camera.panY + 120.0);
        st->hasLastContextWorldPt = false;
        if (st->selectedObjectId != 0) {
            if (const auto* sel = st->doc.FindCanvasObject(st->selectedObjectId)) {
                splitY = sel->bounds.Bottom() + 2.0;
            }
        }
        std::vector<AnnotationObject> beforeVec, afterVec;
        for (const auto& o : st->doc.CanvasObjects()) {
            if (o.bounds.y >= splitY) {
                beforeVec.push_back(o);
                AnnotationObject after = o;
                after.Translate(0.0, dy);
                afterVec.push_back(std::move(after));
            }
        }
        if (!beforeVec.empty()) {
            st->cmdStack.Execute(st->doc, std::make_unique<BatchModifyObjectsCommand>(
                ObjectTarget{ true, 0 }, std::move(beforeVec), std::move(afterVec), "Insertar espacio vertical"));
            AppendWalMutation(st, "insert_vertical_space");
            st->statusBannerUtf8 = "Espacio vertical de " + std::to_string(static_cast<int>(dy)) +
                " pt aplicado a " + std::to_string(beforeVec.size()) + " objeto(s)";
        }
        break;
    }
    case CMD_EDIT_SHEET_CONTENT: {
        const ObjectTarget tgt = CurrentTarget(st);
        const AnnotationObject* obj = CanvasManip::FindObjectConst(st->doc, tgt, st->selectedObjectId);
        if (!obj) break;
        if (obj->kind == ObjectKind::TextBox) {
            BeginInlineTextEdit(st, tgt, *obj);
        } else if (obj->kind == ObjectKind::TableBlock) {
            ExecuteToolbarCommand(st, CMD_ADD_TABLE);
        } else if (obj->kind == ObjectKind::MathBlock) {
            std::wstring exprW = Utf8ToWide(obj->formulaExprUtf8);
            if (ShowTextPrompt(st->hwndMain, L"Editar F\u00F3rmula 2D", L"Expresi\u00F3n:", exprW) && !exprW.empty()) {
                AnnotationObject before = *obj;
                AnnotationObject after = *obj;
                after.formulaExprUtf8 = WideToUtf8(exprW);
                const auto ev = Cas::EvaluateExpression(after.formulaExprUtf8);
                if (ev.ok) after.evaluatedResultUtf8 = ev.formattedResultUtf8;
                st->cmdStack.Execute(st->doc, std::make_unique<ModifyObjectCommand>(tgt, std::move(before), std::move(after)));
                st->statusBannerUtf8 = "F\xC3\xB3rmula recalculada";
            }
        } else if (obj->kind == ObjectKind::PdfCard) {
            // Extract editable text block right next to the printed sheet so user can edit the slide/page text directly
            AnnotationObject tb{};
            tb.kind = ObjectKind::TextBox;
            tb.layerId = st->doc.ActiveLayerId();
            tb.bounds = { obj->bounds.Right() + 24.0, obj->bounds.y, 420.0, (std::min)(520.0, obj->bounds.h) };
            tb.textUtf8 = !obj->printoutTextUtf8.empty() ? obj->printoutTextUtf8 : obj->captionUtf8;
            tb.fontSizePt = 12.0;
            tb.strokeColor = DocColor::RGBA(20, 26, 36, 255);
            st->cmdStack.Execute(st->doc, std::make_unique<AddObjectCommand>(tgt, std::move(tb)));
            const std::uint64_t newId = AppActions::LastInsertedId(st->doc, tgt);
            if (newId != 0) {
                st->selectedObjectId = newId;
                st->selectedIsCanvas = tgt.isCanvas;
                st->selectedPageIndex = tgt.pageIndex;
                if (const auto* created = CanvasManip::FindObjectConst(st->doc, tgt, newId)) {
                    BeginInlineTextEdit(st, tgt, *created);
                }
            }
            st->statusBannerUtf8 = "Texto de la hoja extra\xC3\xAD" "do como bloque editable junto a la p\xC3\xA1gina";
        }
        break;
    }
    case CMD_SNIP_REGION_AS_IMAGE: {
        DocRect worldRect = st->lastSnipRectWorld;
        const std::vector<DocPoint>* polyPtr = (st->lastSnipPolyWorld.size() >= 3) ? &st->lastSnipPolyWorld : nullptr;
        if (!st->hasLastSnipRegion || worldRect.w < 12.0 || worldRect.h < 12.0) {
            // Fall back to currently selected object(s) bounding box in world coordinates
            std::vector<std::uint64_t> ids = st->lassoSelectedIds;
            if (ids.empty() && st->selectedObjectId != 0) ids.push_back(st->selectedObjectId);
            const ObjectTarget tgt = CurrentTarget(st);
            double ox = 0.0, oy = 0.0;
            if (!tgt.isCanvas) {
                if (const auto* pl = st->doc.Layout().PlacementAt(tgt.pageIndex)) {
                    ox = pl->WorldRect().x;
                    oy = pl->WorldRect().y;
                }
            }
            bool any = false;
            for (std::uint64_t oid : ids) {
                if (const auto* o = CanvasManip::FindObjectConst(st->doc, tgt, oid)) {
                    const DocRect wb{ ox + o->bounds.x, oy + o->bounds.y, o->bounds.w, o->bounds.h };
                    worldRect = any ? DocRect::FromMinMax(
                        (std::min)(worldRect.x, wb.x), (std::min)(worldRect.y, wb.y),
                        (std::max)(worldRect.Right(), wb.Right()), (std::max)(worldRect.Bottom(), wb.Bottom())) : wb;
                    any = true;
                }
            }
            polyPtr = nullptr;
        }
        if (!SnipWorldRegionAsImage(st, worldRect, polyPtr)) {
            st->statusBannerUtf8 = "Encierre primero una regi\xC3\xB3n con Lazo (c\xC3\xADrculo) o Recorte (rect\xC3\xA1ngulo) para copiarla como imagen";
        }
        break;
    }
    case CMD_SEARCH_IN_THIS_SHEET: {
        std::wstring qW;
        if (!ShowTextPrompt(st->hwndMain, L"Buscar en esta hoja", L"Palabra o frase:", qW) || qW.empty()) break;
        if (!st->searchVisible) {
            st->searchVisible = true;
            LayoutMainChildren(st);
        }
        if (st->hwndSearchEdit) {
            SetWindowTextW(st->hwndSearchEdit, qW.c_str());
        }
        st->lastSearchQueryUtf8.clear();
        ExecuteToolbarCommand(st, CMD_SEARCH_NEXT);
        break;
    }
    case CMD_TOGGLE_PARTIAL_ERASER:
        st->eraserActionMode = (st->eraserActionMode == EraserActionMode::WholeStroke)
            ? EraserActionMode::PartialPixel : EraserActionMode::WholeStroke;
        st->activeTool = ToolKind::Eraser;
        st->statusBannerUtf8 = (st->eraserActionMode == EraserActionMode::PartialPixel)
            ? "Borrador de Precisi\xC3\xB3n / P\xC3\xADxel activo (divide trazos)"
            : "Borrador de Trazo Completo activo";
        break;
    case CMD_CYCLE_PEN_STYLE: {
        const int next = (static_cast<int>(st->penStyle) + 1) % 4;
        st->penStyle = static_cast<InkPenStyle>(next);
        static const char* kStyleNames[4] = { "Bol\xC3\xADgrafo", "Pluma Fuente", "Pincel Caligr\xC3\xA1""fico", "L\xC3\xA1piz Grafito" };
        st->activeTool = ToolKind::Pen;
        st->statusBannerUtf8 = std::string("Estilo de l\xC3\xA1piz: ") + kStyleNames[next];
        break;
    }
    case CMD_CUSTOM_INK_COLOR: {
        static COLORREF customPalette[16] = {
            RGB(26,115,232), RGB(220,38,38), RGB(21,128,61), RGB(245,158,11),
            RGB(124,58,237), RGB(14,116,144), RGB(190,24,93), RGB(17,24,39),
            RGB(71,85,105), RGB(234,88,12), RGB(37,99,235), RGB(5,150,105),
            RGB(168,85,247), RGB(217,119,6), RGB(225,29,72), RGB(15,23,42)
        };
        CHOOSECOLORW cc{};
        cc.lStructSize = sizeof(cc);
        cc.hwndOwner = st->hwndMain;
        cc.rgbResult = RGB(st->penColor.r, st->penColor.g, st->penColor.b);
        cc.lpCustColors = customPalette;
        cc.Flags = CC_FULLOPEN | CC_RGBINIT;
        if (ChooseColorW(&cc)) {
            st->penColor = DocColor::RGBA(GetRValue(cc.rgbResult), GetGValue(cc.rgbResult), GetBValue(cc.rgbResult), 255);
            st->statusBannerUtf8 = "Color de tinta personalizado aplicado";
        }
        break;
    }
    case CMD_TOGGLE_SNAP_GRID:
        st->snapToGrid = !st->snapToGrid;
        st->statusBannerUtf8 = st->snapToGrid ? "Ajuste a cuadr\xC3\xAD" "cula ACTIVADO" : "Ajuste a cuadr\xC3\xAD" "cula desactivado";
        break;
    case CMD_CYCLE_GEOMETRY_TOOL: {
        if (!st->rulerState.visible) {
            RECT rc{};
            GetClientRect(st->hwndViewport, &rc);
            const DocPoint cW = st->camera.ScreenToWorld((rc.right - rc.left) * 0.5, (rc.bottom - rc.top) * 0.55);
            st->rulerState.centerX = cW.x;
            st->rulerState.centerY = cW.y;
            st->rulerState.mode = RulerMode::Straightedge;
            st->rulerState.visible = true;
            st->statusBannerUtf8 = "Regla Recta activa";
        } else if (st->rulerState.mode == RulerMode::Straightedge) {
            st->rulerState.mode = RulerMode::Protractor;
            st->statusBannerUtf8 = "Transportador 180\xC2\xB0 activo (traza arcos precisos)";
        } else if (st->rulerState.mode == RulerMode::Protractor) {
            st->rulerState.mode = RulerMode::Compass;
            st->rulerState.compassRadiusPt = 110.0;
            st->statusBannerUtf8 = "Comp\xC3\xA1s geom\xC3\xA9trico activo (radio 110 pt)";
        } else {
            st->rulerState.visible = false;
            st->rulerState.mode = RulerMode::Straightedge;
            st->statusBannerUtf8 = "Herramienta geom\xC3\xA9trica oculta";
        }
        break;
    }
    case CMD_COPY_STROKE_STYLE: {
        if (const auto* o = CanvasManip::FindObjectConst(st->doc, CurrentTarget(st), st->selectedObjectId)) {
            st->penColor = o->strokeColor;
            st->penWidth = std::clamp(o->strokeWidth, 0.8, 24.0);
            st->penStyle = o->penStyle;
            st->statusBannerUtf8 = "Estilo del objeto copiado al l\xC3\xA1piz activo";
        } else {
            st->statusBannerUtf8 = "Seleccione un trazo u objeto para copiar su estilo";
        }
        break;
    }
    case CMD_RESTYLE_INK: {
        if (IsDocumentLockedForEdit(st)) break;
        const ObjectTarget tgt = CurrentTarget(st);
        std::vector<std::uint64_t> ids = st->lassoSelectedIds;
        if (ids.empty() && st->selectedObjectId != 0) ids.push_back(st->selectedObjectId);
        std::vector<AnnotationObject> beforeSnaps;
        for (std::uint64_t oid : ids) {
            if (const auto* o = CanvasManip::FindObjectConst(st->doc, tgt, oid)) {
                if (o->kind == ObjectKind::InkStroke) beforeSnaps.push_back(*o);
            }
        }
        const bool ok = !beforeSnaps.empty() && InkEngine::NeatenAndRestyleStrokes(st->doc, tgt, ids);
        if (ok) {
            std::vector<AnnotationObject> afterSnaps;
            for (const auto& b : beforeSnaps) {
                if (AnnotationObject* m = CanvasManip::FindObjectMut(st->doc, tgt, b.id)) {
                    afterSnaps.push_back(*m);
                    *m = b;
                }
            }
            if (afterSnaps.size() == beforeSnaps.size()) {
                st->cmdStack.Execute(st->doc, std::make_unique<BatchModifyObjectsCommand>(
                    tgt, std::move(beforeSnaps), std::move(afterSnaps), "Estilizar tinta"));
                AppendWalMutation(st, "restyle_ink");
            }
        }
        st->statusBannerUtf8 = ok
            ? ("Estilizados y enderezados " + std::to_string(ids.size()) + " trazo(s)")
            : "Seleccione o encierre con Lazo los trazos a estilizar";
        break;
    }
    case CMD_HTR_TO_TEXT:
    case CMD_HTR_TO_MATH: {
        std::vector<std::uint64_t> ids = st->lassoSelectedIds;
        if (ids.empty() && st->selectedObjectId != 0) ids.push_back(st->selectedObjectId);
        GuiDialogs::RunOfflineInkHtr(st->hwndMain, st->doc, st->cmdStack, CurrentTarget(st), ids, (id == CMD_HTR_TO_MATH), st->statusBannerUtf8);
        break;
    }
    case CMD_GROUP_OBJECTS:
    case CMD_UNGROUP_OBJECTS: {
        std::vector<std::uint64_t> ids = st->lassoSelectedIds;
        if (ids.empty() && st->selectedObjectId != 0) ids.push_back(st->selectedObjectId);
        if (CanvasManip::GroupSelectedObjects(st->doc, st->cmdStack, CurrentTarget(st), ids, id == CMD_UNGROUP_OBJECTS)) {
            st->statusBannerUtf8 = (id == CMD_UNGROUP_OBJECTS) ? "Objetos desagrupados" : ("Agrupados " + std::to_string(ids.size()) + " objetos");
        } else {
            st->statusBannerUtf8 = "Seleccione uno o m\xC3\xA1s objetos primero";
        }
        break;
    }
    case CMD_DUPLICATE_OBJECTS: {
        std::vector<std::uint64_t> ids = st->lassoSelectedIds;
        if (ids.empty() && st->selectedObjectId != 0) ids.push_back(st->selectedObjectId);
        const auto dup = CanvasManip::DuplicateSelectedObjects(st->doc, st->cmdStack, CurrentTarget(st), ids);
        if (!dup.empty()) {
            st->lassoSelectedIds = dup;
            st->selectedObjectId = dup.back();
            st->statusBannerUtf8 = "Duplicado(s) " + std::to_string(dup.size()) + " objeto(s)";
        }
        break;
    }
    case CMD_CLIPBOARD_COPY:
    case CMD_CLIPBOARD_CUT: {
        std::vector<std::uint64_t> ids = st->lassoSelectedIds;
        if (ids.empty() && st->selectedObjectId != 0) ids.push_back(st->selectedObjectId);
        const ObjectTarget tgt = CurrentTarget(st);
        if (!ids.empty()) {
            st->objectClipboard.clear();
            std::string combinedTxt;
            for (std::uint64_t oid : ids) {
                if (const auto* o = CanvasManip::FindObjectConst(st->doc, tgt, oid)) {
                    st->objectClipboard.push_back(*o);
                    const std::string t = !o->textUtf8.empty() ? o->textUtf8
                        : (!o->formulaExprUtf8.empty() ? o->formulaExprUtf8
                        : (!o->printoutTextUtf8.empty() ? o->printoutTextUtf8 : o->evaluatedResultUtf8));
                    if (!t.empty()) {
                        if (!combinedTxt.empty()) combinedTxt += "\r\n";
                        combinedTxt += t;
                    }
                }
            }
            if (!combinedTxt.empty()) {
                CanvasManip::CopyTextToClipboardWin32(st->hwndMain, combinedTxt);
            }
            if (id == CMD_CLIPBOARD_CUT) {
                if (ids.size() > 1) {
                    st->cmdStack.Execute(st->doc, std::make_unique<BatchEraseObjectsCommand>(tgt, ids));
                } else {
                    st->cmdStack.Execute(st->doc, std::make_unique<RemoveObjectCommand>(tgt, ids[0]));
                }
                st->lassoSelectedIds.clear();
                st->selectedObjectId = 0;
                st->statusBannerUtf8 = "Cortado(s) " + std::to_string(st->objectClipboard.size()) + " objeto(s) al portapapeles";
                AppendWalMutation(st, "clipboard_cut");
            } else {
                st->statusBannerUtf8 = "Copiado(s) " + std::to_string(st->objectClipboard.size()) + " objeto(s) al portapapeles";
            }
        } else if (!st->lastSelectedPdfTextUtf8.empty()) {
            CanvasManip::CopyTextToClipboardWin32(st->hwndMain, st->lastSelectedPdfTextUtf8);
            st->statusBannerUtf8 = "Texto PDF copiado";
        }
        break;
    }
    case CMD_CLIPBOARD_PASTE: {
        double x = 80.0, y = 80.0;
        if (st->hasLastContextWorldPt && st->doc.Mode() == DocumentMode::InfiniteCanvas) {
            x = st->lastContextWorldPt.x;
            y = st->lastContextWorldPt.y;
            st->hasLastContextWorldPt = false;
        } else {
            NextCardPlacement(st, x, y);
        }
        const ObjectTarget tgt = CurrentTarget(st);
        if (!st->objectClipboard.empty()) {
            DocRect unionBox = st->objectClipboard[0].bounds;
            for (std::size_t i = 1; i < st->objectClipboard.size(); ++i) {
                const auto& b = st->objectClipboard[i].bounds;
                unionBox = DocRect::FromMinMax(
                    (std::min)(unionBox.x, b.x),
                    (std::min)(unionBox.y, b.y),
                    (std::max)(unionBox.Right(), b.Right()),
                    (std::max)(unionBox.Bottom(), b.Bottom()));
            }
            const double dx = x - unionBox.x;
            const double dy = y - unionBox.y;
            std::vector<std::uint64_t> newIds;
            for (const auto& src : st->objectClipboard) {
                AnnotationObject clone = src;
                clone.id = 0;
                clone.zOrder = 0;
                clone.Translate(dx, dy);
                st->cmdStack.Execute(st->doc, std::make_unique<AddObjectCommand>(tgt, std::move(clone)));
                const std::uint64_t nid = AppActions::LastInsertedId(st->doc, tgt);
                if (nid != 0) newIds.push_back(nid);
            }
            if (!newIds.empty()) {
                st->selectedIsCanvas = tgt.isCanvas;
                st->selectedPageIndex = tgt.pageIndex;
                st->selectedObjectId = newIds.back();
                st->lassoSelectedIds = (newIds.size() > 1) ? newIds : std::vector<std::uint64_t>{};
                st->statusBannerUtf8 = "Pegado(s) " + std::to_string(newIds.size()) + " objeto(s)";
                AppendWalMutation(st, "clipboard_paste_objs");
            }
            break;
        }
        if (!CanvasManip::PasteClipboardIntoDocument(st->hwndMain, st->doc, st->cmdStack, tgt, x, y, st->statusBannerUtf8)) {
            st->statusBannerUtf8 = "No hay objeto, imagen ni texto compatible en el portapapeles";
        }
        break;
    }
    case CMD_ADD_REDACTION: {
        double x = 90.0, y = 120.0;
        NextCardPlacement(st, x, y);
        AnnotationObject red{};
        red.kind = ObjectKind::Shape;
        red.shapeKind = ShapeKind::Rectangle;
        red.layerId = st->doc.ActiveLayerId();
        red.bounds = { x, y, 220.0, 32.0 };
        red.isRedaction = true;
        red.fillColor = DocColor::RGBA(0, 0, 0, 255);
        red.strokeColor = DocColor::RGBA(0, 0, 0, 255);
        st->cmdStack.Execute(st->doc, std::make_unique<AddObjectCommand>(CurrentTarget(st), std::move(red)));
        st->statusBannerUtf8 = "Rect\xC3\xA1ngulo negro insertado. Solo tapa: el texto de debajo sigue dentro del PDF exportado";
        break;
    }
    case CMD_ADD_CONNECTOR: {
        const ObjectTarget tgt = CurrentTarget(st);
        const auto& vec = tgt.isCanvas ? st->doc.CanvasObjects() : st->doc.Pages()[tgt.pageIndex].objects;
        AnnotationObject conn{};
        conn.kind = ObjectKind::Shape;
        conn.shapeKind = ShapeKind::Connector;
        conn.layerId = st->doc.ActiveLayerId();
        conn.strokeColor = st->penColor;
        conn.strokeWidth = 2.0;
        if (vec.size() >= 2) {
            const auto& a = vec[vec.size() - 2];
            const auto& b = vec[vec.size() - 1];
            conn.connectorFromId = a.id;
            conn.connectorToId = b.id;
            conn.shapeStart = { a.bounds.x + a.bounds.w * 0.5, a.bounds.y + a.bounds.h * 0.5 };
            conn.shapeEnd = { b.bounds.x + b.bounds.w * 0.5, b.bounds.y + b.bounds.h * 0.5 };
        } else {
            conn.shapeStart = { 120.0, 140.0 };
            conn.shapeEnd = { 320.0, 210.0 };
        }
        conn.RecomputeBounds();
        st->cmdStack.Execute(st->doc, std::make_unique<AddObjectCommand>(tgt, std::move(conn)));
        st->statusBannerUtf8 = "Conector magn\xC3\xA9tico enlazado";
        break;
    }
    case CMD_IMPORT_IMAGE_MULTI: {
        double x = 80.0, y = 80.0;
        NextCardPlacement(st, x, y);
        GuiDialogs::RunMultiFormatImageImport(st->hwndMain, st->doc, st->cmdStack, CurrentTarget(st), x, y, st->statusBannerUtf8);
        break;
    }
    case CMD_IMG_ENHANCE_WHITEBOARD:
    case CMD_IMG_REMOVE_BG:
    case CMD_IMG_ROTATE_90:
    case CMD_IMG_TOGGLE_OPACITY:
    case CMD_IMG_CROP: {
        const int m = (id == CMD_IMG_ENHANCE_WHITEBOARD) ? 0
            : (id == CMD_IMG_REMOVE_BG) ? 1
            : (id == CMD_IMG_ROTATE_90) ? 2
            : (id == CMD_IMG_TOGGLE_OPACITY) ? 3 : 4;
        GuiDialogs::EnhanceSelectedImage(st->doc, st->cmdStack, CurrentTarget(st), st->selectedObjectId, m, st->statusBannerUtf8);
        break;
    }
    case CMD_STICKER_OPAMP:
    case CMD_STICKER_RESISTOR:
    case CMD_STICKER_AXES:
    case CMD_STICKER_NOTE: {
        double x = 90.0, y = 90.0;
        NextCardPlacement(st, x, y);
        const int sk = (id == CMD_STICKER_OPAMP) ? 0 : (id == CMD_STICKER_RESISTOR) ? 1 : (id == CMD_STICKER_AXES) ? 2 : 3;
        GuiDialogs::InsertEngineeringSticker(st->doc, st->cmdStack, CurrentTarget(st), x, y, sk, st->statusBannerUtf8);
        break;
    }
    case CMD_PAPER_ISOMETRIC:
    case CMD_PAPER_LOGLOG:
    case CMD_PAPER_POLAR:
    case CMD_PAPER_SMITH:
    case CMD_PAPER_CORNELL:
    case CMD_PAPER_MUSIC: {
        const PaperPattern pat = (id == CMD_PAPER_ISOMETRIC) ? PaperPattern::Isometric
            : (id == CMD_PAPER_LOGLOG) ? PaperPattern::LogLog
            : (id == CMD_PAPER_POLAR) ? PaperPattern::Polar
            : (id == CMD_PAPER_SMITH) ? PaperPattern::SmithChart
            : (id == CMD_PAPER_CORNELL) ? PaperPattern::Cornell : PaperPattern::MusicStaff;
        st->cmdStack.Execute(st->doc, std::make_unique<SetBackgroundCommand>(
            ObjectTarget{ st->doc.Mode() == DocumentMode::InfiniteCanvas, st->activePageIndex }, pat));
        st->statusBannerUtf8 = std::string("Plantilla aplicada: ") + PaperPatternLabelUtf8(pat);
        break;
    }
    case CMD_AUDIO_BOOKMARK: {
        std::wstring lbl = L"Explicaci\u00F3n clave";
        if (ShowTextPrompt(st->hwndMain, L"Marcador de Audio", L"Etiqueta del marcador temporal:", lbl) && !lbl.empty()) {
            const std::uint64_t tMs = st->replayActive ? st->replayCursorMs : st->audioSession.DurationMs();
            st->audioSession.AddBookmark(WideToUtf8(lbl), tMs);
            st->statusBannerUtf8 = "Marcador de audio guardado en " + std::to_string(tMs / 1000) + " s";
        }
        break;
    }
    case CMD_AUDIO_IMPORT: {
        static constexpr COMDLG_FILTERSPEC kW[] = { { L"Audio WAV PCM (*.wav)", L"*.wav" } };
        std::vector<std::wstring> paths;
        if (ShowOpenDialog(st->hwndMain, L"Importar Audio WAV", kW, 1, paths, false)) {
            std::ifstream ifs(std::filesystem::path(paths[0]), std::ios::binary | std::ios::ate);
            if (ifs.is_open()) {
                const auto sz = ifs.tellg();
                if (sz >= 44 && static_cast<std::uint64_t>(sz) <= 128ull * 1024ull * 1024ull) {
                    std::vector<std::uint8_t> buf(static_cast<std::size_t>(sz));
                    ifs.seekg(0, std::ios::beg);
                    if (ifs.read(reinterpret_cast<char*>(buf.data()), sz) &&
                        st->audioSession.LoadFromWavBytes(buf.data(), buf.size())) {
                        double x = 80.0, y = 80.0;
                        NextCardPlacement(st, x, y);
                        AnnotationObject clip{};
                        clip.kind = ObjectKind::AudioClip;
                        clip.layerId = st->doc.ActiveLayerId();
                        clip.bounds = { x, y, 270.0, 56.0 };
                        clip.captionUtf8 = "Audio WAV (" + std::to_string(st->audioSession.DurationMs() / 1000) + " s)";
                        clip.inkStartTimeMs = 0;
                        clip.inkEndTimeMs = st->audioSession.DurationMs();
                        const std::string key = st->doc.RegisterAsset(buf);
                        clip.assetKey = key;
                        clip.audioAssetKey = key;
                        st->cmdStack.Execute(st->doc, std::make_unique<AddObjectCommand>(CurrentTarget(st), std::move(clip)));
                        st->statusBannerUtf8 = "Audio WAV importado (" + std::to_string(st->audioSession.DurationMs() / 1000) + " s)";
                    } else {
                        st->statusBannerUtf8 = "Archivo WAV inv\xC3\xA1lido o formato PCM no soportado";
                    }
                } else {
                    st->statusBannerUtf8 = "Archivo WAV vac\xC3\xADo o superior al l\xC3\xADmite de 128 MB";
                }
            }
        }
        break;
    }
    case CMD_AUDIO_TRANSCRIBE: {
        st->statusBannerUtf8 = "Transcribiendo audio en segundo plano...";
        HWND hwndTarget = st->hwndMain;
        st->parity.Sesion().trabajos.Enviar(
            "Transcribir audio", "audio",
            [st, hwndTarget](const CuadernU::Core::ContextoEjecucionTrabajo& jctx) -> CuadernU::Core::ResultadoTrabajo {
                if (jctx.Cancelado()) return { false, true, "Transcripcion cancelada", "", {} };
                const auto segs = st->audioSession.TranscribeOffline();
                if (jctx.Cancelado()) return { false, true, "Transcripcion cancelada", "", {} };
                PostUiJobCallback(hwndTarget, [st, segs]() {
                    std::ostringstream os;
                    os << "Segmentos de voz detectados sin conexi\xC3\xB3n (" << segs.size() << "):\r\n\r\n";
                    for (const auto& sg : segs) {
                        os << "  [" << (sg.startMs / 1000.0) << "s - " << (sg.endMs / 1000.0) << "s] " << sg.textUtf8 << "\r\n";
                    }
                    if (segs.empty()) os << "  (Grabe o importe audio WAV primero para transcribir.)";
                    st->statusBannerUtf8 = "Transcripci\xC3\xB3n finalizada: " + std::to_string(segs.size()) + " segmento(s)";
                    InvalidateViews(st);
                    if (!IsAutomationRun(st)) {
                        GuiDialogs::ShowReportDialog(st->hwndMain, L"Transcripci\u00F3n y Segmentos de Audio", Utf8ToWide(os.str()));
                    }
                });
                return { true, false, "Transcripcion lista", "", { { "segmentos", segs.size() } } };
            });
        break;
    }
    case CMD_AUDIO_EXPORT_HTML5: {
        static constexpr COMDLG_FILTERSPEC kH[] = { { L"Tutorial Interactivo HTML5 (*.html)", L"*.html" } };
        std::wstring outPath;
        if (ShowSaveDialog(st->hwndMain, L"Exportar Tutorial HTML5 Sincronizado", kH, 1, L"html", L"tutorial_cuadernu.html", outPath)) {
            std::string err;
            if (st->audioSession.ExportSyncedTutorialHtml5(st->doc, WideToUtf8(outPath), &err)) {
                st->statusBannerUtf8 = "Tutorial HTML5 sincronizado exportado";
            } else {
                st->statusBannerUtf8 = "Error HTML5: " + err;
            }
        }
        break;
    }
    case CMD_ADD_TABLE: {
        if (IsDocumentLockedForEdit(st)) break;
        double x = 80.0, y = 80.0;
        NextCardPlacement(st, x, y);
        GuiDialogs::RunReactiveTableDialog(st->hwndMain, st->doc, st->cmdStack, CurrentTarget(st), x, y, MakePromptAdapter(st), st->statusBannerUtf8);
        break;
    }
    case CMD_ADD_CODE_BLOCK: {
        if (IsDocumentLockedForEdit(st)) break;
        double x = 80.0, y = 80.0;
        NextCardPlacement(st, x, y);
        GuiDialogs::RunEngineeringToolboxOrCodeBlock(st->hwndMain, st->doc, st->cmdStack, CurrentTarget(st), x, y, 2, MakePromptAdapter(st), st->statusBannerUtf8);
        break;
    }
    case CMD_ADV_MATH: {
        double x = 80.0, y = 80.0;
        NextCardPlacement(st, x, y);
        GuiDialogs::RunAdvancedMathDialog(st->hwndMain, st->doc, st->cmdStack, CurrentTarget(st), x, y, MakePromptAdapter(st), st->statusBannerUtf8);
        break;
    }
    case CMD_CHECK_MY_WORK:
    case CMD_TEACH_ME:
    case CMD_SUMMARIZE_NOTES:
    case CMD_LOCAL_QA:
    case CMD_COMPARE_4_CASIO: {
        if (st->examModeLocked && id != CMD_COMPARE_4_CASIO) {
            st->statusBannerUtf8 = "Modo Examen activo: funciones asistidas bloqueadas (desbloquee con PIN)";
            break;
        }
        double x = 80.0, y = 80.0;
        NextCardPlacement(st, x, y);
        const int m = (id == CMD_CHECK_MY_WORK) ? 0
            : (id == CMD_TEACH_ME) ? 1
            : (id == CMD_SUMMARIZE_NOTES) ? 2
            : (id == CMD_LOCAL_QA) ? 3 : 4;
        GuiDialogs::RunCheckMyWorkOrTeachMe(st->hwndMain, st->doc, st->cmdStack, CurrentTarget(st), x, y, m, MakePromptAdapter(st), st->statusBannerUtf8);
        break;
    }
    case CMD_RECOGNIZE_CIRCUIT:
    case CMD_ENG_TOOLBOX:
    case CMD_FORMULA_AST_SEARCH:
    case CMD_CONTROL_BLOCK_LAB:
    case CMD_CIRCUIT_TOPO_AUDIT: {
        double x = 80.0, y = 80.0;
        NextCardPlacement(st, x, y);
        const int m = (id == CMD_RECOGNIZE_CIRCUIT) ? 0
            : (id == CMD_ENG_TOOLBOX) ? 1
            : (id == CMD_FORMULA_AST_SEARCH) ? 3
            : (id == CMD_CONTROL_BLOCK_LAB) ? 4 : 5;
        GuiDialogs::RunEngineeringToolboxOrCodeBlock(st->hwndMain, st->doc, st->cmdStack, CurrentTarget(st), x, y, m, MakePromptAdapter(st), st->statusBannerUtf8);
        break;
    }
    case CMD_EXAM_VARIANTS_LMS:
        GuiDialogs::RunExamVariantsAndLmsDialog(st->hwndMain, st->doc, MakePromptAdapter(st), st->statusBannerUtf8);
        break;
    case CMD_LAN_QR:
        GuiDialogs::RunSecurityOrLanFlow(st->hwndMain, st->doc, 2, MakePasswordPromptAdapter(st), st->statusBannerUtf8);
        break;
    case CMD_EXAM_PIN_LOCK: {
        std::wstring pinW;
        if (!st->examModeLocked) {
            if (ShowTextPrompt(st->hwndMain, L"Activar Modo Examen", L"Establezca un PIN de 4 d\u00EDgitos para bloquear funciones asistidas:", pinW, nullptr, nullptr, false, true) && !pinW.empty()) {
                st->examPinUtf8 = WideToUtf8(pinW);
                st->examModeLocked = true;
                st->statusBannerUtf8 = "Modo Examen ACTIVADO (bloqueado por PIN)";
            }
        } else {
            if (ShowTextPrompt(st->hwndMain, L"Desbloquear Modo Examen", L"Ingrese el PIN para desactivar el Modo Examen:", pinW, nullptr, nullptr, false, true)) {
                if (WideToUtf8(pinW) == st->examPinUtf8) {
                    st->examModeLocked = false;
                    st->examPinUtf8.clear();
                    st->statusBannerUtf8 = "Modo Examen desactivado";
                } else {
                    st->statusBannerUtf8 = "PIN incorrecto";
                }
            }
        }
        break;
    }
    case CMD_PEN_WIDTH_FINE:   st->penWidth = 1.5; st->activeTool = ToolKind::Pen; st->statusBannerUtf8 = "Grosor de tinta: Fino (1.5 pt)"; break;
    case CMD_PEN_WIDTH_MED:    st->penWidth = 2.6; st->activeTool = ToolKind::Pen; st->statusBannerUtf8 = "Grosor de tinta: Medio (2.6 pt)"; break;
    case CMD_PEN_WIDTH_BOLD:   st->penWidth = 4.8; st->activeTool = ToolKind::Pen; st->statusBannerUtf8 = "Grosor de tinta: Grueso (4.8 pt)"; break;
    case CMD_PEN_WIDTH_MARKER: st->penWidth = 8.0; st->activeTool = ToolKind::Pen; st->statusBannerUtf8 = "Grosor de tinta: Marcador (8.0 pt)"; break;
    case CMD_PEN_OPACITY_100:  st->penOpacity = 1.00; st->statusBannerUtf8 = "Opacidad de tinta: 100%"; break;
    case CMD_PEN_OPACITY_75:   st->penOpacity = 0.75; st->statusBannerUtf8 = "Opacidad de tinta: 75%"; break;
    case CMD_PEN_OPACITY_50:   st->penOpacity = 0.50; st->statusBannerUtf8 = "Opacidad de tinta: 50%"; break;
    case CMD_PEN_OPACITY_30:   st->penOpacity = 0.30; st->statusBannerUtf8 = "Opacidad de tinta: 30%"; break;
    case CMD_TEXT_BOLD:
    case CMD_TEXT_ITALIC:
    case CMD_TEXT_UNDERLINE:
    case CMD_TEXT_BULLET_LIST:
    case CMD_TEXT_CHECKBOX_TOGGLE: {
        const ObjectTarget tgt = CurrentTarget(st);
        if (AnnotationObject* obj = CanvasManip::FindObjectMut(st->doc, tgt, st->selectedObjectId)) {
            if (obj->kind == ObjectKind::TextBox) {
                AnnotationObject before = *obj;
                AnnotationObject after = *obj;
                if (id == CMD_TEXT_BOLD) after.bold = !after.bold;
                else if (id == CMD_TEXT_ITALIC) after.italic = !after.italic;
                else if (id == CMD_TEXT_UNDERLINE) after.underline = !after.underline;
                else if (id == CMD_TEXT_BULLET_LIST) {
                    std::istringstream iss(after.textUtf8);
                    std::ostringstream oss;
                    std::string ln;
                    bool first = true;
                    while (std::getline(iss, ln)) {
                        if (!first) oss << '\n';
                        first = false;
                        if (ln.rfind("\xE2\x80\xA2 ", 0) == 0) oss << ln.substr(4);
                        else oss << "\xE2\x80\xA2 " << ln;
                    }
                    after.textUtf8 = oss.str();
                } else if (id == CMD_TEXT_CHECKBOX_TOGGLE) {
                    std::istringstream iss(after.textUtf8);
                    std::ostringstream oss;
                    std::string ln;
                    bool first = true;
                    while (std::getline(iss, ln)) {
                        if (!first) oss << '\n';
                        first = false;
                        if (ln.rfind("\xE2\x98\x90 ", 0) == 0) oss << "\xE2\x98\x91 " << ln.substr(4);
                        else if (ln.rfind("\xE2\x98\x91 ", 0) == 0) oss << "\xE2\x98\x90 " << ln.substr(4);
                        else oss << "\xE2\x98\x90 " << ln;
                    }
                    after.textUtf8 = oss.str();
                }
                st->cmdStack.Execute(st->doc, std::make_unique<ModifyObjectCommand>(tgt, std::move(before), std::move(after)));
                st->statusBannerUtf8 = "Formato de texto actualizado";
            }
        }
        break;
    }
    case CMD_COMMAND_PALETTE: {
        if (st->commandPalette.All().empty()) st->commandPalette.RegisterDefaultCommands();
        std::string selTitle;
        const int chosenCmd = FeatureDialogs::ShowInteractiveCommandPaletteDialog(st->hwndMain, st->commandPalette, &selTitle);
        if (chosenCmd > 0 && chosenCmd != CMD_COMMAND_PALETTE) {
            st->statusBannerUtf8 = "Paleta ejecut\xC3\xB3: " + selTitle;
            ExecuteToolbarCommand(st, static_cast<WORD>(chosenCmd));
            return;
        }
        break;
    }
    case CMD_OPEN_DAILY_NOTE: {
        std::time_t now = std::time(nullptr);
        std::tm tmNow{};
        localtime_s(&tmNow, &now);
        char dBuf[16]{};
        std::strftime(dBuf, sizeof(dBuf), "%Y-%m-%d", &tmNow);
        const std::string nid = st->knowledgeVault.OpenOrCreateDailyNote(dBuf);
        if (const auto* n = st->knowledgeVault.FindNoteById(nid)) {
            double x = 80.0, y = 80.0;
            NextCardPlacement(st, x, y);
            AnnotationObject tb;
            tb.kind = ObjectKind::TextBox;
            tb.layerId = st->doc.ActiveLayerId();
            tb.bounds = { x, y, 360.0, 140.0 };
            tb.textUtf8 = n->bodyMarkdownUtf8;
            tb.captionUtf8 = "Nota Diaria " + n->dailyDateIsoUtf8;
            st->cmdStack.Execute(st->doc, std::make_unique<AddObjectCommand>(CurrentTarget(st), std::move(tb)));
            st->statusBannerUtf8 = "Nota Diaria abierta: " + n->titleUtf8;
        }
        break;
    }
    case CMD_TOGGLE_GRAPH_VIEW: {
        // Sin datos inventados (27-nov-2026): antes, con el mapa vacío, se creaban las notas
        // «Resumen» y «Formulario» que nadie escribió.
        st->activeGraphView = st->knowledgeVault.BuildGlobalGraph();
        KnowledgeVault::ComputeGraphLayout2D(st->activeGraphView, 60, 800.0, 560.0);
        st->graphOverlayVisible = !st->graphOverlayVisible;
        if (st->graphOverlayVisible && st->activeGraphView.nodes.empty()) {
            st->statusBannerUtf8 = "El mapa de notas est\xC3\xA1 vac\xC3\xADo: crea una nota o enlaza con [[ ]] para verla aqu\xC3\xAD";
        } else {
            st->statusBannerUtf8 = st->graphOverlayVisible
                ? ("Vista de Grafo activa (" + std::to_string(st->activeGraphView.nodes.size()) + " nodos)")
                : "Vista de Grafo oculta";
        }
        break;
    }
    case CMD_VIEW_BACKLINKS: {
        std::string openTitle;
        bool mutated = false;
        if (ClosureDialogs::ShowKnowledgeLinksDialog(st->hwndMain, st->knowledgeVault, st->doc.Title(), openTitle, mutated)) {
            if (const auto* n = st->knowledgeVault.FindNoteByTitleOrAlias(openTitle)) {
                st->cachedReadingTextUtf8 = n->bodyMarkdownUtf8;
                st->readingViewMode = true;
                st->statusBannerUtf8 = "Enlace abierto en Vista de Lectura: " + n->titleUtf8;
            }
        }
        if (mutated) PersistStudioProfileNow(st);
        break;
    }
    case CMD_NEW_TEMPLATE_NOTE: {
        std::wstring tplW = L"# {{title}}\nFecha: {{date}} {{time}}\nID: {{uuid}}\n\n- [ ] Punto 1";
        if (ShowTextPrompt(st->hwndMain, L"Crear Nota desde Plantilla",
                L"Plantilla con variables {{title}}, {{date}}, {{time}}, {{uuid}}:", tplW, nullptr, nullptr, true, false)) {
            NoteTemplate nt;
            nt.nameUtf8 = "Estudio";
            nt.contentTemplateUtf8 = WideToUtf8(tplW);
            st->knowledgeVault.RegisterTemplate(nt);
            const std::string nid = st->knowledgeVault.CreateNoteFromTemplate("Estudio", st->doc.Title());
            if (const auto* n = st->knowledgeVault.FindNoteById(nid)) {
                double x = 80.0, y = 80.0;
                NextCardPlacement(st, x, y);
                AnnotationObject tb;
                tb.kind = ObjectKind::TextBox;
                tb.layerId = st->doc.ActiveLayerId();
                tb.bounds = { x, y, 360.0, 130.0 };
                tb.textUtf8 = n->bodyMarkdownUtf8;
                st->cmdStack.Execute(st->doc, std::make_unique<AddObjectCommand>(CurrentTarget(st), std::move(tb)));
                st->statusBannerUtf8 = "Plantilla aplicada con variables expandidas";
            }
        }
        break;
    }
    case CMD_INSERT_SYNCED_BLOCK: {
        // Sin texto de ejemplo: antes el cuadro venía lleno con un «teorema» inventado que entraba al
        // cuaderno si se daba Aceptar (regla 13).
        std::wstring syncW;
        if (ShowTextPrompt(st->hwndMain, L"Insertar Bloque Sincronizado",
                L"Contenido del bloque sincronizado (:::sync[nombre] ... :::):", syncW, nullptr, nullptr, true, false)) {
            if (syncW.find_first_not_of(L" \t\r\n") == std::wstring::npos) {
                st->statusBannerUtf8 = "Falta el contenido del bloque sincronizado.";
                break;
            }
            double x = 80.0, y = 80.0;
            NextCardPlacement(st, x, y);
            AnnotationObject tb;
            tb.kind = ObjectKind::TextBox;
            tb.layerId = st->doc.ActiveLayerId();
            tb.bounds = { x, y, 360.0, 110.0 };
            tb.textUtf8 = WideToUtf8(syncW);
            tb.captionUtf8 = "Bloque Sincronizado";
            st->cmdStack.Execute(st->doc, std::make_unique<AddObjectCommand>(CurrentTarget(st), std::move(tb)));
            st->statusBannerUtf8 = "Bloque sincronizado insertado";
        }
        break;
    }
    case CMD_SAVE_REUSABLE_SNIPPET: {
        std::vector<AnnotationObject> selObjs;
        const ObjectTarget tgt = CurrentTarget(st);
        const auto& vec = tgt.isCanvas ? st->doc.CanvasObjects() : st->doc.Pages()[tgt.pageIndex].objects;
        for (const auto& o : vec) {
            if (o.id == st->selectedObjectId ||
                std::find(st->lassoSelectedIds.begin(), st->lassoSelectedIds.end(), o.id) != st->lassoSelectedIds.end()) {
                selObjs.push_back(o);
            }
        }
        if (selObjs.empty() && !vec.empty()) selObjs.push_back(vec.back());
        if (!selObjs.empty()) {
            std::wstring nameW = L"Fragmento " + std::to_wstring(st->snippetLibrary.Entries().size() + 1);
            if (ShowTextPrompt(st->hwndMain, L"Guardar Elemento Reutilizable", L"Nombre del fragmento:", nameW) && !nameW.empty()) {
                const std::string sid = st->snippetLibrary.SaveSnippet(WideToUtf8(nameW), "Fragmentos", selObjs);
                PersistStudioProfileNow(st);
                st->statusBannerUtf8 = "Elemento guardado y persistido (" + sid + ")";
            }
        } else {
            st->statusBannerUtf8 = "Seleccione al menos un objeto para guardar en la biblioteca";
        }
        break;
    }
    case CMD_INSERT_REUSABLE_SNIPPET: {
        if (IsDocumentLockedForEdit(st)) break;
        if (st->snippetLibrary.Entries().empty()) {
            st->statusBannerUtf8 = "La biblioteca de fragmentos est\xC3\xA1 vac\xC3\xAD""a";
            break;
        }
        bool mutated = false;
        const std::string pickedId = ClosureDialogs::ShowSnippetManagerDialog(st->hwndMain, st->snippetLibrary, mutated);
        if (mutated) PersistStudioProfileNow(st);
        if (!pickedId.empty()) {
            double x = 96.0, y = 96.0;
            NextCardPlacement(st, x, y);
            if (st->snippetLibrary.InsertSnippetIntoDocument(pickedId, st->doc, st->cmdStack, CurrentTarget(st), x, y)) {
                st->statusBannerUtf8 = "Elemento reutilizable insertado (" + pickedId + ")";
            }
        }
        break;
    }
    case CMD_EXPORT_STICKY_NOTES: {
        const auto exp = ExportStickyNotesFromDocument(st->doc);
        std::wstring savePath;
        if (FeatureDialogs::PickSaveFileWin32(st->hwndMain,
                L"Markdown (*.md)\0*.md\0JSON (*.json)\0*.json\0\0", L"md", L"notas_adhesivas.md",
                L"Exportar Notas Adhesivas", savePath)) {
            const bool asJson = (GetFileExtLower(savePath) == L".json");
            std::ofstream ofs(savePath, std::ios::binary | std::ios::trunc);
            const std::string& payload = asJson ? exp.jsonUtf8 : exp.markdownUtf8;
            ofs.write(payload.data(), static_cast<std::streamsize>(payload.size()));
            CanvasManip::CopyTextToClipboardWin32(st->hwndMain, payload);
            st->statusBannerUtf8 = "Notas adhesivas exportadas (" + std::to_string(exp.count) + ") y copiadas al portapapeles";
        }
        break;
    }
    case CMD_EDIT_PROPERTIES: {
        if (IsDocumentLockedForEdit(st)) break;
        std::wstring propW = st->docYamlFrontmatterUtf8.empty()
            ? L"---\nestado: En progreso\nprioridad: 1\npublish: true\ntags:\n  - estudio\n---"
            : Utf8ToWide(st->docYamlFrontmatterUtf8);
        if (ShowTextPrompt(st->hwndMain, L"Propiedades de la Nota (Frontmatter YAML)",
                L"Propiedades tipadas (texto, n\u00FAmero, fecha, casilla, lista):", propW, nullptr, nullptr, true, false)) {
            const std::string raw = WideToUtf8(propW);
            std::vector<NoteProperty> parsedProps;
            std::vector<std::string> parsedAliases, parsedTags;
            std::string bodyRemainder;
            KnowledgeVault::ParseFrontmatterAndBody(raw, parsedProps, parsedAliases, parsedTags, bodyRemainder);
            st->docYamlFrontmatterUtf8 = raw;
            st->docProperties = parsedProps;
            st->docAliasesUtf8 = parsedAliases;
            st->docTagsUtf8 = parsedTags;
            // Sync into KnowledgeVault so Graph / Publish / Search immediately reflect updated frontmatter
            const std::string docTitle = st->doc.Title().empty() ? "Cuaderno" : st->doc.Title();
            if (const auto* existing = st->knowledgeVault.FindNoteByTitleOrAlias(docTitle)) {
                if (auto* mutNote = st->knowledgeVault.FindNoteMutableById(existing->noteIdUtf8)) {
                    mutNote->properties = parsedProps;
                    mutNote->aliasesUtf8 = parsedAliases;
                    mutNote->tagsUtf8 = parsedTags;
                }
            } else {
                st->knowledgeVault.CreateNote(docTitle, "Cuaderno", raw + "\n", parsedProps);
            }
            st->doc.BumpRevision();
            PersistStudioProfileNow(st);
            st->statusBannerUtf8 = "Propiedades YAML guardadas (" + std::to_string(parsedProps.size()) + " prop., " + std::to_string(parsedTags.size()) + " tags)";
        }
        break;
    }
    case CMD_TOGGLE_READING_VIEW: {
        st->readingViewMode = !st->readingViewMode;
        if (st->readingViewMode) RebuildReadingViewText(st);
        st->statusBannerUtf8 = st->readingViewMode ? "Vista de Lectura activada" : "Modo Edici\xC3\xB3n activo";
        break;
    }
    case CMD_CUSTOM_SHORTCUTS: {
        std::wstring jsonW = Utf8ToWide(st->keymapProfile.ToJson().dump(2));
        if (ShowTextPrompt(st->hwndMain, L"Editor de Atajos Personalizados (JSON)",
                L"Edite las asignaciones en 'bindings' (ej. \"view.command_palette\": \"Ctrl+K\"):", jsonW, nullptr, nullptr, true, false)) {
            try {
                const auto parsed = nlohmann::json::parse(WideToUtf8(jsonW));
                st->keymapProfile = KeymapProfile::FromJson(parsed);
                PersistStudioProfileNow(st);
                st->statusBannerUtf8 = "Atajos personalizados guardados (" + std::to_string(st->keymapProfile.actionToShortcut.size()) + " atajos, " +
                    std::to_string(st->keymapProfile.warnings.size()) + " advertencias)";
            } catch (const std::exception& ex) {
                MessageBoxW(st->hwndMain, Utf8ToWide(std::string("JSON inv\xC3\xA1lido: ") + ex.what()).c_str(), L"Error en Atajos", MB_ICONWARNING);
            }
        }
        break;
    }
    case CMD_THEME_SELECTOR: {
        ExecuteToolbarCommand(st, CMD_TOGGLE_APPEARANCE);
        return;
    }
    case CMD_INSERT_STRUCTURED_DB: {
        if (IsDocumentLockedForEdit(st)) break;
        if (st->activeDatabase.Columns().empty()) {
            st->activeDatabase.AddColumn({ "estado", "Estado", DbColumnType::Status, { "Pendiente", "En curso", "Completado" } });
            st->activeDatabase.AddColumn({ "prioridad", "Prioridad", DbColumnType::Number });
            st->activeDatabase.AddColumn({ "fecha", "Fecha", DbColumnType::Date });
            // Sin datos inventados (27-nov-2026): la base nueva empieza sin registros de ejemplo
        }
        double x = 80.0, y = 80.0;
        NextCardPlacement(st, x, y);
        st->activeDatabase.SyncToDocumentTableObject(st->doc, st->cmdStack, CurrentTarget(st), x, y, true);
        st->dbPanelVisible = true;
        st->statusBannerUtf8 = "Base de datos estructurada (.base) insertada y panel visual abierto";
        break;
    }
    case CMD_CYCLE_DB_VIEW: {
        static const char* kViewNames[] = {
            "Tabla", "Lista", "Galer\xC3\xAD""a", "Kanban", "Calendario", "Cronograma", "Gr\xC3\xA1""fico", "Panel", "Mapa"
        };
        if (st->activeDatabase.Columns().empty()) {
            st->activeDatabase.AddColumn({ "estado", "Estado", DbColumnType::Status, { "Pendiente", "En curso", "Completado" } });
            st->activeDatabase.AddColumn({ "prioridad", "Prioridad", DbColumnType::Number });
            st->activeDatabase.AddColumn({ "fecha", "Fecha", DbColumnType::Date });
        }
        // Salta Kanban, Calendario y Cronograma mientras lo experimental está escondido
        st->activeDbViewCycle = Experimental::NextDbView(st->activeDbViewCycle, st->showExperimental);
        st->dbPanelVisible = true;
        st->statusBannerUtf8 = std::string("Vista de Base de Datos activa: ") + kViewNames[st->activeDbViewCycle];
        break;
    }
    case CMD_TOGGLE_DB_PANEL: {
        st->dbPanelVisible = !st->dbPanelVisible;
        if (st->dbPanelVisible && st->activeDatabase.Columns().empty()) {
            st->activeDatabase.AddColumn({ "estado", "Estado", DbColumnType::Status, { "Pendiente", "En curso", "Completado" } });
            st->activeDatabase.AddColumn({ "prioridad", "Prioridad", DbColumnType::Number });
            st->activeDatabase.AddColumn({ "fecha", "Fecha", DbColumnType::Date });
            // Sin datos inventados: antes aparecía una «Tarea 1» que nadie creó
        }
        st->statusBannerUtf8 = st->dbPanelVisible ? "Panel de Base de Datos visible (clic en pesta\xC3\xB1""as para cambiar vista)" : "Panel de Base de Datos oculto";
        break;
    }
    case CMD_EXPORT_BASE_FILE: {
        std::wstring outPath;
        if (FeatureDialogs::PickSaveFileWin32(st->hwndMain,
                L"Base de Datos (*.base)\0*.base\0JSON (*.json)\0*.json\0\0", L"base", L"datos.base",
                L"Exportar Base de Datos (.base)", outPath)) {
            std::string err;
            if (st->activeDatabase.SaveToBaseFile(outPath, &err)) {
                st->statusBannerUtf8 = "Base de datos exportada en disco (.base)";
            } else {
                MessageBoxW(st->hwndMain, Utf8ToWide(err).c_str(), L"Error exportando .base", MB_ICONERROR);
            }
        }
        break;
    }
    case CMD_IMPORT_BASE_FILE: {
        std::wstring inPath;
        if (FeatureDialogs::PickOpenFileWin32(st->hwndMain,
                L"Base de Datos (*.base;*.json)\0*.base;*.json\0\0", L"Importar Base de Datos (.base)", inPath)) {
            std::string err;
            if (st->activeDatabase.LoadFromBaseFile(inPath, &err)) {
                st->dbPanelVisible = true;
                st->statusBannerUtf8 = "Base .base importada (" + std::to_string(st->activeDatabase.Records().size()) + " registros)";
            } else {
                MessageBoxW(st->hwndMain, Utf8ToWide(err).c_str(), L"Error importando .base", MB_ICONERROR);
            }
        }
        break;
    }
    case CMD_AUTOMATION_RULES: {
        std::wstring ruleW = L"estado=Completado -> set_prop:revisado=Si";
        if (ShowTextPrompt(st->hwndMain, L"Regla de Automatizaci\u00F3n de Base de Datos",
                L"Formato: columna=valor -> set_prop:col=val  (o add_tag:etiqueta)", ruleW)) {
            const std::string s = WideToUtf8(ruleW);
            const auto arrow = s.find("->");
            const auto eq = s.find('=');
            if (arrow != std::string::npos && eq != std::string::npos && eq < arrow) {
                auto trimS = [](std::string v) {
                    while (!v.empty() && v.front() == ' ') v.erase(v.begin());
                    while (!v.empty() && v.back() == ' ') v.pop_back();
                    return v;
                };
                AutomationRule r{};
                r.ruleIdUtf8 = "rule_" + std::to_string(st->automations.Rules().size() + 1);
                r.nameUtf8 = s;
                r.trigger = AutomationTriggerKind::OnPropertyChanged;
                r.watchColumnIdUtf8 = trimS(s.substr(0, eq));
                r.watchValueUtf8 = trimS(s.substr(eq + 1, arrow - eq - 1));
                const std::string act = trimS(s.substr(arrow + 2));
                AutomationActionStep step{};
                if (act.rfind("add_tag:", 0) == 0) {
                    step.actionKindUtf8 = "add_tag";
                    step.valueUtf8 = trimS(act.substr(8));
                } else {
                    step.actionKindUtf8 = "set_property";
                    const std::string body = (act.rfind("set_prop:", 0) == 0) ? trimS(act.substr(9)) : act;
                    const auto eq2 = body.find('=');
                    if (eq2 != std::string::npos) {
                        step.targetKeyUtf8 = trimS(body.substr(0, eq2));
                        step.valueUtf8 = trimS(body.substr(eq2 + 1));
                    }
                }
                r.steps.push_back(std::move(step));
                st->automations.RegisterRule(r);
                int firedTotal = 0;
                for (const auto& rec : st->activeDatabase.Records()) {
                    auto it = rec.cells.find(r.watchColumnIdUtf8);
                    if (it != rec.cells.end() && it->second.textUtf8 == r.watchValueUtf8) {
                        firedTotal += static_cast<int>(st->automations.TriggerEvent(
                            AutomationTriggerKind::OnPropertyChanged,
                            st->activeDatabase, rec.recordIdUtf8, r.watchColumnIdUtf8, r.watchValueUtf8));
                    }
                }
                st->statusBannerUtf8 = "Regla de automatizaci\xC3\xB3n registrada (" + std::to_string(firedTotal) + " ejecuciones inmediatas)";
            }
        }
        break;
    }
    case CMD_FLEXCIL_POPUP_OVERLAY: {
        const bool nowVisible = !st->flexcilOverlay.IsPopupNoteVisible();
        st->flexcilOverlay.SetPopupNoteVisible(nowVisible);
        st->statusBannerUtf8 = nowVisible
            ? "Nota de estudio flotante activa (clic en citas para saltar al origen)"
            : "Nota de estudio flotante oculta";
        break;
    }
    case CMD_FLEXCIL_GESTURE_MODE: {
        const bool nextGesture = !st->flexcilOverlay.IsGestureModeActive();
        st->flexcilOverlay.SetGestureModeActive(nextGesture);
        if (nextGesture) st->flexcilOverlay.SetPopupNoteVisible(true);
        st->statusBannerUtf8 = nextGesture
            ? "Modo Gestos activo (trace L, rect\xC3\xA1ngulo o subrayado sobre el documento)"
            : "Modo L\xC3\xA1piz normal activo";
        break;
    }
    case CMD_SELECTIVE_PDF_EXPORT: {
        PdfSelectiveExportOptions opts{};
        std::wstring outPath;
        if (FeatureDialogs::ShowSelectivePdfExportDialog(st->hwndMain, (std::max<std::size_t>)(1u, st->doc.Pages().size()), opts, outPath)) {
            std::vector<std::uint8_t> pdfBytes;
            std::string err;
            if (FlexcilStudyOverlay::ExportSelectivePdfToBytes(st->doc, opts, pdfBytes, &err)) {
                std::ofstream ofs(outPath, std::ios::binary | std::ios::trunc);
                ofs.write(reinterpret_cast<const char*>(pdfBytes.data()), static_cast<std::streamsize>(pdfBytes.size()));
                st->statusBannerUtf8 = opts.flattened
                    ? "PDF selectivo exportado (aplanado)"
                    : "PDF selectivo exportado con una copia del cuaderno adjunta (solo CuadernU la lee)";
            } else {
                MessageBoxW(st->hwndMain, Utf8ToWide(err).c_str(), L"Error al exportar PDF", MB_ICONERROR);
            }
        }
        break;
    }
    case CMD_HANDWRITING_REFLOW: {
        if (IsDocumentLockedForEdit(st)) break;
        const ObjectTarget tgt = CurrentTarget(st);
        const std::size_t moved = SmartScriptReflowEngine::ReflowHandwrittenWordsToWidth(st->doc, st->cmdStack, tgt, 48.0, 48.0, 460.0);
        st->statusBannerUtf8 = "Reflujo manuscrito aplicado (" + std::to_string(moved) + " palabra(s) reposicionada(s))";
        break;
    }
    case CMD_PASTE_AS_HANDWRITING: {
        if (IsDocumentLockedForEdit(st)) break;
        std::wstring txtW = L"Apunte transformado a caligraf\u00EDa vectorial";
        if (ShowTextPrompt(st->hwndMain, L"Pegar Texto como Escritura Manuscrita",
                L"Texto a sintetizar como trazos de tinta vectorial legible:", txtW)) {
            double x = 72.0, y = 96.0;
            NextCardPlacement(st, x, y);
            const auto ids = SmartScriptReflowEngine::PasteTextAsHandwriting(
                st->doc, st->cmdStack, CurrentTarget(st), WideToUtf8(txtW), x, y);
            st->statusBannerUtf8 = "Texto pegado como escritura manuscrita (" + std::to_string(ids.size()) + " trazo(s))";
        }
        break;
    }
    case CMD_HANDWRITING_SPELLING: {
        if (IsDocumentLockedForEdit(st)) break;
        const auto issues = SmartScriptReflowEngine::CheckHandwritingSpelling(st->doc, CurrentTarget(st));
        if (issues.empty()) {
            st->statusBannerUtf8 = "Ortograf\xC3\xAD""a manuscrita verificada: 0 errores detectados";
        } else {
            SmartScriptReflowEngine::ApplyHandwritingSpellingCorrection(
                st->doc, st->cmdStack, CurrentTarget(st), issues.front());
            st->statusBannerUtf8 = "Correcci\xC3\xB3n ortogr\xC3\xA1""fica aplicada: " +
                issues.front().misspelledWordUtf8 + " -> " + issues.front().correctedWordUtf8;
        }
        break;
    }
    case CMD_ZOOM_WRITING_BOX: {
        st->zoomWritingBox.active = !st->zoomWritingBox.active;
        st->statusBannerUtf8 = st->zoomWritingBox.active
            ? "Caja de Zoom activa: escriba en el panel inferior (auto-avance al llegar a la zona azul)"
            : "Caja de Zoom desactivada";
        break;
    }
    case CMD_REACTIVE_MATH_EVAL: {
        if (IsDocumentLockedForEdit(st)) break;
        const auto lines = MathChem::ReactiveMathChemistryEngine::EvaluateReactiveEqualsOnDocument(
            st->doc, CurrentTarget(st));
        st->statusBannerUtf8 = "Matem\xC3\xA1ticas reactivas (=) actualizadas: " + std::to_string(lines.size()) + " expresi\xC3\xB3n(es) resuelta(s)";
        break;
    }
    case CMD_CHEMISTRY_BALANCER: {
        if (IsDocumentLockedForEdit(st)) break;
        std::wstring chemW = L"KMnO4 + HCl -> KCl + MnCl2 + Cl2 + H2O";
        if (ShowTextPrompt(st->hwndMain, L"Reconocimiento y Balanceo Qu\u00EDmico 2D (118 elementos)",
                L"F\u00F3rmula o ecuaci\u00F3n qu\u00EDmica:", chemW)) {
            const auto res = MathChem::ReactiveMathChemistryEngine::AnalyzeAndBalanceChemistry(WideToUtf8(chemW));
            if (res.valid) {
                double x = 80.0, y = 80.0;
                NextCardPlacement(st, x, y);
                AnnotationObject node;
                node.kind = ObjectKind::MathBlock;
                node.layerId = st->doc.ActiveLayerId();
                node.bounds = { x, y, 380.0, 84.0 };
                node.formulaExprUtf8 = res.balancedEquationUtf8;
                node.evaluatedResultUtf8 = res.latexUtf8;
                node.textUtf8 = res.natural2DUtf8;
                st->cmdStack.Execute(st->doc, std::make_unique<AddObjectCommand>(CurrentTarget(st), std::move(node)));
                st->statusBannerUtf8 = "Qu\xC3\xADmica 2D: " + res.natural2DUtf8;
            } else {
                st->statusBannerUtf8 = "Ecuaci\xC3\xB3n qu\xC3\xADmica no reconocida o sin balance entero";
            }
        }
        break;
    }
    case CMD_CONTENT_VIEWS: {
        st->contentViews.UpsertFromDocument(st->doc, WideToUtf8(st->currentDocPath));
        std::wstring openPath;
        bool mutated = false;
        const bool wantOpen = ClosureDialogs::ShowFullLibraryManagerDialog(st->hwndMain, st->contentViews, openPath, mutated);
        if (mutated) PersistStudioProfileNow(st);
        if (wantOpen && !openPath.empty()) {
            OpenDocumentFile(st, openPath);
        } else {
            st->statusBannerUtf8 = "Biblioteca y Vistas de Contenido actualizadas (" + std::to_string(st->contentViews.Items().size()) + " elementos)";
        }
        break;
    }
    case CMD_AUDIO_DIARIZE: {
        st->audioTimelineVisible = true;
        st->audioSession.TranscribeOffline();
        const auto segs = st->audioSession.DiarizeMultiSpeakerTranscript();
        if (!segs.empty()) {
            std::ostringstream oss;
            oss << "Transcripci\xC3\xB3n Multi-Hablante (" << segs.size() << " segmentos)\n";
            for (const auto& s : segs) {
                oss << "[" << (s.startMs / 1000) << "s] " << s.speakerIdUtf8 << ": " << s.textUtf8 << "\n";
            }
            double x = 80.0, y = 80.0;
            NextCardPlacement(st, x, y);
            AnnotationObject tb;
            tb.kind = ObjectKind::TextBox;
            tb.layerId = st->doc.ActiveLayerId();
            tb.bounds = { x, y, 420.0, 160.0 };
            tb.textUtf8 = oss.str();
            st->cmdStack.Execute(st->doc, std::make_unique<AddObjectCommand>(CurrentTarget(st), std::move(tb)));
        }
        st->statusBannerUtf8 = "Transcripci\xC3\xB3n y diarizaci\xC3\xB3n: " + std::to_string(segs.size()) + " segmento(s)";
        break;
    }
    case CMD_MEETING_MINUTES_ICS: {
        if (IsDocumentLockedForEdit(st)) break;
        std::wstring icsPath;
        if (!FeatureDialogs::PickOpenFileWin32(st->hwndMain,
                L"Calendario iCalendar (*.ics)\0*.ics\0Todos (*.*)\0*.*\0\0",
                L"Seleccionar evento de calendario (.ics)", icsPath)) {
            break;
        }
        std::ifstream ifs(icsPath, std::ios::binary);
        if (!ifs.is_open()) {
            st->statusBannerUtf8 = "No se pudo leer el archivo .ics seleccionado";
            break;
        }
        const std::string icsContent((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        const auto segs = st->audioSession.DiarizeMultiSpeakerTranscript();
        const auto rep = AudioTimelineSession::GenerateCalendarMeetingNotesFromIcs(icsContent, segs, st->doc.Title());
        double x = 80.0, y = 80.0;
        NextCardPlacement(st, x, y);
        AnnotationObject tb;
        tb.kind = ObjectKind::TextBox;
        tb.layerId = st->doc.ActiveLayerId();
        tb.bounds = { x, y, 440.0, 200.0 };
        tb.textUtf8 = rep.combinedMarkdownUtf8;
        st->cmdStack.Execute(st->doc, std::make_unique<AddObjectCommand>(CurrentTarget(st), std::move(tb)));
        st->statusBannerUtf8 = "Acta generada desde archivo .ics: " + rep.eventTitleUtf8;
        break;
    }
    case CMD_ANCHORED_COMMENTS: {
        bool mutated = false;
        FeatureDialogs::ShowCommentsManagerDialog(st->hwndMain, st->commentThreads, st->activePageIndex, st->selectedObjectId, mutated);
        st->commentsPanelVisible = !st->commentThreads.AllThreads().empty();
        if (mutated) st->doc.BumpRevision();
        st->statusBannerUtf8 = "Comentarios anclados: " + std::to_string(st->commentThreads.ActiveThreads().size()) + " activo(s)";
        break;
    }
    case CMD_TOGGLE_COMMENTS_PANEL: {
        st->commentsPanelVisible = !st->commentsPanelVisible;
        st->statusBannerUtf8 = st->commentsPanelVisible ? "Panel de comentarios visible" : "Panel de comentarios oculto";
        break;
    }
    case CMD_STATIC_SITE_PUBLISH: {
        std::wstring outDir;
        if (!FeatureDialogs::PickFolderWin32(st->hwndMain, L"Seleccionar carpeta para publicar sitio HTML5", outDir)) break;
        if (st->knowledgeVault.TotalNoteCount() == 0) {
            RebuildReadingViewText(st);
            const std::string title = st->doc.Title().empty() ? "Cuaderno" : st->doc.Title();
            st->knowledgeVault.CreateNote(title, "Publico", "---\npublish: true\n---\n# " + title + "\n\n" + st->cachedReadingTextUtf8);
        }
        const auto rep = StaticSitePublisher::PublishVaultToStaticHtml(
            st->knowledgeVault, {}, outDir, nullptr, st->uiPrefs.customCssSnippetUtf8);
        if (rep.ok) {
            st->statusBannerUtf8 = "Sitio HTML5 publicado (" + std::to_string(rep.publishedNoteCount) + " notas p\xC3\xBA" "blicas, " +
                std::to_string(rep.skippedPrivateNoteCount) + " privadas omitidas)";
            const std::wstring msg = L"Sitio publicado en:\n" + Utf8ToWide(rep.indexHtmlPathUtf8) +
                L"\n\nNotas p\u00FAblicas: " + std::to_wstring(rep.publishedNoteCount) +
                L"\nPrivadas omitidas: " + std::to_wstring(rep.skippedPrivateNoteCount) +
                L"\n\n\u00BFDesea abrir index.html en el navegador?";
            if (MessageBoxW(st->hwndMain, msg.c_str(), L"Sitio Web Est\u00E1tico Publicado", MB_YESNO | MB_ICONINFORMATION) == IDYES) {
                ShellExecuteW(st->hwndMain, L"open", Utf8ToWide(rep.indexHtmlPathUtf8).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            }
        } else {
            st->statusBannerUtf8 = "No se pudo publicar el sitio (verifique que existan notas con publish: true)";
        }
        break;
    }
    case CMD_FOLDER_SYNC_3MODES: {
        const std::wstring localDir = StudioProfileStore::DefaultProfileRootDir();
        PersistStudioProfileNow(st);
        std::wstring targetDir;
        FolderSyncMode mode = FolderSyncMode::MergeLossless;
        SelectiveSyncFilter filter{};
        if (FeatureDialogs::ShowFolderSyncDialog(st->hwndMain, localDir, targetDir, mode, filter)) {
            const auto rep = LocalFirstSyncEngine::SynchronizeDirectories(localDir, targetDir, mode, filter);
            std::ostringstream oss;
            oss << rep.diagnosticUtf8 << "\n\n"
                << "  - Subidos: " << rep.uploadedFiles << "\n"
                << "  - Descargados: " << rep.downloadedFiles << "\n"
                << "  - Conflictos preservados: " << rep.mergedConflicts << "\n"
                << "  - Respaldados antes de sobrescribir: " << rep.backedUpBeforeChange << "\n"
                << "  - Omitidos por filtro: " << rep.skippedBySelectiveFilter << "\n";
            if (!rep.backupDirUtf8.empty()) oss << "  - Respaldo: " << rep.backupDirUtf8 << "\n";
            MessageBoxW(st->hwndMain, Utf8ToWide(oss.str()).c_str(), L"Resultado de sincronizaci\u00F3n",
                MB_OK | (rep.ok ? MB_ICONINFORMATION : MB_ICONWARNING));
            st->statusBannerUtf8 = rep.diagnosticUtf8;
        }
        break;
    }
    case CMD_WEB_CLIPPER_CAPTURE: {
        if (IsDocumentLockedForEdit(st)) break;
        WebClipCaptureResult clipped{};
        std::string err;
        if (FeatureDialogs::ShowWebClipperDialog(st->hwndMain, clipped, err) && clipped.ok) {
            double x = 80.0, y = 80.0;
            NextCardPlacement(st, x, y);
            AnnotationObject tb;
            tb.kind = ObjectKind::TextBox;
            tb.layerId = st->doc.ActiveLayerId();
            tb.bounds = { x, y, 420.0, 180.0 };
            tb.textUtf8 = clipped.markdownOutputUtf8;
            tb.captionUtf8 = clipped.extractedTitleUtf8;
            st->cmdStack.Execute(st->doc, std::make_unique<AddObjectCommand>(CurrentTarget(st), std::move(tb)));
            st->knowledgeVault.CreateNote(clipped.extractedTitleUtf8.empty() ? "Captura Web" : clipped.extractedTitleUtf8,
                "WebClipper", clipped.markdownOutputUtf8);
            PersistStudioProfileNow(st);
            st->statusBannerUtf8 = "Captura Web Clipper insertada: " + clipped.extractedTitleUtf8;
        }
        break;
    }
    case CMD_JSON_CANVAS_EXPORT: {
        std::wstring outPath;
        if (FeatureDialogs::PickSaveFileWin32(st->hwndMain,
                L"JSON Canvas 1.0 (*.canvas)\0*.canvas\0JSON (*.json)\0*.json\0\0", L"canvas", L"lienzo.canvas",
                L"Exportar JSON Canvas 1.0 (.canvas)", outPath)) {
            const std::string jCanvas = UniversalFormatsInterop::ExportToJsonCanvas(st->doc);
            std::ofstream ofs(outPath, std::ios::binary | std::ios::trunc);
            ofs.write(jCanvas.data(), static_cast<std::streamsize>(jCanvas.size()));
            st->statusBannerUtf8 = "Exportado a JSON Canvas 1.0 (.canvas)";
        }
        break;
    }
    case CMD_IMPORT_JSON_CANVAS: {
        if (IsDocumentLockedForEdit(st)) break;
        std::wstring inPath;
        if (FeatureDialogs::PickOpenFileWin32(st->hwndMain,
                L"JSON Canvas 1.0 (*.canvas;*.json)\0*.canvas;*.json\0\0", L"Importar JSON Canvas 1.0", inPath)) {
            std::ifstream ifs(inPath, std::ios::binary);
            const std::string raw((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
            std::string err;
            if (UniversalFormatsInterop::ImportFromJsonCanvas(raw, st->doc, &err)) {
                st->statusBannerUtf8 = "JSON Canvas 1.0 importado al lienzo";
            } else {
                MessageBoxW(st->hwndMain, Utf8ToWide(err).c_str(), L"Error importando .canvas", MB_ICONERROR);
            }
        }
        break;
    }
    case CMD_GROUNDED_AI_CITATIONS: {
        const auto segs = st->audioSession.DiarizeMultiSpeakerTranscript();
        const LocalLlmConfig* llmPtr = st->uiPrefs.llmConfig.enabled ? &st->uiPrefs.llmConfig : nullptr;
        std::string insertMd;
        int jumpPage0 = -1;
        if (ClosureDialogs::ShowGroundedAiStudioDialog(st->hwndMain, st->doc, segs, llmPtr, insertMd, &jumpPage0, &st->aiVault, &st->speechSynth)) {
            PersistStudioProfileNow(st);
            if (!insertMd.empty() && !IsDocumentLockedForEdit(st)) {
                double x = 80.0, y = 80.0;
                NextCardPlacement(st, x, y);
                AnnotationObject tb;
                tb.kind = ObjectKind::TextBox;
                tb.layerId = st->doc.ActiveLayerId();
                tb.bounds = { x, y, 420.0, 180.0 };
                tb.textUtf8 = insertMd;
                tb.captionUtf8 = "Respuesta Asistente";
                st->cmdStack.Execute(st->doc, std::make_unique<AddObjectCommand>(CurrentTarget(st), std::move(tb)));
                st->statusBannerUtf8 = "Respuesta del asistente insertada en el documento";
            }
            if (jumpPage0 >= 0 && static_cast<std::size_t>(jumpPage0) < st->doc.Pages().size()) {
                st->doc.SetMode(DocumentMode::PaginatedPdf);
                CenterCameraOnPage(st, static_cast<std::size_t>(jumpPage0));
                st->statusBannerUtf8 = "Saltado a cita en p\xC3\xA1gina " + std::to_string(jumpPage0 + 1);
            }
        }
        break;
    }
    case CMD_AUTO_QUIZ_GENERATOR: {
        const auto quiz = GroundedStudyAiAssistant::GenerateMultipleChoiceQuiz(st->doc, 5);
        if (quiz.empty()) {
            st->statusBannerUtf8 = "Agregue apuntes o f\xC3\xB3rmulas al documento para generar un cuestionario";
            break;
        }
        QuizGradeReport grade{};
        int jumpPage0 = -1;
        if (FeatureDialogs::ShowInteractiveQuizDialog(st->hwndMain, quiz, grade, &jumpPage0)) {
            char buf[64];
            std::snprintf(buf, sizeof(buf), "Cuestionario: %zu/%zu correctas (%.0f%%)",
                grade.correctCount, grade.totalQuestions, grade.scorePercent);
            st->statusBannerUtf8 = buf;
            MessageBoxW(st->hwndMain, Utf8ToWide(std::string(buf)).c_str(), L"Resultado del Cuestionario", MB_ICONINFORMATION);
        }
        if (jumpPage0 >= 0 && static_cast<std::size_t>(jumpPage0) < st->doc.Pages().size()) {
            st->doc.SetMode(DocumentMode::PaginatedPdf);
            CenterCameraOnPage(st, static_cast<std::size_t>(jumpPage0));
        }
        break;
    }
    case CMD_LOCK_NOTE_PASSPHRASE: {
        std::wstring passW;
        if (!st->permissions.IsNoteLocked()) {
            if (ShowTextPrompt(st->hwndMain, L"Bloquear la edici\u00F3n con contrase\u00F1a",
                    L"Contrase\u00F1a para volver a editar. El archivo NO se cifra: para eso usa \u00ABGuardar cuaderno cifrado\u00BB.", passW, nullptr, nullptr, false, true) && !passW.empty()) {
                if (st->permissions.LockNoteWithPassphrase(WideToUtf8(passW))) {
                    st->doc.BumpRevision();
                    st->statusBannerUtf8 = "Edici\xC3\xB3n bloqueada en CuadernU. El contenido no est\xC3\xA1 cifrado: para protegerlo usa \xC2\xAB""Guardar cuaderno cifrado\xC2\xBB";
                }
            }
        } else {
            if (ShowTextPrompt(st->hwndMain, L"Desbloquear Nota",
                    L"Ingrese la contrase\u00F1a para habilitar edici\u00F3n:", passW, nullptr, nullptr, false, true)) {
                if (st->permissions.UnlockNoteWithPassphrase(WideToUtf8(passW))) {
                    st->doc.BumpRevision();
                    st->statusBannerUtf8 = "Nota desbloqueada correctamente";
                } else {
                    MessageBoxW(st->hwndMain, L"Contrase\u00F1a incorrecta.", L"Bloqueo de Nota", MB_ICONWARNING);
                    st->statusBannerUtf8 = "Contrase\u00F1a incorrecta";
                }
            }
        }
        break;
    }
    case CMD_EXPORT_SVG: {
        std::wstring outPath;
        if (FeatureDialogs::PickSaveFileWin32(st->hwndMain, L"Gr\u00E1fico Vectorial SVG (*.svg)\0*.svg\0\0", L"svg", L"pagina.svg",
                L"Exportar P\u00E1gina a SVG", outPath)) {
            const std::string svg = UniversalFormatsInterop::ExportPageToSvg(st->doc, st->activePageIndex);
            std::ofstream ofs(outPath, std::ios::binary | std::ios::trunc);
            ofs.write(svg.data(), static_cast<std::streamsize>(svg.size()));
            st->statusBannerUtf8 = "P\xC3\xA1gina exportada a SVG vectorial";
        }
        break;
    }
    case CMD_EXPORT_PAGE_IMAGE: {
        std::wstring outPath;
        if (FeatureDialogs::PickSaveFileWin32(st->hwndMain,
                L"Imagen PNG (*.png)\0*.png\0Imagen JPEG (*.jpg)\0*.jpg\0\0", L"png", L"pagina.png",
                L"Exportar P\u00E1gina como Imagen", outPath)) {
            const bool asJpeg = (GetFileExtLower(outPath) == L".jpg" || GetFileExtLower(outPath) == L".jpeg");
            std::string err;
            if (FlexcilStudyOverlay::ExportPageToPngOrJpegFile(st->doc, st->activePageIndex, outPath, asJpeg, 1600, &err)) {
                st->statusBannerUtf8 = asJpeg ? "P\xC3\xA1gina exportada como JPEG" : "P\xC3\xA1gina exportada como PNG";
            } else {
                MessageBoxW(st->hwndMain, Utf8ToWide(err).c_str(), L"Error exportando imagen", MB_ICONERROR);
            }
        }
        break;
    }
    case CMD_TOGGLE_LAN_COLLAB_SERVER: {
        if (st->lanServer.IsRunning()) {
            st->lanServer.Stop();
            st->statusBannerUtf8 = "Servidor colaborativo LAN detenido";
        } else {
            std::string err;
            const bool ok = st->lanServer.Start(
                0,
                false,
                [st]() -> std::string {
                    nlohmann::json j = {
                        {"title", st->doc.Title()},
                        {"pages", st->doc.Pages().size()},
                        {"locked", st->permissions.IsNoteLocked()},
                        {"comments", nlohmann::json::parse(st->commentThreads.SerializeToJson(), nullptr, false)}
                    };
                    return j.dump();
                },
                [st](const std::string& author, const std::string& body, std::size_t pg) -> bool {
                    if (st->permissions.IsNoteLocked()) return false;
                    st->commentThreads.CreateThread(pg, 0, { 72.0, 72.0, 160.0, 44.0 }, author, body);
                    return true;
                },
                &err);
            if (ok) {
                const std::string url = st->lanServer.BaseUrl();
                CanvasManip::CopyTextToClipboardWin32(st->hwndMain, url);
                st->statusBannerUtf8 = "Servidor LAN activo en puerto " + std::to_string(st->lanServer.BoundPort());
                MessageBoxW(st->hwndMain,
                    Utf8ToWide("Servidor colaborativo LAN iniciado (sin nube).\n\nURL con token (copiada al portapapeles):\n" + url).c_str(),
                    L"Colaboraci\u00F3n LAN Local", MB_ICONINFORMATION);
            } else {
                MessageBoxW(st->hwndMain, Utf8ToWide(err).c_str(), L"Error Servidor LAN", MB_ICONERROR);
            }
        }
        break;
    }
    case CMD_AI_SETTINGS:
    case CMD_AI_PROVIDERS_VAULT: {
        if (FeatureDialogs::ShowAiAndAsrSettingsDialog(st->hwndMain, st->uiPrefs, &st->aiVault)) {
            PersistStudioProfileNow(st);
            const auto* act = st->aiVault.FindProvider(st->aiVault.ActiveProviderId());
            st->statusBannerUtf8 = (st->aiVault.IsEnabled() && act)
                ? ("IA activa: " + act->displayNameUtf8 + " (" + act->modelNameUtf8 + ")")
                : "IA en modo local determinista (BM25)";
        }
        break;
    }
    case CMD_TOOLBAR_ORIENTATION: {
        st->uiPrefs.toolbarOrientation = (st->uiPrefs.toolbarOrientation + 1) % 3;
        PersistStudioProfileNow(st);
        static const char* kOrient[3] = { "Superior", "Izquierda", "Derecha" };
        st->statusBannerUtf8 = std::string("Orientaci\xC3\xB3n de barra de herramientas: ") + kOrient[st->uiPrefs.toolbarOrientation];
        LayoutMainChildren(st);
        break;
    }
    case CMD_EDIT_CUSTOM_CSS: {
        std::wstring cssW = Utf8ToWide(st->uiPrefs.customCssSnippetUtf8.empty()
            ? "/* CSS personalizado para Sitio Publicado y Exportaci\xC3\xB3n HTML */\nbody { font-size: 16px; }\n"
            : st->uiPrefs.customCssSnippetUtf8);
        if (ShowTextPrompt(st->hwndMain, L"Fragmentos CSS Personalizados",
                L"Reglas CSS aplicadas a publicaci\u00F3n HTML5 y exportaci\u00F3n:", cssW, nullptr, nullptr, true, false)) {
            st->uiPrefs.customCssSnippetUtf8 = WideToUtf8(cssW);
            PersistStudioProfileNow(st);
            st->statusBannerUtf8 = "CSS personalizado guardado";
        }
        break;
    }
    case CMD_AUDIO_NOISE_REDUCTION: {
        st->audioTimelineVisible = true;
        if (!st->audioSession.Samples().empty()) {
            st->audioSession.ApplyNoiseReductionHighPass();
            st->statusBannerUtf8 = "Reducci\xC3\xB3n de ruido (filtro paso-alto) aplicada al audio";
        } else {
            st->statusBannerUtf8 = "Grabe o importe audio antes de aplicar reducci\xC3\xB3n de ruido";
        }
        break;
    }
    case CMD_AUDIO_SPEED_CYCLE: {
        st->audioTimelineVisible = true;
        static constexpr double kSpeeds[] = { 0.75, 1.0, 1.25, 1.5, 2.0, 2.5 };
        double cur = st->audioSession.PlaybackSpeed();
        double next = 1.0;
        for (std::size_t i = 0; i < std::size(kSpeeds); ++i) {
            if (cur < kSpeeds[i] - 0.05) { next = kSpeeds[i]; break; }
            if (i + 1 == std::size(kSpeeds)) next = kSpeeds[0];
        }
        st->audioSession.SetPlaybackSpeed(next);
        char sb[64];
        std::snprintf(sb, sizeof(sb), "Velocidad de reproducci\xC3\xB3n: %.2fx", next);
        st->statusBannerUtf8 = sb;
        break;
    }
    case CMD_AUDIO_SKIP_BACK: {
        st->audioTimelineVisible = true;
        const std::uint64_t cur = st->replayActive ? st->replayCursorMs : st->audioSession.CursorMs();
        const std::uint64_t target = (cur > 10000u) ? (cur - 10000u) : 0u;
        st->audioSession.SeekMs(target);
        st->replayCursorMs = target;
        st->statusBannerUtf8 = "Audio retrocedido a " + std::to_string(target / 1000) + " s";
        break;
    }
    case CMD_AUDIO_SKIP_FWD: {
        st->audioTimelineVisible = true;
        const std::uint64_t cur = st->replayActive ? st->replayCursorMs : st->audioSession.CursorMs();
        const std::uint64_t dur = st->audioSession.DurationMs();
        const std::uint64_t target = (dur > 0) ? (std::min)(dur, cur + 10000u) : (cur + 10000u);
        st->audioSession.SeekMs(target);
        st->replayCursorMs = target;
        st->statusBannerUtf8 = "Audio adelantado a " + std::to_string(target / 1000) + " s";
        break;
    }
    case CMD_EXPORT_ANKI_DECK: {
        std::wstring outPath;
        if (FeatureDialogs::PickSaveFileWin32(st->hwndMain, L"Mazo Anki TSV (*.tsv)\0*.tsv\0\0", L"tsv", L"tarjetas_anki.tsv",
                L"Exportar Tarjetas a Anki (.tsv)", outPath)) {
            const std::string tsv = UniversalFormatsInterop::ExportStudyDeckToDelimited(st->activeDeck, '\t');
            std::ofstream ofs(outPath, std::ios::binary | std::ios::trunc);
            ofs.write(tsv.data(), static_cast<std::streamsize>(tsv.size()));
            st->statusBannerUtf8 = "Mazo exportado a Anki (.tsv)";
        }
        break;
    }
    case CMD_EXPORT_ONENOTE_HTML: {
        std::wstring outPath;
        if (FeatureDialogs::PickSaveFileWin32(st->hwndMain, L"HTML OneNote (*.html)\0*.html\0\0", L"html", L"cuaderno_onenote.html",
                L"Exportar HTML Compatible OneNote", outPath)) {
            const std::string html = UniversalFormatsInterop::ExportPageToOneNoteGraphHtml(st->doc, st->activePageIndex);
            std::ofstream ofs(outPath, std::ios::binary | std::ios::trunc);
            ofs.write(html.data(), static_cast<std::streamsize>(html.size()));
            st->statusBannerUtf8 = "Documento exportado a HTML compatible OneNote";
        }
        break;
    }
    case CMD_IMPORT_UNIVERSAL_PKG: {
        std::wstring inPath;
        if (FeatureDialogs::PickOpenFileWin32(st->hwndMain,
                L"Paquetes de Notas (*.cuadernu-pkg;*.goodnotes;*.note;*.nebo;*.ntb;*.nsa)\0*.cuadernu-pkg;*.goodnotes;*.note;*.nebo;*.ntb;*.nsa\0\0",
                L"Importar Paquete de Notas Universal", inPath)) {
            DocumentModel imported;
            std::string detectedFmt, err;
            if (UniversalFormatsInterop::ImportUniversalNotePackage(inPath, imported, &detectedFmt, &err)) {
                st->doc = std::move(imported);
                st->cmdStack.Clear();
                st->pageCache.InvalidateAll(++st->asyncGen);
                CenterCameraOnPage(st, 0);
                st->statusBannerUtf8 = "Paquete importado (" + detectedFmt + ")";
            } else {
                MessageBoxW(st->hwndMain, Utf8ToWide(err).c_str(), L"Importaci\u00F3n de Paquete", MB_ICONWARNING);
            }
        }
        break;
    }
    case CMD_EXPORT_UNIVERSAL_PKG: {
        std::wstring outPath;
        if (FeatureDialogs::PickSaveFileWin32(st->hwndMain,
                L"Paquete Portable CuadernU (*.cuadernu-pkg)\0*.cuadernu-pkg\0\0", L"cuadernu-pkg", L"cuaderno.cuadernu-pkg",
                L"Exportar Paquete Portable", outPath)) {
            std::string err;
            if (UniversalFormatsInterop::ExportUniversalNotePackage(st->doc, outPath, "cuadernu-pkg", &err)) {
                st->statusBannerUtf8 = "Paquete portable .cuadernu-pkg exportado";
            } else {
                MessageBoxW(st->hwndMain, Utf8ToWide(err).c_str(), L"Error exportando paquete", MB_ICONERROR);
            }
        }
        break;
    }
    case CMD_TRANSLATE_SELECTION: {
        std::wstring srcW = L"";
        if (st->selectedObjectId != 0) {
            if (const auto* o = CanvasManip::FindObjectConst(st->doc, CurrentTarget(st), st->selectedObjectId)) {
                srcW = Utf8ToWide(o->textUtf8);
            }
        }
        std::wstring langW = L"en";
        if (ShowTextPrompt(st->hwndMain, L"Traducir Texto (ES <-> EN)",
                L"Texto a traducir:", srcW, L"Idioma destino (en / es):", &langW) && !srcW.empty()) {
            const LocalLlmConfig* llmPtr = st->uiPrefs.llmConfig.enabled ? &st->uiPrefs.llmConfig : nullptr;
            const AiProviderVault* vaultPtr = st->aiVault.IsEnabled() ? &st->aiVault : nullptr;
            const std::string tr = GroundedStudyAiAssistant::TranslateSelectionOffline(WideToUtf8(srcW), WideToUtf8(langW), llmPtr, vaultPtr);
            CanvasManip::CopyTextToClipboardWin32(st->hwndMain, tr);
            MessageBoxW(st->hwndMain, Utf8ToWide(tr + "\n\n(Copiado al portapapeles)").c_str(), L"Traducci\u00F3n", MB_ICONINFORMATION);
            st->statusBannerUtf8 = "Traducci\xC3\xB3n completada y copiada al portapapeles";
        }
        break;
    }
    case CMD_BACKUP_RESTORE_MGR: {
        PersistStudioProfileNow(st);
        ClosureDialogs::ShowBackupRestoreDialog(st->hwndMain, StudioProfileStore::DefaultProfileRootDir(), st->statusBannerUtf8);
        break;
    }
    case CMD_NOTE_COVER_PAPER: {
        std::wstring colW = L"1D4ED8", papW = L"grid";
        if (ShowTextPrompt(st->hwndMain, L"Portada y Papel de la Nota",
                L"Color de portada HEX (ej. 1D4ED8, 059669, DC2626):", colW,
                L"Papel (plain / ruled / grid / dotted / cornell / isometric):", &papW)) {
            const std::uint32_t rgb = static_cast<std::uint32_t>(std::wcstoul(colW.c_str(), nullptr, 16));
            const std::uint32_t rgba = (rgb << 8) | 0xFFu;
            const std::string ps = WideToUtf8(papW);
            PaperPattern pp = PaperPattern::Grid;
            if (ps == "plain") pp = PaperPattern::Plain;
            else if (ps == "ruled") pp = PaperPattern::Ruled;
            else if (ps == "dotted") pp = PaperPattern::Dots;
            else if (ps == "cornell") pp = PaperPattern::Cornell;
            else if (ps == "isometric") pp = PaperPattern::Isometric;
            if (st->activePageIndex < st->doc.Pages().size()) {
                st->doc.MutablePages()[st->activePageIndex].background = pp;
            }
            const std::string docTitle = st->doc.Title().empty() ? "Cuaderno" : st->doc.Title();
            if (const auto* existing = st->knowledgeVault.FindNoteByTitleOrAlias(docTitle)) {
                st->knowledgeVault.SetNoteCoverAndPaper(existing->noteIdUtf8, rgba, pp);
            } else {
                const std::string nid = st->knowledgeVault.CreateNote(docTitle, "Cuaderno", "", {}, pp, rgba);
                st->knowledgeVault.SetNoteCoverAndPaper(nid, rgba, pp);
            }
            st->doc.BumpRevision();
            PersistStudioProfileNow(st);
            st->statusBannerUtf8 = "Portada y estilo de papel actualizados";
        }
        break;
    }
    case CMD_SHARE_LINKS_MGR: {
        if (ClosureDialogs::ShowShareLinksAndPermissionsDialog(
                st->hwndMain, st->permissions, st->doc.Title(), st->activePageIndex, st->statusBannerUtf8)) {
            st->doc.BumpRevision();
        }
        break;
    }
    case CMD_GRAPH_LOCAL_FILTER: {
        std::wstring tagW = Utf8ToWide(st->graphFilter.requiredTagUtf8);
        std::wstring foldW = Utf8ToWide(st->graphFilter.folderPrefixUtf8);
        if (ShowTextPrompt(st->hwndMain, L"Grafo Local y Filtros de Nodos",
                L"Filtrar por etiqueta (vac\u00EDo = todas):", tagW,
                L"Filtrar por carpeta (o 'local' para alternar Grafo Local):", &foldW)) {
            st->graphFilter.requiredTagUtf8 = WideToUtf8(tagW);
            const std::string fw = WideToUtf8(foldW);
            if (fw == "local") {
                st->graphLocalMode = !st->graphLocalMode;
            } else {
                st->graphFilter.folderPrefixUtf8 = fw;
                st->graphLocalMode = true;
            }
            // Sin datos inventados: con el mapa vacío el grafo queda vacío
            st->activeGraphView = st->graphLocalMode
                ? st->knowledgeVault.BuildLocalGraph(st->doc.Title(), 2, st->graphFilter)
                : st->knowledgeVault.BuildGlobalGraph(st->graphFilter);
            KnowledgeVault::ComputeGraphLayout2D(st->activeGraphView, 60, 800.0, 560.0);
            st->graphOverlayVisible = true;
            st->statusBannerUtf8 = (st->graphLocalMode ? "Grafo Local (" : "Grafo Global (") +
                std::to_string(st->activeGraphView.nodes.size()) + " nodos)";
        }
        break;
    }
    case CMD_VAULT_SEARCH_RENAME: {
        std::string picked;
        bool mutated = false;
        if (ClosureDialogs::ShowVaultSearchRenameDialog(st->hwndMain, st->knowledgeVault, picked, mutated, st->statusBannerUtf8)) {
            if (const auto* n = st->knowledgeVault.FindNoteByTitleOrAlias(picked)) {
                st->cachedReadingTextUtf8 = n->bodyMarkdownUtf8;
                st->readingViewMode = true;
                st->statusBannerUtf8 = "Nota abierta desde B\xC3\xB3veda: " + n->titleUtf8;
            }
        }
        if (mutated) PersistStudioProfileNow(st);
        break;
    }
    case CMD_DOCUMENT_OUTLINE: {
        RebuildReadingViewText(st);
        const RichBlockDocument rbd = RichBlockDocument::FromMarkdown(st->cachedReadingTextUtf8);
        const auto outline = rbd.ExtractOutline();
        const auto hls = rbd.ExtractHighlights();
        std::size_t words = 0;
        {
            std::istringstream ws(st->cachedReadingTextUtf8);
            std::string tok;
            while (ws >> tok) ++words;
        }
        std::ostringstream oss;
        oss << "Documento: " << st->doc.Title() << "\r\n"
            << "Palabras: " << words << "  |  Caracteres: " << st->cachedReadingTextUtf8.size()
            << "  |  Resaltados: " << hls.size() << "\r\n\r\n"
            << "Esquema de encabezados (" << outline.size() << "):\r\n";
        for (const auto& h : outline) {
            oss << std::string(static_cast<std::size_t>((std::max)(1, h.level)) * 2u, ' ')
                << "- " << h.titleUtf8 << " (L" << (h.lineIndex0 + 1) << ")\r\n";
        }
        if (outline.empty()) oss << "  (Sin encabezados Markdown # en el documento)\r\n";
        GuiDialogs::ShowReportDialog(st->hwndMain, L"Esquema y Contador de Palabras", Utf8ToWide(oss.str()));
        st->statusBannerUtf8 = "Esquema: " + std::to_string(outline.size()) + " encabezados, " + std::to_string(words) + " palabras";
        break;
    }
    case CMD_DB_EDITOR_MGR: {
        if (IsDocumentLockedForEdit(st)) break;
        if (ClosureDialogs::ShowDatabaseEditorDialog(st->hwndMain, st->activeDatabase, st->knowledgeVault, st->automations, st->statusBannerUtf8)) {
            st->dbPanelVisible = true;
            st->doc.BumpRevision();
            PersistStudioProfileNow(st);
        }
        break;
    }
    case CMD_DB_SUBMIT_FORM: {
        if (IsDocumentLockedForEdit(st)) break;
        if (st->activeDatabase.Columns().empty()) ExecuteToolbarCommand(st, CMD_INSERT_STRUCTURED_DB);
        if (ClosureDialogs::ShowDatabaseFormDialog(st->hwndMain, st->activeDatabase, st->statusBannerUtf8)) {
            st->dbPanelVisible = true;
            st->doc.BumpRevision();
        }
        break;
    }
    case CMD_DB_ACTION_BUTTON: {
        if (IsDocumentLockedForEdit(st)) break;
        if (st->activeDatabase.Records().empty()) {
            st->statusBannerUtf8 = "No hay registros en la Base de Datos para ejecutar el bot\xC3\xB3n de acci\xC3\xB3n";
            break;
        }
        if (st->automations.Rules().empty()) {
            AutomationRule btnRule{};
            btnRule.ruleIdUtf8 = "action_btn_1";
            btnRule.nameUtf8 = "Marcar revisado";
            btnRule.trigger = AutomationTriggerKind::OnActionButtonClicked;
            btnRule.steps.push_back({ "set_property", "estado", "Completado" });
            st->automations.RegisterRule(std::move(btnRule));
        }
        const std::size_t fired = st->automations.TriggerEvent(
            AutomationTriggerKind::OnActionButtonClicked,
            st->activeDatabase,
            st->activeDatabase.Records().front().recordIdUtf8);
        st->activeDatabase.RecomputeFormulasAndRollups(&st->knowledgeVault);
        st->doc.BumpRevision();
        st->statusBannerUtf8 = "Bot\xC3\xB3n de acci\xC3\xB3n ejecutado (" + std::to_string(fired) + " regla(s) disparada(s))";
        break;
    }
    case CMD_AUDIO_PAUSE_RESUME: {
        st->audioTimelineVisible = true;
        if (st->audioSession.IsPaused()) {
            st->audioSession.ResumeRecording();
            st->statusBannerUtf8 = "Grabaci\xC3\xB3n de audio reanudada";
        } else {
            st->audioSession.PauseRecording();
            st->statusBannerUtf8 = "Grabaci\xC3\xB3n de audio en pausa";
        }
        break;
    }
    case CMD_AUDIO_SEARCH_SEEK: {
        st->audioTimelineVisible = true;
        std::wstring qW = L"";
        if (ShowTextPrompt(st->hwndMain, L"Buscar en Transcripci\u00F3n de Audio", L"Palabra o frase:", qW) && !qW.empty()) {
            const auto segs = st->audioSession.DiarizeMultiSpeakerTranscript();
            std::uint64_t matchedMs = 0;
            if (st->audioSession.SearchTranscriptAndSeek(WideToUtf8(qW), segs, &matchedMs)) {
                st->replayCursorMs = matchedMs;
                st->statusBannerUtf8 = "Audio posicionado en coincidencia (" + std::to_string(matchedMs / 1000) + " s)";
            } else {
                st->statusBannerUtf8 = "Sin coincidencias en la transcripci\xC3\xB3n actual";
            }
        }
        break;
    }
    case CMD_AUDIO_EXPORT_WAV: {
        std::wstring outWav;
        if (FeatureDialogs::PickSaveFileWin32(st->hwndMain, L"Audio WAV (*.wav)\0*.wav\0\0", L"wav", L"grabacion.wav", L"Exportar Audio WAV", outWav)) {
            std::string err;
            if (st->audioSession.ExportWavFile(WideToUtf8(outWav), &err)) {
                st->statusBannerUtf8 = "Audio exportado a archivo WAV";
            } else {
                MessageBoxW(st->hwndMain, Utf8ToWide(err).c_str(), L"Error exportando WAV", MB_ICONERROR);
            }
        }
        break;
    }
    case CMD_AUDIO_MERGE_WAV: {
        std::wstring inWav;
        if (FeatureDialogs::PickOpenFileWin32(st->hwndMain, L"Audio WAV (*.wav)\0*.wav\0\0", L"Combinar Pista WAV", inWav)) {
            AudioTimelineSession other;
            std::string err;
            if (other.LoadFromWavFile(WideToUtf8(inWav), &err) && st->audioSession.MergeWithTrack(other)) {
                st->audioTimelineVisible = true;
                st->statusBannerUtf8 = "Pista WAV combinada (" + std::to_string(st->audioSession.DurationMs() / 1000) + " s totales)";
            } else {
                MessageBoxW(st->hwndMain, Utf8ToWide(err.empty() ? "No se pudo combinar la pista." : err).c_str(), L"Combinar Audio", MB_ICONWARNING);
            }
        }
        break;
    }
    case CMD_STUDY_PROGRESS_TIMER: {
        const ULONGLONG nowTick = GetTickCount64();
        if (st->studyTimerRunning && st->lastStudyClockMs > 0 && nowTick > st->lastStudyClockMs) {
            st->uiPrefs.totalStudySeconds += (nowTick - st->lastStudyClockMs) / 1000ull;
        }
        st->studyTimerRunning = !st->studyTimerRunning;
        st->lastStudyClockMs = st->studyTimerRunning ? nowTick : 0ull;
        const std::uint64_t nowSec = static_cast<std::uint64_t>(std::time(nullptr));
        const auto prog = GroundedStudyAiAssistant::ComputeStudyProgress(st->uiPrefs.totalStudySeconds / 60ull, st->activeDeck);
        const std::size_t dueCnt = StudySetManager::CountDueCards(st->activeDeck, nowSec);
        PersistStudioProfileNow(st);
        std::ostringstream oss;
        oss << "Cron\xC3\xB3metro de estudio: " << (st->studyTimerRunning ? "ACTIVO" : "PAUSADO") << "\n"
            << "Tiempo acumulado: " << prog.totalStudyMinutes << " min (" << (st->uiPrefs.totalStudySeconds % 60ull) << " s)\n"
            << "Tarjetas dominadas: " << prog.masteredCards << " / " << prog.totalCards
            << " (" << static_cast<int>(prog.completionRatio * 100.0) << "%)\n"
            << "Pendientes hoy (SM-2): " << dueCnt;
        MessageBoxW(st->hwndMain, Utf8ToWide(oss.str()).c_str(), L"Progreso de Estudio y Cron\u00F3metro", MB_ICONINFORMATION);
        st->statusBannerUtf8 = std::string("Cron\xC3\xB3metro ") + (st->studyTimerRunning ? "activo" : "pausado") +
            " (" + std::to_string(prog.totalStudyMinutes) + " min, " + std::to_string(prog.masteredCards) + "/" + std::to_string(prog.totalCards) + " dominadas)";
        SyncDynamicTimers(st);
        break;
    }
    case CMD_IMPORT_STUDY_DECK: {
        std::wstring inPath;
        if (FeatureDialogs::PickOpenFileWin32(st->hwndMain,
                L"Tarjetas CSV / TSV (*.csv;*.tsv)\0*.csv;*.tsv\0\0", L"Importar Tarjetas de Estudio", inPath)) {
            std::ifstream ifs(inPath, std::ios::binary);
            const std::string raw((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
            const char delim = (GetFileExtLower(inPath) == L".tsv") ? '\t' : ',';
            const StudyDeck imp = UniversalFormatsInterop::ImportStudyDeckFromDelimited(raw, delim, st->doc.Title());
            for (const auto& c : imp.cards) st->activeDeck.cards.push_back(c);
            st->doc.BumpRevision();
            st->statusBannerUtf8 = "Tarjetas importadas: " + std::to_string(imp.cards.size()) + " (total mazo: " + std::to_string(st->activeDeck.cards.size()) + ")";
        }
        break;
    }
    case CMD_LAYERS_MANAGER: {
        if (IsDocumentLockedForEdit(st)) break;
        if (ClosureDialogs::ShowLayersManagerDialog(st->hwndMain, st->doc, st->statusBannerUtf8)) {
            st->doc.BumpRevision();
        }
        break;
    }
    case CMD_PDF_ANNOTATIONS_MGR: {
        int jumpPage0 = -1;
        if (ClosureDialogs::ShowPdfAnnotationsAndBookmarksDialog(
                st->hwndMain, st->doc, st->cmdStack, st->flexcilOverlay, st->activePageIndex, jumpPage0, st->statusBannerUtf8)) {
            st->doc.BumpRevision();
        }
        if (jumpPage0 >= 0 && static_cast<std::size_t>(jumpPage0) < st->doc.Pages().size()) {
            st->doc.SetMode(DocumentMode::PaginatedPdf);
            CenterCameraOnPage(st, static_cast<std::size_t>(jumpPage0));
        }
        break;
    }
    case CMD_PDF_SCROLL_DIRECTION: {
        const auto nextDir = (st->flexcilOverlay.ScrollDirection() == PdfScrollDirection::Vertical)
            ? PdfScrollDirection::Horizontal
            : PdfScrollDirection::Vertical;
        st->flexcilOverlay.SetScrollDirection(nextDir);
        st->statusBannerUtf8 = (nextDir == PdfScrollDirection::Horizontal)
            ? "Desplazamiento PDF: Horizontal"
            : "Desplazamiento PDF: Vertical";
        break;
    }
    case CMD_STYLUS_DOUBLE_TAP_ERASER: {
        st->floatingInkToolbar.eraserActive = (st->activeTool == ToolKind::Eraser);
        if (st->activeTool == ToolKind::Highlighter) {
            st->floatingInkToolbar.activePen = InkPenStyle::Highlighter;
        } else if (st->activeTool == ToolKind::Pen) {
            st->floatingInkToolbar.activePen = st->penStyle;
        }
        SmartScriptReflowEngine::HandleStylusDoubleTapToggle(st->floatingInkToolbar);
        if (st->floatingInkToolbar.eraserActive) {
            st->activeTool = ToolKind::Eraser;
        } else {
            st->activeTool = (st->floatingInkToolbar.activePen == InkPenStyle::Highlighter)
                ? ToolKind::Highlighter : ToolKind::Pen;
        }
        st->statusBannerUtf8 = st->floatingInkToolbar.eraserActive
            ? "Doble toque: Borrador activo"
            : (st->activeTool == ToolKind::Highlighter ? "Doble toque: Resaltador activo" : "Doble toque: L\xC3\xA1piz activo");
        break;
    }
    case CMD_INK_WORD_SPACE_GESTURE: {
        if (IsDocumentLockedForEdit(st)) break;
        const std::vector<InkPoint> splitStroke = {
            { 160.0, 60.0, 0.7f, 0, 0, 1 }, { 160.0, 220.0, 0.7f, 0, 0, 2 }
        };
        const bool ok = SmartScriptReflowEngine::ApplyWordJoinOrSplitSpaceGesture(st->doc, st->cmdStack, CurrentTarget(st), splitStroke);
        st->statusBannerUtf8 = ok
            ? "Espaciado entre palabras manuscritas ajustado"
            : "Escriba al menos dos trazos manuscritos para ajustar espaciado";
        break;
    }
    case CMD_IMPORT_XLSX: {
        std::wstring inPath;
        if (FeatureDialogs::PickOpenFileWin32(st->hwndMain, L"Libro Excel (*.xlsx)\0*.xlsx\0\0", L"Importar Hoja de C\u00E1lculo Excel", inPath)) {
            std::string err;
            if (DocStudioApp::ImportFromXlsxFile(WideToUtf8(inPath), st->doc, &err)) {
                st->cmdStack.Clear();
                st->pageCache.InvalidateAll(++st->asyncGen);
                CenterCameraOnPage(st, 0);
                st->statusBannerUtf8 = "Hoja Excel (.xlsx) importada (" + std::to_string(st->doc.Pages().size()) + " p\xC3\xA1gina(s))";
            } else {
                MessageBoxW(st->hwndMain, Utf8ToWide(err).c_str(), L"Error importando Excel", MB_ICONERROR);
            }
        }
        break;
    }
    case CMD_EXPORT_XLSX: {
        std::wstring outPath;
        if (FeatureDialogs::PickSaveFileWin32(st->hwndMain, L"Libro Excel (*.xlsx)\0*.xlsx\0\0", L"xlsx", L"cuaderno.xlsx", L"Exportar a Excel (.xlsx)", outPath)) {
            std::string err;
            if (DocStudioApp::ExportToXlsxFile(st->doc, WideToUtf8(outPath), &err)) {
                st->statusBannerUtf8 = "Documento exportado a Excel (.xlsx)";
            } else {
                MessageBoxW(st->hwndMain, Utf8ToWide(err).c_str(), L"Error exportando Excel", MB_ICONERROR);
            }
        }
        break;
    }
    case CMD_EXPORT_CSV: {
        std::wstring outPath;
        if (FeatureDialogs::PickSaveFileWin32(st->hwndMain, L"CSV (*.csv)\0*.csv\0\0", L"csv", L"cuaderno.csv", L"Exportar a CSV", outPath)) {
            std::string err;
            if (DocStudioApp::ExportToCsvFile(st->doc, WideToUtf8(outPath), &err)) {
                st->statusBannerUtf8 = "Tablas y texto exportados a CSV";
            } else {
                MessageBoxW(st->hwndMain, Utf8ToWide(err).c_str(), L"Error exportando CSV", MB_ICONERROR);
            }
        }
        break;
    }
    case CMD_IMPORT_NOTION_PAGE: {
        std::wstring reference;
        if (!ShowTextPrompt(st->hwndMain, L"Guardar p\u00E1gina de Notion", L"Enlace o ID de p\u00E1gina",
                reference)) break;
        std::wstring savePath;
        if (!FeatureDialogs::PickSaveFileWin32(st->hwndMain, L"CuadernU (*.cudoc)\0*.cudoc\0\0",
                L"cudoc", L"Notion.cudoc", L"Guardar p\u00E1gina como cuaderno", savePath)) break;
        std::wstring token;
        if (!ShowTextPrompt(st->hwndMain, L"Conexi\u00F3n con Notion", L"Clave de la conexi\u00F3n de lectura",
                token, nullptr, nullptr, false, true)) break;
        std::string markdown, error;
        const bool fetched = NotionMarkdown::FetchPage(WideToUtf8(reference), token, markdown, error);
        SecureZeroMemory(token.data(), token.size() * sizeof(wchar_t));
        if (!fetched) {
            MessageBoxW(st->hwndMain, Utf8ToWide(error).c_str(), L"Lectura de Notion", MB_OK | MB_ICONWARNING);
            break;
        }
        DocumentModel imported;
        if (DocStudioApp::ImportFromMarkdownText(markdown, "Notion", imported) &&
            CudocStorage::SaveToFile(savePath, imported, &error)) {
            st->statusBannerUtf8 = "P\xC3\xA1gina de Notion guardada como cuaderno";
        } else {
            MessageBoxW(st->hwndMain, Utf8ToWide(error).c_str(), L"Guardar p\u00E1gina de Notion",
                MB_OK | MB_ICONWARNING);
        }
        break;
    }
    case CMD_IMPORT_MARKDOWN: {
        std::wstring inPath;
        if (FeatureDialogs::PickOpenFileWin32(st->hwndMain, L"Markdown (*.md)\0*.md\0\0", L"Importar Markdown (.md)", inPath)) {
            std::string err;
            if (DocStudioApp::ImportFromMarkdownFile(WideToUtf8(inPath), st->doc, &err)) {
                st->cmdStack.Clear();
                st->pageCache.InvalidateAll(++st->asyncGen);
                CenterCameraOnPage(st, 0);
                st->statusBannerUtf8 = "Documento Markdown (.md) importado";
            } else {
                MessageBoxW(st->hwndMain, Utf8ToWide(err).c_str(), L"Error importando Markdown", MB_ICONERROR);
            }
        }
        break;
    }
    case CMD_EXPORT_MARKDOWN: {
        std::wstring outPath;
        if (FeatureDialogs::PickSaveFileWin32(st->hwndMain, L"Markdown (*.md)\0*.md\0\0", L"md", L"documento.md", L"Exportar a Markdown (.md)", outPath)) {
            RebuildReadingViewText(st);
            const RichBlockDocument rbd = RichBlockDocument::FromMarkdown(st->cachedReadingTextUtf8);
            std::string md = rbd.ToMarkdown();
            const auto hls = rbd.ExtractHighlights();
            if (!hls.empty()) {
                md += "\n\n## Resaltados Extraidos\n";
                for (const auto& h : hls) md += "- " + h.highlightedTextUtf8 + "\n";
            }
            std::ofstream ofs(outPath, std::ios::binary | std::ios::trunc);
            ofs.write(md.data(), static_cast<std::streamsize>(md.size()));
            st->statusBannerUtf8 = "Exportado a Markdown (" + std::to_string(hls.size()) + " resaltados)";
        }
        break;
    }
    case CMD_IMPORT_ONENOTE_HTML: {
        std::wstring inPath;
        if (FeatureDialogs::PickOpenFileWin32(st->hwndMain, L"HTML (*.html;*.htm)\0*.html;*.htm\0\0", L"Importar HTML / OneNote HTML", inPath)) {
            std::ifstream ifs(inPath, std::ios::binary);
            const std::string html((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
            std::string err;
            if (UniversalFormatsInterop::ImportPageFromOneNoteGraphHtml(html, st->doc, &err)) {
                st->cmdStack.Clear();
                st->pageCache.InvalidateAll(++st->asyncGen);
                CenterCameraOnPage(st, 0);
                st->statusBannerUtf8 = "P\xC3\xA1gina HTML / OneNote importada";
            } else {
                MessageBoxW(st->hwndMain, Utf8ToWide(err).c_str(), L"Error importando HTML", MB_ICONERROR);
            }
        }
        break;
    }
    case CMD_EXPORT_DXF: {
        std::wstring outPath;
        if (FeatureDialogs::PickSaveFileWin32(st->hwndMain, L"AutoCAD DXF (*.dxf)\0*.dxf\0\0", L"dxf", L"plano.dxf", L"Exportar Geometr\u00EDa CAD (.dxf)", outPath)) {
            std::string err;
            if (DocStudioApp::ExportToDxfFile(st->doc, WideToUtf8(outPath), "1:1", &err)) {
                st->statusBannerUtf8 = "Geometr\xC3\xAD""a exportada a AutoCAD DXF";
            } else {
                MessageBoxW(st->hwndMain, Utf8ToWide(err).c_str(), L"Error exportando DXF", MB_ICONERROR);
            }
        }
        break;
    }
    case CMD_SCAN_RECTIFY_TO_PDF: {
        if (IsDocumentLockedForEdit(st)) break;
        std::wstring inImg;
        if (FeatureDialogs::PickOpenFileWin32(st->hwndMain,
                L"Imagen de Escaneo (*.png;*.jpg;*.jpeg;*.bmp)\0*.png;*.jpg;*.jpeg;*.bmp\0\0",
                L"Seleccionar Fotografia de Documento", inImg)) {
            std::vector<std::uint8_t> png;
            int w = 0, h = 0;
            std::string err;
            if (ClosureDialogs::RectifyScanFileToPngBytes(inImg, png, w, h, &err)) {
                AnnotationObject img;
                img.kind = ObjectKind::Image;
                img.layerId = st->doc.ActiveLayerId();
                img.pngBytes = std::move(png);
                img.imagePixelW = w;
                img.imagePixelH = h;
                img.bounds = { 48.0, 48.0, 460.0, 460.0 * static_cast<double>(h) / (std::max)(1, w) };
                st->cmdStack.Execute(st->doc, std::make_unique<AddObjectCommand>(CurrentTarget(st), std::move(img)));
                st->statusBannerUtf8 = "Escaneo rectificado con homograf\xC3\xAD""a y mejora de contraste (" + std::to_string(w) + "x" + std::to_string(h) + ")";
            } else {
                MessageBoxW(st->hwndMain, Utf8ToWide(err).c_str(), L"Rectificar Escaneo", MB_ICONWARNING);
            }
        }
        break;
    }
    case CMD_GLOBAL_SCREEN_CAPTURE: {
        if (IsDocumentLockedForEdit(st)) break;
        ShowWindow(st->hwndMain, SW_MINIMIZE);
        Sleep(220);
        std::vector<std::uint8_t> png;
        int w = 0, h = 0;
        const bool ok = ClosureDialogs::CaptureDesktopScreenPngBytes(png, w, h);
        ShowWindow(st->hwndMain, SW_RESTORE);
        SetForegroundWindow(st->hwndMain);
        if (ok && !png.empty()) {
            double x = 60.0, y = 60.0;
            NextCardPlacement(st, x, y);
            AnnotationObject img;
            img.kind = ObjectKind::Image;
            img.layerId = st->doc.ActiveLayerId();
            img.pngBytes = std::move(png);
            img.imagePixelW = w;
            img.imagePixelH = h;
            const double dw = 480.0;
            const double dh = dw * static_cast<double>(h) / (std::max)(1, w);
            img.bounds = { x, y, dw, dh };
            st->cmdStack.Execute(st->doc, std::make_unique<AddObjectCommand>(CurrentTarget(st), std::move(img)));
            st->statusBannerUtf8 = "Captura de pantalla insertada (" + std::to_string(w) + "x" + std::to_string(h) + ")";
        } else {
            st->statusBannerUtf8 = "No se pudo capturar la pantalla del escritorio";
        }
        break;
    }
    case CMD_AUTO_SYNC_WATCHER: {
        if (st->uiPrefs.autoSyncEnabled && st->uiPrefs.autoSyncEncrypted && st->autoSyncPassphraseUtf8.empty()) {
            std::wstring passW;
            if (ShowTextPrompt(st->hwndMain, L"Reanudar sincronizaci\u00F3n cifrada",
                    L"Introduzca la frase de cifrado", passW, nullptr, nullptr, false, true) && !passW.empty()) {
                SelectiveSyncFilter filter{};
                filter.encryptPassphraseUtf8 = WideToUtf8(passW);
                const auto rep = LocalFirstSyncEngine::SynchronizeDirectories(
                    StudioProfileStore::DefaultProfileRootDir(),
                    Utf8ToWide(st->uiPrefs.autoSyncFolderUtf8), FolderSyncMode::MergeLossless, filter);
                st->statusBannerUtf8 = rep.diagnosticUtf8;
                if (rep.ok) st->autoSyncPassphraseUtf8 = std::move(filter.encryptPassphraseUtf8);
            }
        } else if (st->uiPrefs.autoSyncEnabled) {
            st->uiPrefs.autoSyncEnabled = false;
            st->autoSyncPassphraseUtf8.clear();
            PersistStudioProfileNow(st);
            st->statusBannerUtf8 = "Auto-sincronizaci\xC3\xB3n por carpeta desactivada";
        } else {
            std::wstring syncDir;
            if (FeatureDialogs::PickFolderWin32(st->hwndMain, L"Seleccionar Carpeta de Auto-Sincronizaci\u00F3n", syncDir)) {
                std::wstring passW;
                if (!ShowTextPrompt(st->hwndMain, L"Cifrado de carpeta sincronizada",
                        L"Frase de cifrado opcional", passW, nullptr, nullptr, false, true)) break;
                PersistStudioProfileNow(st);
                SelectiveSyncFilter flt{};
                flt.encryptPassphraseUtf8 = WideToUtf8(passW);
                const auto rep = LocalFirstSyncEngine::SynchronizeDirectories(
                    StudioProfileStore::DefaultProfileRootDir(), syncDir, FolderSyncMode::MergeLossless, flt);
                st->statusBannerUtf8 = rep.diagnosticUtf8;
                if (rep.ok) {
                    st->uiPrefs.autoSyncFolderUtf8 = WideToUtf8(syncDir);
                    st->uiPrefs.autoSyncEncrypted = !passW.empty();
                    st->autoSyncPassphraseUtf8 = std::move(flt.encryptPassphraseUtf8);
                    st->uiPrefs.autoSyncEnabled = true;
                    PersistStudioProfileNow(st);
                }
            }
        }
        SyncDynamicTimers(st);
        break;
    }
    case CMD_EXPORT_KEYMAP_LOAD_THEME: {
        std::wstring outKm;
        if (FeatureDialogs::PickSaveFileWin32(st->hwndMain, L"Atajos JSON (*.json)\0*.json\0\0", L"json", L"atajos_cuadernu.json", L"Exportar Atajos (Cancelar = Cargar Tema)", outKm)) {
            if (st->keymapProfile.ExportToFile(WideToUtf8(outKm))) {
                st->statusBannerUtf8 = "Perfil de atajos exportado a JSON";
            }
        } else {
            std::wstring inTheme;
            if (FeatureDialogs::PickOpenFileWin32(st->hwndMain, L"Perfil de Tema (*.json)\0*.json\0\0", L"Cargar Perfil de Tema (.json)", inTheme)) {
                ThemeProfile prof{};
                std::string err;
                if (ThemeProfileRegistry::LoadProfileFromFile(inTheme, prof, &err)) {
                    st->uiPrefs.themeProfileIdUtf8 = prof.idUtf8;
                    if (!prof.cssSnippetUtf8.empty()) st->uiPrefs.customCssSnippetUtf8 = prof.cssSnippetUtf8;
                    PersistStudioProfileNow(st);
                    st->statusBannerUtf8 = "Perfil de tema cargado: " + prof.displayNameUtf8;
                }
            }
        }
        break;
    }
    case CMD_INSERT_VIDEO_CLIP: {
        if (IsDocumentLockedForEdit(st)) break;
        std::wstring inVid;
        if (FeatureDialogs::PickOpenFileWin32(st->hwndMain,
                L"Video (*.mp4;*.mkv;*.wmv;*.avi;*.webm)\0*.mp4;*.mkv;*.wmv;*.avi;*.webm\0\0",
                L"Insertar Video Reproducible", inVid)) {
            RasterImageBgra32 posterBgra;
            std::vector<std::uint8_t> posterPng;
            std::uint64_t durMs = 0;
            int vw = 640, vh = 360;
            std::string vErr;
            const bool extracted = ExtractVideoPosterAndMetadata(inVid, posterBgra, posterPng, durMs, vw, vh, &vErr);

            std::string vKey;
            std::error_code ec;
            const auto fsz = std::filesystem::file_size(std::filesystem::path(inVid), ec);
            if (!ec && fsz > 0 && fsz <= 16ull * 1024ull * 1024ull) {
                std::ifstream ifs(inVid, std::ios::binary);
                if (ifs.is_open()) {
                    std::vector<std::uint8_t> vbytes(static_cast<std::size_t>(fsz));
                    ifs.read(reinterpret_cast<char*>(vbytes.data()), static_cast<std::streamsize>(fsz));
                    vKey = st->doc.RegisterAsset(vbytes);
                }
            }
            const std::string fname = WideToUtf8(std::filesystem::path(inVid).filename().wstring());
            double x = 80.0, y = 80.0;
            NextCardPlacement(st, x, y);
            const double aspect = (vw > 0 && vh > 0) ? (static_cast<double>(vh) / static_cast<double>(vw)) : 0.5625;
            const double dw = 360.0;
            const double dh = std::clamp(dw * aspect, 168.0, 320.0);

            AnnotationObject card{};
            card.kind = ObjectKind::VideoClip;
            card.layerId = st->doc.ActiveLayerId();
            card.bounds = { x, y, dw, dh };
            card.captionUtf8 = fname;
            card.videoSourcePathUtf8 = WideToUtf8(inVid);
            card.videoAssetKey = vKey;
            card.videoDurationMs = durMs;
            card.videoPosterPngBytes = std::move(posterPng);
            card.imagePixelW = vw;
            card.imagePixelH = vh;
            const ObjectTarget tgt = CurrentTarget(st);
            st->cmdStack.Execute(st->doc, std::make_unique<AddObjectCommand>(tgt, std::move(card)));
            const std::uint64_t newId = AppActions::LastInsertedId(st->doc, tgt);
            if (newId != 0) {
                st->selectedObjectId = newId;
                st->selectedIsCanvas = tgt.isCanvas;
                st->selectedPageIndex = tgt.pageIndex;
            }
            AppendWalMutation(st, "add_video_clip");
            st->statusBannerUtf8 = extracted
                ? ("Video insertado: " + fname + " (" + std::to_string(durMs / 1000) + " s" + (vKey.empty() ? ", vinculado" : ", incrustado") + ") \xE2\x80\x94 doble clic para reproducir")
                : ("Video insertado: " + fname + " (sin p\xC3\xB3ster: " + vErr + ")");
        }
        break;
    }
    case CMD_A11Y_CENTER: {
        if (ClosureDialogs::ShowAccessibilityCenterDialog(st->hwndMain, st->uiPrefs.accessibility, st->speechSynth)) {
            RebuildScaledUiFonts(st);
            PersistStudioProfileNow(st);
            LayoutMainChildren(st);
            st->statusBannerUtf8 = std::string("Accesibilidad actualizada — Papel: ") +
                AccessibilityEngine::PaperTintLabelUtf8(st->uiPrefs.accessibility.paperTint);
        }
        break;
    }
    case CMD_A11Y_TTS_SPEAK: {
        const std::string textToSpeak = AccessibilityEngine::ExtractReadableSpeechText(st->doc, st->activePageIndex, st->selectedObjectId);
        if (textToSpeak.empty()) {
            st->statusBannerUtf8 = "No hay texto ni f\xC3\xB3rmulas en la vista actual para leer en voz alta";
        } else {
            st->speechSynth.SetRate(st->uiPrefs.accessibility.ttsRate);
            st->speechSynth.SetVolume(st->uiPrefs.accessibility.ttsVolume);
            std::string ttsErr;
            if (st->speechSynth.SpeakAsync(textToSpeak, &ttsErr)) {
                st->statusBannerUtf8 = "Leyendo en voz alta...";
            } else {
                st->statusBannerUtf8 = ttsErr;
            }
        }
        break;
    }
    case CMD_A11Y_TTS_STOP: {
        st->speechSynth.Stop();
        st->statusBannerUtf8 = "Lectura en voz alta detenida";
        break;
    }
    case CMD_A11Y_READING_RULER: {
        st->uiPrefs.accessibility.readingRulerEnabled = !st->uiPrefs.accessibility.readingRulerEnabled;
        PersistStudioProfileNow(st);
        st->statusBannerUtf8 = st->uiPrefs.accessibility.readingRulerEnabled
            ? "Regla de lectura enfocada ACTIVADA (mueva el cursor verticalmente)"
            : "Regla de lectura enfocada desactivada";
        break;
    }
    case CMD_A11Y_DYSLEXIA_MODE: {
        st->uiPrefs.accessibility.dyslexiaFriendlyMode = !st->uiPrefs.accessibility.dyslexiaFriendlyMode;
        PersistStudioProfileNow(st);
        st->statusBannerUtf8 = st->uiPrefs.accessibility.dyslexiaFriendlyMode
            ? "Modo lectura amigable para dislexia ACTIVADO (Verdana 1.48x)"
            : "Modo lectura amigable desactivado";
        break;
    }
    case CMD_A11Y_CYCLE_TINT: {
        const int nextTint = (static_cast<int>(st->uiPrefs.accessibility.paperTint) + 1) % 5;
        st->uiPrefs.accessibility.paperTint = static_cast<PaperTintPreset>(nextTint);
        PersistStudioProfileNow(st);
        st->statusBannerUtf8 = std::string("Tinte de papel: ") +
            AccessibilityEngine::PaperTintLabelUtf8(st->uiPrefs.accessibility.paperTint);
        break;
    }
    case CMD_A11Y_CYCLE_COLORBLIND: {
        const int nextCb = (static_cast<int>(st->uiPrefs.accessibility.colorBlindMode) + 1) % 4;
        st->uiPrefs.accessibility.colorBlindMode = static_cast<ColorBlindPaletteMode>(nextCb);
        PersistStudioProfileNow(st);
        st->statusBannerUtf8 = std::string("Paleta de color: ") +
            AccessibilityEngine::ColorBlindModeLabelUtf8(st->uiPrefs.accessibility.colorBlindMode);
        break;
    }
    case CMD_TUTOR_WHITEBOARD_OPEN: {
        if (st->examModeLocked) {
            st->statusBannerUtf8 = "Bloqueado en Modo Examen";
            break;
        }
        std::string tutorErr;
        const AiProviderVault* vPtr = st->aiVault.IsEnabled() ? &st->aiVault : nullptr;
        const bool ok = st->tutorPanel.OpenOrFocus(
            st->hwndMain,
            st->glassSettings,
            vPtr,
            [st](const std::string& beatsJsonArrayUtf8) -> Tutor::TutorBakeReport {
                Tutor::TutorBakeReport rep;
                if (IsDocumentLockedForEdit(st)) {
                    rep.summaryUtf8 = "El documento est\xC3\xA1 bloqueado para edici\xC3\xB3n.";
                    return rep;
                }
                Tutor::TutorSessionStateMachine sm;
                sm.Reset("baked_from_panel");
                try {
                    const auto arr = nlohmann::json::parse(beatsJsonArrayUtf8);
                    if (arr.is_array()) {
                        for (const auto& item : arr) {
                            Tutor::TutorBeat b;
                            Tutor::TutorValidationResult vr;
                            if (Tutor::ParseAndValidateTutorBeat(item.dump(), b, vr) && vr.ok) {
                                sm.ApplyBeat(b);
                            }
                        }
                    }
                } catch (...) {}
                double bx = 80.0, by = 80.0;
                NextCardPlacement(st, bx, by);
                rep = Tutor::BakeTutorSessionToDocument(st->doc, st->cmdStack, CurrentTarget(st), sm, bx, by);
                if (rep.ok) {
                    if (st->hwndViewport && IsWindow(st->hwndViewport)) {
                        InvalidateRect(st->hwndViewport, nullptr, FALSE);
                    }
                    if (st->hwndMain && IsWindow(st->hwndMain)) {
                        InvalidateRect(st->hwndMain, nullptr, FALSE);
                    }
                }
                return rep;
            },
            [st](const std::string& statusUtf8) {
                if (!statusUtf8.empty()) {
                    st->statusBannerUtf8 = statusUtf8;
                    if (st->hwndMain && IsWindow(st->hwndMain)) {
                        InvalidateRect(st->hwndMain, nullptr, FALSE);
                    }
                }
            },
            &tutorErr);
        if (!ok) {
            st->statusBannerUtf8 = tutorErr.empty()
                ? "No se pudo abrir la Pizarra Tutor Audiovisual"
                : tutorErr;
            MessageBoxW(
                st->hwndMain,
                Utf8ToWide(st->statusBannerUtf8).c_str(),
                L"CuadernU \u00B7 Pizarra Tutor Audiovisual",
                MB_ICONWARNING | MB_OK);
        }
        break;
    }
    case CMD_STUDY_TUTOR_STEP: {
        std::string insertMd;
        const AiProviderVault* vPtr = st->aiVault.IsEnabled() ? &st->aiVault : nullptr;
        if (ClosureDialogs::ShowGuidedTutorDialog(st->hwndMain, st->doc, vPtr, &st->speechSynth, insertMd) &&
            !insertMd.empty() && !IsDocumentLockedForEdit(st)) {
            double x = 80.0, y = 80.0;
            NextCardPlacement(st, x, y);
            AnnotationObject tb;
            tb.kind = ObjectKind::TextBox;
            tb.layerId = st->doc.ActiveLayerId();
            tb.bounds = { x, y, 440.0, 210.0 };
            tb.captionUtf8 = "Tutor Paso a Paso";
            tb.textUtf8 = insertMd;
            st->cmdStack.Execute(st->doc, std::make_unique<AddObjectCommand>(CurrentTarget(st), std::move(tb)));
            st->statusBannerUtf8 = "Gu\xC3\xAD""a del Tutor insertada en el cuaderno";
        }
        break;
    }
    case CMD_STUDY_GEN_FLASHCARDS_AI: {
        st->statusBannerUtf8 = "Generando tarjetas de estudio en segundo plano...";
        std::vector<std::uint8_t> docSnapBytes;
        std::string serErr;
        CudocStorage::SerializeToBytes(st->doc, docSnapBytes, &serErr);
        const bool useAi = st->aiVault.IsEnabled();
        HWND hwndTarget = st->hwndMain;
        st->parity.Sesion().trabajos.Enviar(
            "Generar tarjetas SM-2", "ia",
            [st, hwndTarget, docSnapBytes = std::move(docSnapBytes), useAi](const CuadernU::Core::ContextoEjecucionTrabajo& jctx) -> CuadernU::Core::ResultadoTrabajo {
                if (jctx.Cancelado()) return { false, true, "Cancelado", "", {} };
                DocumentModel docSnap;
                std::string loadErr;
                if (!docSnapBytes.empty()) {
                    CudocStorage::DeserializeFromBytes(docSnapBytes.data(), docSnapBytes.size(), docSnap, &loadErr);
                }
                bool usedAi = false;
                const AiProviderVault* vPtr = useAi ? &st->aiVault : nullptr;
                const auto generated = StudyAssistantTools::GenerateSmartFlashcards(docSnap, 8, vPtr, &usedAi);
                if (jctx.Cancelado()) return { false, true, "Cancelado", "", {} };
                PostUiJobCallback(hwndTarget, [st, generated, usedAi]() {
                    if (generated.empty()) {
                        st->statusBannerUtf8 = "Agregue apuntes, definiciones o f\xC3\xB3rmulas para generar tarjetas SM-2";
                        InvalidateViews(st);
                        return;
                    }
                    std::size_t addedToDeck = 0;
                    for (const auto& fc : generated) {
                        bool dup = false;
                        for (const auto& ex : st->activeDeck.cards) {
                            if (ex.questionUtf8 == fc.questionUtf8) { dup = true; break; }
                        }
                        if (!dup) { st->activeDeck.cards.push_back(fc); ++addedToDeck; }
                    }
                    if (!IsDocumentLockedForEdit(st)) {
                        double x = 80.0, y = 80.0;
                        NextCardPlacement(st, x, y);
                        StudyAssistantTools::InsertPracticeStudyTapes(st->doc, st->cmdStack, CurrentTarget(st), generated, x, y);
                    }
                    st->doc.BumpRevision();
                    st->statusBannerUtf8 = std::to_string(generated.size()) + " tarjeta(s) de pr\xC3\xA1""ctica generadas (" +
                        std::to_string(addedToDeck) + " nuevas en SM-2" + (usedAi ? ", IA)" : ", Local)");
                    InvalidateViews(st);
                });
                return { true, false, "Tarjetas generadas", "", { { "cantidad", generated.size() } } };
            });
        break;
    }
    case CMD_STUDY_CONCEPT_MAP: {
        if (IsDocumentLockedForEdit(st)) break;
        std::wstring topicW = Utf8ToWide(st->doc.Title().empty() ? "Tema Central" : st->doc.Title());
        if (!ShowTextPrompt(st->hwndMain, L"Generador de Mapa Conceptual", L"Tema central del esquema:", topicW) || topicW.empty()) break;
        if (st->doc.Mode() != DocumentMode::InfiniteCanvas) {
            st->doc.SetMode(DocumentMode::InfiniteCanvas);
            LayoutMainChildren(st);
        }
        HCURSOR oldC = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
        const AiProviderVault* vPtr = st->aiVault.IsEnabled() ? &st->aiVault : nullptr;
        const auto mapRes = StudyAssistantTools::GenerateConceptMapInDocument(
            st->doc, st->cmdStack, ObjectTarget{ true, 0 }, WideToUtf8(topicW), vPtr, 120.0, 100.0);
        SetCursor(oldC);
        if (mapRes.ok) {
            CenterCameraOnWorldRect(st, { 100.0, 80.0, 780.0, 420.0 });
            st->statusBannerUtf8 = mapRes.summaryUtf8;
        }
        break;
    }
    case CMD_STUDY_FORMULA_GLOSSARY: {
        if (IsDocumentLockedForEdit(st)) break;
        const auto sheet = StudyAssistantTools::BuildFormulaSheetAndGlossary(st->doc, &st->knowledgeVault);
        if (StudyAssistantTools::AppendFormulaSheetPage(st->doc, st->cmdStack, sheet)) {
            if (st->doc.Mode() == DocumentMode::PaginatedPdf && !st->doc.Pages().empty()) {
                st->doc.RebuildLayout();
                CenterCameraOnPage(st, st->doc.Pages().size() - 1);
            }
            st->statusBannerUtf8 = "Hoja de F\xC3\xB3rmulas (" + std::to_string(sheet.formulaCount) +
                ") y Glosario (" + std::to_string(sheet.glossaryCount) + ") compilados";
        }
        break;
    }
    case CMD_STUDY_POMODORO: {
        if (ClosureDialogs::ShowPomodoroDialog(st->hwndMain, st->pomodoro)) {
            if (st->pomodoro.running && !st->pomodoro.paused && st->pomodoro.autoEnableFocusMode && !st->pomodoro.inBreakPhase) {
                st->focusMode = true;
                LayoutMainChildren(st);
            }
            st->statusBannerUtf8 = "Pomodoro: " + st->pomodoro.FormatHudBadgeUtf8();
            SyncDynamicTimers(st);
        }
        break;
    }
    case CMD_AUTO_EXTRACT_TASKS_ICS: {
        const auto rep = StudyAssistantTools::ExtractTasksAndDeadlines(st->doc, &st->knowledgeVault, &st->activeDatabase);
        if (rep.extracted.empty()) {
            st->statusBannerUtf8 = "No se detectaron tareas (- [ ], TODO:, Entrega:, Examen:) en el cuaderno";
            break;
        }
        st->dbPanelVisible = true;
        st->doc.BumpRevision();
        st->statusBannerUtf8 = "Tareas extra\xC3\xAD""das: " + std::to_string(rep.extracted.size()) +
            " (" + std::to_string(rep.insertedIntoDatabaseCount) + " nuevas en BD)";
        std::wstring icsPath;
        if (FeatureDialogs::PickSaveFileWin32(st->hwndMain, L"Calendario iCalendar (*.ics)\0*.ics\0\0", L"ics",
                L"entregas_cuadernu.ics", L"Exportar Tareas y Entregas a Calendario (.ics) [Cancelar = Solo BD]", icsPath)) {
            std::ofstream ofs(icsPath, std::ios::binary | std::ios::trunc);
            ofs.write(rep.icsCalendarUtf8.data(), static_cast<std::streamsize>(rep.icsCalendarUtf8.size()));
            st->statusBannerUtf8 += " + .ics exportado";
        }
        break;
    }
    case CMD_AUTO_POST_LECTURE: {
        if (IsDocumentLockedForEdit(st)) break;
        HCURSOR oldC = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
        double x = 80.0, y = 80.0;
        NextCardPlacement(st, x, y);
        const AiProviderVault* vPtr = st->aiVault.IsEnabled() ? &st->aiVault : nullptr;
        const auto rep = StudyAssistantTools::RunPostLectureAutomation(
            st->doc, st->cmdStack, CurrentTarget(st), st->audioSession, st->activeDatabase, vPtr, x, y);
        SetCursor(oldC);
        st->statusBannerUtf8 = rep.statusNoteUtf8;
        break;
    }
    case CMD_STUDY_BIBLIOGRAPHY_CITE: {
        std::string citeText;
        if (ClosureDialogs::ShowBibliographyCitationDialog(st->hwndMain, st->doc, &st->flexcilOverlay, citeText) &&
            !citeText.empty() && !IsDocumentLockedForEdit(st)) {
            double x = 80.0, y = 80.0;
            NextCardPlacement(st, x, y);
            AnnotationObject tb;
            tb.kind = ObjectKind::TextBox;
            tb.layerId = st->doc.ActiveLayerId();
            tb.bounds = { x, y, 420.0, 110.0 };
            tb.captionUtf8 = "Referencia Bibliogr\xC3\xA1""fica";
            tb.textUtf8 = citeText;
            st->cmdStack.Execute(st->doc, std::make_unique<AddObjectCommand>(CurrentTarget(st), std::move(tb)));
            st->statusBannerUtf8 = "Referencia bibliogr\xC3\xA1""fica insertada";
        }
        break;
    }
    case CMD_INSERT_LINK_CARD: {
        if (IsDocumentLockedForEdit(st)) break;
        // El diálogo se abre vacío: antes traía un enlace de ejemplo (Desmos) que entraba al cuaderno
        // si se daba Aceptar (regla 13). El propio diálogo exige título y una dirección segura.
        ClosureDialogs::LinkCardInput inp{};
        if (ClosureDialogs::ShowInsertLinkCardDialog(st->hwndMain, st->doc.Pages().size(), inp)) {
            double x = 80.0, y = 80.0;
            NextCardPlacement(st, x, y);
            AnnotationObject card{};
            card.kind = ObjectKind::LinkCard;
            card.layerId = st->doc.ActiveLayerId();
            card.bounds = { x, y, 310.0, 82.0 };
            card.linkTitleUtf8 = inp.titleUtf8;
            card.linkUrlUtf8 = inp.urlUtf8;
            card.linkDescriptionUtf8 = inp.descriptionUtf8;
            card.linkTargetPageIndex = inp.targetPageIndex0;
            const ObjectTarget tgt = CurrentTarget(st);
            st->cmdStack.Execute(st->doc, std::make_unique<AddObjectCommand>(tgt, std::move(card)));
            const std::uint64_t newId = AppActions::LastInsertedId(st->doc, tgt);
            if (newId != 0) {
                st->selectedObjectId = newId;
                st->selectedIsCanvas = tgt.isCanvas;
                st->selectedPageIndex = tgt.pageIndex;
            }
            AppendWalMutation(st, "add_link_card");
            st->statusBannerUtf8 = (inp.targetPageIndex0 >= 0)
                ? ("Enlace interno a p\xC3\xA1gina " + std::to_string(inp.targetPageIndex0 + 1) + " insertado")
                : ("Enlace web insertado: " + ExtractUrlDomainUtf8(inp.urlUtf8));
        }
        break;
    }
    case CMD_INSERT_GIF: {
        if (IsDocumentLockedForEdit(st)) break;
        std::wstring gifPath;
        if (FeatureDialogs::PickOpenFileWin32(st->hwndMain,
                L"GIF animado (*.gif)\0*.gif\0Todas las im\u00E1genes (*.gif;*.png;*.webp)\0*.gif;*.png;*.webp\0\0",
                L"Insertar GIF Animado", gifPath)) {
            OpenDocumentFile(st, gifPath);
            AppendWalMutation(st, "add_gif");
        }
        break;
    }
    case CMD_INSERT_HTML_EMBED: {
        if (IsDocumentLockedForEdit(st)) break;
        ClosureDialogs::HtmlEmbedInput inp{};
        if (ClosureDialogs::ShowInsertHtmlEmbedDialog(st->hwndMain, inp)) {
            std::string htmlSrc = inp.htmlSourceUtf8;
            std::string htmlUrl = inp.urlUtf8;
            // If user picked a local .html file, load its UTF-8 content inline so .cudoc stays self-contained
            if (!htmlUrl.empty() && !IsSafeExternalLinkUrl(htmlUrl)) {
                std::ifstream ifs(Utf8ToWide(htmlUrl), std::ios::binary);
                if (ifs.is_open()) {
                    htmlSrc.assign((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
                    htmlUrl.clear();
                }
            }
            double x = 80.0, y = 80.0;
            NextCardPlacement(st, x, y);
            AnnotationObject blk{};
            blk.kind = ObjectKind::HtmlEmbed;
            blk.layerId = st->doc.ActiveLayerId();
            blk.bounds = { x, y, 420.0, 260.0 };
            blk.htmlTitleUtf8 = inp.titleUtf8;
            blk.htmlSourceUtf8 = std::move(htmlSrc);
            blk.htmlUrlUtf8 = std::move(htmlUrl);
            blk.htmlAllowNetwork = inp.allowNetwork;
            blk.htmlInteractive = false;
            const ObjectTarget tgt = CurrentTarget(st);
            st->cmdStack.Execute(st->doc, std::make_unique<AddObjectCommand>(tgt, std::move(blk)));
            const std::uint64_t newId = AppActions::LastInsertedId(st->doc, tgt);
            if (newId != 0) {
                st->selectedObjectId = newId;
                st->selectedIsCanvas = tgt.isCanvas;
                st->selectedPageIndex = tgt.pageIndex;
            }
            AppendWalMutation(st, "add_html_embed");
            st->statusBannerUtf8 = "Bloque HTML insertado: " + inp.titleUtf8 + " (doble clic para interactuar en vivo)";
        }
        break;
    }
    case CMD_TOGGLE_GPU_ACCEL: {
        const bool nextHw = !st->renderer.IsHardwareAccelerationEnabled();
        st->uiPrefs.hardwareGpuAcceleration = nextHw;
        st->renderer.SetHardwareAcceleration(nextHw);
        SyncVitralCompositorHwMode(st, nextHw);
        PersistStudioProfileNow(st);
        st->statusBannerUtf8 = nextHw
            ? (st->vitralCompositor.IsDirectCompositionActive()
                ? "Modo de gr\xC3\xA1""ficos: Vitral GPU + DirectComposition activo"
                : "Modo de gr\xC3\xA1""ficos: Acelerado por GPU (opcional)")
            : "Modo de gr\xC3\xA1""ficos: Renderizado por software (D2D)";
        break;
    }
    case CMD_TOGGLE_CALC_PANEL: {
        const auto actor = CuadernU::Core::IdentidadAgente::UsuarioLocal(true);
        CuadernU::Core::ContextoComando ctx{ st->parity.Sesion(), &st->parity.Ajustes(), actor };
        const auto res = st->parity.Comandos().Ejecutar("calculadora.alternar", ctx, nlohmann::json::object());
        st->statusBannerUtf8 = res.mensaje;
        LayoutMainChildren(st);
        if (st->hwndCalcPanel && IsWindowVisible(st->hwndCalcPanel)) {
            InvalidateRect(st->hwndCalcPanel, nullptr, FALSE);
        }
        InvalidateViews(st);
        break;
    }
    case CMD_CALC_SELECT_570LAX:
    case CMD_CALC_SELECT_570VN:
    case CMD_CALC_SELECT_CG50:
    case CMD_CALC_SELECT_991CW: {
        static const char* kModelNames[4] = { "fx-570LA X", "fx-570VN PLUS", "fx-CG50", "fx-991CW" };
        const int idx = std::clamp(static_cast<int>(id) - static_cast<int>(CMD_CALC_SELECT_570LAX), 0, 3);
        const auto actor = CuadernU::Core::IdentidadAgente::UsuarioLocal(true);
        CuadernU::Core::ContextoComando ctx{ st->parity.Sesion(), &st->parity.Ajustes(), actor };
        if (!st->parity.Sesion().calcQuickPanel.IsVisible()) {
            st->parity.Sesion().calcQuickPanel.Show();
        }
        const auto res = st->parity.Comandos().Ejecutar("calculadora.elegir_modelo", ctx,
            nlohmann::json{ { "modelo", kModelNames[idx] } });
        st->statusBannerUtf8 = res.mensaje;
        LayoutMainChildren(st);
        if (st->hwndCalcPanel && IsWindowVisible(st->hwndCalcPanel)) {
            InvalidateRect(st->hwndCalcPanel, nullptr, FALSE);
        }
        InvalidateViews(st);
        break;
    }
    case CMD_CALC_PASTE_2D: {
        const auto& slot = st->parity.Sesion().calcQuickPanel.ActiveSlot();
        if (slot.lastResultUtf8.empty() && !slot.currentInputUtf8.empty()) {
            st->parity.Sesion().calcQuickPanel.EvaluateExpression(slot.currentInputUtf8);
        }
        double px = 80.0, py = 96.0;
        NextCardPlacement(st, px, py);
        const std::uint64_t oid = st->parity.Sesion().calcQuickPanel.PasteResult2DToDocument(
            st->doc, st->cmdStack, CurrentTarget(st), { px, py });
        st->statusBannerUtf8 = (oid != 0)
            ? "Resultado 2D pegado desde la calculadora"
            : "Calcula una expresi\xC3\xB3n primero para pegar en la p\xC3\xA1gina";
        UpdateWindowTitle(st);
        InvalidateViews(st);
        break;
    }
    case CMD_CALC_EMBED_CARD: {
        const auto& slot = st->parity.Sesion().calcQuickPanel.ActiveSlot();
        if (slot.lastResultUtf8.empty() && !slot.currentInputUtf8.empty()) {
            st->parity.Sesion().calcQuickPanel.EvaluateExpression(slot.currentInputUtf8);
        }
        double px = 80.0, py = 96.0;
        NextCardPlacement(st, px, py);
        const std::uint64_t oid = st->parity.Sesion().calcQuickPanel.EmbedLiveCalcCardToDocument(
            st->doc, st->cmdStack, CurrentTarget(st), { px, py, 340.0, 170.0 });
        st->statusBannerUtf8 = (oid != 0)
            ? "Tarjeta de c\xC3\xA1lculo insertada en la p\xC3\xA1gina"
            : "No se pudo insertar tarjeta de c\xC3\xA1lculo";
        UpdateWindowTitle(st);
        InvalidateViews(st);
        break;
    }
    case CMD_QUICK_PHOTO_TRAY: {
        RunQuickPhotoTrayDialog(st);
        break;
    }
    case CMD_QUICK_CAMERA_LAUNCH: {
        ShellExecuteW(st->hwndMain, L"open", L"ms-camera:", nullptr, nullptr, SW_SHOWNORMAL);
        st->statusBannerUtf8 = "C\xC3\xA1mara de Windows abierta; usa Fotos (Alt+F) para insertar la captura al instante";
        InvalidateStatusOnly(st);
        break;
    }
    case CMD_MEDIA_PLAY_PAUSE: {
        const ObjectTarget tgt{ st->selectedIsCanvas, st->selectedPageIndex };
        AnnotationObject* obj = (st->selectedObjectId != 0)
            ? CanvasManip::FindObjectMut(st->doc, tgt, st->selectedObjectId) : nullptr;
        if (!obj) {
            st->statusBannerUtf8 = "Seleccione primero un video o GIF animado";
            break;
        }
        if (obj->kind == ObjectKind::VideoClip) {
            if (st->videoPlayer.IsPlaying() && st->videoPlayer.ActiveObjectId() == obj->id) {
                obj->videoPositionMs = st->videoPlayer.CurrentPositionMs();
                st->videoPlayer.Pause();
                st->statusBannerUtf8 = "Video en pausa (decodificador liberado \xC2\xB7 0% CPU/GPU)";
            } else {
                const std::wstring vPath = ResolveVideoPathOnDisk(st, *obj);
                std::string vErr;
                if (!vPath.empty() && st->videoPlayer.Start(
                        obj->id, vPath, obj->videoPositionMs, obj->videoPlaybackRate, obj->videoMuted, obj->videoLoop, &vErr)) {
                    if (obj->videoDurationMs == 0) obj->videoDurationMs = st->videoPlayer.DurationMs();
                    st->statusBannerUtf8 = "Reproduciendo video: " + obj->captionUtf8;
                } else {
                    st->statusBannerUtf8 = "No se pudo reproducir el video: " + (vErr.empty() ? "archivo no encontrado" : vErr);
                }
            }
            SyncDynamicTimers(st);
        } else if (IsAnimatedGifObject(st->doc, *obj)) {
            obj->gifPaused = !obj->gifPaused;
            st->statusBannerUtf8 = obj->gifPaused ? "GIF animado pausado (0% CPU)" : "GIF animado reanudado";
            SyncDynamicTimers(st);
        } else if (obj->kind == ObjectKind::AudioClip) {
            ExecuteToolbarCommand(st, CMD_REPLAY_TOGGLE);
            return;
        }
        break;
    }
    case CMD_HTML_FREEZE_RESUME: {
        const ObjectTarget tgt{ st->selectedIsCanvas, st->selectedPageIndex };
        AnnotationObject* obj = (st->selectedObjectId != 0)
            ? CanvasManip::FindObjectMut(st->doc, tgt, st->selectedObjectId) : nullptr;
        if (!obj || obj->kind != ObjectKind::HtmlEmbed) {
            st->statusBannerUtf8 = "Seleccione primero un bloque HTML animado";
            break;
        }
        if (st->activeHtmlObjectId == obj->id) {
            // Freeze block: capture crisp PNG snapshot and suspend host!
            const std::uint64_t freezeId = obj->id;
            const bool isCanvas = tgt.isCanvas;
            const std::size_t pgIdx = tgt.pageIndex;
            HWND mainH = st->hwndMain;
            obj->htmlInteractive = false;
            st->activeHtmlObjectId = 0;
            st->htmlHost.CaptureSnapshotAndSuspend(freezeId, [mainH, freezeId, isCanvas, pgIdx](std::uint64_t, std::vector<std::uint8_t> png) {
                if (png.empty() || !IsWindow(mainH)) return;
                auto* payload = new HtmlSnapshotPayload{ freezeId, isCanvas, pgIdx, std::move(png) };
                if (!PostMessageW(mainH, WM_APP_HTML_SNAPSHOT_READY, 0, reinterpret_cast<LPARAM>(payload))) {
                    delete payload;
                }
            });
            st->statusBannerUtf8 = "HTML congelado en miniatura PNG (suspendido \xC2\xB7 ~0% CPU)";
        } else {
            if (st->activeHtmlObjectId != 0) {
                st->htmlHost.DeactivateBlock(st->activeHtmlObjectId);
                st->activeHtmlObjectId = 0;
            }
            // Renderizado nativo sin WebView2 (cero procesos Chromium)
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
            HWND mainH = st->hwndMain;
            const bool ok = st->htmlHost.ActivateBlock(
                st->hwndViewport, obj->id, bnd, obj->htmlSourceUtf8, obj->htmlUrlUtf8, obj->htmlAllowNetwork,
                [mainH](std::uint64_t, bool ready) {
                    if (ready && IsWindow(mainH)) PostMessageW(mainH, WM_APP_ASYNC_PAGE_READY, 0, 0);
                });
            if (ok) {
                st->activeHtmlObjectId = obj->id;
                st->activeHtmlTarget = tgt;
                obj->htmlInteractive = true;
                st->statusBannerUtf8 = "HTML interactivo activo (clic en barra superior o Ctrl+K -> Congelar HTML para suspender)";
            } else {
                st->statusBannerUtf8 = "No se pudo iniciar la vista HTML interactiva";
            }
        }
        break;
    }
    case CMD_MEDIA_CAPTURE_FRAME: {
        if (IsDocumentLockedForEdit(st)) break;
        std::vector<std::uint8_t> png;
        int cw = 360, ch = 220;
        if (st->videoPlayer.IsPlaying() && st->videoPlayer.CaptureCurrentFramePng(png) && !png.empty()) {
            cw = st->videoPlayer.CurrentFrameBgra().width;
            ch = st->videoPlayer.CurrentFrameBgra().height;
        } else if (st->selectedObjectId != 0) {
            if (const auto* o = CanvasManip::FindObjectConst(st->doc, ObjectTarget{ st->selectedIsCanvas, st->selectedPageIndex }, st->selectedObjectId)) {
                if (o->kind == ObjectKind::VideoClip && !o->videoPosterPngBytes.empty()) {
                    png = o->videoPosterPngBytes;
                    cw = (o->imagePixelW > 0) ? o->imagePixelW : 360;
                    ch = (o->imagePixelH > 0) ? o->imagePixelH : 220;
                } else if (o->kind == ObjectKind::HtmlEmbed && !o->htmlSnapshotPngBytes.empty()) {
                    png = o->htmlSnapshotPngBytes;
                }
            }
        }
        if (png.empty()) {
            st->statusBannerUtf8 = "No hay fotograma activo disponible para capturar";
            break;
        }
        double x = 80.0, y = 80.0;
        NextCardPlacement(st, x, y);
        AnnotationObject snap{};
        snap.kind = ObjectKind::Image;
        snap.layerId = st->doc.ActiveLayerId();
        snap.pngBytes = std::move(png);
        snap.imagePixelW = cw;
        snap.imagePixelH = ch;
        snap.captionUtf8 = "Fotograma capturado";
        const double dw = 340.0;
        const double dh = dw * static_cast<double>((std::max)(1, ch)) / static_cast<double>((std::max)(1, cw));
        snap.bounds = { x, y, dw, dh };
        st->cmdStack.Execute(st->doc, std::make_unique<AddObjectCommand>(CurrentTarget(st), std::move(snap)));
        AppendWalMutation(st, "capture_media_frame");
        st->statusBannerUtf8 = "Fotograma capturado como imagen anotable (" + std::to_string(cw) + "x" + std::to_string(ch) + ")";
        break;
    }
    case CMD_MEDIA_TRIM_MEMORY: {
        st->videoPlayer.Pause();
        if (st->activeHtmlObjectId != 0) {
            st->htmlHost.SuspendAll();
            st->activeHtmlObjectId = 0;
        }
        TrimApplicationMemoryNow(st, true);
        SyncDynamicTimers(st);
        PROCESS_MEMORY_COUNTERS pmc{};
        std::string ramTxt;
        if (GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc))) {
            const double mb = static_cast<double>(pmc.WorkingSetSize) / (1024.0 * 1024.0);
            char mbBuf[48]{};
            std::snprintf(mbBuf, sizeof(mbBuf), " (RAM activa: %.1f MB)", mb);
            ramTxt = mbBuf;
        }
        st->statusBannerUtf8 = "Cach\xC3\xA9 y RAM liberados correctamente" + ramTxt;
        break;
    }
    case CMD_GEMINI_NOTEBOOK_HUB: {
#ifdef DOC_STUDIO_HAS_GEMINI_NOTEBOOK
        if (!st->gnStoreLoaded) {
            st->gnStore.LoadAll(nullptr);
            st->gnStoreLoaded = true;
        }
        bool reqAiStudy = false;
        GeminiNotebookUi::ShowGeminiNotebookHubDialog(
            st->hwndMain, st->gnStore, &st->doc, st->statusBannerUtf8, &reqAiStudy);
        if (reqAiStudy) {
            ExecuteToolbarCommand(st, CMD_GROUNDED_AI_CITATIONS);
            return;
        }
#else
        st->statusBannerUtf8 = "El modulo opcional Gemini Notebook no esta habilitado en esta compilacion";
#endif
        break;
    }
    case CMD_GEMINI_NOTEBOOK_CONNECT: {
#ifdef DOC_STUDIO_HAS_GEMINI_NOTEBOOK
        if (!st->gnStoreLoaded) {
            st->gnStore.LoadAll(nullptr);
            st->gnStoreLoaded = true;
        }
        if (GeminiNotebookUi::ShowGeminiNotebookConnectDialog(st->hwndMain, st->gnStore)) {
            st->statusBannerUtf8 = st->gnStore.Tokens().HasAnyCredential()
                ? "Cuenta personal de Google configurada para Gemini Notebook"
                : "Sesion de Gemini Notebook actualizada";
        }
#endif
        break;
    }
    case CMD_GEMINI_NOTEBOOK_SYNC_TEC: {
#ifdef DOC_STUDIO_HAS_GEMINI_NOTEBOOK
        ExecuteToolbarCommand(st, CMD_GEMINI_NOTEBOOK_HUB);
        return;
#endif
        break;
    }
    case CMD_GEMINI_NOTEBOOK_SEND_DOC: {
#ifdef DOC_STUDIO_HAS_GEMINI_NOTEBOOK
        if (!st->gnStoreLoaded) {
            st->gnStore.LoadAll(nullptr);
            st->gnStoreLoaded = true;
        }
        const std::string md = GeminiNotebook::ExportDocumentToSyncMarkdown(st->doc);
        GeminiNotebook::AcademicMaterialCandidate cand{};
        cand.inputKind = GeminiNotebook::SourceInputKind::InlineTextOrMarkdown;
        cand.displayNameUtf8 = (st->doc.Title().empty() ? "Cuaderno" : st->doc.Title()) + ".md";
        cand.inlineMarkdownUtf8 = md;
        cand.inlineMimeTypeUtf8 = "text/markdown";
        const std::string nbKey = "doc:" + (st->doc.Title().empty() ? "actual" : st->doc.Title());
        const auto plan = st->gnStore.ComputeIncrementalSyncPlan(
            nbKey, st->doc.Title().empty() ? "Cuaderno CuadernU" : st->doc.Title(), { cand });
        if (st->gnStore.Tokens().HasAnyCredential()) {
            GeminiNotebook::GeminiNotebookRestClient client(st->gnStore);
            const auto sum = client.ExecuteSyncPlan(plan);
            st->statusBannerUtf8 = sum.ok
                ? ("Cuaderno sincronizado con Gemini Notebook (" + std::to_string(sum.uploadedCount + sum.versionedCount) + " nueva, " + std::to_string(sum.skippedCount) + " sin cambios)")
                : ("Gemini Notebook: " + sum.errorUtf8);
        } else {
            GeminiNotebookUi::ShowGeminiNotebookHubDialog(st->hwndMain, st->gnStore, &st->doc, st->statusBannerUtf8);
        }
#endif
        break;
    }
    case CMD_GEMINI_NOTEBOOK_SEND_URL: {
#ifdef DOC_STUDIO_HAS_GEMINI_NOTEBOOK
        if (!st->gnStoreLoaded) {
            st->gnStore.LoadAll(nullptr);
            st->gnStoreLoaded = true;
        }
        std::string urlToSend = st->lastContextInlineUrlUtf8;
        if (urlToSend.empty() && st->selectedObjectId != 0) {
            const ObjectTarget selTgt{ st->selectedIsCanvas, st->selectedPageIndex };
            if (const auto* selObj = CanvasManip::FindObjectConst(st->doc, selTgt, st->selectedObjectId)) {
                if (selObj->kind == ObjectKind::LinkCard) {
                    urlToSend = selObj->linkUrlUtf8;
                } else if (selObj->kind == ObjectKind::TextBox) {
                    const auto urls = ExtractSafeInlineUrls(selObj->textUtf8);
                    if (!urls.empty()) urlToSend = urls.front().normalizedUrlUtf8;
                }
            }
        }
        if (!IsSafeExternalLinkUrl(urlToSend)) {
            st->statusBannerUtf8 = "Selecciona primero una tarjeta de enlace o un texto con enlace valido";
            break;
        }
        GeminiNotebook::AcademicMaterialCandidate cand{};
        cand.sourceUrlUtf8 = urlToSend;
        cand.inputKind = IsYouTubeUrlUtf8(urlToSend)
            ? GeminiNotebook::SourceInputKind::YouTubeUrl : GeminiNotebook::SourceInputKind::WebUrl;
        cand.displayNameUtf8 = ExtractUrlDomainUtf8(urlToSend);
        const std::string nbKey = "doc:" + (st->doc.Title().empty() ? "actual" : st->doc.Title());
        const auto plan = st->gnStore.ComputeIncrementalSyncPlan(
            nbKey, st->doc.Title().empty() ? "Cuaderno CuadernU" : st->doc.Title(), { cand });
        if (st->gnStore.Tokens().HasAnyCredential()) {
            GeminiNotebook::GeminiNotebookRestClient client(st->gnStore);
            const auto sum = client.ExecuteSyncPlan(plan);
            st->statusBannerUtf8 = sum.ok
                ? ("Enlace enviado a Gemini Notebook: " + cand.displayNameUtf8)
                : ("Gemini Notebook: " + sum.errorUtf8);
        } else {
            GeminiNotebook::LocalNotebookMapping nm{};
            nm.localKeyUtf8 = nbKey;
            nm.displayNameUtf8 = st->doc.Title().empty() ? "Cuaderno CuadernU" : st->doc.Title();
            nm.webUrlUtf8 = "https://notebooklm.google.com/";
            st->gnStore.UpsertNotebookMapping(nm);
            const auto pre = GeminiNotebook::ValidateSourceForUpload(cand, st->gnStore.Config(), true);
            if (pre.ok) {
                GeminiNotebook::LocalSyncSourceEntry e{};
                e.localIdUtf8 = nbKey + ":" + pre.sha256Hex.substr(0, 16);
                e.notebookKeyUtf8 = nbKey;
                e.displayNameUtf8 = cand.displayNameUtf8;
                e.inputKind = cand.inputKind;
                e.sourceUrlUtf8 = cand.sourceUrlUtf8;
                e.mimeTypeUtf8 = pre.detectedMimeTypeUtf8;
                e.sha256Hex = pre.sha256Hex;
                e.state = GeminiNotebook::SyncSourceState::LocalOnly;
                st->gnStore.UpsertSourceEntry(e);
                st->gnStore.SaveManifest(nullptr);
            }
            st->statusBannerUtf8 = "Enlace guardado en inventario local de Gemini Notebook (" + cand.displayNameUtf8 + ")";
        }
#endif
        break;
    }
    case CMD_GEMINI_NOTEBOOK_MCP_CONFIG: {
#ifdef DOC_STUDIO_HAS_GEMINI_NOTEBOOK
        if (!st->gnStoreLoaded) {
            st->gnStore.LoadAll(nullptr);
            st->gnStoreLoaded = true;
        }
        GeminiNotebookUi::ShowGeminiNotebookMcpConfigDialog(st->hwndMain, st->gnStore.Config());
#endif
        break;
    }
    case CMD_GEMINI_NOTEBOOK_OPEN_WEB: {
#ifdef DOC_STUDIO_HAS_GEMINI_NOTEBOOK
        if (!st->gnStoreLoaded) {
            st->gnStore.LoadAll(nullptr);
            st->gnStoreLoaded = true;
        }
        std::string url = "https://notebooklm.google.com/";
        const std::string nbKey = "doc:" + (st->doc.Title().empty() ? "actual" : st->doc.Title());
        if (const auto* nb = st->gnStore.FindNotebookByLocalKey(nbKey)) {
            if (!nb->webUrlUtf8.empty()) url = nb->webUrlUtf8;
        } else if (!st->gnStore.NotebookMappings().empty() && !st->gnStore.NotebookMappings().front().webUrlUtf8.empty()) {
            url = st->gnStore.NotebookMappings().front().webUrlUtf8;
        }
        if (IsSafeExternalLinkUrl(url)) {
            ShellExecuteW(st->hwndMain, L"open", Utf8ToWide(url).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            st->statusBannerUtf8 = "Abriendo Gemini Notebook en el navegador...";
        }
#endif
        break;
    }
    case CMD_TEXTBOX_URL_TO_LINKCARD: {
        if (IsDocumentLockedForEdit(st)) break;
        std::string url = st->lastContextInlineUrlUtf8;
        DocRect anchor{ 80.0, 80.0, 320.0, 86.0 };
        if (st->selectedObjectId != 0) {
            const ObjectTarget selTgt{ st->selectedIsCanvas, st->selectedPageIndex };
            if (const auto* selObj = CanvasManip::FindObjectConst(st->doc, selTgt, st->selectedObjectId)) {
                anchor = { selObj->bounds.x, selObj->bounds.Bottom() + 14.0, 320.0, 86.0 };
                if (url.empty() && selObj->kind == ObjectKind::TextBox) {
                    const auto spans = ExtractSafeInlineUrls(selObj->textUtf8);
                    if (!spans.empty()) url = spans.front().normalizedUrlUtf8;
                }
            }
        }
        if (!IsSafeExternalLinkUrl(url)) {
            st->statusBannerUtf8 = "No se encontro un enlace seguro en el bloque de texto seleccionado";
            break;
        }
        AnnotationObject lk{};
        lk.kind = ObjectKind::LinkCard;
        lk.layerId = st->doc.ActiveLayerId();
        lk.bounds = anchor;
        lk.linkTitleUtf8 = ExtractUrlDomainUtf8(url);
        lk.linkUrlUtf8 = url;
        lk.linkDescriptionUtf8 = IsYouTubeUrlUtf8(url) ? "Video de YouTube enlazado desde texto" : "Enlace convertido desde cuadro de texto";
        lk.linkTargetPageIndex = -1;
        const ObjectTarget tgt = CurrentTarget(st);
        st->cmdStack.Execute(st->doc, std::make_unique<AddObjectCommand>(tgt, std::move(lk)));
        AppendWalMutation(st, "textbox_url_to_linkcard");
        st->statusBannerUtf8 = "Enlace convertido en tarjeta interactiva: " + ExtractUrlDomainUtf8(url);
        break;
    }
    default:
        // Red de seguridad: un comando sin caso propio en la ventana ya no se queda callado. Se ejecuta
        // en el registro único; si allí tampoco puede, el aviso lo dice.
        if (!RunSharedRegistryCommand(st, id)) {
            st->statusBannerUtf8 = "Comando " + std::to_string(id) + " sin funci\xC3\xB3n en esta ventana.";
        }
        break;
    }
    UpdateWindowTitle(st);
    InvalidateViews(st);
}

// ---------------- Hit-testing for Eraser & Selection ----------------


} // namespace DocStudio::App
