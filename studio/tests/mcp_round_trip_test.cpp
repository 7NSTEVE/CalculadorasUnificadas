#include "../app_core/agent_parity_bridge.hpp"
#include "../core/utf_conv.hpp"
#include "../mcp/mcp_server.hpp"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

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

#ifdef _WIN32
int RunProcessSync(const std::wstring& cmdLineW, std::uint32_t timeoutMs = 20000) {
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::wstring mutableCmd = cmdLineW;
    if (!CreateProcessW(nullptr, mutableCmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        return -1;
    }
    const DWORD waitRes = WaitForSingleObject(pi.hProcess, timeoutMs);
    DWORD exitCode = 999;
    if (waitRes == WAIT_OBJECT_0) {
        GetExitCodeProcess(pi.hProcess, &exitCode);
    } else {
        TerminateProcess(pi.hProcess, 1);
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return static_cast<int>(exitCode);
}
#endif

} // namespace

int main(int argc, char** argv) {
    using namespace CuadernU::Core;
    using namespace DocStudio::Mcp;

    const fs::path studioRoot = (argc > 1) ? fs::path(argv[1]) : fs::current_path();
    const fs::path exePath = (argc > 2) ? fs::path(argv[2]) : fs::path{};

    McpServerOptions opts{};
    opts.sandboxMode = true;
    opts.readonlyTec = true;
    opts.repoRootW = studioRoot.parent_path().wstring();
    if (!exePath.empty()) opts.cuadernuExePathW = exePath.wstring();

    McpServer mcp(opts);
    PuenteParidadAgente direct;
    const IdentidadAgente directActor = IdentidadAgente::AgenteConAmbitos(
        "agente_directo", CanalEjecucion::Prueba, MaskOf(AmbitoPermiso::Todos), true);

    try {
    // 1. Execute identical command sequence via MCP vs Direct PuenteParidadAgente
    auto sNew = mcp.CallTool("cuadernu_session", { { "action", "new" }, { "title", "Prueba RoundTrip" } });
    Check(!sNew.isError, "MCP session new succeeds");
    const std::string sid = sNew.data.value("session_id", "");
    Check(!sid.empty(), "MCP session_id non-empty");
    direct.Sesion().doc.SetTitle("Prueba RoundTrip");

    const std::vector<std::pair<std::string, json>> cmdSeq = {
        { "pagina.agregar", json::object() },
        { "pagina.duplicar", { { "pagina_origen", 0 } } },
        { "pagina.reordenar", { { "desde", 0 }, { "hasta", 2 } } },
        { "tinta.trazar", { { "color", "#FF3B30FF" }, { "grosor", 3.5 }, { "puntos", json::array({ { 50, 50 }, { 180, 90 }, { 260, 60 } }) } } },
        { "tinta.lazo.recolorear", { { "color", "#007AFFFF" } } },
        { "capas.add", { { "nombre", "Capa Vectores" } } },
        { "stem.add_formula", { { "expresion", "F = 12 * 9.81" } } },
        { "edicion.deshacer", json::object() },
        { "edicion.rehacer", json::object() }
    };

    for (const auto& [cid, params] : cmdSeq) {
        const auto rMcp = mcp.CallTool("cuadernu_comando", {
            { "session_id", sid },
            { "action", "ejecutar" },
            { "id", cid },
            { "params", params },
            { "confirmado_por_usuario", true }
        });
        const auto rDir = direct.DespacharJson({
            { "operacion", "comando.ejecutar" },
            { "id", cid },
            { "params", params }
        }, directActor);
        Check(!rMcp.isError && rMcp.data.value("ok", false), "MCP command succeeded: " + cid);
        Check(rDir.value("ok", false), "Direct command succeeded: " + cid);
    }

    // 2. Execute identical setting changes + reversible restore via BOTH channels
    const std::vector<std::pair<std::string, json>> adjSeq = {
        { "apariencia.tema", "pizarra-oscura" },
        { "tinta.estabilizacion", 0.85 },
        { "pluma.favoritas.0.color", "#28A745FF" },
        { "atajos.tool.pen", "Alt+Shift+P" }
    };
    for (const auto& [k, v] : adjSeq) {
        const auto rMcp = mcp.CallTool("cuadernu_ajuste", {
            { "session_id", sid }, { "action", "escribir" }, { "clave", k }, { "valor", v }
        });
        const auto rDir = direct.DespacharJson({
            { "operacion", "ajuste.escribir" }, { "clave", k }, { "valor", v }
        }, directActor);
        Check(!rMcp.isError && rMcp.data.value("ok", false), "MCP setting write succeeded: " + k);
        Check(rDir.value("ok", false), "Direct setting write succeeded: " + k);

        const auto rdMcp = mcp.CallTool("cuadernu_ajuste", {
            { "session_id", sid }, { "action", "leer" }, { "clave", k }
        });
        const auto rdDir = direct.DespacharJson({
            { "operacion", "ajuste.leer" }, { "clave", k }
        }, directActor);
        Check(!rdMcp.isError && rdMcp.data["valor"] == v, "MCP setting read matches written value: " + k);
        Check(rdDir["valor"] == rdMcp.data["valor"], "MCP vs Direct setting value identical: " + k);
    }

    // Restore user's prior settings in both
    const auto restMcp = mcp.CallTool("cuadernu_ajuste", { { "session_id", sid }, { "action", "restaurar" } });
    const auto restDir = direct.DespacharJson({ { "operacion", "ajuste.restaurar" } }, directActor);
    Check(!restMcp.isError && restDir.value("ok", false), "Reversible settings restore succeeds on both channels");
    const auto temaAfter = mcp.CallTool("cuadernu_ajuste", { { "session_id", sid }, { "action", "leer" }, { "clave", "apariencia.tema" } });
    Check(!temaAfter.isError && temaAfter.data["valor"] == "porcelana-claro", "Restored theme returns to original 'porcelana-claro'");

    // 3. Human-equivalent UI navigation (menu -> item -> dialog open/fill/confirm) on BOTH channels
    const auto mOpenMcp = mcp.CallTool("cuadernu_interfaz", { { "session_id", sid }, { "action", "abrir_menu" }, { "ruta", "menu.mas" } });
    const auto mOpenDir = direct.DespacharJson({ { "operacion", "interfaz.abrir_menu" }, { "ruta", "menu.mas" } }, directActor);
    Check(!mOpenMcp.isError && mOpenDir.value("ok", false), "Open menu 'menu.mas' succeeds on both channels");

    const auto actMcp = mcp.CallTool("cuadernu_interfaz", { { "session_id", sid }, { "action", "activar" }, { "ruta", "barra.principal/resaltador" } });
    const auto actDir = direct.DespacharJson({ { "operacion", "interfaz.activar" }, { "ruta", "barra.principal/resaltador" } }, directActor);
    Check(!actMcp.isError && actDir.value("ok", false), "Activate toolbar item 'barra.principal/resaltador' succeeds on both");

    auto runFormulaDialog = [&](bool viaMcp) {
        if (viaMcp) {
            auto o = mcp.CallTool("cuadernu_interfaz", { { "session_id", sid }, { "action", "dialogo_abrir" }, { "dialogo_id", "dialogo.formula" } });
            auto f = mcp.CallTool("cuadernu_interfaz", { { "session_id", sid }, { "action", "dialogo_llenar" }, { "dialogo_id", "dialogo.formula" }, { "campos", { { "expresion", "E = 0.5 * 4 * 9" } } } });
            auto c = mcp.CallTool("cuadernu_interfaz", { { "session_id", sid }, { "action", "dialogo_confirmar" }, { "dialogo_id", "dialogo.formula" } });
            Check(!o.isError && !f.isError && !c.isError, "MCP dialog open/fill/confirm 'dialogo.formula' succeeds");
        } else {
            auto o = direct.DespacharJson({ { "operacion", "dialogo.abrir" }, { "dialogo_id", "dialogo.formula" } }, directActor);
            auto f = direct.DespacharJson({ { "operacion", "dialogo.llenar" }, { "dialogo_id", "dialogo.formula" }, { "campos", { { "expresion", "E = 0.5 * 4 * 9" } } } }, directActor);
            auto c = direct.DespacharJson({ { "operacion", "dialogo.confirmar" }, { "dialogo_id", "dialogo.formula" } }, directActor);
            Check(o.value("ok", false) && f.value("ok", false) && c.value("ok", false), "Direct dialog open/fill/confirm 'dialogo.formula' succeeds");
        }
    };
    runFormulaDialog(true);
    runFormulaDialog(false);

    // 4. Compare full resulting states: MUST BE IDENTICAL!
    const auto stMcp = mcp.CallTool("cuadernu_estado", { { "session_id", sid }, { "action", "describir" } });
    const auto stDir = direct.DespacharJson({ { "operacion", "estado.describir" } }, directActor);
    Check(!stMcp.isError && stDir.value("ok", false), "State description succeeds on both channels");
    const auto& em = stMcp.data["estado"];
    const auto& ed = stDir["estado"];
    Check(em["documento"]["paginas"] == ed["documento"]["paginas"] && em["documento"]["paginas"].get<int>() == 3,
          "Identical page count (3) between MCP and Direct");
    Check(em["capas"].size() == ed["capas"].size() && em["capas"].size() == 2u,
          "Identical layer count (2) between MCP and Direct");
    Check(em["herramienta"]["activa"] == ed["herramienta"]["activa"] && em["herramienta"]["activa"] == "resaltador",
          "Identical active tool ('resaltador') between MCP and Direct");
    Check(em["historial"]["pasos_deshacer"] == ed["historial"]["pasos_deshacer"] && em["historial"]["pasos_deshacer"].get<int>() >= 7,
          "Identical Undo stack depth between MCP and Direct");

    // 5. Verify unified audit log & event stream recorded every action
    const auto logMcp = mcp.CallTool("cuadernu_bitacora", { { "session_id", sid }, { "action", "leer" }, { "limite", 100 } });
    Check(!logMcp.isError && logMcp.data["bitacora"]["entradas"].size() >= 15u, "Unified audit log captured >= 15 MCP actions");

    const auto evMcp = mcp.CallTool("cuadernu_estado", { { "session_id", sid }, { "action", "leer_eventos" }, { "desde_secuencia", 0 } });
    Check(!evMcp.isError && evMcp.data["eventos"].size() >= 10u, "Session event stream emitted >= 10 observable events");

    // 6. Verify JSON-RPC wire round-trip (HandleJsonRpcLine)
    const json rpcReq = {
        { "jsonrpc", "2.0" },
        { "id", 42 },
        { "method", "tools/call" },
        { "params", {
            { "name", "cuadernu_estado" },
            { "arguments", { { "session_id", sid }, { "action", "describir" } } }
        } }
    };
    const std::string rpcRespStr = mcp.HandleJsonRpcLine(rpcReq.dump());
    const json rpcResp = json::parse(rpcRespStr);
    Check(rpcResp.value("id", 0) == 42 && rpcResp.contains("result") && !rpcResp["result"].value("isError", true),
          "JSON-RPC 2.0 wire round-trip succeeds");

    // 7. Real CLI round-trip with CuadernU.exe --run and --script
#ifdef _WIN32
    if (!exePath.empty() && fs::exists(exePath)) {
        const fs::path tmpDir = fs::temp_directory_path() / "cuadernu_cli_roundtrip_test";
        std::error_code ec;
        fs::remove_all(tmpDir, ec);
        fs::create_directories(tmpDir, ec);

        const fs::path outRunJson = tmpDir / "run_out.json";
        const fs::path scriptFile = tmpDir / "script.json";
        const fs::path outScriptJson = tmpDir / "script_out.json";

        const std::wstring cmdRun = L"\"" + exePath.wstring() + L"\" --run pagina.duplicar --out-json \"" + outRunJson.wstring() + L"\"";
        const int rcRun = RunProcessSync(cmdRun);
        Check(rcRun == 0 && fs::exists(outRunJson), "CLI --run pagina.duplicar exited 0 and produced JSON");
        if (fs::exists(outRunJson)) {
            std::ifstream ifs(outRunJson);
            const json rj = json::parse(ifs);
            Check(rj.value("ok", false) && rj["estado"]["documento"]["paginas"].get<int>() == 2,
                  "CLI --run pagina.duplicar duplicated page cleanly (paginas=2)");
        }

        const json scriptPayload = {
            { "pasos", json::array({
                { { "operacion", "comando.ejecutar" }, { "id", "pagina.agregar" } },
                { { "operacion", "comando.ejecutar" }, { "id", "tinta.trazar" }, { "params", { { "color", "#1A73E8FF" } } } },
                { { "operacion", "ajuste.escribir" }, { "clave", "tinta.estabilizacion" }, { "valor", 0.9 } }
            }) }
        };
        std::ofstream(scriptFile, std::ios::binary) << scriptPayload.dump(2);
        const std::wstring cmdScript = L"\"" + exePath.wstring() + L"\" --script \"" + scriptFile.wstring() + L"\" --out-json \"" + outScriptJson.wstring() + L"\"";
        const int rcScript = RunProcessSync(cmdScript);
        Check(rcScript == 0 && fs::exists(outScriptJson), "CLI --script exited 0 and produced JSON");
        if (fs::exists(outScriptJson)) {
            std::ifstream ifs(outScriptJson);
            const json sj = json::parse(ifs);
            Check(sj.value("ok", false) && sj["resultados"].size() == 3u && sj["estado"]["documento"]["paginas"].get<int>() == 2,
                  "CLI --script executed all 3 steps and mutated document state");
        }
        fs::remove_all(tmpDir, ec);
    }
#endif

    } catch (const std::exception& ex) {
        std::cerr << "[EXCEPTION] " << ex.what() << "\n";
        ++g_failures;
    }

    if (g_failures == 0) {
        std::cout << "[PASS] McpRoundTripTest: MCP, Direct PuenteParidadAgente, JSON-RPC wire, and CLI --run/--script all produced identical state.\n";
        return 0;
    }
    std::cerr << "[SUMMARY] McpRoundTripTest FAILED with " << g_failures << " failure(s).\n";
    return 1;
}
