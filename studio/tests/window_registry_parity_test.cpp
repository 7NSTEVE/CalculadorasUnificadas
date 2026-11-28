// Paridad ventana <-> registro (paso 1 del cambio de orden del 28-nov-2026).
//
// Para cada orden de la ventana que no abre diálogos, compara su efecto en CuadernU.exe real (oculto,
// por la misma ruta que los botones y Ctrl+K: ExecuteToolbarCommand) con su efecto en el registro único
// sin ventana, partiendo del mismo cuaderno. Mira qué cambió en cada lado (documento, herramienta,
// capas, deshacer, paneles, apariencia) y exige lo mismo. Así se ve cualquier orden que la ventana no
// haga, o que haga distinto de lo que usan MCP y los agentes.
//
// Las órdenes que abren un diálogo, una ventana, el micrófono, la voz o una captura de la pantalla no
// se ejecutan aquí (no habría nadie que las conteste, o harían ruido o tomarían datos de la persona).
// Las diferencias que hoy existen están en kDiferenciasConocidas: esa lista solo puede achicarse. La
// prueba falla si aparece una diferencia nueva o si una de la lista ya no ocurre y sigue anotada.
//
// Uso: WindowRegistryParityTest <ruta de CuadernU.exe> <carpeta de trabajo dentro de build/>

#include "../app/studio_command_ids.hpp"
#include "../app_core/agent_parity_bridge.hpp"
#include "../core/cudoc_storage.hpp"
#include "../core/utf_conv.hpp"
#include "../mcp/mcp_gui_ipc.hpp"

#include <nlohmann/json.hpp>

#include <cmath>
#include <filesystem>
#include <iostream>
#include <map>
#include <set>
#include <string>

namespace fs = std::filesystem;
using json = nlohmann::json;
using namespace DocStudio::CmdIds;
using namespace CuadernU::Core;

