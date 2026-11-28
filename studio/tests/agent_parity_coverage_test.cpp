#include "../app_core/agent_parity_bridge.hpp"
#include "../app/studio_command_ids.hpp"
#include "../core/cudoc_crypto.hpp"
#include "../core/cudoc_storage.hpp"
#include "../core/image_processing.hpp"
#include "../core/utf_conv.hpp"
#include "../interop/universal_formats_clipper.hpp"
#include "../mcp/mcp_server.hpp"
#include "../media/native_video_engine.hpp"
#include "../pdf/interop_openxml.hpp"
#include "../pdf/pdf_writer.hpp"
#include "../pdf/table_interop.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

int g_failures = 0;

void Check(bool cond, const std::string& msg) {
    if (!cond) {
        std::cerr << "[FAIL] " << msg << "\n";
        ++g_failures;
    }
}

std::string ReadWholeFile(const fs::path& p) {
    std::ifstream ifs(p, std::ios::binary);
    if (!ifs) return {};
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return oss.str();
}

bool ContainsFourByteEmoji(const std::string& s) {
    for (std::size_t i = 0; i < s.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if ((c & 0xF8u) == 0xF0u) return true;
    }
    return false;
}

bool ContainsBannedJargon(const std::string& s) {
    static const char* kBanned[] = {
        "(DPAPI)", "(SAPI)", "Windows SAPI", "(WebView2)", "(TrySuspend)",
        "(Media Foundation)", "(ISpellChecker)", "Direct2D Software"
    };
    for (const char* b : kBanned) {
        if (s.find(b) != std::string::npos) return true;
    }
    return false;
}

} // namespace

