#include "session.hpp"

#include "../core/cudoc_storage.hpp"
#include "../core/utf_conv.hpp"
#include "../interop/notebook_migration_engine.hpp"
#include "../pdf/interop_openxml.hpp"
#include "../pdf/pdf_parser.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <filesystem>

namespace fs = std::filesystem;

namespace CuadernU::Core {

namespace {

std::string LowerAscii(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::wstring LowerExt(const std::wstring& path) {
    const auto dot = path.rfind(L'.');
    if (dot == std::wstring::npos) return {};
    std::wstring ext = path.substr(dot);
    for (wchar_t& c : ext) c = static_cast<wchar_t>(towlower(c));
    return ext;
}

} // namespace

std::string HerramientaActivaToString(HerramientaActiva h) {
    switch (h) {
    case HerramientaActiva::Mano:       return "mano";
    case HerramientaActiva::Lapiz:      return "lapiz";
    case HerramientaActiva::Resaltador: return "resaltador";
    case HerramientaActiva::Borrador:   return "borrador";
    case HerramientaActiva::Lazo:       return "lazo";
    case HerramientaActiva::Laser:      return "laser";
    case HerramientaActiva::Rectangulo: return "rectangulo";
    case HerramientaActiva::Flecha:     return "flecha";
    case HerramientaActiva::Texto:      return "texto";
    case HerramientaActiva::Recorte:    return "recorte";
    }
    return "lapiz";
}

HerramientaActiva ParseHerramientaActiva(const std::string& s, HerramientaActiva fallback) {
    const std::string k = LowerAscii(s);
    if (k == "mano" || k == "hand") return HerramientaActiva::Mano;
    if (k == "lapiz" || k == "pen") return HerramientaActiva::Lapiz;
    if (k == "resaltador" || k == "highlighter" || k == "hl") return HerramientaActiva::Resaltador;
    if (k == "borrador" || k == "eraser") return HerramientaActiva::Borrador;
    if (k == "lazo" || k == "lasso") return HerramientaActiva::Lazo;
    if (k == "laser") return HerramientaActiva::Laser;
    if (k == "rectangulo" || k == "rect" || k == "rectangle") return HerramientaActiva::Rectangulo;
    if (k == "flecha" || k == "arrow") return HerramientaActiva::Flecha;
    if (k == "texto" || k == "text" || k == "textbox") return HerramientaActiva::Texto;
    if (k == "recorte" || k == "crop") return HerramientaActiva::Recorte;
    return fallback;
}

std::uint64_t SesionDocumento::NowSteadyMs() {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count());
}

std::string SesionDocumento::FormatColorHex(DocStudio::DocColor c) {
    char buf[16]{};
    std::snprintf(buf, sizeof(buf), "#%02X%02X%02X%02X", c.r, c.g, c.b, c.a);
    return buf;
}

DocStudio::DocColor SesionDocumento::ParseColorHex(const std::string& s, DocStudio::DocColor fallback) {
    std::string hex = s;
    if (!hex.empty() && hex[0] == '#') hex.erase(hex.begin());
    if (hex.size() != 6 && hex.size() != 8) return fallback;
    try {
        const auto r = static_cast<std::uint8_t>(std::stoul(hex.substr(0, 2), nullptr, 16));
        const auto g = static_cast<std::uint8_t>(std::stoul(hex.substr(2, 2), nullptr, 16));
        const auto b = static_cast<std::uint8_t>(std::stoul(hex.substr(4, 2), nullptr, 16));
        const auto a = (hex.size() == 8)
            ? static_cast<std::uint8_t>(std::stoul(hex.substr(6, 2), nullptr, 16))
            : static_cast<std::uint8_t>(255u);
        return DocStudio::DocColor::RGBA(r, g, b, a);
    } catch (...) {
        return fallback;
    }
}

SesionDocumento::SesionDocumento() {
    flexcilOverlay.SetPopupNoteVisible(false);
    flexcilOverlay.SetGestureModeActive(false);
    plumasFavoritas = {
        { "Azul tinta",     DocStudio::InkPenStyle::Fountain,    "#1A73E8FF", 2.6, 1.0 },
        { "Negro fino",     DocStudio::InkPenStyle::Ballpoint,   "#161B26FF", 1.8, 1.0 },
        { "Rojo correccion",DocStudio::InkPenStyle::Fountain,    "#DC2626FF", 2.4, 1.0 },
        { "Resaltador",     DocStudio::InkPenStyle::Highlighter, "#F5B80A64", 12.0, 0.40 }
    };
}

DocStudio::ObjectTarget SesionDocumento::CurrentTarget() const noexcept {
    if (doc.Mode() == DocStudio::DocumentMode::InfiniteCanvas) {
        return { true, 0 };
    }
    const std::size_t pg = doc.Pages().empty() ? 0u : (std::min)(activePageIndex, doc.Pages().size() - 1u);
    return { false, pg };
}

void SesionDocumento::NextCardPlacement(double& outX, double& outY) const noexcept {
    if (hasLastContextWorldPt) {
        outX = lastContextWorldPt.x;
        outY = lastContextWorldPt.y;
        return;
    }
    const auto tgt = CurrentTarget();
    const std::size_t n = tgt.isCanvas
        ? doc.CanvasObjects().size()
        : (tgt.pageIndex < doc.Pages().size() ? doc.Pages()[tgt.pageIndex].objects.size() : 0u);
    outX = 72.0 + static_cast<double>((n % 4u) * 28u);
    outY = 72.0 + static_cast<double>((n % 8u) * 32u);
}

bool SesionDocumento::IsDocumentLockedForEdit() const noexcept {
    return permissions.IsNoteLocked() || examModeLocked;
}

DocStudio::DocumentExtensionBundle SesionDocumento::BuildExtensionBundle() {
    DocStudio::DocumentExtensionBundle b{};
    b.yamlFrontmatterUtf8 = docYamlFrontmatterUtf8;
    b.properties = docProperties;
    b.aliasesUtf8 = docAliasesUtf8;
    b.tagsUtf8 = docTagsUtf8;
    b.comments = &commentThreads;
    b.database = &activeDatabase;
    b.permissions = &permissions;
    b.automations = &automations;
    b.flexcil = &flexcilOverlay;
    b.studyDeck = &activeDeck;
    b.customCssUtf8 = uiPrefs.customCssSnippetUtf8;
    b.activeDbViewKind = activeDbViewCycle;
    return b;
}

void SesionDocumento::PackExtensionsToDoc() {
    auto b = BuildExtensionBundle();
    DocStudio::StudioProfileStore::PackExtensionsIntoDocument(doc, b);
}

void SesionDocumento::UnpackExtensionsFromDoc() {
    auto b = BuildExtensionBundle();
    DocStudio::StudioProfileStore::UnpackExtensionsFromDocument(doc, b);
    docYamlFrontmatterUtf8 = std::move(b.yamlFrontmatterUtf8);
    docProperties = std::move(b.properties);
    docAliasesUtf8 = std::move(b.aliasesUtf8);
    docTagsUtf8 = std::move(b.tagsUtf8);
    if (!b.customCssUtf8.empty()) uiPrefs.customCssSnippetUtf8 = b.customCssUtf8;
    activeDbViewCycle = std::clamp(b.activeDbViewKind, 0, 8);
}

bool SesionDocumento::AbrirArchivoHeadless(const std::wstring& path, std::string* outErr) {
    if (path.empty()) {
        if (outErr) *outErr = "Ruta de archivo vacia.";
        return false;
    }
    const std::wstring ext = LowerExt(path);
    const std::string pathUtf8 = DocStudio::WideToUtf8(path);

    if (ext == L".cudoc") {
        bool usedBak = false;
        std::string err;
        std::size_t replayed = 0;
        const std::wstring walPath = path + L"-wal";
        bool ok = false;
        std::error_code ec;
        if (fs::exists(fs::path(walPath), ec)) {
            ok = DocStudio::CudocWal::RecoverDocument(path, walPath, doc, &replayed, &err);
        }
        if (!ok) {
            ok = DocStudio::CudocStorage::LoadFromFileWithRecovery(path, doc, &usedBak, &err);
        }
        if (!ok) {
            if (outErr) *outErr = err;
            return false;
        }
        cmdStack.Clear();
        currentDocPath = path;
        UnpackExtensionsFromDoc();
        activePageIndex = 0;
        selectedObjectId = 0;
        lassoSelectedIds.clear();
        if (replayed == 0) cmdStack.MarkClean(doc);
        statusBannerUtf8 = (replayed > 0)
            ? ("Recuperado con WAL (" + std::to_string(replayed) + " deltas)")
            : (usedBak ? "Recuperado desde respaldo .bak" : ".cudoc cargado");
    } else if (ext == L".pdf") {
        DocStudio::PdfDocument pdf;
        std::string err;
        if (!pdf.LoadFromFile(path, &err) || !pdf.PopulateDocumentModel(doc, pathUtf8, &err)) {
            if (outErr) *outErr = err;
            return false;
        }
        cmdStack.Clear();
        cmdStack.MarkClean(doc);
        currentDocPath.clear();
        activePdfSourcePathUtf8 = pathUtf8;
        doc.SetTitle(DocStudio::WideToUtf8(fs::path(path).stem().wstring()));
        activePageIndex = 0;
        selectedObjectId = 0;
        lassoSelectedIds.clear();
        statusBannerUtf8 = "PDF abierto: " + std::to_string(doc.Pages().size()) + " paginas";
    } else if (ext == L".docx") {
        std::string err;
        if (!DocStudio::OpenXmlInterop::ImportFromDocxFile(path, doc, &err)) {
            if (outErr) *outErr = err;
            return false;
        }
        cmdStack.Clear();
        cmdStack.MarkClean(doc);
        currentDocPath.clear();
        activePageIndex = 0;
        statusBannerUtf8 = "Word .docx importado";
    } else if (ext == L".pptx") {
        std::string err;
        if (!DocStudio::OpenXmlInterop::ImportFromPptxFile(path, doc, &err)) {
            if (outErr) *outErr = err;
            return false;
        }
        cmdStack.Clear();
        cmdStack.MarkClean(doc);
        currentDocPath.clear();
        activePageIndex = 0;
        statusBannerUtf8 = "PowerPoint .pptx importado";
    } else if (ext == L".goodnotes" || ext == L".note" || ext == L".one" || ext == L".onepkg" || ext == L".tinta") {
        DocStudio::DocumentModel migrated;
        DocStudio::Interop::MigrationResult migRes{};
        if (!DocStudio::Interop::NotebookMigrationEngine::ImportAndMigrateFile(path, migrated, migRes)) {
            if (outErr) *outErr = migRes.errorUtf8;
            return false;
        }
        doc = std::move(migrated);
        if (!migRes.primaryAudioWavBytes.empty()) {
            audioSession.LoadFromWavBytes(migRes.primaryAudioWavBytes.data(), migRes.primaryAudioWavBytes.size());
        }
        cmdStack.Clear();
        cmdStack.MarkClean(doc);
        currentDocPath.clear();
        activePageIndex = 0;
        statusBannerUtf8 = "Migrado desde " + migRes.report.formatLabelUtf8;
    } else {
        if (outErr) *outErr = "Extension no soportada: " + DocStudio::WideToUtf8(ext);
        return false;
    }

    draftDirtyPending = false;
    EmitirEvento("documento.abierto", { { "ruta", pathUtf8 }, { "titulo", doc.Title() }, { "paginas", doc.Pages().size() } });
    if (onStateChanged) onStateChanged("documento.abierto");
    return true;
}

bool SesionDocumento::GuardarDocumentoHeadless(const std::wstring& path, std::string* outErr) {
    const std::wstring target = path.empty() ? currentDocPath : path;
    if (target.empty()) {
        if (outErr) *outErr = "Ruta de guardado no especificada.";
        return false;
    }
    PackExtensionsToDoc();
    std::string err;
    if (!DocStudio::CudocStorage::SaveToFile(target, doc, &err)) {
        if (outErr) *outErr = err;
        return false;
    }
    currentDocPath = target;
    cmdStack.MarkClean(doc);
    draftDirtyPending = false;
    DescartarBorrador();
    statusBannerUtf8 = "Cuaderno guardado";
    EmitirEvento("documento.guardado", { { "ruta", DocStudio::WideToUtf8(target) }, { "titulo", doc.Title() } });
    if (onStateChanged) onStateChanged("documento.guardado");
    return true;
}

void SesionDocumento::MarcarEdicion(std::uint64_t nowSteadyMs) {
    lastEditSteadyMs = (nowSteadyMs == 0) ? NowSteadyMs() : nowSteadyMs;
    doc.SetDirty(true);
    draftDirtyPending = true;
}

bool SesionDocumento::DebeGuardarBorrador(std::uint64_t nowSteadyMs) const noexcept {
    if (!draftDirtyPending || !doc.IsDirty() || cmdStack.IsAutoSavePaused()) return false;
    const std::uint64_t now = (nowSteadyMs == 0) ? NowSteadyMs() : nowSteadyMs;
    if (now < lastEditSteadyMs) return false;
    return (now - lastEditSteadyMs) >= autosaveDebounceMs;
}

bool SesionDocumento::GuardarBorradorSiPendiente(const std::wstring& draftsDir, std::string* outErr) {
    if (!draftDirtyPending || !doc.IsDirty()) return false;
    if (draftsDir.empty()) return false;
    std::error_code ec;
    fs::create_directories(fs::path(draftsDir), ec);
    if (sessionDraftPath.empty()) {
        const std::wstring fileName = DocStudio::Utf8ToWide("borrador_" + doc.DocumentUuid() + ".cudoc");
        sessionDraftPath = (fs::path(draftsDir) / fileName).wstring();
    }
    PackExtensionsToDoc();
    const bool ok = DocStudio::CudocStorage::SaveToFile(sessionDraftPath, doc, outErr);
    if (ok) {
        lastAutosaveSteadyMs = NowSteadyMs();
        draftDirtyPending = false;
        EmitirEvento("borrador.guardado", { { "ruta", DocStudio::WideToUtf8(sessionDraftPath) } });
    }
    return ok;
}

void SesionDocumento::DescartarBorrador() {
    if (sessionDraftPath.empty()) return;
    std::error_code ec;
    fs::remove(fs::path(sessionDraftPath), ec);
    sessionDraftPath.clear();
    draftDirtyPending = false;
}

void SesionDocumento::GuardarInstantaneaPestanaActiva() {
    if (tabs.empty()) {
        PestanaDocumento t{};
        t.ruta = currentDocPath;
        t.camara = camera;
        t.titulo = doc.Title();
        PackExtensionsToDoc();
        DocStudio::CudocStorage::SerializeToBytes(doc, t.cudocSerializado);
        tabs.push_back(std::move(t));
        activeTabIdx = 0;
        return;
    }
    if (activeTabIdx >= tabs.size()) activeTabIdx = tabs.size() - 1u;
    auto& cur = tabs[activeTabIdx];
    cur.ruta = currentDocPath;
    cur.camara = camera;
    cur.titulo = doc.Title();
    PackExtensionsToDoc();
    DocStudio::CudocStorage::SerializeToBytes(doc, cur.cudocSerializado);
}

void SesionDocumento::CambiarAPestana(std::size_t idx) {
    if (tabs.empty() || idx >= tabs.size()) return;
    GuardarInstantaneaPestanaActiva();
    activeTabIdx = idx;
    const auto& dst = tabs[activeTabIdx];
    if (!dst.cudocSerializado.empty()) {
        DocStudio::DocumentModel loaded;
        if (DocStudio::CudocStorage::DeserializeFromBytes(dst.cudocSerializado.data(), dst.cudocSerializado.size(), loaded)) {
            doc = std::move(loaded);
            UnpackExtensionsFromDoc();
        }
    }
    currentDocPath = dst.ruta;
    camera = dst.camara;
    activePageIndex = 0;
    selectedObjectId = 0;
    lassoSelectedIds.clear();
    EmitirEvento("pestana.cambiada", { { "indice", activeTabIdx }, { "titulo", doc.Title() } });
    if (onStateChanged) onStateChanged("pestana.cambiada");
}

void SesionDocumento::AgregarNuevaPestana(bool notaRapida) {
    GuardarInstantaneaPestanaActiva();
    doc.ResetToBlank(notaRapida ? DocStudio::DocumentMode::InfiniteCanvas : DocStudio::DocumentMode::PaginatedPdf);
    doc.SetTitle(notaRapida ? "Nota rapida" : ("Cuaderno " + std::to_string(tabs.size() + 1u)));
    currentDocPath.clear();
    cmdStack.Clear();
    cmdStack.MarkClean(doc);
    camera = {};
    activePageIndex = 0;
    selectedObjectId = 0;
    lassoSelectedIds.clear();

    PestanaDocumento nueva{};
    nueva.ruta = currentDocPath;
    nueva.camara = camera;
    nueva.titulo = doc.Title();
    PackExtensionsToDoc();
    DocStudio::CudocStorage::SerializeToBytes(doc, nueva.cudocSerializado);
    tabs.push_back(std::move(nueva));
    activeTabIdx = tabs.size() - 1u;
    EmitirEvento("pestana.creada", { { "indice", activeTabIdx }, { "titulo", doc.Title() }, { "nota_rapida", notaRapida } });
    if (onStateChanged) onStateChanged("pestana.creada");
}

std::uint64_t SesionDocumento::EmitirEvento(const std::string& tipo, nlohmann::json datos) {
    EventoSesion ev{};
    std::vector<std::function<void(const EventoSesion&)>> cbs;
    {
        std::lock_guard<std::mutex> lk(eventosMtx_);
        ev.secuencia = nextEventoSeq_++;
        ev.timestampMs = NowSteadyMs();
        ev.tipo = tipo;
        ev.datos = std::move(datos);
        eventos_.push_back(ev);
        if (eventos_.size() > 512u) {
            eventos_.erase(eventos_.begin(), eventos_.begin() + static_cast<std::ptrdiff_t>(eventos_.size() - 512u));
        }
        for (const auto& s : suscripciones_) {
            if (!s.cb) continue;
            if (s.tipos.empty() || std::find(s.tipos.begin(), s.tipos.end(), tipo) != s.tipos.end() ||
                std::find(s.tipos.begin(), s.tipos.end(), "*") != s.tipos.end()) {
                cbs.push_back(s.cb);
            }
        }
    }
    for (const auto& cb : cbs) {
        try { cb(ev); } catch (...) {}
    }
    return ev.secuencia;
}

std::uint64_t SesionDocumento::SuscribirEventos(
    std::vector<std::string> tipos,
    std::function<void(const EventoSesion&)> cb)
{
    std::lock_guard<std::mutex> lk(eventosMtx_);
    const std::uint64_t id = nextSubId_++;
    suscripciones_.push_back({ id, std::move(tipos), std::move(cb) });
    return id;
}

bool SesionDocumento::CancelarSuscripcion(std::uint64_t subId) {
    std::lock_guard<std::mutex> lk(eventosMtx_);
    const auto oldSize = suscripciones_.size();
    suscripciones_.erase(
        std::remove_if(suscripciones_.begin(), suscripciones_.end(),
            [subId](const Suscripcion& s) { return s.id == subId; }),
        suscripciones_.end());
    return suscripciones_.size() != oldSize;
}

std::vector<EventoSesion> SesionDocumento::LeerEventosDesde(std::uint64_t desdeSecuencia, std::size_t limite) const {
    std::lock_guard<std::mutex> lk(eventosMtx_);
    std::vector<EventoSesion> out;
    for (const auto& e : eventos_) {
        if (e.secuencia >= desdeSecuencia) out.push_back(e);
    }
    if (limite > 0 && out.size() > limite) {
        out.erase(out.begin(), out.end() - static_cast<std::ptrdiff_t>(limite));
    }
    return out;
}

nlohmann::json SesionDocumento::DescribirEstadoJson() const {
    const auto tgt = CurrentTarget();
    const std::size_t objCount = tgt.isCanvas
        ? doc.CanvasObjects().size()
        : (tgt.pageIndex < doc.Pages().size() ? doc.Pages()[tgt.pageIndex].objects.size() : 0u);

    nlohmann::json layersArr = nlohmann::json::array();
    for (const auto& l : doc.Layers()) {
        layersArr.push_back({
            { "id", l.id },
            { "nombre", l.nameUtf8 },
            { "visible", l.visible },
            { "bloqueada", l.locked },
            { "exportable", l.includeInExport },
            { "opacidad", l.opacity },
            { "activa", l.id == doc.ActiveLayerId() }
        });
    }

    return nlohmann::json{
        { "documento", {
            { "titulo", doc.Title() },
            { "uuid", doc.DocumentUuid() },
            { "ruta", DocStudio::WideToUtf8(currentDocPath) },
            { "modo", doc.Mode() == DocStudio::DocumentMode::InfiniteCanvas ? "lienzo" : "paginado" },
            { "paginas", doc.Pages().size() },
            { "pagina_activa", activePageIndex },
            { "objetos_en_objetivo", objCount },
            { "objetos_lienzo", doc.CanvasObjects().size() },
            { "modificado", doc.IsDirty() },
            { "doble_pagina", doc.DoublePageSpread() },
            { "revision", doc.Revision() },
            { "bloqueado_edicion", IsDocumentLockedForEdit() }
        } },
        { "camara", {
            { "zoom", camera.zoom },
            { "pan_x", camera.panX },
            { "pan_y", camera.panY }
        } },
        { "herramienta", {
            { "activa", HerramientaActivaToString(herramientaActiva) },
            { "color_hex", FormatColorHex(penColor) },
            { "grosor", penWidth },
            { "opacidad", penOpacity },
            { "estabilizacion", penStabilization },
            { "estilo", static_cast<int>(penStyle) },
            { "formas_al_mantener", snapShapes },
            { "tachar_para_borrar", scribbleEraseEnabled },
            { "ajustar_cuadricula", snapToGrid },
            { "borrador_parcial", eraserActionMode == DocStudio::EraserActionMode::PartialPixel },
            { "filtro_borrador", static_cast<int>(eraserFilterMode) }
        } },
        { "seleccion", {
            { "objeto_id", selectedObjectId },
            { "en_lienzo", selectedIsCanvas },
            { "pagina", selectedPageIndex },
            { "lazo_ids", lassoSelectedIds }
        } },
        { "capas", std::move(layersArr) },
        { "historial", {
            { "puede_deshacer", cmdStack.CanUndo() },
            { "puede_rehacer", cmdStack.CanRedo() },
            { "pasos_deshacer", cmdStack.UndoCount() },
            { "pasos_rehacer", cmdStack.RedoCount() },
            { "limite_deshacer", cmdStack.MaxDepth() }
        } },
        { "paneles", {
            { "barra_lateral", paneles.barraLateralVisible },
            { "inspector", paneles.inspectorVisible },
            { "pestana_inspector", paneles.pestanaInspector },
            { "busqueda", paneles.busquedaVisible },
            { "popover_apariencia", paneles.popoverAparienciaAbierto },
            { "panel_base", paneles.panelBaseVisible },
            { "panel_comentarios", paneles.panelComentariosVisible },
            { "grafo", paneles.grafoVisible },
            { "modo_lectura", paneles.modoLectura },
            { "minimapa", paneles.minimapaVisible },
            { "modo_concentracion", paneles.modoConcentracion },
            { "modo_presentador", paneles.modoPresentador },
            { "vista_dividida", paneles.vistaDividida },
            { "vista_dividida_vertical", paneles.vistaDivididaVertical }
        } },
        { "apariencia", {
            { "tema", uiPrefs.themeProfileIdUtf8 },
            { "modo", apariencia.modo },
            { "opacidad_vidrio", apariencia.opacidadVidrio },
            { "reducir_transparencia", apariencia.reducirTransparencia },
            { "aumentar_contraste", apariencia.aumentarContraste },
            { "reducir_movimiento", apariencia.reducirMovimiento }
        } },
        { "experimentales_visibles", showExperimental },
        { "trabajos_activos", trabajos.Activos() },
        { "pestanas", tabs.size() },
        { "pestana_activa", activeTabIdx },
        { "estado_barra", statusBannerUtf8 }
    };
}

} // namespace CuadernU::Core
