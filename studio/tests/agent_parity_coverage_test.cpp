#include "../app_core/agent_parity_bridge.hpp"
#include "../app/studio_command_ids.hpp"
#include "../core/cudoc_crypto.hpp"
#include "../core/cudoc_storage.hpp"
#include "../core/utf_conv.hpp"
#include "../mcp/mcp_server.hpp"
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
    }

    // 5. Execute 100% of ALL Madurez::Estable commands headlessly on isolated sessions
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
            runBridge.Comandos().Ejecutar("objeto.agregar_texto", seedCtx, { { "texto", "Nota base https://example.org" } });
            runBridge.Comandos().Ejecutar("tinta.trazar", seedCtx, { { "puntos", json::array({ { 40, 40 }, { 120, 60 }, { 200, 45 } }) } });
            if (c.id == "ajustes.restaurar") {
                runBridge.Ajustes().CrearPuntoRestauracion(sess, "Respaldo de prueba", adminActor);
            }
        }

        json args = json::object();
        if (c.id == "archivo.abrir") args["ruta"] = fCudoc.string();
        else if (c.id == "seguridad.guardar_cifrado") { args["ruta"] = (tmpDir / "out_enc.cudoc").string(); args["contrasena"] = "Clave#1"; }
        else if (c.id == "seguridad.abrir_cifrado") { args["ruta"] = fEnc.string(); args["contrasena"] = "ClaveFixture#2026"; }
        else if (c.id == "seguridad.bloquear_nota") args["contrasena"] = "Bloqueo#2026";
        else if (c.id == "seguridad.modo_examen") args["pin"] = "1234";
        else if (c.id == "importar.docx") args["ruta"] = fDocx.string();
        else if (c.id == "importar.pptx") args["ruta"] = fPptx.string();
        else if (c.id == "importar.xlsx") args["ruta"] = fXlsx.string();
        else if (c.id == "exportar.xlsx") args["ruta"] = (tmpDir / "out.xlsx").string();
        else if (c.id == "exportar.dxf") args["ruta"] = (tmpDir / "out.dxf").string();
        else if (c.id == "importar.migrate_notebook") args["ruta"] = fCudoc.string();
        else if (c.id == "importar.markdown") args["ruta"] = fMd.string();
        else if (c.id == "pdf.verificar_firma") args["ruta"] = fPdf.string();

        ContextoComando execCtx{ sess, &runBridge.Ajustes(), adminActor };
        const ResultadoComando res = runBridge.Comandos().Ejecutar(c.id, execCtx, args);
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