namespace {

// Abren un diálogo o una ventana, usan el micrófono o la voz, capturan la pantalla o abren el navegador.
const std::set<int> kNoEjecutar = {
    CMD_A11Y_CENTER, CMD_A11Y_TTS_SPEAK, CMD_A11Y_TTS_STOP, CMD_ACADEMIC_CALENDAR_TEC,
    CMD_ACADEMIC_EVALS_TEC, CMD_ACADEMIC_MALLA_TEC, CMD_ACADEMIC_MATRICULA_TEC, CMD_ACADEMIC_NOTAS_TEC,
    CMD_ACADEMIC_PLAGIO_TEC, CMD_ACADEMIC_SEARCH_MATERIALS, CMD_ACADEMIC_SOLVE_SCHEDULE,
    CMD_ACADEMIC_SYNC_TEC, CMD_ADD_BODE_PLOT, CMD_ADD_CALC_CARD, CMD_ADD_CIRCUIT, CMD_ADD_CODE_BLOCK,
    CMD_ADD_FORMULA, CMD_ADD_KMAP, CMD_ADD_MATRIX_SEL, CMD_ADD_PHASOR_DIAG, CMD_ADD_PLOT, CMD_ADD_PLOT_3D,
    CMD_ADD_TABLE, CMD_ADD_TAPE, CMD_ADD_TRANSIENT_LAPLACE, CMD_ADJUST_SHEET_SPACING, CMD_ADV_MATH,
    CMD_AI_PROVIDERS_VAULT, CMD_AI_SETTINGS, CMD_ANCHORED_COMMENTS, CMD_AUDIO_BOOKMARK,
    CMD_AUDIO_EXPORT_HTML5, CMD_AUDIO_EXPORT_WAV, CMD_AUDIO_IMPORT, CMD_AUDIO_MERGE_WAV,
    CMD_AUDIO_PAUSE_RESUME, CMD_AUDIO_REC, CMD_AUDIO_SEARCH_SEEK, CMD_AUDIO_SKIP_BACK, CMD_AUDIO_SKIP_FWD,
    CMD_AUDIO_TRANSCRIBE, CMD_AUTOMATION_RULES, CMD_AUTO_EXTRACT_TASKS_ICS, CMD_AUTO_QUIZ_GENERATOR,
    CMD_AUTO_SYNC_WATCHER, CMD_BACKUP_RESTORE_MGR, CMD_CASIO_REVERSE_KEYS, CMD_CHECK_MY_WORK, CMD_CHECK_STEP,
    CMD_CHEMISTRY_BALANCER, CMD_CIRCUIT_TOPO_AUDIT, CMD_COMMAND_PALETTE, CMD_COMPARE_4_CASIO,
    CMD_CONFLICT_MERGE, CMD_CONTENT_VIEWS, CMD_CONTROL_BLOCK_LAB, CMD_CUSTOM_INK_COLOR, CMD_CUSTOM_SHORTCUTS,
    CMD_DB_EDITOR_MGR, CMD_DB_SUBMIT_FORM, CMD_DOCUMENT_OUTLINE, CMD_EDIT_CUSTOM_CSS, CMD_EDIT_PROPERTIES,
    CMD_EDIT_SHEET_CONTENT, CMD_ENG_TOOLBOX, CMD_EXAM_PIN_LOCK, CMD_EXAM_VARIANTS_LMS, CMD_EXPORT_ANKI_DECK,
    CMD_EXPORT_BASE_FILE, CMD_EXPORT_CIRCUIT, CMD_EXPORT_CSV, CMD_EXPORT_DOCX, CMD_EXPORT_DXF,
    CMD_EXPORT_KEYMAP_LOAD_THEME, CMD_EXPORT_LAB_HTML, CMD_EXPORT_MARKDOWN, CMD_EXPORT_ONENOTE_HTML,
    CMD_EXPORT_PAGE_IMAGE, CMD_EXPORT_PDF, CMD_EXPORT_PPTX, CMD_EXPORT_STICKY_NOTES, CMD_EXPORT_SVG,
    CMD_EXPORT_UNIVERSAL_PKG, CMD_EXPORT_XLSX, CMD_FILE_MENU, CMD_FOLDER_SYNC_3MODES, CMD_FORMULA_AST_SEARCH,
    CMD_FREEZE_PROJECTOR, CMD_FTS_SEARCH, CMD_GEMINI_NOTEBOOK_CONNECT, CMD_GEMINI_NOTEBOOK_HUB,
    CMD_GEMINI_NOTEBOOK_MCP_CONFIG, CMD_GEMINI_NOTEBOOK_OPEN_WEB, CMD_GEMINI_NOTEBOOK_SEND_DOC,
    CMD_GEMINI_NOTEBOOK_SEND_URL, CMD_GEMINI_NOTEBOOK_SYNC_TEC, CMD_GLOBAL_SCREEN_CAPTURE,
    CMD_GRAPH_LOCAL_FILTER, CMD_GROUNDED_AI_CITATIONS, CMD_HTR_TO_MATH, CMD_HTR_TO_TEXT,
    CMD_IMPORT_BASE_FILE, CMD_IMPORT_DOCX, CMD_IMPORT_IMAGE_MULTI, CMD_IMPORT_JSON_CANVAS,
    CMD_IMPORT_MARKDOWN, CMD_IMPORT_NOTION_PAGE, CMD_IMPORT_ONENOTE_HTML, CMD_IMPORT_PDF_TO_CANVAS,
    CMD_IMPORT_PPTX, CMD_IMPORT_STUDY_DECK, CMD_IMPORT_UNIVERSAL_PKG, CMD_IMPORT_XLSX, CMD_INSERT_GIF,
    CMD_INSERT_HTML_EMBED, CMD_INSERT_IMAGE, CMD_INSERT_LINK_CARD, CMD_INSERT_PRINTOUT,
    CMD_INSERT_REUSABLE_SNIPPET, CMD_INSERT_SYNCED_BLOCK, CMD_INSERT_VERTICAL_SPACE, CMD_INSERT_VIDEO_CLIP,
    CMD_INTEROP_MENU, CMD_JSON_CANVAS_EXPORT, CMD_LAN_QR, CMD_LAYERS_MANAGER, CMD_LAYER_ADD, CMD_LOCAL_QA,
    CMD_LOCK_NOTE_PASSPHRASE, CMD_MEETING_MINUTES_ICS, CMD_MERGE_PDF, CMD_MIGRATE_NOTEBOOK,
    CMD_MORE_OVERFLOW, CMD_NEW_TEMPLATE_NOTE, CMD_NOTE_COVER_PAPER, CMD_OCR_CONFIRM_FORMULA, CMD_OPEN,
    CMD_OPEN_DRAFTS, CMD_OPEN_ENCRYPTED, CMD_OPEN_PROJECTOR, CMD_OPEN_VAULT_LIBRARY, CMD_PARAM_SLIDER,
    CMD_PASTE_AS_HANDWRITING, CMD_PDF_ANNOTATIONS_MGR, CMD_PRINT, CMD_QUICK_CAMERA_LAUNCH,
    CMD_QUICK_PHOTO_TRAY, CMD_RECOGNIZE_CIRCUIT, CMD_REPLAY_TOGGLE, CMD_SAVE_CUDOC, CMD_SAVE_ENCRYPTED,
    CMD_SAVE_REUSABLE_SNIPPET, CMD_SCAN_RECTIFY_TO_PDF, CMD_SEARCH_IN_THIS_SHEET, CMD_SELECTIVE_PDF_EXPORT,
    CMD_SHARE_LINKS_MGR, CMD_SIGN_PDF, CMD_SPLIT_PDF, CMD_STATIC_SITE_PUBLISH, CMD_STEM_MENU,
    CMD_STUDY_BIBLIOGRAPHY_CITE, CMD_STUDY_CONCEPT_MAP, CMD_STUDY_DECK, CMD_STUDY_MENU, CMD_STUDY_POMODORO,
    CMD_STUDY_PROGRESS_TIMER, CMD_STUDY_TUTOR_STEP, CMD_SUMMARIZE_NOTES, CMD_TAG_OBJECT_BOARD, CMD_TEACH_ME,
    CMD_TOGGLE_LAN_COLLAB_SERVER, CMD_TRANSLATE_SELECTION, CMD_TUTOR_WHITEBOARD_OPEN, CMD_VAR_INSPECTOR,
    CMD_VAULT_SEARCH_RENAME, CMD_VERIFY_SIG, CMD_VERSION_HISTORY, CMD_VIEW_ATTACHMENTS, CMD_VIEW_BACKLINKS,
    CMD_WEB_CLIPPER_CAPTURE,
};

// Diferencias ventana <-> registro que existían el 28-nov-2026 (primera corrida). Solo puede achicarse:
// cada orden que se pase al registro sale de aquí.
const std::set<std::string> kDiferenciasConocidas = {
    // Formato de texto, fijar, duplicar, cortar, recortar región y anclar: la ventana solo actúa sobre
    // lo seleccionado; el registro toma el último objeto o crea uno.
    "objeto.text_bold", "objeto.text_italic", "objeto.text_underline", "objeto.text_bullet_list",
    "objeto.text_checkbox_toggle", "objeto.toggle_lock_in_place", "objeto.duplicate_objects",
    "objeto.clipboard_cut", "objeto.snip_region_as_image", "general.anchor_ink", "tinta.restyle_ink",
    "multimedia.textbox_url_to_linkcard",
    // Pegar, nota diaria, base de datos, hoja de fórmulas y tarjeta de calculadora: la ventana inserta
    // y el registro no (o al revés).
    "objeto.clipboard_paste", "conocimiento.open_daily_note", "base.insert_structured_db",
    "estudio.study_formula_glossary", "calculadora.insertar_tarjeta", "general.cycle_db_view",
    // Pestañas: el registro abre una pestaña nueva; la ventana cambia el documento de la actual.
    "cuaderno.new_tab", "cuaderno.quick_note",
    // En la ventana «Tema» abre el panel de Apariencia para elegir; en el registro cambia el tema.
    "vista.theme_selector",
};

// Campos comparables del estado (SesionDocumento::DescribirEstadoJson).
const char* const kCampos[] = {
    "/documento/paginas", "/documento/pagina_activa", "/documento/objetos_en_objetivo",
    "/documento/objetos_lienzo", "/documento/modo", "/documento/doble_pagina", "/documento/bloqueado_edicion",
    "/herramienta/activa", "/herramienta/color_hex", "/herramienta/grosor", "/herramienta/opacidad",
    "/herramienta/estabilizacion", "/herramienta/estilo", "/herramienta/formas_al_mantener",
    "/herramienta/tachar_para_borrar", "/herramienta/ajustar_cuadricula", "/herramienta/borrador_parcial",
    "/herramienta/filtro_borrador", "/capas", "/historial/puede_deshacer", "/historial/puede_rehacer",
    "/historial/pasos_deshacer", "/historial/pasos_rehacer", "/paneles/barra_lateral", "/paneles/inspector",
    "/paneles/busqueda", "/paneles/panel_base", "/paneles/panel_comentarios", "/paneles/grafo",
    "/paneles/modo_lectura", "/paneles/minimapa", "/paneles/modo_concentracion", "/paneles/modo_presentador",
    "/paneles/vista_dividida", "/paneles/vista_dividida_vertical", "/apariencia/tema", "/apariencia/modo",
    "/apariencia/reducir_transparencia", "/apariencia/aumentar_contraste", "/apariencia/reducir_movimiento",
    "/experimentales_visibles", "/pestanas", "/pestana_activa",
};

json Campo(const json& estado, const char* ptr) {
    const json::json_pointer p(ptr);
    return estado.contains(p) ? estado.at(p) : json();
}

// Qué cambió entre antes y después: campo -> valor nuevo. El zoom se compara por dirección, porque la
// ventana acerca alrededor del centro de la vista y el registro alrededor del origen.
std::map<std::string, json> Cambios(const json& antes, const json& despues) {
    std::map<std::string, json> out;
    for (const char* c : kCampos) {
        const json a = Campo(antes, c);
        const json d = Campo(despues, c);
        if (a != d) out[c] = d;
    }
    const json za = Campo(antes, "/camara/zoom");
    const json zd = Campo(despues, "/camara/zoom");
    if (za.is_number() && zd.is_number() && std::fabs(zd.get<double>() - za.get<double>()) > 1e-6) {
        out["/camara/zoom"] = (zd.get<double>() > za.get<double>()) ? "acerca" : "aleja";
    }
    if (Campo(antes, "/documento/revision") != Campo(despues, "/documento/revision")) out["/documento/revision"] = "cambia";
    return out;
}

std::string Describir(const std::map<std::string, json>& cambios) {
    std::string s;
    for (const auto& [k, v] : cambios) s += (s.empty() ? "" : ", ") + k + "=" + v.dump();
    return s.empty() ? "(nada)" : s;
}

struct Ventana {
    DocStudio::Mcp::McpGuiInstanceManager mgr;
    std::wstring exe;
    std::wstring perfil;

