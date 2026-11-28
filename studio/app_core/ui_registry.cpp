#include "ui_registry.hpp"
#include "command_catalog_table.hpp"

#include "../app/studio_command_ids.hpp"
#include "../app/studio_funciones_experimentales.hpp"

#include <algorithm>
#include <sstream>

using json = nlohmann::json;

namespace CuadernU::Core {

namespace {

std::string CmdIdForLegacy(std::uint16_t legacyId) {
    for (const auto& sp : Detail::kStaticCommandSpecs) {
        if (sp.legacyCmdId == legacyId) return sp.id;
    }
    return {};
}

std::vector<std::string> SplitPath(const std::string& ruta) {
    std::vector<std::string> parts;
    std::string cur;
    for (char ch : ruta) {
        if (ch == '/' || ch == '>') {
            if (!cur.empty()) { parts.push_back(cur); cur.clear(); }
        } else {
            cur.push_back(ch);
        }
    }
    if (!cur.empty()) parts.push_back(cur);
    return parts;
}

ElementoUi MakeSep(const std::string& id) {
    ElementoUi e{};
    e.id = id;
    e.tipo = TipoElementoUi::Separador;
    return e;
}

ElementoUi MakeAct(
    const std::string& id,
    std::uint16_t legacyCmdId,
    const std::string& etiquetaEs,
    const std::string& etiquetaEn = "",
    std::function<std::string(const SesionDocumento&)> dynLabel = nullptr,
    std::function<bool(const SesionDocumento&)> checkedFn = nullptr,
    std::function<bool(const SesionDocumento&)> enabledFn = nullptr,
    std::function<bool(const SesionDocumento&)> visibleFn = nullptr)
{
    ElementoUi e{};
    e.id = id;
    e.etiquetaEs = etiquetaEs;
    e.etiquetaEn = etiquetaEn.empty() ? etiquetaEs : etiquetaEn;
    e.tipo = TipoElementoUi::Accion;
    e.commandId = CmdIdForLegacy(legacyCmdId);
    e.etiquetaDinamicaEs = std::move(dynLabel);
    e.marcado = std::move(checkedFn);
    e.habilitado = std::move(enabledFn);
    e.visible = std::move(visibleFn);
    return e;
}

ElementoUi MakeActById(
    const std::string& id,
    const std::string& commandId,
    const std::string& etiquetaEs,
    const std::string& etiquetaEn = "")
{
    ElementoUi e{};
    e.id = id;
    e.etiquetaEs = etiquetaEs;
    e.etiquetaEn = etiquetaEn.empty() ? etiquetaEs : etiquetaEn;
    e.tipo = TipoElementoUi::Accion;
    e.commandId = commandId;
    return e;
}

ElementoUi MakeSettingItem(
    const std::string& id,
    const std::string& settingKey,
    const std::string& etiquetaEs,
    const std::string& etiquetaEn = "")
{
    ElementoUi e{};
    e.id = id;
    e.etiquetaEs = etiquetaEs;
    e.etiquetaEn = etiquetaEn.empty() ? etiquetaEs : etiquetaEn;
    e.tipo = TipoElementoUi::Ajuste;
    e.settingKey = settingKey;
    return e;
}

ElementoUi MakeSubmenu(const std::string& id, const std::string& etiquetaEs, const std::string& etiquetaEn, std::vector<ElementoUi> hijos) {
    ElementoUi e{};
    e.id = id;
    e.etiquetaEs = etiquetaEs;
    e.etiquetaEn = etiquetaEn;
    e.tipo = TipoElementoUi::Submenu;
    e.hijos = std::move(hijos);
    return e;
}

ElementoUi MakeToolbarBtn(
    const std::string& id,
    std::uint16_t legacyCmdId,
    const std::string& etiquetaEs,
    int anchoPx,
    const std::string& zona,
    const std::string& icono,
    bool tieneIcono,
    bool tieneEtiqueta,
    bool acento = false,
    bool muestraColor = false,
    std::uint32_t rgb = 0)
{
    ElementoUi e{};
    e.id = id;
    e.etiquetaEs = etiquetaEs;
    e.etiquetaEn = etiquetaEs;
    e.tipo = TipoElementoUi::BotonBarra;
    e.commandId = CmdIdForLegacy(legacyCmdId);
    e.anchoPx = anchoPx;
    e.zonaBarra = zona;
    e.icono = icono;
    e.tieneIcono = tieneIcono;
    e.tieneEtiqueta = tieneEtiqueta;
    e.acento = acento;
    e.esMuestraColor = muestraColor;
    e.colorMuestraRgb = rgb;
    return e;
}

void AuditarNodo(
    const ElementoUi& nodo,
    const std::string& prefijoRuta,
    const RegistroComandos& regCmds,
    const RegistroAjustes& regAjustes,
    ResultadoAuditoriaUi& out)
{
    const std::string ruta = prefijoRuta.empty() ? nodo.id : (prefijoRuta + "/" + nodo.id);
    if (nodo.tipo == TipoElementoUi::Accion || nodo.tipo == TipoElementoUi::BotonBarra) {
        ++out.totalElementosInteractivos;
        if (!nodo.commandId.empty() && regCmds.BuscarPorId(nodo.commandId) != nullptr) {
            ++out.elementosRegistrados;
        } else {
            out.errores.push_back("Elemento sin comando registrado: " + ruta + " (commandId='" + nodo.commandId + "')");
        }
    } else if (nodo.tipo == TipoElementoUi::Ajuste) {
        ++out.totalElementosInteractivos;
        if (!nodo.settingKey.empty() && regAjustes.Buscar(nodo.settingKey) != nullptr) {
            ++out.elementosRegistrados;
        } else {
            out.errores.push_back("Elemento sin ajuste registrado: " + ruta + " (settingKey='" + nodo.settingKey + "')");
        }
    }
    for (const auto& h : nodo.hijos) {
        AuditarNodo(h, ruta, regCmds, regAjustes, out);
    }
}

json SerializarNodoUi(
    const ElementoUi& nodo,
    const std::string& prefijoRuta,
    const SesionDocumento& sesion,
    const RegistroComandos& regCmds,
    const RegistroAjustes& regAjustes,
    bool incluirExperimentales)
{
    const std::string ruta = prefijoRuta.empty() ? nodo.id : (prefijoRuta + "/" + nodo.id);
    const std::string etiqueta = nodo.etiquetaDinamicaEs ? nodo.etiquetaDinamicaEs(sesion) : nodo.etiquetaEs;
    bool vis = nodo.visible ? nodo.visible(sesion) : true;
    bool hab = nodo.habilitado ? nodo.habilitado(sesion) : true;
    std::string razonDeshab;

    if (!nodo.commandId.empty()) {
        const auto* cmd = regCmds.BuscarPorId(nodo.commandId);
        if (cmd && cmd->madurez == Madurez::Experimental && !incluirExperimentales) {
            vis = false;
        }
        if (cmd && cmd->ambitoPermiso == AmbitoPermiso::RedEIa && sesion.examModeLocked) {
            hab = false;
            razonDeshab = "Modo examen activo";
        }
    }

    json j = {
        { "id", nodo.id },
        { "ruta", ruta },
        { "etiqueta", etiqueta },
        { "tipo", TipoElementoUiToString(nodo.tipo) },
        { "visible", vis },
        { "habilitado", hab },
        { "marcado", nodo.marcado ? nodo.marcado(sesion) : false }
    };
    if (!razonDeshab.empty()) j["razon_deshabilitado"] = razonDeshab;
    if (!nodo.commandId.empty()) j["command_id"] = nodo.commandId;
    if (!nodo.settingKey.empty()) {
        j["setting_key"] = nodo.settingKey;
        if (const auto* d = regAjustes.Buscar(nodo.settingKey); d && d->leer) {
            j["valor_actual"] = d->leer(sesion);
        }
    }
    if (!nodo.hijos.empty()) {
        json arr = json::array();
        for (const auto& h : nodo.hijos) {
            if (h.tipo == TipoElementoUi::Separador) continue;
            json childJ = SerializarNodoUi(h, ruta, sesion, regCmds, regAjustes, incluirExperimentales);
            if (childJ.value("visible", true)) arr.push_back(std::move(childJ));
        }
        j["hijos"] = std::move(arr);
    }
    return j;
}

} // namespace

std::string TipoElementoUiToString(TipoElementoUi t) {
    switch (t) {
    case TipoElementoUi::Menu:         return "menu";
    case TipoElementoUi::Submenu:      return "submenu";
    case TipoElementoUi::Accion:       return "accion";
    case TipoElementoUi::Ajuste:       return "ajuste";
    case TipoElementoUi::Separador:    return "separador";
    case TipoElementoUi::BotonBarra:   return "boton_barra";
    case TipoElementoUi::Panel:        return "panel";
    case TipoElementoUi::PestanaPanel: return "pestana_panel";
    case TipoElementoUi::Dialogo:      return "dialogo";
    case TipoElementoUi::CampoDialogo: return "campo_dialogo";
    }
    return "accion";
}

void RegistroInterfaz::RegistrarSuperficie(ElementoUi superficie) {
    if (superficie.id.empty()) return;
    auto it = indiceSuperficie_.find(superficie.id);
    if (it != indiceSuperficie_.end()) {
        superficies_[it->second] = std::move(superficie);
        return;
    }
    indiceSuperficie_[superficie.id] = superficies_.size();
    superficies_.push_back(std::move(superficie));
}

void RegistroInterfaz::RegistrarDialogo(DescriptorDialogoUi dialogo) {
    if (dialogo.id.empty()) return;
    auto it = indiceDialogo_.find(dialogo.id);
    if (it != indiceDialogo_.end()) {
        dialogos_[it->second] = std::move(dialogo);
        return;
    }
    indiceDialogo_[dialogo.id] = dialogos_.size();
    dialogos_.push_back(std::move(dialogo));
}

const ElementoUi* RegistroInterfaz::BuscarSuperficie(const std::string& id) const {
    auto it = indiceSuperficie_.find(id);
    return (it == indiceSuperficie_.end()) ? nullptr : &superficies_[it->second];
}

const ElementoUi* RegistroInterfaz::ResolverRuta(const std::string& ruta) const {
    const auto parts = SplitPath(ruta);
    if (parts.empty()) return nullptr;
    const ElementoUi* cur = BuscarSuperficie(parts[0]);
    if (!cur) return nullptr;
    for (std::size_t i = 1; i < parts.size(); ++i) {
        const ElementoUi* next = nullptr;
        for (const auto& h : cur->hijos) {
            if (h.id == parts[i] || h.etiquetaEs == parts[i] || h.commandId == parts[i]) {
                next = &h;
                break;
            }
        }
        if (!next) return nullptr;
        cur = next;
    }
    return cur;
}

const DescriptorDialogoUi* RegistroInterfaz::BuscarDialogo(const std::string& id) const {
    auto it = indiceDialogo_.find(id);
    return (it == indiceDialogo_.end()) ? nullptr : &dialogos_[it->second];
}

ResultadoAuditoriaUi RegistroInterfaz::AuditarCobertura(
    const RegistroComandos& regCmds,
    const RegistroAjustes& regAjustes) const
{
    ResultadoAuditoriaUi res{};
    for (const auto& surf : superficies_) {
        AuditarNodo(surf, "", regCmds, regAjustes, res);
    }
    for (const auto& dlg : dialogos_) {
        ++res.totalElementosInteractivos;
        if (!dlg.comandoConfirmarId.empty() && regCmds.BuscarPorId(dlg.comandoConfirmarId) != nullptr) {
            ++res.elementosRegistrados;
        } else {
            res.errores.push_back("Dialogo sin comando registrado: " + dlg.id + " ('" + dlg.comandoConfirmarId + "')");
        }
    }
    return res;
}

json RegistroInterfaz::ExportarArbolJson(
    const SesionDocumento& sesion,
    const RegistroComandos& regCmds,
    const RegistroAjustes& regAjustes,
    bool incluirExperimentales) const
{
    json surfArr = json::array();
    for (const auto& s : superficies_) {
        surfArr.push_back(SerializarNodoUi(s, "", sesion, regCmds, regAjustes, incluirExperimentales));
    }
    json dlgArr = json::array();
    for (const auto& d : dialogos_) {
        json campos = json::array();
        for (const auto& c : d.campos) {
            campos.push_back({
                { "nombre", c.nombre },
                { "etiqueta", c.etiquetaEs },
                { "tipo", c.tipo },
                { "valor_por_defecto", c.valorPorDefecto },
                { "opciones", c.opciones },
                { "requerido", c.requerido }
            });
        }
        dlgArr.push_back({
            { "id", d.id },
            { "titulo_es", d.tituloEs },
            { "titulo_en", d.tituloEn },
            { "comando_confirmar", d.comandoConfirmarId },
            { "campos", std::move(campos) }
        });
    }
    return json{
        { "superficies", std::move(surfArr) },
        { "dialogos", std::move(dlgArr) }
    };
}

void RegistroInterfaz::RegistrarInterfazDefault() {
    using namespace DocStudio::CmdIds;

    superficies_.clear();
    indiceSuperficie_.clear();
    dialogos_.clear();
    indiceDialogo_.clear();

    // 1. Barra principal (34 botones en 7 zonas: fuente unica de verdad para Win32 y futuro Vitral)
    {
        ElementoUi bar{};
        bar.id = "barra.principal";
        bar.etiquetaEs = "Barra principal";
        bar.etiquetaEn = "Primary toolbar";
        bar.tipo = TipoElementoUi::Panel;
        bar.hijos = {
            MakeToolbarBtn("barra_lateral", CMD_TOGGLE_SIDEBAR, "", 30, "Leading", "SidebarLeft", true, false),
            MakeToolbarBtn("menu_archivo", CMD_FILE_MENU, "Archivo", 80, "Leading", "FolderOpen", true, true),
            MakeToolbarBtn("modo_pdf", CMD_MODE_PDF, "PDF", 60, "Leading", "PdfPages", true, true),
            MakeToolbarBtn("modo_lienzo", CMD_MODE_CANVAS, "Lienzo", 78, "Leading", "InfiniteCanvas", true, true),

            MakeToolbarBtn("mano", CMD_TOOL_HAND, "", 27, "CenterTools", "HandPan", true, false),
            MakeToolbarBtn("lapiz", CMD_TOOL_PEN, "", 27, "CenterTools", "PenTool", true, false),
            MakeToolbarBtn("resaltador", CMD_TOOL_HL, "", 27, "CenterTools", "HighlighterTool", true, false),
            MakeToolbarBtn("borrador", CMD_TOOL_ERASER, "", 27, "CenterTools", "EraserTool", true, false),
            MakeToolbarBtn("lazo", CMD_TOOL_LASSO, "", 27, "CenterTools", "LassoTool", true, false),
            MakeToolbarBtn("rectangulo", CMD_TOOL_RECT, "", 27, "CenterTools", "ShapeRect", true, false),
            MakeToolbarBtn("flecha", CMD_TOOL_ARROW, "", 27, "CenterTools", "ShapeArrow", true, false),
            MakeToolbarBtn("texto", CMD_TOOL_TEXT, "", 27, "CenterTools", "TextMath", true, false),
            MakeToolbarBtn("laser", CMD_TOOL_LASER, "", 27, "CenterTools", "LaserTool", true, false),
            MakeToolbarBtn("recorte", CMD_TOOL_CROP, "", 27, "CenterTools", "CropTool", true, false),

            MakeToolbarBtn("color_negro", CMD_COL_BLACK, "", 20, "CenterInk", "PenTool", false, false, false, true, 0x161B26u),
            MakeToolbarBtn("color_azul", CMD_COL_BLUE, "", 20, "CenterInk", "PenTool", false, false, false, true, 0x007AFFu),
            MakeToolbarBtn("color_rojo", CMD_COL_RED, "", 20, "CenterInk", "PenTool", false, false, false, true, 0xFF3B30u),
            MakeToolbarBtn("color_verde", CMD_COL_GREEN, "", 20, "CenterInk", "PenTool", false, false, false, true, 0x28A745u),
            MakeToolbarBtn("color_amarillo", CMD_COL_YELLOW, "", 20, "CenterInk", "PenTool", false, false, false, true, 0xF5B80Au),
            MakeToolbarBtn("formas_mantener", CMD_TOGGLE_SNAP, "", 25, "CenterInk", "SnapMagnet", true, false),
            MakeToolbarBtn("deshacer", CMD_UNDO, "", 25, "CenterInk", "Undo", true, false),
            MakeToolbarBtn("rehacer", CMD_REDO, "", 25, "CenterInk", "Redo", true, false),

            MakeToolbarBtn("menu_stem", CMD_STEM_MENU, "STEM", 68, "CenterHub", "StemAtom", true, true),
            MakeToolbarBtn("menu_estudio", CMD_STUDY_MENU, "Estudio", 76, "CenterHub", "StudySparkles", true, true),
            MakeToolbarBtn("panel_academico", CMD_TOGGLE_ACADEMIC, "Acad\xC3\xA9mico", 104, "CenterHub", "AcademicCap", true, true),

            MakeToolbarBtn("explorar", CMD_COMMAND_PALETTE, "Explorar", 84, "TrailingUtility", "Search", true, true),
            MakeToolbarBtn("buscar", CMD_TOGGLE_SEARCH, "", 28, "TrailingUtility", "CompareGrid", true, false),
            MakeToolbarBtn("apariencia", CMD_TOGGLE_APPEARANCE, "", 28, "TrailingUtility", "SlidersGlass", true, false),
            MakeToolbarBtn("inspector", CMD_TOGGLE_INSPECTOR, "", 28, "TrailingUtility", "InspectorRight", true, false),
            MakeToolbarBtn("mas", CMD_MORE_OVERFLOW, "", 28, "TrailingUtility", "MoreEllipsis", true, false),

            MakeToolbarBtn("exportar", CMD_EXPORT_PDF, "Exportar", 92, "TrailingProminent", "ShareExport", true, true, true),

            MakeToolbarBtn("zoom_menos", CMD_ZOOM_OUT, "-", 24, "StatusZoom", "ZoomOut", true, false),
            MakeToolbarBtn("zoom_100", CMD_ZOOM_RESET, "100%", 46, "StatusZoom", "Search", false, true),
            MakeToolbarBtn("zoom_mas", CMD_ZOOM_IN, "+", 24, "StatusZoom", "ZoomIn", true, false)
        };
        RegistrarSuperficie(std::move(bar));
    }

    // 2. Menu Archivo
    {
        ElementoUi m{};
        m.id = "menu.archivo";
        m.etiquetaEs = "Archivo";
        m.etiquetaEn = "File";
        m.tipo = TipoElementoUi::Menu;
        m.hijos = {
            MakeAct("abrir", CMD_OPEN, "Abrir documento... (Ctrl+O)"),
            MakeAct("copia_impresa", CMD_INSERT_PRINTOUT, "Insertar copia impresa (PDF / Word / PowerPoint)..."),
            MakeAct("migrar", CMD_MIGRATE_NOTEBOOK, "Importar / Migrar Cuaderno (Goodnotes / Notability / OneNote / Office / .tinta)..."),
            MakeAct("biblioteca", CMD_OPEN_VAULT_LIBRARY, "Biblioteca de Cuadernos y B\xC3\xBAsqueda Global..."),
            MakeAct("guardar", CMD_SAVE_CUDOC, "Guardar cuaderno .cudoc (Ctrl+S)"),
            MakeAct("borradores", CMD_OPEN_DRAFTS, "Recuperar borradores..."),
            MakeAct("exportar_pdf", CMD_EXPORT_PDF, "Exportar PDF..."),
            MakeSep("sep_1"),
            MakeSubmenu("pestanas", "Pesta\xC3\xB1""as y Vista", "Tabs & View", {
                MakeAct("nueva_pestana", CMD_NEW_TAB, "Nueva pesta\xC3\xB1""a de cuaderno (Ctrl+T)"),
                MakeAct("nota_rapida", CMD_QUICK_NOTE, "Nota r\xC3\xA1pida instant\xC3\xA1nea (Ctrl+Shift+N)"),
                MakeAct("siguiente_pestana", CMD_NEXT_TAB, "Cambiar a siguiente pesta\xC3\xB1""a (Ctrl+Tab)"),
                MakeAct("vista_dividida_h", CMD_TOGGLE_SPLIT_VIEW, "Vista Dividida Horizontal (Lado a Lado)", "Horizontal Split View",
                    [](const SesionDocumento& s) { return (s.paneles.vistaDividida && !s.paneles.vistaDivididaVertical) ? "Cerrar Vista Dividida Horizontal" : "Vista Dividida Horizontal (Lado a Lado)"; }),
                MakeAct("vista_dividida_v", CMD_TOGGLE_SPLIT_VERTICAL, "Vista Dividida Vertical (Arriba / Abajo)", "Vertical Split View",
                    [](const SesionDocumento& s) { return (s.paneles.vistaDividida && s.paneles.vistaDivididaVertical) ? "Cerrar Vista Dividida Vertical" : "Vista Dividida Vertical (Arriba / Abajo)"; }),
                MakeAct("doble_pagina", CMD_TOGGLE_SPREAD, "Vista Doble P\xC3\xA1gina (Libro)", "Double-Page Spread",
                    [](const SesionDocumento& s) { return s.doc.DoublePageSpread() ? "Vista de P\xC3\xA1gina \xC3\x9Anica" : "Vista Doble P\xC3\xA1gina (Libro)"; })
            }),
            MakeSubmenu("pdf", "Herramientas PDF", "PDF Tools", {
                MakeAct("combinar", CMD_MERGE_PDF, "Combinar PDFs..."),
                MakeAct("dividir", CMD_SPLIT_PDF, "Dividir / Extraer p\xC3\xA1ginas..."),
                MakeAct("exportar_selectivo", CMD_SELECTIVE_PDF_EXPORT, "Exportar PDF Selectivo (Editable / Aplanado)..."),
                MakeAct("anotaciones", CMD_PDF_ANNOTATIONS_MGR, "Gestor de Anotaciones, Marcadores y Adjuntos PDF..."),
                MakeAct("direccion_pdf", CMD_PDF_SCROLL_DIRECTION, "Desplazamiento PDF: Vertical / Horizontal", "PDF Scroll Direction",
                    [](const SesionDocumento& s) { return s.flexcilOverlay.ScrollDirection() == DocStudio::PdfScrollDirection::Horizontal ? "Desplazamiento PDF: Cambiar a Vertical" : "Desplazamiento PDF: Cambiar a Horizontal"; }),
                MakeAct("nota_flotante", CMD_FLEXCIL_POPUP_OVERLAY, "Nota de Estudio Flotante", "Floating Study Note",
                    [](const SesionDocumento& s) { return s.flexcilOverlay.IsPopupNoteVisible() ? "Ocultar Nota de Estudio Flotante" : "Mostrar Nota de Estudio Flotante"; }),
                MakeAct("modo_gestos", CMD_FLEXCIL_GESTURE_MODE, "Modo Gestos PDF", "PDF Gesture Mode",
                    [](const SesionDocumento& s) { return s.flexcilOverlay.IsGestureModeActive() ? "Desactivar Modo Gestos PDF" : "Activar Modo Gestos PDF (L / Recuadro / Subrayado)"; }),
                MakeAct("rectificar", CMD_SCAN_RECTIFY_TO_PDF, "Rectificar Foto Escaneada + OCR..."),
                MakeAct("adjuntos", CMD_VIEW_ATTACHMENTS, "Ver adjuntos incrustados en PDF..."),
                MakeAct("firmar", CMD_SIGN_PDF, "Firmar PDF (PKCS#7)..."),
                MakeAct("verificar_firma", CMD_VERIFY_SIG, "Verificar firma digital..."),
                MakeAct("ocr", CMD_RUN_OCR, "Reconocer texto (OCR sin conexi\xC3\xB3n)")
            }),
            MakeSubmenu("exportar", "Exportar e Interoperabilidad", "Export & Interop", {
                MakeAct("exportar_docx", CMD_EXPORT_DOCX, "Exportar Word (.docx, im\xC3\xA1genes de las primeras 12 p\xC3\xA1ginas)..."),
                MakeAct("exportar_pptx", CMD_EXPORT_PPTX, "Exportar PowerPoint (.pptx, im\xC3\xA1genes de las primeras 12 p\xC3\xA1ginas)..."),
                MakeAct("importar_docx", CMD_IMPORT_DOCX, "Importar Word (.docx)..."),
                MakeAct("importar_pptx", CMD_IMPORT_PPTX, "Importar PowerPoint (.pptx)..."),
                MakeAct("importar_xlsx", CMD_IMPORT_XLSX, "Importar Excel (.xlsx)..."),
                MakeAct("exportar_xlsx", CMD_EXPORT_XLSX, "Exportar Excel (.xlsx)..."),
                MakeAct("exportar_csv", CMD_EXPORT_CSV, "Exportar Tablas a CSV..."),
                MakeAct("importar_md", CMD_IMPORT_MARKDOWN, "Importar Markdown (.md)..."),
                MakeAct("importar_notion", CMD_IMPORT_NOTION_PAGE, "Guardar p\xC3\xA1gina de Notion..."),
                MakeAct("exportar_md", CMD_EXPORT_MARKDOWN, "Exportar Markdown y Resaltados (.md)..."),
                MakeAct("importar_html", CMD_IMPORT_ONENOTE_HTML, "Importar HTML / OneNote HTML..."),
                MakeAct("exportar_dxf", CMD_EXPORT_DXF, "Exportar Geometr\xC3\xAD""a CAD (.dxf)..."),
                MakeSep("sep_exp"),
                MakeAct("exportar_svg", CMD_EXPORT_SVG, "Exportar p\xC3\xA1gina a SVG vectorial..."),
                MakeAct("exportar_img", CMD_EXPORT_PAGE_IMAGE, "Exportar p\xC3\xA1gina como imagen (PNG / JPEG)..."),
                MakeAct("exportar_onenote", CMD_EXPORT_ONENOTE_HTML, "Exportar HTML compatible OneNote..."),
                MakeAct("exportar_anki", CMD_EXPORT_ANKI_DECK, "Exportar tarjetas a Anki (.tsv)..."),
                MakeAct("exportar_canvas", CMD_JSON_CANVAS_EXPORT, "Exportar JSON Canvas 1.0 (.canvas)..."),
                MakeAct("importar_canvas", CMD_IMPORT_JSON_CANVAS, "Importar JSON Canvas 1.0 (.canvas)..."),
                MakeAct("exportar_pkg", CMD_EXPORT_UNIVERSAL_PKG, "Exportar paquete portable (.cuadernu-pkg)..."),
                MakeAct("importar_pkg", CMD_IMPORT_UNIVERSAL_PKG, "Importar paquete (.cuadernu-pkg / .goodnotes / .note / .nebo)...")
            }),
            MakeSubmenu("seguridad", "Seguridad, Sincronizaci\xC3\xB3n y Publicaci\xC3\xB3n", "Security & Sync", {
                MakeAct("bloquear_nota", CMD_LOCK_NOTE_PASSPHRASE, "Bloquear edici\xC3\xB3n con contrase\xC3\xB1""a...", "Lock note",
                    [](const SesionDocumento& s) { return s.permissions.IsNoteLocked() ? "Quitar el bloqueo de edici\xC3\xB3n..." : "Bloquear la edici\xC3\xB3n con contrase\xC3\xB1""a (no cifra el archivo)..."; }),
                MakeAct("enlaces", CMD_SHARE_LINKS_MGR, "Permisos y Enlaces Compartidos..."),
                MakeAct("guardar_cifrado", CMD_SAVE_ENCRYPTED, "Guardar Cuaderno Cifrado (AES-256-GCM)..."),
                MakeAct("abrir_cifrado", CMD_OPEN_ENCRYPTED, "Abrir Cuaderno Cifrado..."),
                MakeAct("respaldo", CMD_BACKUP_RESTORE_MGR, "Respaldo Completo y Restauraci\xC3\xB3n Individual..."),
                MakeAct("versiones", CMD_VERSION_HISTORY, "Guardar / Ver Historial de Versiones..."),
                MakeAct("fusionar", CMD_CONFLICT_MERGE, "Fusionar Cuaderno Concurrente sin P\xC3\xA9rdida..."),
                MakeSep("sep_sec"),
                MakeAct("sync_carpeta", CMD_FOLDER_SYNC_3MODES, "Sincronizaci\xC3\xB3n de Carpetas (3 Modos + Respaldo)..."),
                MakeAct("auto_sync", CMD_AUTO_SYNC_WATCHER, "Configurar sincronizaci\xC3\xB3n autom\xC3\xA1tica..."),
                MakeAct("publicar_sitio", CMD_STATIC_SITE_PUBLISH, "Publicar B\xC3\xB3veda como Sitio Web HTML5..."),
                MakeAct("servidor_lan", CMD_TOGGLE_LAN_COLLAB_SERVER, "Servidor Colaborativo LAN...")
            }),
            MakeSep("sep_2"),
            MakeSubmenu("multimedia", "Insertar Multimedia (Enlace / Video / GIF / HTML)", "Insert Media", {
                MakeAct("enlace", CMD_INSERT_LINK_CARD, "Insertar enlace interactivo (Web / P\xC3\xA1gina)..."),
                MakeAct("gif", CMD_INSERT_GIF, "Insertar GIF animado..."),
                MakeAct("video", CMD_INSERT_VIDEO_CLIP, "Insertar video reproducible..."),
                MakeAct("html", CMD_INSERT_HTML_EMBED, "Insertar bloque HTML / CSS / JS animado..."),
                MakeSep("sep_m"),
                MakeAct("imagen", CMD_INSERT_IMAGE, "Insertar imagen (PNG/JPG/GIF/SVG/WEBP/TIFF)..."),
                MakeAct("captura_pantalla", CMD_GLOBAL_SCREEN_CAPTURE, "Capturar recorte de pantalla del escritorio")
            }),
            MakeAct("imprimir", CMD_PRINT, "Imprimir (Ctrl+P)")
        };
        RegistrarSuperficie(std::move(m));
    }

    // 3. Menu Interop
    {
        ElementoUi m{};
        m.id = "menu.interop";
        m.etiquetaEs = "Interoperabilidad";
        m.etiquetaEn = "Interoperability";
        m.tipo = TipoElementoUi::Menu;
        m.hijos = {
            MakeAct("exportar_docx", CMD_EXPORT_DOCX, "Exportar a Word (.docx, im\xC3\xA1genes de las primeras 12 p\xC3\xA1ginas)..."),
            MakeAct("exportar_pptx", CMD_EXPORT_PPTX, "Exportar a PowerPoint (.pptx, im\xC3\xA1genes de las primeras 12 p\xC3\xA1ginas)..."),
            MakeSep("sep_io"),
            MakeAct("importar_docx", CMD_IMPORT_DOCX, "Importar Word (.docx)..."),
            MakeAct("importar_pptx", CMD_IMPORT_PPTX, "Importar PowerPoint (.pptx)...")
        };
        RegistrarSuperficie(std::move(m));
    }

    // 4. Menu STEM
    {
        ElementoUi m{};
        m.id = "menu.stem";
        m.etiquetaEs = "STEM";
        m.etiquetaEn = "STEM";
        m.tipo = TipoElementoUi::Menu;
        m.hijos = {
            MakeAct("formula", CMD_ADD_FORMULA, "Insertar F\xC3\xB3rmula #varsub / Unidades..."),
            MakeAct("lab_matematico", CMD_ADV_MATH, "Laboratorio Matem\xC3\xA1tico Avanzado (Eigen / EDO / C\xC3\xA1lculo)..."),
            MakeAct("tabla", CMD_ADD_TABLE, "Insertar Tabla Reactiva (CSV con F\xC3\xB3rmulas)..."),
            MakeAct("codigo", CMD_ADD_CODE_BLOCK, "Insertar Bloque de C\xC3\xB3""digo / MCU..."),
            MakeAct("submodo", CMD_CYCLE_MATH_SUBMODE, "Alternar Modo de Sustituci\xC3\xB3n (#varsub / #nosub / #novar)"),
            MakeAct("slider", CMD_PARAM_SLIDER, "Slider de Par\xC3\xA1metro Reactivo..."),
            MakeAct("verificar_paso", CMD_CHECK_STEP, "Verificar Paso Algebraico..."),
            MakeAct("matriz", CMD_ADD_MATRIX_SEL, "Matriz / Sistema de Ecuaciones Lineales (SEL)..."),
            MakeAct("ocr_formula", CMD_OCR_CONFIRM_FORMULA, "OCR -> F\xC3\xB3rmula con Tarjeta de Confirmaci\xC3\xB3n..."),
            MakeAct("ast", CMD_FORMULA_AST_SEARCH, "B\xC3\xBAsqueda Sem\xC3\xA1ntica de F\xC3\xB3rmulas (AST)..."),
            MakeSep("sep_s1"),
            MakeAct("circuito", CMD_ADD_CIRCUIT, "Resolver Circuito MNA (DC / AC / Diodos)..."),
            MakeAct("reconocer_circuito", CMD_RECOGNIZE_CIRCUIT, "Reconocer Circuito a Mano Alzada..."),
            MakeAct("auditar_circuito", CMD_CIRCUIT_TOPO_AUDIT, "Auditor\xC3\xAD""a Topol\xC3\xB3gica de Circuitos..."),
            MakeAct("control_pid", CMD_CONTROL_BLOCK_LAB, "Diagrama de Bloques de Control (PID / Routh)..."),
            MakeAct("caja_ing", CMD_ENG_TOOLBOX, "Caja de Herramientas de Ingenier\xC3\xAD""a (RC / Op-Amp / SMD)..."),
            MakeAct("laplace", CMD_ADD_TRANSIENT_LAPLACE, "Simulaci\xC3\xB3n Transitoria Osciloscopio + Laplace (s)..."),
            MakeAct("karnaugh", CMD_ADD_KMAP, "Simplificar Mapa de Karnaugh..."),
            MakeAct("grafica_2d", CMD_ADD_PLOT, "Gr\xC3\xA1""fico 2D / Regresi\xC3\xB3n CSV..."),
            MakeAct("superficie_3d", CMD_ADD_PLOT_3D, "Superficie 3D z = f(x,y) [Rotable con Rat\xC3\xB3n]..."),
            MakeAct("fasores", CMD_ADD_PHASOR_DIAG, "Diagrama Fasorial Vectorial (Rect / Polar / Exp)..."),
            MakeAct("bode", CMD_ADD_BODE_PLOT, "Diagrama de Bode Semilogar\xC3\xADtmico |H(jw)| dB..."),
            MakeAct("casio_card", CMD_ADD_CALC_CARD, "Insertar Tarjeta CASIO Interactiva..."),
            MakeAct("casio_teclas", CMD_CASIO_REVERSE_KEYS, "Traducir Ecuaci\xC3\xB3n/Matriz/Fasor -> Teclas CASIO..."),
            MakeAct("casio_comparar", CMD_COMPARE_4_CASIO, "Comparador de 4 Modelos CASIO..."),
            MakeAct("var_inspector", CMD_VAR_INSPECTOR, "Inspector de Variables y Dimensiones F\xC3\xADsicas..."),
            MakeSep("sep_s2"),
            MakeAct("exportar_circuito", CMD_EXPORT_CIRCUIT, "Exportar Circuito (SVG / DXF / KiCad)..."),
            MakeAct("informe_lab", CMD_EXPORT_LAB_HTML, "Exportar Memoria de C\xC3\xA1lculo / Informe Lab (.html)...")
        };
        RegistrarSuperficie(std::move(m));
    }

    // 5. Menu Estudio
    {
        auto notExam = [](const SesionDocumento& s) { return !s.examModeLocked; };
        ElementoUi m{};
        m.id = "menu.estudio";
        m.etiquetaEs = "Estudio";
        m.etiquetaEn = "Study";
        m.tipo = TipoElementoUi::Menu;
        m.hijos = {
            MakeAct("tutor_pizarra", CMD_TUTOR_WHITEBOARD_OPEN, "Pizarra Tutor Audiovisual (Voz + Lazo + PDF)...", "", nullptr, nullptr, notExam),
            MakeSep("sep_e1"),
            MakeAct("check_my_work", CMD_CHECK_MY_WORK, "Revisar mi Procedimiento (Check My Work)...", "", nullptr, nullptr, notExam),
            MakeAct("teach_me", CMD_TEACH_ME, "Gu\xC3\xAD""a Socr\xC3\xA1tica Paso a Paso (Teach Me)...", "", nullptr, nullptr, notExam),
            MakeAct("resumir", CMD_SUMMARIZE_NOTES, "Extracto de notas sin IA (en una capa aparte)", "", nullptr, nullptr, notExam),
            MakeAct("consulta_local", CMD_LOCAL_QA, "Consulta Local con Citas sobre Apuntes...", "", nullptr, nullptr, notExam),
            MakeAct("consulta_ia", CMD_GROUNDED_AI_CITATIONS, "Consulta con Citas Fundamentadas (IA / BM25)...", "", nullptr, nullptr, notExam),
            MakeAct("tutor_paso", CMD_STUDY_TUTOR_STEP, "Tutor Paso a Paso (Gu\xC3\xAD""a Socr\xC3\xA1tica)...", "", nullptr, nullptr, notExam),
            MakeAct("cuestionario", CMD_AUTO_QUIZ_GENERATOR, "Cuestionario Autocalificable Interactivo...", "", nullptr, nullptr, notExam),
            MakeAct("traducir", CMD_TRANSLATE_SELECTION, "Traducir Texto Seleccionado (ES / EN)...", "", nullptr, nullptr, notExam),
            MakeAct("proveedores_ia", CMD_AI_PROVIDERS_VAULT, "Proveedores de IA y Claves API (Gemini / NVIDIA / OpenAI / Anthropic / OpenCode)..."),
            MakeSubmenu("apoyo", "Apoyo al Estudio y Automatizaciones", "Study Support", {
                MakeAct("generar_tarjetas", CMD_STUDY_GEN_FLASHCARDS_AI, "Generar Tarjetas SM-2 y Pr\xC3\xA1""ctica con Cinta (IA / Local)", "", nullptr, nullptr, notExam),
                MakeAct("mapa_conceptual", CMD_STUDY_CONCEPT_MAP, "Generar Mapa Conceptual Jer\xC3\xA1rquico en Lienzo...", "", nullptr, nullptr, notExam),
                MakeAct("hoja_formulas", CMD_STUDY_FORMULA_GLOSSARY, "Compilar Hoja de F\xC3\xB3rmulas y Glosario Autom\xC3\xA1tico"),
                MakeAct("pomodoro", CMD_STUDY_POMODORO, "Temporizador Pomodoro (25/5, 50/10)..."),
                MakeSep("sep_ap"),
                MakeAct("extraer_tareas", CMD_AUTO_EXTRACT_TASKS_ICS, "Extraer Tareas y Entregas a Base de Datos / .ics..."),
                MakeAct("post_audio", CMD_AUTO_POST_LECTURE, "Flujo Post-Audio (Transcribir + Resumir + Tareas)"),
                MakeAct("bibliografia", CMD_STUDY_BIBLIOGRAPHY_CITE, "Generador de Citas Bibliogr\xC3\xA1""ficas (APA 7 / IEEE / BibTeX)...")
            }),
            MakeSubmenu("accesibilidad", "Accesibilidad Universal", "Accessibility", {
                MakeAct("centro_a11y", CMD_A11Y_CENTER, "Centro de Accesibilidad Universal..."),
                MakeSep("sep_a1"),
                MakeAct("tts_hablar", CMD_A11Y_TTS_SPEAK, "Leer P\xC3\xA1gina o Selecci\xC3\xB3n en Voz Alta"),
                MakeAct("tts_detener", CMD_A11Y_TTS_STOP, "Detener Lectura en Voz Alta"),
                MakeAct("regla_lectura", CMD_A11Y_READING_RULER, "Regla de Lectura Enfocada", "", nullptr, [](const SesionDocumento& s) { return s.uiPrefs.accessibility.readingRulerEnabled; }),
                MakeAct("dislexia", CMD_A11Y_DYSLEXIA_MODE, "Modo Lectura Amigable (Dislexia)", "", nullptr, [](const SesionDocumento& s) { return s.uiPrefs.accessibility.dyslexiaFriendlyMode; }),
                MakeAct("tinte", CMD_A11Y_CYCLE_TINT, "Rotar Tinte de Papel Anti-Fatiga (Sepia / Menta / Lavanda)"),
                MakeAct("daltonismo", CMD_A11Y_CYCLE_COLORBLIND, "Rotar Paleta para Daltonismo (Okabe-Ito)")
            }),
            MakeAct("repasar_sm2", CMD_STUDY_DECK, "Repasar Flashcards (SM-2)..."),
            MakeAct("progreso", CMD_STUDY_PROGRESS_TIMER, "Cron\xC3\xB3metro y Progreso de Estudio SM-2..."),
            MakeAct("importar_tarjetas", CMD_IMPORT_STUDY_DECK, "Importar Tarjetas de Estudio (CSV / TSV)..."),
            MakeAct("buscar_fts", CMD_FTS_SEARCH, "Buscar en \xC3\x8Dndice Unicode (FTS Vault)..."),
            MakeAct("vistas_contenido", CMD_CONTENT_VIEWS, "Biblioteca y Vistas de Contenido..."),
            MakeAct("variantes_examen", CMD_EXAM_VARIANTS_LMS, "Generar Variantes de Examen y Paquete LMS..."),
            MakeSep("sep_e2"),
            MakeSubmenu("audio", "Audio Sincronizado e Ink Replay", "Audio & Ink Replay", {
                MakeAct("grabar", CMD_AUDIO_REC, "Grabar Audio Continuo en Segundo Plano (Mic)", "",
                    [](const SesionDocumento& s) { return s.audioSession.IsContinuousRecording() ? "Detener Grabaci\xC3\xB3n Continua (Mic)" : "Grabar Audio Continuo en Segundo Plano (Mic)"; }),
                MakeAct("pausar", CMD_AUDIO_PAUSE_RESUME, "Pausar / Reanudar Grabaci\xC3\xB3n de Audio", "",
                    [](const SesionDocumento& s) { return s.audioSession.IsPaused() ? "Reanudar Grabaci\xC3\xB3n de Audio" : "Pausar Grabaci\xC3\xB3n de Audio"; }),
                MakeAct("replay", CMD_REPLAY_TOGGLE, "Reproducir Ink Replay + Altavoces", "",
                    [](const SesionDocumento& s) { return s.replayActive ? "Detener Ink Replay + Audio" : "Reproducir Ink Replay + Altavoces"; }),
                MakeAct("velocidad", CMD_AUDIO_SPEED_CYCLE, "Cambiar velocidad de reproducci\xC3\xB3n (0.75x - 2.5x)"),
                MakeAct("retroceder", CMD_AUDIO_SKIP_BACK, "Retroceder audio -10 s"),
                MakeAct("adelantar", CMD_AUDIO_SKIP_FWD, "Adelantar audio +10 s"),
                MakeAct("ruido", CMD_AUDIO_NOISE_REDUCTION, "Aplicar reducci\xC3\xB3n de ruido"),
                MakeAct("marcador", CMD_AUDIO_BOOKMARK, "Insertar Marcador en L\xC3\xADnea de Audio..."),
                MakeAct("importar_wav", CMD_AUDIO_IMPORT, "Importar Archivo de Audio (.wav)..."),
                MakeAct("exportar_wav", CMD_AUDIO_EXPORT_WAV, "Exportar Grabaci\xC3\xB3n (.wav)..."),
                MakeAct("combinar_wav", CMD_AUDIO_MERGE_WAV, "Combinar Pista de Audio Externa (.wav)..."),
                MakeAct("transcribir", CMD_AUDIO_TRANSCRIBE, "Transcribir Audio (Whisper / voz del sistema)"),
                MakeAct("diarizar", CMD_AUDIO_DIARIZE, "Transcripci\xC3\xB3n Multi-Hablante (Diarizaci\xC3\xB3n)"),
                MakeAct("buscar_audio", CMD_AUDIO_SEARCH_SEEK, "Buscar en Transcripci\xC3\xB3n y Saltar..."),
                MakeAct("acta_ics", CMD_MEETING_MINUTES_ICS, "Generar Acta de Reuni\xC3\xB3n desde Calendario (.ics)..."),
                MakeAct("exportar_html5", CMD_AUDIO_EXPORT_HTML5, "Exportar Tutorial Sincronizado HTML5...")
            }),
            MakeSubmenu("capas", "Capas del Documento", "Document Layers", {
                MakeAct("gestor", CMD_LAYERS_MANAGER, "Gestor de Capas (Orden / Eliminar / Exportar)..."),
                MakeAct("nueva", CMD_LAYER_ADD, "Nueva capa..."),
                MakeAct("siguiente", CMD_LAYER_NEXT, "Cambiar capa activa"),
                MakeAct("visibilidad", CMD_LAYER_TOGGLE_VIS, "Mostrar / Ocultar capa activa"),
                MakeAct("bloqueo", CMD_LAYER_TOGGLE_LOCK, "Bloquear / Desbloquear capa activa"),
                MakeAct("privada", CMD_TEACHER_PRIVATE_LAYER, "Crear Capa Privada (Oculta en Proyecci\xC3\xB3n/PDF)")
            }),
            MakeSep("sep_e3"),
            MakeAct("cinta_estudio", CMD_ADD_TAPE, "Insertar Study Tape (Ocultar/Revelar)..."),
            MakeAct("anclar_tinta", CMD_ANCHOR_INK, "Anclar tinta seleccionada a objeto"),
            MakeAct("inklink", CMD_ADD_INKLINK, "Vincular p\xC3\xA1gina PDF \xE2\x86\x94 Lienzo (InkLink)"),
            MakeAct("colapsar", CMD_TOGGLE_COLLAPSE, "Colapsar / Expandir rango PDF actual"),
            MakeAct("etiquetar", CMD_TAG_OBJECT_BOARD, "Etiquetar Objeto (#examen / #duda) y Ver Tablero..."),
            MakeSep("sep_e4"),
            MakeAct("proyector", CMD_OPEN_PROJECTOR, "Abrir Ventana de Proyector (Segundo Monitor)"),
            MakeAct("congelar_proyector", CMD_FREEZE_PROJECTOR, "Congelar / Descongelar Proyector"),
            MakeAct("presentador", CMD_PRESENTER_MODE, "Modo Presentador + Puntero L\xC3\xA1ser"),
            MakeAct("lan_qr", CMD_LAN_QR, "Difusi\xC3\xB3n LAN Local con C\xC3\xB3""digo QR..."),
            MakeAct("modo_examen", CMD_EXAM_PIN_LOCK, "Activar / Desbloquear Modo Examen con PIN...", "",
                [](const SesionDocumento& s) { return s.examModeLocked ? "Desbloquear Modo Examen (PIN)..." : "Activar Modo Examen con PIN..."; }),
            MakeAct("concentracion", CMD_FOCUS_MODE, "Modo Concentraci\xC3\xB3n (Sin Distracciones)")
        };
        RegistrarSuperficie(std::move(m));
    }

    // 6. Menu Mas (Overflow)
    {
        ElementoUi m{};
        m.id = "menu.mas";
        m.etiquetaEs = "M\xC3\xA1s herramientas";
        m.etiquetaEn = "More tools";
        m.tipo = TipoElementoUi::Menu;
        m.hijos = {
            MakeSubmenu("tinta", "Tinta y Escritura", "Ink & Writing", {
                MakeAct("estilo", CMD_CYCLE_PEN_STYLE, "Cambiar estilo de l\xC3\xA1piz (Bol\xC3\xADgrafo / Pluma / Pincel / L\xC3\xA1piz)"),
                MakeSubmenu("grosor", "Grosor de trazo", "Stroke Width", {
                    MakeAct("fino", CMD_PEN_WIDTH_FINE, "Fino (1.5 pt)", "", nullptr, [](const SesionDocumento& s) { return s.penWidth < 2.0; }),
                    MakeAct("medio", CMD_PEN_WIDTH_MED, "Medio (2.6 pt)", "", nullptr, [](const SesionDocumento& s) { return s.penWidth >= 2.0 && s.penWidth < 3.8; }),
                    MakeAct("grueso", CMD_PEN_WIDTH_BOLD, "Grueso (4.8 pt)", "", nullptr, [](const SesionDocumento& s) { return s.penWidth >= 3.8 && s.penWidth < 6.5; }),
                    MakeAct("marcador", CMD_PEN_WIDTH_MARKER, "Marcador (8.0 pt)", "", nullptr, [](const SesionDocumento& s) { return s.penWidth >= 6.5; })
                }),
                MakeSubmenu("opacidad", "Opacidad de tinta", "Ink Opacity", {
                    MakeAct("100", CMD_PEN_OPACITY_100, "100% (Opaco)", "", nullptr, [](const SesionDocumento& s) { return s.penOpacity > 0.90; }),
                    MakeAct("75", CMD_PEN_OPACITY_75, "75%", "", nullptr, [](const SesionDocumento& s) { return s.penOpacity <= 0.90 && s.penOpacity > 0.62; }),
                    MakeAct("50", CMD_PEN_OPACITY_50, "50%", "", nullptr, [](const SesionDocumento& s) { return s.penOpacity <= 0.62 && s.penOpacity > 0.40; }),
                    MakeAct("30", CMD_PEN_OPACITY_30, "30% (Transl\xC3\xBA""cido)", "", nullptr, [](const SesionDocumento& s) { return s.penOpacity <= 0.40; })
                }),
                MakeAct("color_personalizado", CMD_CUSTOM_INK_COLOR, "Color personalizado de tinta..."),
                MakeAct("borrador_parcial", CMD_TOGGLE_PARTIAL_ERASER, "Borrador de precisi\xC3\xB3n / trazo completo", "",
                    [](const SesionDocumento& s) { return s.eraserActionMode == DocStudio::EraserActionMode::PartialPixel ? "Borrador: Cambiar a Trazo Completo" : "Borrador: Cambiar a Precisi\xC3\xB3n / P\xC3\xADxel"; }),
                MakeAct("filtro_borrador", CMD_CYCLE_ERASER_FILTER, "Filtro de borrador (Todo / Solo Resaltador / Solo Tinta)"),
                MakeAct("limpiar_resaltados", CMD_CLEAR_HIGHLIGHTS, "Limpiar todos los resaltados"),
                MakeAct("estabilizacion", CMD_TOGGLE_STAB, "Estabilizaci\xC3\xB3n de trazo"),
                MakeAct("cuadricula", CMD_TOGGLE_SNAP_GRID, "Ajuste a cuadr\xC3\xAD""cula", "",
                    [](const SesionDocumento& s) { return s.snapToGrid ? "Desactivar ajuste a cuadr\xC3\xAD""cula" : "Activar ajuste a cuadr\xC3\xAD""cula"; }),
                MakeAct("geometria", CMD_CYCLE_GEOMETRY_TOOL, "Herramienta de geometr\xC3\xAD""a (Regla / Transportador / Comp\xC3\xA1s)"),
                MakeSep("sep_i1"),
                MakeAct("formas_mantener", CMD_TOGGLE_SNAP, "Formas al mantener el l\xC3\xA1piz quieto", "", nullptr, [](const SesionDocumento& s) { return s.snapShapes; }),
                MakeAct("tachar_borrar", CMD_TOGGLE_SCRIBBLE_ERASE, "Tachar para borrar (solo tinta)", "", nullptr, [](const SesionDocumento& s) { return s.scribbleEraseEnabled; }),
                MakeAct("experimentales", CMD_TOGGLE_EXPERIMENTAL, "Mostrar funciones experimentales", "", nullptr, [](const SesionDocumento& s) { return s.showExperimental; }),
                MakeSep("sep_i2"),
                MakeAct("copiar_estilo", CMD_COPY_STROKE_STYLE, "Copiar estilo del trazo seleccionado"),
                MakeAct("restyle", CMD_RESTYLE_INK, "Enderezar y estilizar tinta seleccionada"),
                MakeAct("htr_texto", CMD_HTR_TO_TEXT, "Convertir escritura a texto editable (HTR)"),
                MakeAct("htr_math", CMD_HTR_TO_MATH, "Convertir escritura a expresi\xC3\xB3n en una l\xC3\xADnea"),
                MakeSep("sep_i3"),
                MakeAct("zoom_box", CMD_ZOOM_WRITING_BOX, "Caja de Zoom para Escritura (Auto-avance)", "",
                    [](const SesionDocumento& s) { return s.zoomWritingBox.active ? "Cerrar Caja de Zoom para Escritura" : "Caja de Zoom para Escritura (Auto-avance)"; }),
                MakeAct("reflujo", CMD_HANDWRITING_REFLOW, "Reflujo continuo de escritura manuscrita"),
                MakeAct("pegar_manuscrito", CMD_PASTE_AS_HANDWRITING, "Pegar texto como caligraf\xC3\xAD""a vectorial..."),
                MakeAct("ortografia", CMD_HANDWRITING_SPELLING, "Revisar ortograf\xC3\xAD""a manuscrita"),
                MakeAct("doble_toque", CMD_STYLUS_DOUBLE_TAP_ERASER, "Alternar l\xC3\xA1piz / borrador (doble toque)"),
                MakeAct("espacio_tinta", CMD_INK_WORD_SPACE_GESTURE, "Insertar espacio / unir palabras manuscritas"),
                MakeAct("math_reactiva", CMD_REACTIVE_MATH_EVAL, "Evaluar matem\xC3\xA1ticas reactivas (=)"),
                MakeAct("quimica", CMD_CHEMISTRY_BALANCER, "Balanceador Qu\xC3\xADmico 2D (118 elementos)...")
            }),
            MakeSubmenu("objetos", "Objetos, Texto e Im\xC3\xA1genes", "Objects & Images", {
                MakeAct("pegar", CMD_CLIPBOARD_PASTE, "Pegar imagen o texto (Ctrl+V)"),
                MakeAct("agrupar", CMD_GROUP_OBJECTS, "Agrupar selecci\xC3\xB3n (Ctrl+G)"),
                MakeAct("desagrupar", CMD_UNGROUP_OBJECTS, "Desagrupar selecci\xC3\xB3n (Ctrl+Shift+G)"),
                MakeAct("duplicar", CMD_DUPLICATE_OBJECTS, "Duplicar selecci\xC3\xB3n (Ctrl+D)"),
                MakeAct("conector", CMD_ADD_CONNECTOR, "Insertar conector magn\xC3\xA9tico"),
                MakeAct("censura", CMD_ADD_REDACTION, "Tapar con rect\xC3\xA1ngulo negro (el texto sigue en el archivo)"),
                MakeSep("sep_o1"),
                MakeAct("negrita", CMD_TEXT_BOLD, "Texto: Negrita (Ctrl+B)"),
                MakeAct("cursiva", CMD_TEXT_ITALIC, "Texto: Cursiva (Ctrl+I)"),
                MakeAct("subrayado", CMD_TEXT_UNDERLINE, "Texto: Subrayado (Ctrl+U)"),
                MakeAct("vinetas", CMD_TEXT_BULLET_LIST, "Texto: Alternar vi\xC3\xB1""etas"),
                MakeAct("casilla", CMD_TEXT_CHECKBOX_TOGGLE, "Texto: Alternar casilla"),
                MakeSep("sep_o2"),
                MakeAct("mejorar_pizarra", CMD_IMG_ENHANCE_WHITEBOARD, "Imagen: Mejorar contraste de pizarra"),
                MakeAct("quitar_fondo", CMD_IMG_REMOVE_BG, "Imagen: Quitar fondo blanco"),
                MakeAct("rotar_img", CMD_IMG_ROTATE_90, "Imagen: Rotar +90\xC2\xB0"),
                MakeAct("opacidad_img", CMD_IMG_TOGGLE_OPACITY, "Imagen: Alternar opacidad 55% / 100%"),
                MakeAct("recortar_img", CMD_IMG_CROP, "Imagen: Recortar m\xC3\xA1rgenes"),
                MakeSep("sep_o3"),
                MakeAct("opamp", CMD_STICKER_OPAMP, "Elemento: Amplificador Op-Amp"),
                MakeAct("resistor", CMD_STICKER_RESISTOR, "Elemento: Resistencia vectorial"),
                MakeAct("ejes", CMD_STICKER_AXES, "Elemento: Ejes XY"),
                MakeAct("nota_adhesiva", CMD_STICKER_NOTE, "Elemento: Nota adhesiva")
            }),
            MakeSubmenu("papel", "Plantillas de Papel", "Paper Templates", {
                MakeAct("siguiente", CMD_PAPER_NEXT, "Siguiente plantilla de papel"),
                MakeSep("sep_p1"),
                MakeAct("isometrico", CMD_PAPER_ISOMETRIC, "Papel Isom\xC3\xA9trico 30\xC2\xB0"),
                MakeAct("loglog", CMD_PAPER_LOGLOG, "Papel Log-Log"),
                MakeAct("polar", CMD_PAPER_POLAR, "Papel Polar"),
                MakeAct("smith", CMD_PAPER_SMITH, "Carta de Smith"),
                MakeAct("cornell", CMD_PAPER_CORNELL, "Plantilla Cornell"),
                MakeAct("pentagrama", CMD_PAPER_MUSIC, "Pentagrama musical")
            }),
            MakeSep("sep_m1"),
            MakeAct("stem", CMD_STEM_MENU, "Ingenier\xC3\xAD""a STEM (+F\xC3\xB3rmula / Circuito / Gr\xC3\xA1""fica)..."),
            MakeAct("estudio", CMD_STUDY_MENU, "Estudio SM-2 / Capas / Audio..."),
            MakeAct("accesibilidad", CMD_A11Y_CENTER, "Centro de Accesibilidad Universal..."),
            MakeAct("proveedores_ia", CMD_AI_PROVIDERS_VAULT, "Proveedores de IA y Claves API..."),
            MakeAct("panel_academico", CMD_TOGGLE_ACADEMIC, "Panel Acad\xC3\xA9mico (TEC Digital y HorariosTEC)"),
            MakeAct("tec_digital", CMD_ACADEMIC_SYNC_TEC, "Centro Acad\xC3\xA9mico TEC Digital... (Ctrl+Shift+T)"),
            MakeAct("matricula_tec", CMD_ACADEMIC_MATRICULA_TEC, "Matr\xC3\xAD""cula TEC Aut\xC3\xB3noma..."),
            MakeAct("paleta", CMD_COMMAND_PALETTE, "Paleta de comandos... (Ctrl+K)"),
            MakeSubmenu("conocimiento", "Conocimiento, Grafo y Plantillas", "Knowledge & Databases", {
                MakeAct("diaria", CMD_OPEN_DAILY_NOTE, "Abrir o crear Nota Diaria (hoy)"),
                MakeAct("grafo", CMD_TOGGLE_GRAPH_VIEW, "Mostrar / Ocultar Vista de Grafo"),
                MakeAct("grafo_local", CMD_GRAPH_LOCAL_FILTER, "Grafo Local y Filtros de Nodos..."),
                MakeAct("backlinks", CMD_VIEW_BACKLINKS, "Panel de Backlinks, Salientes, Menciones y Enlaces Rotos..."),
                MakeAct("buscar_boveda", CMD_VAULT_SEARCH_RENAME, "Buscar en B\xC3\xB3veda, Filtros y Renombrado Propagado..."),
                MakeAct("esquema", CMD_DOCUMENT_OUTLINE, "Esquema de Encabezados y Contador de Palabras..."),
                MakeAct("portada", CMD_NOTE_COVER_PAPER, "Cambiar Portada y Papel del Cuaderno..."),
                MakeAct("plantilla", CMD_NEW_TEMPLATE_NOTE, "Crear nota desde plantilla..."),
                MakeAct("propiedades", CMD_EDIT_PROPERTIES, "Propiedades de nota (Frontmatter)..."),
                MakeSep("sep_k1"),
                MakeAct("sincronizado", CMD_INSERT_SYNCED_BLOCK, "Insertar bloque sincronizado..."),
                MakeAct("guardar_elemento", CMD_SAVE_REUSABLE_SNIPPET, "Guardar selecci\xC3\xB3n en biblioteca de elementos..."),
                MakeAct("usar_elemento", CMD_INSERT_REUSABLE_SNIPPET, "Gestor de elementos y pegatinas guardadas..."),
                MakeAct("exportar_adhesivas", CMD_EXPORT_STICKY_NOTES, "Exportar notas adhesivas..."),
                MakeAct("lectura", CMD_TOGGLE_READING_VIEW, "Alternar Vista de Lectura / Edici\xC3\xB3n"),
                MakeSep("sep_k2"),
                MakeAct("insertar_base", CMD_INSERT_STRUCTURED_DB, "Insertar Base de Datos Estructurada (.base)"),
                MakeAct("editar_base", CMD_DB_EDITOR_MGR, "Editor de Base de Datos (Columnas / F\xC3\xB3rmulas / Vistas)..."),
                MakeAct("formulario_base", CMD_DB_SUBMIT_FORM, "Formulario Conectado a Base de Datos..."),
                MakeAct("boton_accion", CMD_DB_ACTION_BUTTON, "Ejecutar Bot\xC3\xB3n de Acci\xC3\xB3n (Automatizaci\xC3\xB3n)"),
                MakeAct("panel_base", CMD_TOGGLE_DB_PANEL, "Mostrar / Ocultar Panel Visual de Base de Datos", "",
                    [](const SesionDocumento& s) { return s.paneles.panelBaseVisible ? "Ocultar Panel Visual de Base de Datos" : "Mostrar Panel Visual de Base de Datos (9 vistas)"; }),
                MakeAct("siguiente_vista_base", CMD_CYCLE_DB_VIEW, "Siguiente Vista de Base (Tabla / Lista / Galer\xC3\xAD""a / Kanban / Calendario / Mapa)"),
                MakeAct("reglas_base", CMD_AUTOMATION_RULES, "Reglas de Automatizaci\xC3\xB3n de Base..."),
                MakeAct("exportar_base", CMD_EXPORT_BASE_FILE, "Exportar archivo .base..."),
                MakeAct("importar_base", CMD_IMPORT_BASE_FILE, "Importar archivo .base..."),
                MakeSep("sep_k3"),
                MakeAct("perfil_tema", CMD_EXPORT_KEYMAP_LOAD_THEME, "Exportar Atajos / Cargar Perfil de Tema (.json)..."),
                MakeAct("web_clipper", CMD_WEB_CLIPPER_CAPTURE, "Capturar P\xC3\xA1gina Web (Web Clipper)..."),
                MakeAct("comentarios", CMD_ANCHORED_COMMENTS, "Comentarios Anclados y @Menciones..."),
                MakeAct("panel_comentarios", CMD_TOGGLE_COMMENTS_PANEL, "Mostrar / Ocultar Panel de Comentarios", "",
                    [](const SesionDocumento& s) { return s.paneles.panelComentariosVisible ? "Ocultar Panel de Comentarios" : "Mostrar Panel de Comentarios"; }),
                MakeSep("sep_k4"),
                MakeAct("atajos", CMD_CUSTOM_SHORTCUTS, "Personalizar Atajos de Teclado..."),
                MakeAct("orientacion_barra", CMD_TOOLBAR_ORIENTATION, "Cambiar orientaci\xC3\xB3n de barra (Superior / Izquierda / Derecha)"),
                MakeAct("css_personalizado", CMD_EDIT_CUSTOM_CSS, "Editar Fragmentos CSS Personalizados..."),
                MakeActById("restaurar_ajustes", "ajustes.restaurar", "Restaurar mis ajustes de antes", "Restore previous settings")
            }),
            MakeSep("sep_m2"),
            MakeAct("agregar_pagina", CMD_ADD_PAGE, "A\xC3\xB1""adir p\xC3\xA1gina"),
            MakeActById("duplicar_pagina", "pagina.duplicar", "Duplicar p\xC3\xA1gina actual", "Duplicate active page"),
            MakeActById("reordenar_pagina", "pagina.reordenar", "Reordenar p\xC3\xA1gina", "Reorder page"),
            MakeAct("rotar_pagina", CMD_ROTATE_PAGE, "Rotar p\xC3\xA1gina 90\xC2\xB0"),
            MakeAct("eliminar_pagina", CMD_DEL_PAGE, "Eliminar p\xC3\xA1gina actual"),
            MakeAct("deshacer", CMD_UNDO, "Deshacer (Ctrl+Z)"),
            MakeAct("rehacer", CMD_REDO, "Rehacer (Ctrl+Y)"),
            MakeAct("regla", CMD_TOGGLE_RULER, "Regla graduada"),
            MakeAct("minimapa", CMD_TOGGLE_MINIMAP, "Minimapa de lienzo"),
            MakeAct("concentracion", CMD_FOCUS_MODE, "Modo Concentraci\xC3\xB3n"),
            MakeSep("sep_m3"),
            MakeAct("modo_gpu", CMD_TOGGLE_GPU_ACCEL, "Modo Ultra Eficiente (0% GPU) / Acelerado", "",
                [](const SesionDocumento& s) { return s.hardwareGpuEnabled ? "Cambiar a Modo Ultra Eficiente (0% GPU)" : "Modo Ultra Eficiente activo (0% GPU) - Activar GPU"; },
                [](const SesionDocumento& s) { return !s.hardwareGpuEnabled; }),
            MakeAct("liberar_ram", CMD_MEDIA_TRIM_MEMORY, "Liberar cach\xC3\xA9 y RAM ahora")
        };
        RegistrarSuperficie(std::move(m));
    }

    // 7. Menu Contextual del Lienzo
    {
        ElementoUi m{};
        m.id = "menu.contextual_lienzo";
        m.etiquetaEs = "Men\xC3\xBA contextual del lienzo";
        m.etiquetaEn = "Canvas context menu";
        m.tipo = TipoElementoUi::Menu;
        m.hijos = {
            MakeAct("cortar", CMD_CLIPBOARD_CUT, "Cortar (Ctrl+X)"),
            MakeAct("copiar", CMD_CLIPBOARD_COPY, "Copiar (Ctrl+C)"),
            MakeAct("recortar_imagen", CMD_SNIP_REGION_AS_IMAGE, "Copiar recorte de regi\xC3\xB3n como imagen (Ctrl+Shift+C)"),
            MakeAct("pegar", CMD_CLIPBOARD_PASTE, "Pegar (Ctrl+V)"),
            MakeAct("copia_impresa", CMD_INSERT_PRINTOUT, "Insertar copia impresa (PDF / Word / PowerPoint / Excel)..."),
            MakeSubmenu("multimedia", "Insertar multimedia", "Insert media", {
                MakeAct("enlace", CMD_INSERT_LINK_CARD, "Insertar enlace interactivo..."),
                MakeAct("gif", CMD_INSERT_GIF, "Insertar GIF animado..."),
                MakeAct("video", CMD_INSERT_VIDEO_CLIP, "Insertar video reproducible..."),
                MakeAct("html", CMD_INSERT_HTML_EMBED, "Insertar bloque HTML animado...")
            }),
            MakeAct("espaciado_hojas", CMD_ADJUST_SHEET_SPACING, "Espacio personalizado entre hojas..."),
            MakeAct("espacio_vertical", CMD_INSERT_VERTICAL_SPACE, "Insertar / quitar espacio vertical desde aqu\xC3\xAD..."),
            MakeAct("fijar_fondo", CMD_TOGGLE_LOCK_IN_PLACE, "Fijar / Desfijar copia impresa del fondo"),
            MakeAct("editar_hoja", CMD_EDIT_SHEET_CONTENT, "Editar hoja / Extraer texto editable..."),
            MakeAct("buscar_hoja", CMD_SEARCH_IN_THIS_SHEET, "Buscar en esta hoja...")
        };
        RegistrarSuperficie(std::move(m));
    }

    // 8. Panel de Apariencia (todos los controles apuntan a claves de RegistroAjustes!)
    {
        ElementoUi p{};
        p.id = "panel.apariencia";
        p.etiquetaEs = "Panel de Apariencia";
        p.etiquetaEn = "Appearance Panel";
        p.tipo = TipoElementoUi::Panel;
        p.hijos = {
            MakeSettingItem("tema", "apariencia.tema", "Tema visual", "Visual theme"),
            MakeSettingItem("opacidad_vidrio", "apariencia.opacidad_vidrio", "Opacidad del material transl\xC3\xBA""cido", "Glass opacity"),
            MakeSettingItem("reducir_transparencia", "apariencia.reducir_transparencia", "Reducir transparencia", "Reduce transparency"),
            MakeSettingItem("aumentar_contraste", "apariencia.aumentar_contraste", "Aumentar contraste", "Increase contrast"),
            MakeSettingItem("reducir_movimiento", "apariencia.reducir_movimiento", "Reducir movimiento", "Reduce motion")
        };
        RegistrarSuperficie(std::move(p));
    }

    // 9. Dialogos automatizables por agentes (dialogo.llenar + dialogo.confirmar)
    RegistrarDialogo({
        "dialogo.exportar_pdf", "Exportar PDF", "Export PDF", "archivo.exportar_pdf",
        {
            { "ruta", "Ruta de destino (.pdf)", "string", "", {}, false },
            { "incluir_capas", "Incluir capas exportables", "boolean", true, {}, false }
        }
    });
    RegistrarDialogo({
        "dialogo.formula", "Insertar f\xC3\xB3rmula matem\xC3\xA1tica", "Insert math formula", "stem.add_formula",
        {
            { "expresion", "Expresi\xC3\xB3n (#varsub / unidades)", "string", "F = 10 * 9.81", {}, true },
            { "paso_anterior", "Paso anterior (opcional)", "string", "", {}, false }
        }
    });
    RegistrarDialogo({
        "dialogo.circuito", "Resolver circuito MNA", "Solve MNA circuit", "stem.add_circuit",
        {
            { "netlist", "Netlist SPICE", "string", "V1 1 0 12\nR1 1 2 1000\nR2 2 0 1000", {}, true },
            { "frecuencia_hz", "Frecuencia (Hz, 0 = DC)", "number", 0.0, {}, false }
        }
    });
    RegistrarDialogo({
        "dialogo.grafica_2d", "Insertar gr\xC3\xA1""fica 2D", "Insert 2D plot", "stem.add_plot",
        {
            { "expresion", "Funci\xC3\xB3n y(x) o CSV", "string", "sin(x)", {}, true },
            { "x_min", "x m\xC3\xADnimo", "number", -6.28, {}, false },
            { "x_max", "x m\xC3\xA1ximo", "number", 6.28, {}, false }
        }
    });
    RegistrarDialogo({
        "dialogo.capa_nueva", "Nueva capa", "New layer", "capas.add",
        {
            { "nombre", "Nombre de capa", "string", "Anotaciones", {}, true }
        }
    });
    RegistrarDialogo({
        "dialogo.titulo_documento", "Renombrar cuaderno", "Rename notebook", "documento.titulo",
        {
            { "titulo", "Nuevo t\xC3\xADtulo", "string", "Cuaderno de estudio", {}, true }
        }
    });
    RegistrarDialogo({
        "dialogo.bloqueo_nota", "Bloquear o desbloquear nota", "Lock or unlock note", "seguridad.bloquear_nota",
        {
            { "contrasena", "Contrase\xC3\xB1""a", "string", "", {}, true }
        }
    });
}

// ---------------- NavegadorInterfaz ----------------

json NavegadorInterfaz::DescribirInterfaz(
    const SesionDocumento& sesion,
    const RegistroInterfaz& regUi,
    const RegistroComandos& regCmds,
    const RegistroAjustes& regAjustes) const
{
    json out = {
        { "ok", true },
        { "menu_abierto", menuAbiertoRuta_ },
        { "dialogo_abierto", dialogoAbiertoId_ },
        { "campos_dialogo", camposDialogoActual_ },
        { "arbol", regUi.ExportarArbolJson(sesion, regCmds, regAjustes, sesion.showExperimental) }
    };
    if (!menuAbiertoRuta_.empty()) {
        if (const auto* m = regUi.ResolverRuta(menuAbiertoRuta_)) {
            out["menu_abierto_detalle"] = SerializarNodoUi(*m, "", sesion, regCmds, regAjustes, sesion.showExperimental);
        }
    }
    return out;
}

json NavegadorInterfaz::AbrirMenu(
    SesionDocumento& sesion,
    const RegistroInterfaz& regUi,
    const RegistroComandos& regCmds,
    const RegistroAjustes& regAjustes,
    const std::string& rutaMenu,
    const IdentidadAgente& actor)
{
    const auto ev = sesion.gestorPermisos.Evaluar(actor, AmbitoPermiso::Leer, false, "abrir menu " + rutaMenu);
    if (!ev.permitido) {
        return json{ { "ok", false }, { "permiso_denegado", true }, { "error", ev.razon } };
    }
    const auto* node = regUi.ResolverRuta(rutaMenu);
    if (!node) {
        return json{ { "ok", false }, { "error", "Ruta de menu no encontrada: " + rutaMenu } };
    }
    if (node->tipo != TipoElementoUi::Menu && node->tipo != TipoElementoUi::Submenu && node->tipo != TipoElementoUi::Panel) {
        return json{ { "ok", false }, { "error", "La ruta no corresponde a un menu o submenu: " + rutaMenu } };
    }
    menuAbiertoRuta_ = rutaMenu;
    sesion.bitacora.Registrar(actor, "interfaz", "abrir_menu:" + rutaMenu, true, "Menu abierto");
    sesion.EmitirEvento("interfaz.menu_abierto", { { "ruta", rutaMenu } });
    return json{
        { "ok", true },
        { "ruta", rutaMenu },
        { "contenido", SerializarNodoUi(*node, "", sesion, regCmds, regAjustes, sesion.showExperimental) }
    };
}

ResultadoComando NavegadorInterfaz::ActivarElemento(
    SesionDocumento& sesion,
    const RegistroInterfaz& regUi,
    const RegistroComandos& regCmds,
    RegistroAjustes& regAjustes,
    const std::string& rutaElemento,
    const json& args,
    const IdentidadAgente& actor)
{
    const auto* node = regUi.ResolverRuta(rutaElemento);
    if (!node) {
        ResultadoComando r{};
        r.ok = false;
        r.mensaje = "Elemento de interfaz no encontrado: " + rutaElemento;
        return r;
    }

    if (node->tipo == TipoElementoUi::Menu || node->tipo == TipoElementoUi::Submenu) {
        menuAbiertoRuta_ = rutaElemento;
        ResultadoComando r{};
        r.ok = true;
        r.comandoId = rutaElemento;
        r.mensaje = "Menu abierto: " + node->etiquetaEs;
        r.datos = SerializarNodoUi(*node, "", sesion, regCmds, regAjustes, sesion.showExperimental);
        return r;
    }

    if (node->tipo == TipoElementoUi::Ajuste) {
        ResultadoComando r{};
        r.comandoId = node->settingKey;
        if (!args.contains("valor")) {
            const auto rd = regAjustes.Leer(sesion, node->settingKey, actor);
            r.ok = rd.ok;
            r.permisoDenegado = rd.permisoDenegado;
            r.mensaje = rd.mensaje;
            r.datos = { { "clave", rd.clave }, { "valor", rd.valorActual } };
            return r;
        }
        const auto wr = regAjustes.Escribir(sesion, node->settingKey, args["valor"], actor);
        r.ok = wr.ok;
        r.permisoDenegado = wr.permisoDenegado;
        r.requiereConfirmacion = wr.requiereConfirmacion;
        r.mensaje = wr.mensaje;
        r.datos = { { "clave", wr.clave }, { "valor_anterior", wr.valorAnterior }, { "valor_actual", wr.valorActual } };
        return r;
    }

    // Elemento de accion o boton de barra: ejecuta el MISMO comando del registro!
    json mergedArgs = node->argsFijos.is_object() ? node->argsFijos : json::object();
    if (args.is_object()) {
        for (auto it = args.begin(); it != args.end(); ++it) mergedArgs[it.key()] = it.value();
    }
    ContextoComando ctx{ sesion, &regAjustes, actor };
    auto res = regCmds.Ejecutar(node->commandId, ctx, mergedArgs);
    sesion.bitacora.Registrar(actor, "interfaz", "activar:" + rutaElemento, res.ok, res.mensaje, { { "comando_id", node->commandId } });
    return res;
}

ResultadoComando NavegadorInterfaz::ElegirOpcion(
    SesionDocumento& sesion,
    const RegistroInterfaz& regUi,
    const RegistroComandos& regCmds,
    RegistroAjustes& regAjustes,
    const std::string& rutaOValor,
    const json& valor,
    const IdentidadAgente& actor)
{
    std::string ruta = rutaOValor;
    if (!menuAbiertoRuta_.empty() && regUi.ResolverRuta(ruta) == nullptr) {
        const std::string rel = menuAbiertoRuta_ + "/" + rutaOValor;
        if (regUi.ResolverRuta(rel) != nullptr) ruta = rel;
    }
    json a = json::object();
    if (!valor.is_null()) a["valor"] = valor;
    return ActivarElemento(sesion, regUi, regCmds, regAjustes, ruta, a, actor);
}

json NavegadorInterfaz::AbrirDialogo(
    SesionDocumento& sesion,
    const RegistroInterfaz& regUi,
    const std::string& dialogoId,
    const IdentidadAgente& actor)
{
    const auto* dlg = regUi.BuscarDialogo(dialogoId);
    if (!dlg) return json{ { "ok", false }, { "error", "Dialogo desconocido: " + dialogoId } };
    dialogoAbiertoId_ = dialogoId;
    camposDialogoActual_ = json::object();
    for (const auto& c : dlg->campos) {
        camposDialogoActual_[c.nombre] = c.valorPorDefecto;
    }
    sesion.bitacora.Registrar(actor, "interfaz", "dialogo.abrir:" + dialogoId, true, "Dialogo abierto");
    return json{
        { "ok", true },
        { "dialogo_id", dialogoId },
        { "titulo", dlg->tituloEs },
        { "campos", camposDialogoActual_ }
    };
}

json NavegadorInterfaz::LlenarDialogo(
    SesionDocumento& sesion,
    const RegistroInterfaz& regUi,
    const std::string& dialogoId,
    const json& campos,
    const IdentidadAgente& actor)
{
    const std::string targetId = dialogoId.empty() ? dialogoAbiertoId_ : dialogoId;
    const auto* dlg = regUi.BuscarDialogo(targetId);
    if (!dlg) return json{ { "ok", false }, { "error", "Dialogo desconocido: " + targetId } };
    if (dialogoAbiertoId_ != targetId) {
        AbrirDialogo(sesion, regUi, targetId, actor);
    }
    if (campos.is_object()) {
        for (auto it = campos.begin(); it != campos.end(); ++it) {
            camposDialogoActual_[it.key()] = it.value();
        }
    }
    sesion.bitacora.Registrar(actor, "interfaz", "dialogo.llenar:" + targetId, true, "Campos actualizados");
    return json{ { "ok", true }, { "dialogo_id", targetId }, { "campos", camposDialogoActual_ } };
}

ResultadoComando NavegadorInterfaz::ConfirmarDialogo(
    SesionDocumento& sesion,
    const RegistroInterfaz& regUi,
    const RegistroComandos& regCmds,
    RegistroAjustes& regAjustes,
    const std::string& dialogoId,
    const IdentidadAgente& actor)
{
    const std::string targetId = dialogoId.empty() ? dialogoAbiertoId_ : dialogoId;
    const auto* dlg = regUi.BuscarDialogo(targetId);
    if (!dlg) {
        ResultadoComando r{};
        r.ok = false;
        r.mensaje = "Dialogo desconocido: " + targetId;
        return r;
    }
    ContextoComando ctx{ sesion, &regAjustes, actor };
    auto res = regCmds.Ejecutar(dlg->comandoConfirmarId, ctx, camposDialogoActual_);
    sesion.bitacora.Registrar(actor, "interfaz", "dialogo.confirmar:" + targetId, res.ok, res.mensaje, { { "comando_id", dlg->comandoConfirmarId } });
    if (res.ok) {
        dialogoAbiertoId_.clear();
        camposDialogoActual_ = json::object();
    }
    return res;
}

} // namespace CuadernU::Core