int main(int argc, char** argv) {
    using namespace CuadernU::Core;
    using namespace DocStudio;

    const fs::path studioRoot = (argc > 1) ? fs::path(argv[1]) : fs::current_path();
    const fs::path cmdIdsPath = studioRoot / "app" / "studio_command_ids.hpp";
    const std::string cmdIdsSrc = ReadWholeFile(cmdIdsPath);
    Check(!cmdIdsSrc.empty(), "Read studio/app/studio_command_ids.hpp");

    // 1. Independently parse EVERY actionable CmdId from studio_command_ids.hpp (excluding 3 Win32 child controls)
    const std::set<std::string> kChildControlIds = {
        "CMD_SEARCH_EDIT", "CMD_SIDEBAR_SCROLL", "CMD_INLINE_EDIT_CTRL"
    };
    std::set<std::uint16_t> expectedLegacyIds;
    std::regex re(R"(\b(CMD_[A-Z0-9_]+)\s*=\s*(\d+))");
    for (std::sregex_iterator it(cmdIdsSrc.begin(), cmdIdsSrc.end(), re), end; it != end; ++it) {
        const std::string name = (*it)[1].str();
        if (kChildControlIds.count(name) > 0) continue;
        expectedLegacyIds.insert(static_cast<std::uint16_t>(std::stoi((*it)[2].str())));
    }
    Check(expectedLegacyIds.size() >= 324u, "Parsed >= 324 actionable CmdIds independently: " + std::to_string(expectedLegacyIds.size()));

    PuenteParidadAgente bridge;
    const auto& regCmds = bridge.Comandos();
    const auto& regAjustes = bridge.Ajustes();
    const auto& regUi = bridge.Interfaz();

    Check(regCmds.Total() >= expectedLegacyIds.size() + 15u,
          "RegistroComandos covers all legacy CmdIds + 15 new Phase 1 commands");

    std::size_t missingLegacy = 0;
    for (const std::uint16_t lid : expectedLegacyIds) {
        if (!regCmds.BuscarPorLegacyId(lid)) {
            ++missingLegacy;
            std::cerr << "[FAIL] Legacy CmdId missing in RegistroComandos: " << lid << "\n";
        }
    }
    Check(missingLegacy == 0u, "100% of all actionable legacy CmdIds registered (missing=" + std::to_string(missingLegacy) + ")");

    // 2. Verify metadata, schema, permissions, zero emojis & zero banned jargon on ALL commands and settings
    for (const auto& c : regCmds.Todos()) {
        Check(!c.id.empty(), "Command id non-empty");
        Check(!c.nombreEs.empty() && !c.nombreEn.empty(), "Command bilingual names non-empty: " + c.id);
        Check(!c.descripcionEs.empty() && !c.descripcionEn.empty(), "Command bilingual descriptions non-empty: " + c.id);
        Check(!c.categoria.empty(), "Command category non-empty: " + c.id);
        Check(c.esquemaArgs.is_object(), "Command JSON schema valid object: " + c.id);
        Check(!ContainsFourByteEmoji(c.nombreEs) && !ContainsFourByteEmoji(c.descripcionEs), "Zero 4-byte emoji in command: " + c.id);
        Check(!ContainsBannedJargon(c.nombreEs) && !ContainsBannedJargon(c.descripcionEs), "Zero banned jargon in command: " + c.id);
    }

    Check(regAjustes.Total() >= 60u, "RegistroAjustes covers >= 60 typed settings: " + std::to_string(regAjustes.Total()));
    const IdentidadAgente adminActor = IdentidadAgente::UsuarioLocal(true);
    for (const auto& a : regAjustes.Todos()) {
        Check(!a.clave.empty() && !a.nombreEs.empty() && !a.nombreEn.empty(), "Setting metadata complete: " + a.clave);
        Check(!ContainsFourByteEmoji(a.nombreEs) && !ContainsBannedJargon(a.nombreEs), "Setting label clean: " + a.clave);
        const auto rd = regAjustes.Leer(bridge.Sesion(), a.clave, adminActor);
        Check(rd.ok, "Setting readable via RegistroAjustes: " + a.clave);
    }

    // 3. Audit UI registry: 0 unregistered interactive items across ALL menus, toolbar, panel, and dialogs
    const auto audit = regUi.AuditarCobertura(regCmds, regAjustes);
    for (const auto& err : audit.errores) {
        std::cerr << "[FAIL] UI coverage error: " << err << "\n";
    }
    Check(audit.Ok(), "RegistroInterfaz::AuditarCobertura reports 0 unregistered UI elements");
    Check(audit.totalElementosInteractivos >= 150u,
          "RegistroInterfaz covers >= 150 interactive UI items (found=" + std::to_string(audit.totalElementosInteractivos) + ")");

    for (const char* surf : { "barra.principal", "menu.archivo", "menu.interop", "menu.stem", "menu.estudio", "menu.mas", "menu.contextual_lienzo", "panel.apariencia" }) {
        Check(regUi.BuscarSuperficie(surf) != nullptr, std::string("UI surface registered: ") + surf);
    }
    for (const char* dlg : { "dialogo.exportar_pdf", "dialogo.formula", "dialogo.circuito", "dialogo.grafica_2d", "dialogo.capa_nueva", "dialogo.titulo_documento", "dialogo.bloqueo_nota" }) {
        Check(regUi.BuscarDialogo(dlg) != nullptr, std::string("UI dialog registered: ") + dlg);
    }

    // 4. Create real temporary fixtures so EVERY stable command executes genuinely without a window
    const fs::path tmpDir = fs::temp_directory_path() / "cuadernu_phase1_parity_fixtures";
    std::error_code ec;
    fs::remove_all(tmpDir, ec);
    fs::create_directories(tmpDir, ec);

    const fs::path fCudoc   = tmpDir / "sample.cudoc";
    const fs::path fEnc     = tmpDir / "sample_enc.cudoc";
    const fs::path fPdf     = tmpDir / "sample.pdf";
    const fs::path fDocx    = tmpDir / "sample.docx";
    const fs::path fPptx    = tmpDir / "sample.pptx";
    const fs::path fXlsx    = tmpDir / "sample.xlsx";
    const fs::path fDxf     = tmpDir / "sample.dxf";
    const fs::path fCsv     = tmpDir / "sample.csv";
    const fs::path fMd      = tmpDir / "sample.md";
    const fs::path fPng     = tmpDir / "sample.png";
    const fs::path fMp4     = tmpDir / "sample.mp4";
    const fs::path fPkg     = tmpDir / "sample.cuadernu-pkg";

    {
        DocumentModel seedDoc;
        seedDoc.SetTitle("Cuaderno Fixture Fase 1");
        AnnotationObject tb{};
        tb.kind = ObjectKind::TextBox;
        tb.layerId = seedDoc.ActiveLayerId();
        tb.bounds = { 60.0, 60.0, 260.0, 60.0 };
        tb.textUtf8 = "Energia cinetica E = 0.5 * m * v^2";
        seedDoc.AddPageObject(0, tb);
        AnnotationObject tbl{};
        tbl.kind = ObjectKind::TableBlock;
        tbl.layerId = seedDoc.ActiveLayerId();
        tbl.bounds = { 60.0, 140.0, 320.0, 100.0 };
        tbl.tableJsonUtf8 = R"([["Magnitud","Valor"],["m","2"],["v","5"]])";
        seedDoc.AddPageObject(0, tbl);

        std::string err;
        Check(CudocStorage::SaveToFile(fCudoc.wstring(), seedDoc, &err), "Write fixture .cudoc: " + err);
        Check(CudocCrypto::SaveEncryptedCudocFile(fEnc.string(), seedDoc, "ClaveFixture#2026", &err), "Write fixture encrypted .cudoc: " + err);
        Check(PdfWriter::ExportDocumentToFile(seedDoc, fPdf.wstring(), &err), "Write fixture .pdf: " + err);
        Check(OpenXmlInterop::ExportToDocxFile(seedDoc, fDocx.wstring(), {}, &err), "Write fixture .docx: " + err);
        Check(OpenXmlInterop::ExportToPptxFile(seedDoc, fPptx.wstring(), {}, &err), "Write fixture .pptx: " + err);
        Check(DocStudioApp::ExportToXlsxFile(seedDoc, fXlsx.string(), &err), "Write fixture .xlsx: " + err);
        Check(DocStudioApp::ExportToDxfFile(seedDoc, fDxf.string(), "1:1", &err), "Write fixture .dxf: " + err);
        Check(DocStudioApp::ExportToCsvFile(seedDoc, fCsv.string(), &err), "Write fixture .csv: " + err);
        std::ofstream(fMd, std::ios::binary) << "# Nota Fixture\n\nTexto de prueba.\n";

        // Real 64x48 test PNG encoded via WIC
        ImageProc::RgbaImage testImg{};
        testImg.width = 64;
        testImg.height = 48;
        testImg.rgba.resize(64u * 48u * 4u, 255u);
        for (int py = 0; py < 48; ++py) {
            for (int px = 0; px < 64; ++px) {
                const std::size_t off = (static_cast<std::size_t>(py) * 64u + static_cast<std::size_t>(px)) * 4u;
                testImg.rgba[off + 0] = static_cast<std::uint8_t>((px * 4) & 0xFF);
                testImg.rgba[off + 1] = static_cast<std::uint8_t>((py * 5) & 0xFF);
                testImg.rgba[off + 2] = 210u;
                testImg.rgba[off + 3] = 255u;
            }
        }
        std::vector<std::uint8_t> pngBytes;
        const HRESULT hrCo = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        const bool encPng = ImageProc::EncodeRgbaToPngWic(testImg, pngBytes) && !pngBytes.empty();
        if (SUCCEEDED(hrCo)) CoUninitialize();
        Check(encPng, "Encode real fixture .png via WIC");
        if (encPng) {
            std::ofstream ofs(fPng, std::ios::binary | std::ios::trunc);
            ofs.write(reinterpret_cast<const char*>(pngBytes.data()), static_cast<std::streamsize>(pngBytes.size()));
        }

        // Real 160x96 test MP4 encoded via Windows Media Foundation & .cuadernu-pkg archive
        Check(WriteSyntheticTestVideoFile(fMp4.wstring(), 160, 96, 15, 10, &err), "Write real fixture .mp4 via Media Foundation: " + err);
        Check(UniversalFormatsInterop::ExportUniversalNotePackage(seedDoc, fPkg.wstring(), ".cuadernu-pkg", &err),
              "Write real fixture .cuadernu-pkg: " + err);
    }

    // 5. Execute 100% of ALL Madurez::Estable commands headlessly on isolated sessions with explicit fixture args
    std::size_t stableTotal = 0;
    std::size_t stablePassed = 0;
    for (const auto& c : regCmds.Todos()) {
        if (c.madurez != Madurez::Estable) continue;
        ++stableTotal;

        PuenteParidadAgente runBridge;
        auto& sess = runBridge.Sesion();
        // Seed a second page first, then add text + ink on the active page so delete/recolor/edit operate on real objects
        {
            ContextoComando seedCtx{ sess, &runBridge.Ajustes(), adminActor };
            runBridge.Comandos().Ejecutar("pagina.agregar", seedCtx, json::object());
            runBridge.Comandos().Ejecutar("objeto.agregar_texto", seedCtx, { { "texto", "Nota base energia https://example.org" } });
            runBridge.Comandos().Ejecutar("tinta.trazar", seedCtx, { { "puntos", json::array({ { 40, 40 }, { 120, 60 }, { 200, 45 } }) } });
            if (c.id == "ajustes.restaurar") {
                runBridge.Ajustes().CrearPuntoRestauracion(sess, "Respaldo de prueba", adminActor);
            } else if (c.id == "objeto.img_enhance_whiteboard" || c.id == "objeto.img_remove_bg" ||
                       c.id == "objeto.img_rotate_90" || c.id == "objeto.img_toggle_opacity" || c.id == "objeto.img_crop" ||
                       c.id == "imagen.enderezar_pizarra" || c.id == "imagen.filtrar_pizarra") {
                // La foto insertada queda seleccionada: las órdenes de imagen trabajan sobre ella.
                runBridge.Comandos().Ejecutar("multimedia.insertar_imagen", seedCtx, { { "ruta", fPng.string() } });
            } else if (c.id == "exportar.circuit") {
                runBridge.Comandos().Ejecutar("stem.add_circuit", seedCtx, { { "netlist", "V1 1 0 12\nR1 1 2 1000\nR2 2 0 1000" } });
            } else if (c.id == "stem.cycle_math_submode") {
                runBridge.Comandos().Ejecutar("stem.add_formula", seedCtx, { { "expresion", "F = 10 * 9.81" } });
            } else if (c.id == "youtube.capturar_fotograma") {
                runBridge.Comandos().Ejecutar("youtube.abrir", seedCtx, { { "archivo_local", fMp4.string() } });
            }
        }

        json args = json::object();
        if (c.id == "archivo.abrir") args["ruta"] = fCudoc.string();
        else if (c.id == "seguridad.guardar_cifrado") { args["ruta"] = (tmpDir / "out_enc.cudoc").string(); args["contrasena"] = "Clave#1"; }
        else if (c.id == "seguridad.abrir_cifrado") { args["ruta"] = fEnc.string(); args["contrasena"] = "ClaveFixture#2026"; }
        else if (c.id == "seguridad.bloquear_nota") args["contrasena"] = "Bloqueo#2026";
        else if (c.id == "seguridad.modo_examen") args["pin"] = "1234";
        else if (c.id == "pdf.firmar") { args["firmante"] = "Prueba Unitaria"; args["razon"] = "Firma de prueba"; }
        else if (c.id == "pdf.censurar_real") args["texto_sensible"] = "Nota base";
        else if (c.id == "importar.docx") args["ruta"] = fDocx.string();
        else if (c.id == "importar.pptx") args["ruta"] = fPptx.string();
        else if (c.id == "importar.xlsx") args["ruta"] = fXlsx.string();
        else if (c.id == "exportar.xlsx") args["ruta"] = (tmpDir / "out.xlsx").string();
        else if (c.id == "exportar.dxf") args["ruta"] = (tmpDir / "out.dxf").string();
        else if (c.id == "importar.migrate_notebook") args["ruta"] = fCudoc.string();
        else if (c.id == "importar.markdown") args["ruta"] = fMd.string();
        else if (c.id == "pdf.verificar_firma") args["ruta"] = fPdf.string();
        else if (c.id == "multimedia.insertar_imagen" || c.id == "importar.image_multi" ||
                 c.id == "multimedia.insert_gif" || c.id == "multimedia.global_screen_capture") args["ruta"] = fPng.string();
        else if (c.id == "multimedia.insert_printout") args["ruta"] = fPdf.string();
        else if (c.id == "multimedia.insert_video_clip") args["ruta"] = fMp4.string();
        else if (c.id == "multimedia.insert_link_card" || c.id == "cuaderno.web_clipper_capture") args["url"] = "https://example.org/apunte";
        else if (c.id == "multimedia.insert_html_embed") args["html"] = "<p>Bloque de prueba</p>";
        else if (c.id == "importar.json_canvas") args["contenido"] = R"({"nodes":[{"id":"n1","type":"text","x":40,"y":40,"width":220,"height":80,"text":"Nodo fixture"}],"edges":[]})";
        else if (c.id == "importar.onenote_html") args["html"] = "<html><head><title>Prueba</title></head><body><p>Linea 1</p></body></html>";
        else if (c.id == "importar.notion_page") {
            args["referencia"] = "0123456789abcdef0123456789abcdef";
            args["cuerpo_json"] = R"({"object":"page_markdown","id":"0123456789abcdef0123456789abcdef","markdown":"# Nota","truncated":false,"unknown_block_ids":[]})";
        }
        else if (c.id == "exportar.universal_pkg") { args["ruta"] = (tmpDir / "out_pkg.cudoc").string(); args["formato"] = ".cudoc"; }
        else if (c.id == "importar.universal_pkg") args["ruta"] = fPkg.string();
        else if (c.id == "stem.add_formula" || c.id == "stem.ocr_confirm_formula" || c.id == "tinta.htr_to_math") args["expresion"] = "E = 0.5 * 4 * 9";
        else if (c.id == "stem.check_step") { args["paso_anterior"] = "2*x + 4 = 10"; args["paso_siguiente"] = "2*x = 6"; }
        else if (c.id == "stem.add_circuit" || c.id == "stem.recognize_circuit" || c.id == "stem.circuit_topo_audit") args["netlist"] = "V1 1 0 12\nR1 1 2 1k\nR2 2 0 1k";
        else if (c.id == "stem.add_transient_laplace" || c.id == "stem.add_bode_plot" || c.id == "stem.control_block_lab") args["netlist"] = "V1 1 0 1\nR1 1 2 1k\nC1 2 0 1u";
        else if (c.id == "stem.add_kmap") args["minterminos"] = "1,3,5,7";
        else if (c.id == "stem.add_plot") args["expresion"] = "sin(x)";
        else if (c.id == "stem.add_calc_card") args["expresion"] = "4.7 * 2";
        else if (c.id == "stem.add_plot_3d" || c.id == "escena3d.graficar_superficie") args["expresion"] = "sin(x)*cos(y)";
        else if (c.id == "stem.add_matrix_sel") args["entrada"] = "2*x + y = 5; x - y = 1";
        else if (c.id == "stem.param_slider") { args["variable"] = "k"; args["valor"] = 2.5; }
        else if (c.id == "stem.casio_reverse_keys" || c.id == "stem.compare_4_casio") args["expresion"] = "2*x + 3 = 11";
        else if (c.id == "stem.add_phasor_diag") args["fasores"] = "V = 120 @ 0 V; I = 4 @ -36.87 A";
        else if (c.id == "stem.adv_math") args["expresion"] = "x^2 - 5*x + 6 = 0";
        else if (c.id == "stem.eng_toolbox") args["expresion"] = "3 bar + 100 kPa | kPa";
        else if (c.id == "stem.chemistry_balancer" || c.id == "mate.validar_quimica") args["reaccion"] = "2 H2 + O2 -> 2 H2O";
        else if (c.id == "stem.verificar_unidades") args["expresion"] = "120 km/h | m/s";
        else if (c.id == "estudio.check_my_work") args["pasos"] = json::array({ "2*x + 4 = 10", "2*x = 6", "x = 3" });
        else if (c.id == "estudio.teach_me" || c.id == "estudio.tutor_paso") args["problema"] = "2*x + 4 = 10";
        else if (c.id == "estudio.local_qa" || c.id == "ia.consultar_citas") args["consulta"] = "energia";
        else if (c.id == "estudio.study_bibliography_cite") { args["autor"] = "Newton, I."; args["anio"] = 1687; }
        else if (c.id == "importar.study_deck") { args["pregunta"] = "Ley de Ohm"; args["respuesta"] = "V = I * R"; }
        else if (c.id == "tinta.paste_as_handwriting" || c.id == "ia.crear_en_pagina") args["texto"] = "Texto de prueba";
        else if (c.id == "ia.agente_ejecutar") args["expresion"] = "2 + 3 * 4";
        else if (c.id == "conector.sincronizar") { args["titulo"] = "Aviso de prueba"; args["cuerpo"] = "Material del curso"; args["fecha"] = "2026-11-28"; }
        else if (c.id == "evento.crear") { args["titulo"] = "Evaluacion de prueba"; args["fecha"] = "2026-12-10"; }
        else if (c.id == "regla.agregar") { args["curso"] = "MA1101"; args["cuaderno"] = "Calculo I"; }
        else if (c.id == "youtube.abrir") args["archivo_local"] = fMp4.string();
        else if (c.id == "calculadora.pulsar_tecla") args["tecla"] = "1";
        else if (c.id == "calculadora.ejecutar_secuencia") args["expresion"] = "6 * 7";
        else if (c.id == "calculadora.pegar_en_pagina" || c.id == "calculadora.insertar_tarjeta") {
            ContextoComando calcSeedCtx{ sess, &runBridge.Ajustes(), adminActor };
            runBridge.Comandos().Ejecutar("calculadora.ejecutar_secuencia", calcSeedCtx, { { "expresion", "6 * 7" } });
            args["tipo"] = "resultado";
        }
        else if (c.id == "documento.fusionar_duplicar") args["modo"] = "duplicar";
        else if (c.id == "pdf.marcador_editar") args["titulo"] = "Capitulo 1";
        else if (c.id == "tinta.ortografia") args["texto"] = "ecuacion fisica";
        else if (c.id == "nota.idioma") args["idioma"] = "es-CR";
        else if (c.id == "documento.importar_markdown_bloques") args["markdown"] = "# Prueba\n> Cita";
        else if (c.id == "imagen.enderezar_pizarra") args["esquinas"] = json::array({ json::array({ 4, 3 }), json::array({ 60, 2 }), json::array({ 62, 45 }), json::array({ 2, 46 }) });

        ContextoComando execCtx{ sess, &runBridge.Ajustes(), adminActor };
        const ResultadoComando res = runBridge.Comandos().Ejecutar(c.id, execCtx, args);
        // Órdenes que solo existen con la ventana (un panel o un reproductor): sin ella deben decirlo
        // (ok=false y requiere_interfaz=true). Antes respondían «ok» sin hacer nada (regla 14).
        static const std::set<std::string> kSoloConVentana = {
            "tutor.abrir_pizarra", "tutor.hornear_documento",
            "multimedia.media_play_pause", "multimedia.html_freeze_resume", "multimedia.media_capture_frame",
        };
        if (kSoloConVentana.count(c.id)) {
            if (res.ok || !res.requiereInterfaz) {
                std::cerr << "[FAIL] " << c.id << " debe decir que requiere la ventana, no responder ok: " << res.mensaje << "\n";
                ++g_failures;
            } else {
                ++stablePassed;
            }
            continue;
        }
        if (!res.ok || res.requiereInterfaz) {
            std::cerr << "[FAIL] Stable command failed headlessly: " << c.id
                      << " (legacy=" << c.legacyCmdId << ", requiereInterfaz=" << res.requiereInterfaz
                      << "): " << res.mensaje << "\n";
            ++g_failures;
        } else {
            ++stablePassed;
        }
    }
    Check(stableTotal >= 300u && stablePassed == stableTotal,
          "100% of stable commands executed headlessly (" + std::to_string(stablePassed) + "/" + std::to_string(stableTotal) + ")");

    // 5b. Rule 13 Negative Test: content-creating commands MUST FAIL CLOSED when called with empty {} args!
    {
        static const char* kMustFailWithoutArgs[] = {
            "conector.sincronizar", "evento.crear", "regla.agregar",
            "youtube.abrir", "youtube.capturar_fotograma",
            "ia.crear_en_pagina", "ia.agente_ejecutar",
            "pdf.censurar_real", "pdf.firmar",
            "calculadora.pulsar_tecla", "calculadora.ejecutar_secuencia", "calculadora.pegar_en_pagina",
            "escena3d.graficar_superficie", "stem.verificar_unidades",
            "stem.add_formula", "stem.add_circuit", "stem.add_kmap", "stem.add_plot",
            "stem.check_step", "stem.chemistry_balancer",
            "estudio.check_my_work", "estudio.teach_me", "estudio.local_qa",
            "multimedia.insertar_imagen", "multimedia.insert_printout",
            "multimedia.insert_video_clip", "multimedia.insert_link_card",
            "objeto.img_enhance_whiteboard", "objeto.img_remove_bg", "exportar.circuit",
            // 28-nov-2026: antes inventaban una foto gris de 16x16, un enlace o un cuadro de texto.
            "imagen.enderezar_pizarra", "imagen.filtrar_pizarra",
            "multimedia.textbox_url_to_linkcard", "conocimiento.save_reusable_snippet"
        };
        std::size_t failedClosedCount = 0;
        for (const char* cid : kMustFailWithoutArgs) {
            PuenteParidadAgente negBridge;
            ContextoComando negCtx{ negBridge.Sesion(), &negBridge.Ajustes(), adminActor };
            const ResultadoComando negRes = negBridge.Comandos().Ejecutar(cid, negCtx, json::object());
            if (!negRes.ok) {
                ++failedClosedCount;
            } else {
                std::cerr << "[FAIL] Rule 13 violation: command succeeded with empty {} args (fabricated data): " << cid << "\n";
                ++g_failures;
            }
        }
        Check(failedClosedCount == (sizeof(kMustFailWithoutArgs) / sizeof(kMustFailWithoutArgs[0])),
              "Rule 13 negative test: 100% of content commands fail closed without input args");

        // Also verify ia.agente_ejecutar fails closed honestly when given an objetivo but NO LLM provider key!
        PuenteParidadAgente noKeyBridge;
        ContextoComando noKeyCtx{ noKeyBridge.Sesion(), &noKeyBridge.Ajustes(), adminActor };
        const ResultadoComando noKeyRes = noKeyBridge.Comandos().Ejecutar("ia.agente_ejecutar", noKeyCtx, { { "objetivo", "Resolver ejercicio" } });
        Check(!noKeyRes.ok && noKeyRes.datos.value("requiere_proveedor_ia", false),
              "ia.agente_ejecutar fails closed honestly when no LLM provider/key is configured");
    }

    // 6. Verify MCP exposure of all 3 registries + capabilities discovery
    DocStudio::Mcp::McpServerOptions mcpOpts{};
    mcpOpts.sandboxMode = true;
    mcpOpts.readonlyTec = true;
    DocStudio::Mcp::McpServer mcpServer(mcpOpts);
    const auto caps = mcpServer.CallTool("cuadernu_capabilities", { { "incluir_paridad", true } });
    Check(!caps.isError && caps.data.contains("paridad_agente") && caps.data.contains("catalogo_paridad"),
          "MCP cuadernu_capabilities exposes full parity catalog");
    const auto cmdList = mcpServer.CallTool("cuadernu_comando", { { "action", "listar" }, { "incluir_experimentales", true } });
    Check(!cmdList.isError && cmdList.data.value("total", std::size_t{ 0 }) == regCmds.Total(),
          "MCP cuadernu_comando exposes 100% of RegistroComandos");
    const auto adjList = mcpServer.CallTool("cuadernu_ajuste", { { "action", "listar" } });
    Check(!adjList.isError && adjList.data.value("total", std::size_t{ 0 }) == regAjustes.Total(),
          "MCP cuadernu_ajuste exposes 100% of RegistroAjustes");
    const auto uiDesc = mcpServer.CallTool("cuadernu_interfaz", { { "action", "describir" } });
    Check(!uiDesc.isError && uiDesc.data.contains("arbol") &&
          uiDesc.data["arbol"].contains("superficies") && uiDesc.data["arbol"].contains("dialogos"),
          "MCP cuadernu_interfaz exposes full UI surface & dialog tree");

    // 7. Verify generated Markdown catalog is non-empty and clean
    const std::string catalogMd = bridge.GenerarCatalogoMarkdown();
    Check(catalogMd.size() > 15000u, "GenerarCatalogoMarkdown produces comprehensive documentation");
    Check(!ContainsFourByteEmoji(catalogMd) && !ContainsBannedJargon(catalogMd), "Catalog Markdown free of emojis and banned jargon");

    fs::remove_all(tmpDir, ec);

    if (g_failures == 0) {
        std::cout << "[PASS] AgentParityCoverageTest: " << stablePassed << "/" << stableTotal
                  << " stable commands executed headlessly, " << regCmds.Total() << " total commands, "
                  << regAjustes.Total() << " settings, " << audit.totalElementosInteractivos
                  << " UI elements audited (0 unregistered).\n";
        return 0;
    }
    std::cerr << "[SUMMARY] AgentParityCoverageTest FAILED with " << g_failures << " failure(s).\n";
    return 1;
}