    bool Abrir() {
        DocStudio::Mcp::LiveGuiInstanceInfo info;
        std::string err;
        if (mgr.SpawnBackgroundGui(exe, perfil, 1280, 800, "porcelain", "paginated", true, info, &err)) return true;
        std::cerr << "[FAIL] No se pudo abrir CuadernU.exe: " << err << "\n";
        return false;
    }
    void Cerrar() { mgr.CloseAllBackgroundGuis(); }
    bool Pedir(const json& req, json& resp, int timeoutMs = 6000) {
        std::string err;
        return mgr.SendRequest(req, resp, "", timeoutMs, &err) && resp.is_object();
    }
};

} // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        std::cerr << "Uso: WindowRegistryParityTest <CuadernU.exe> <carpeta de trabajo>\n";
        return 2;
    }
    const fs::path work = fs::path(DocStudio::Utf8ToWide(argv[2]));
    std::error_code ec;
    fs::remove_all(work, ec);
    fs::create_directories(work / "perfil", ec);

    // Cuaderno de partida (datos de prueba, solo aquí): dos páginas, un texto con enlace, un trazo y una figura.
    const auto actor = IdentidadAgente::UsuarioLocal(true);
    const fs::path semilla = work / "semilla.cudoc";
    {
        PuenteParidadAgente b;
        ContextoComando ctx{ b.Sesion(), &b.Ajustes(), actor };
        b.Comandos().Ejecutar("pagina.agregar", ctx, json::object());
        b.Comandos().Ejecutar("pagina.anterior", ctx, json::object());
        b.Comandos().Ejecutar("objeto.agregar_texto", ctx, { { "texto", "Prueba de paridad https://example.org" } });
        b.Comandos().Ejecutar("tinta.trazar", ctx, { { "puntos", json::array({ json::array({ 60, 60 }), json::array({ 140, 90 }), json::array({ 220, 70 }) }) } });
        b.Comandos().Ejecutar("objeto.agregar_forma", ctx, { { "forma", "elipse" } });
        std::string err;
        if (!DocStudio::CudocStorage::SaveToFile(semilla.wstring(), b.Sesion().doc, &err)) {
            std::cerr << "[FAIL] No se pudo guardar el cuaderno de partida: " << err << "\n";
            return 1;
        }
    }

    Ventana v;
    v.exe = DocStudio::Utf8ToWide(argv[1]);
    v.perfil = (work / "perfil").wstring();

    PuenteParidadAgente catalogo;
    std::set<std::string> diferencias;
    int probadas = 0;
    for (const auto& c : catalogo.Comandos().Todos()) {
        if (c.legacyCmdId == 0 || c.madurez != Madurez::Estable) continue;
        if (kNoEjecutar.count(static_cast<int>(c.legacyCmdId))) continue;

        // Registro sin ventana.
        PuenteParidadAgente h;
        ContextoComando hctx{ h.Sesion(), &h.Ajustes(), actor };
        h.Comandos().Ejecutar("archivo.abrir", hctx, { { "ruta", semilla.string() } });
        const json hAntes = h.Sesion().DescribirEstadoJson();
        h.Comandos().Ejecutar(c.id, hctx, json::object());
        const json hDespues = h.Sesion().DescribirEstadoJson();

        // Ventana real, una nueva para cada orden: mismo punto de partida que el registro.
        if (!v.Abrir()) return 1;
        json r;
        const bool abierto = v.Pedir({ { "action", "open_file_in_gui" }, { "path", semilla.string() } }, r, 15000) && r.value("ok", false);
        json wAntes, wDespues;
        if (v.Pedir({ { "action", "estado.describir" } }, r)) wAntes = r.value("estado", json::object());
        const bool respondio = v.Pedir({ { "action", "execute_command" }, { "command_id", c.legacyCmdId } }, r);
        if (v.Pedir({ { "action", "estado.describir" } }, r)) wDespues = r.value("estado", json::object());
        v.Cerrar();
        ++probadas;
        if (!abierto || !respondio || wAntes.empty() || wDespues.empty()) {
            diferencias.insert(c.id);
            std::cerr << "[DIF] " << c.id << ": la ventana no respondió (¿abrió un diálogo?)\n";
            continue;
        }
        auto cw = Cambios(wAntes, wDespues);
        auto ch = Cambios(hAntes, hDespues);
        // La cámara solo cuenta en las órdenes de zoom: al cambiar de modo o abrir algo la ventana
        // encuadra la página porque conoce el tamaño de la vista, y eso no es una diferencia de función.
        // En «Zoom 100 %» importa el valor final, no desde dónde se llega.
        const bool esZoom = (c.legacyCmdId == CMD_ZOOM_IN || c.legacyCmdId == CMD_ZOOM_OUT || c.legacyCmdId == CMD_ZOOM_RESET);
        const json zw = Campo(wDespues, "/camara/zoom");
        const json zh = Campo(hDespues, "/camara/zoom");
        const bool mismoZoomFinal = zw.is_number() && zh.is_number() && std::fabs(zw.get<double>() - zh.get<double>()) < 1e-6;
        if (!esZoom || (c.legacyCmdId == CMD_ZOOM_RESET && mismoZoomFinal)) {
            cw.erase("/camara/zoom");
            ch.erase("/camara/zoom");
        }
        if (cw != ch) {
            diferencias.insert(c.id);
            std::cerr << "[DIF] " << c.id << "\n      ventana:  " << Describir(cw) << "\n      registro: " << Describir(ch) << "\n";
        }
    }

    int fallas = 0;
    for (const auto& id : diferencias) {
        if (!kDiferenciasConocidas.count(id)) {
            std::cerr << "[FAIL] Diferencia nueva entre la ventana y el registro: " << id << "\n";
            ++fallas;
        }
    }
    for (const auto& id : kDiferenciasConocidas) {
        if (!diferencias.count(id)) {
            std::cerr << "[FAIL] " << id << " ya no difiere: sácala de kDiferenciasConocidas\n";
            ++fallas;
        }
    }
    std::cout << probadas << " órdenes comparadas; " << diferencias.size() << " con diferencias ("
              << kDiferenciasConocidas.size() << " conocidas).\n";
    fs::remove_all(work, ec);
    return fallas == 0 ? 0 : 1;
}
