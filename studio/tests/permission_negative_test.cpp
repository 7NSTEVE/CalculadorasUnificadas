#include "../app_core/agent_parity_bridge.hpp"
#include "../mcp/mcp_server.hpp"

#include <nlohmann/json.hpp>

#include <iostream>
#include <string>

using json = nlohmann::json;

namespace {

int g_failures = 0;

void Check(bool cond, const std::string& msg) {
    if (!cond) {
        std::cerr << "[FAIL] " << msg << "\n";
        ++g_failures;
    }
}

} // namespace

int main() {
    using namespace CuadernU::Core;
    using namespace DocStudio::Mcp;

    PuenteParidadAgente bridge;
    auto& ses = bridge.Sesion();
    const IdentidadAgente owner = IdentidadAgente::UsuarioLocal(true);

    // Seed initial document state (2 pages, 1 highlight stroke)
    bridge.DespacharJson({ { "operacion", "comando.ejecutar" }, { "id", "pagina.agregar" } }, owner);
    bridge.DespacharJson({ { "operacion", "comando.ejecutar" }, { "id", "tinta.trazar" }, { "params", { { "resaltador", true } } } }, owner);
    const std::size_t initPages = ses.doc.Pages().size();
    const std::size_t initObjs = ses.doc.Pages()[ses.activePageIndex].objects.size();
    const int initTema = ses.apariencia.modo;
    const bool initAiOffline = ses.aiOfflineOnly;

    // 1. Token issuance requires explicit user confirmation (denied without confirmation!)
    const auto unconfToken = bridge.DespacharJson({
        { "operacion", "permisos.emitir_token" },
        { "nombre", "AgenteSinConfirmar" },
        { "ambitos", json::array({ "leer" }) }
    }, IdentidadAgente::AgenteConAmbitos("agente_ext", CanalEjecucion::McpStdio, MaskOf(AmbitoPermiso::Todos), false));
    Check(!unconfToken.value("ok", true) && unconfToken.value("requiere_confirmacion", false),
          "Issuing token without user confirmation is rejected");

    // Issue legitimate read-only token WITH owner confirmation
    const auto issuedRo = bridge.DespacharJson({
        { "operacion", "permisos.emitir_token" },
        { "nombre", "LectorSeguro" },
        { "ambitos", json::array({ "leer" }) }
    }, owner);
    Check(issuedRo.value("ok", false) && !issuedRo.value("token_secreto", "").empty(),
          "Owner confirmed read-only token issuance succeeds");
    const std::string roTokenId = issuedRo.value("token_id", "");
    const std::string roSecret = issuedRo.value("token_secreto", "");

    // Authenticate read-only token
    const auto roAuth = ses.gestorPermisos.AutenticarToken(roSecret, CanalEjecucion::McpStdio, false);
    Check(roAuth.has_value(), "Read-only token authenticates cleanly");

    // Read operations MUST succeed
    Check(bridge.DespacharJson({ { "operacion", "estado.describir" } }, *roAuth).value("ok", false),
          "Read-only token can describe state");
    Check(bridge.DespacharJson({ { "operacion", "ajuste.leer" }, { "clave", "apariencia.tema" } }, *roAuth).value("ok", false),
          "Read-only token can read settings");

    // Mutating operations across ALL privileged scopes MUST be denied with ZERO state mutation!
    const auto rEdit = bridge.DespacharJson({ { "operacion", "comando.ejecutar" }, { "id", "tinta.trazar" } }, *roAuth);
    Check(!rEdit.value("ok", true) && rEdit.value("permiso_denegado", false), "Read-only token rejected on editar_contenido");

    const auto rAdj = bridge.DespacharJson({ { "operacion", "ajuste.escribir" }, { "clave", "apariencia.tema" }, { "valor", "oscuro" } }, *roAuth);
    Check(!rAdj.value("ok", true) && rAdj.value("permiso_denegado", false), "Read-only token rejected on cambiar_ajustes");

    const auto rExp = bridge.DespacharJson({ { "operacion", "comando.ejecutar" }, { "id", "archivo.exportar_pdf" } }, *roAuth);
    Check(!rExp.value("ok", true) && rExp.value("permiso_denegado", false), "Read-only token rejected on exportar_y_compartir");

    const auto rIa = bridge.DespacharJson({ { "operacion", "comando.ejecutar" }, { "id", "estudio.generar_tarjetas" } }, *roAuth);
    Check(!rIa.value("ok", true) && rIa.value("permiso_denegado", false), "Read-only token rejected on red_e_ia");

    const auto rSec = bridge.DespacharJson({ { "operacion", "comando.ejecutar" }, { "id", "seguridad.bloquear_nota" }, { "params", { { "contrasena", "1234" } } } }, *roAuth);
    Check(!rSec.value("ok", true) && rSec.value("permiso_denegado", false), "Read-only token rejected on cuenta_y_seguridad");

    // Prove ZERO state mutation occurred
    Check(ses.doc.Pages().size() == initPages, "Zero page mutation after rejected edits");
    Check(ses.doc.Pages()[ses.activePageIndex].objects.size() == initObjs, "Zero object mutation after rejected ink edit");
    Check(ses.apariencia.modo == initTema, "Zero theme mutation after rejected setting write");
    Check(!ses.permissions.IsNoteLocked(), "Note remains unlocked after rejected security command");

    // 2. Destructive / security operations WITH full scopes STILL require explicit user confirmation!
    const IdentidadAgente fullUnconfirmed = IdentidadAgente::AgenteConAmbitos(
        "agente_autonomo", CanalEjecucion::McpStdio, MaskOf(AmbitoPermiso::Todos), false);

    const auto rDelPage = bridge.DespacharJson({ { "operacion", "comando.ejecutar" }, { "id", "pagina.eliminar" } }, fullUnconfirmed);
    Check(!rDelPage.value("ok", true) && rDelPage.value("requiere_confirmacion", false),
          "Destructive pagina.eliminar rejected without user confirmation");
    Check(ses.doc.Pages().size() == initPages, "Page count unchanged after unconfirmed delete");

    const auto rClearHl = bridge.DespacharJson({ { "operacion", "comando.ejecutar" }, { "id", "tinta.limpiar_resaltados" } }, fullUnconfirmed);
    Check(!rClearHl.value("ok", true) && rClearHl.value("requiere_confirmacion", false),
          "Destructive tinta.limpiar_resaltados rejected without user confirmation");
    Check(ses.doc.Pages()[ses.activePageIndex].objects.size() == initObjs, "Highlights unchanged after unconfirmed clear");

    const auto rOfflineAdj = bridge.DespacharJson({
        { "operacion", "ajuste.escribir" },
        { "clave", "privacidad.ia.sin_conexion" },
        { "valor", false }
    }, fullUnconfirmed);
    Check(!rOfflineAdj.value("ok", true) && rOfflineAdj.value("requiere_confirmacion", false),
          "Security setting privacidad.ia.sin_conexion rejected without user confirmation");
    Check(ses.aiOfflineOnly == initAiOffline, "Offline-only AI privacy setting unchanged");

    // Confirming explicitly DOES allow it!
    const auto rDelPageOk = bridge.DespacharJson({ { "operacion", "comando.ejecutar" }, { "id", "pagina.eliminar" } }, owner);
    Check(rDelPageOk.value("ok", false) && ses.doc.Pages().size() == initPages - 1u,
          "Confirmed pagina.eliminar succeeds as expected");

    // 3. Token revocation & wrong/forged token & expired token
    Check(!ses.gestorPermisos.AutenticarToken("cuadernu_forged_bad_token", CanalEjecucion::McpStdio).has_value(),
          "Forged token rejected");
    Check(bridge.DespacharJson({ { "operacion", "permisos.revocar_token" }, { "token_id", roTokenId } }, owner).value("ok", false),
          "Owner revokes read-only token");
    Check(!ses.gestorPermisos.AutenticarToken(roSecret, CanalEjecucion::McpStdio).has_value(),
          "Revoked token immediately rejected");

    // Import an already-expired token and verify rejection
    const std::string expiredPlain = "cuadernu_expired_secret_token_999";
    const json expiredBlob = {
        { "tokens", json::array({
            {
                { "token_id", "tok_expired" },
                { "nombre", "Expirado" },
                { "hash_sha256", GestorPermisos::Sha256Hex(expiredPlain) },
                { "ambitos", json::array({ "leer" }) },
                { "creado_epoch_sec", 1000 },
                { "expira_epoch_sec", 1001 },
                { "revocado", false }
            }
        }) }
    };
    Check(ses.gestorPermisos.ImportarTokensJson(expiredBlob), "Import expired token fixture");
    Check(!ses.gestorPermisos.AutenticarToken(expiredPlain, CanalEjecucion::McpStdio).has_value(),
          "Expired token strictly rejected");

    // 4. Experimental commands blocked by default ("que no dane ni mienta"), allowed when explicitly enabled
    std::string expCmdId;
    for (const auto& c : bridge.Comandos().Todos()) {
        if (c.madurez == Madurez::Experimental) { expCmdId = c.id; break; }
    }
    Check(!expCmdId.empty(), "At least one experimental command exists in catalog");
    if (!expCmdId.empty()) {
        const auto rExpBlk = bridge.DespacharJson({ { "operacion", "comando.ejecutar" }, { "id", expCmdId } }, owner);
        Check(!rExpBlk.value("ok", true) && rExpBlk.value("experimental_bloqueado", false),
              "Experimental command blocked while showExperimental=false: " + expCmdId);
        bridge.DespacharJson({ { "operacion", "ajuste.escribir" }, { "clave", "interfaz.mostrar_experimentales" }, { "valor", true } }, owner);
        const auto rExpAllow = bridge.DespacharJson({ { "operacion", "comando.ejecutar" }, { "id", expCmdId } }, owner);
        Check(!rExpAllow.value("experimental_bloqueado", true),
              "Experimental command no longer blocked after enabling interfaz.mostrar_experimentales");
    }

    // 5. Verify MCP tool layer rejects forged token and read-only scope too
    McpServerOptions mcpOpts{};
    mcpOpts.sandboxMode = true;
    mcpOpts.readonlyTec = true;
    McpServer mcp(mcpOpts);
    const auto mcpForged = mcp.CallTool("cuadernu_comando", {
        { "action", "ejecutar" }, { "id", "pagina.agregar" }, { "token", "bad_token_123" }
    });
    Check(mcpForged.isError && mcpForged.data.value("permiso_denegado", false), "MCP rejects forged token");

    const auto mcpRoDeny = mcp.CallTool("cuadernu_comando", {
        { "action", "ejecutar" }, { "id", "pagina.agregar" }, { "ambitos", json::array({ "leer" }) }
    });
    Check(mcpRoDeny.isError && mcpRoDeny.data.value("permiso_denegado", false), "MCP enforces least-privilege scope list");

    // 6. Verify audit log captured denied attempts
    const auto deniedEntries = ses.bitacora.Consultar(0, 100, "", "permiso_denegado");
    Check(deniedEntries.size() >= 6u, "Audit log recorded >= 6 permission denials (found=" + std::to_string(deniedEntries.size()) + ")");

    if (g_failures == 0) {
        std::cout << "[PASS] PermissionNegativeTest: least-privilege scopes, confirmation gates, revocation, expiry, experimental gating, and zero-mutation invariants all passed.\n";
        return 0;
    }
    std::cerr << "[SUMMARY] PermissionNegativeTest FAILED with " << g_failures << " failure(s).\n";
    return 1;
}
