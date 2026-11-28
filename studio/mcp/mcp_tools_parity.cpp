#include "mcp_server.hpp"

#include "../app_core/agent_parity_bridge.hpp"

#include <string>
#include <vector>

using json = nlohmann::json;

namespace DocStudio::Mcp {

namespace {

CuadernU::Core::IdentidadAgente BuildActorFromArgs(
    const json& args,
    CuadernU::Core::SesionDocumento& sesion,
    bool& outTokenRejected,
    std::string& outRejectMsg)
{
    using namespace CuadernU::Core;
    outTokenRejected = false;
    outRejectMsg.clear();

    const bool confirmed = args.value("confirmado_por_usuario", false);
    const std::string canalStr = args.value("canal", "mcp_stdio");
    const CanalEjecucion canal = ParseCanalEjecucion(canalStr);

    if (args.contains("token") && args["token"].is_string() && !args["token"].get<std::string>().empty()) {
        const auto auth = sesion.gestorPermisos.AutenticarToken(args["token"].get<std::string>(), canal, confirmed);
        if (!auth.has_value()) {
            outTokenRejected = true;
            outRejectMsg = "Token de agente invalido, revocado o expirado.";
            return IdentidadAgente::AgenteConAmbitos("token_invalido", canal, 0u, false);
        }
        return *auth;
    }

    std::uint32_t mask = MaskOf(AmbitoPermiso::Todos);
    if (args.contains("ambitos") && args["ambitos"].is_array()) {
        std::vector<std::string> names;
        for (const auto& s : args["ambitos"]) {
            if (s.is_string()) names.push_back(s.get<std::string>());
        }
        mask = ParseAmbitosList(names);
    }

    const std::string actorId = args.value("actor_id", "agente_mcp");
    return IdentidadAgente::AgenteConAmbitos(actorId, canal, mask, confirmed);
}

McpToolResult DispatchWithSession(
    McpServerContext& ctx,
    const std::string& op,
    const json& args)
{
    ctx.EnsureProfileLoaded();
    auto sess = ctx.GetOrCreateSession(args);
    if (!sess) return McpToolResult::Err("No se pudo obtener sesion activa.");

    std::lock_guard<std::recursive_mutex> lk(ctx.storeMtx);
    // Sincronizar preferencias globales compartidas hacia la sesion activa
    sess->paritySession.uiPrefs = ctx.uiPrefs;
    sess->paritySession.keymapProfile = ctx.keymap;
    ctx.parityBridge.ReenlazarSesion(&sess->paritySession);

    bool tokenRejected = false;
    std::string rejectMsg;
    const auto actor = BuildActorFromArgs(args, sess->paritySession, tokenRejected, rejectMsg);
    if (tokenRejected) {
        sess->paritySession.bitacora.Registrar(actor, "permiso_denegado", op, false, rejectMsg);
        return McpToolResult::Err(rejectMsg, { { "ok", false }, { "permiso_denegado", true } });
    }

    json req = args.is_object() ? args : json::object();
    req["operacion"] = op;
    json resp = ctx.parityBridge.DespacharJson(req, actor);

    // Reflejar cambios de preferencias globales de vuelta al contexto MCP
    ctx.uiPrefs = sess->paritySession.uiPrefs;
    ctx.keymap = sess->paritySession.keymapProfile;
    resp["session_id"] = sess->sessionId;

    if (!resp.value("ok", false)) {
        const std::string err = resp.value("error", resp.value("mensaje", "Operacion rechazada."));
        return McpToolResult::Err(err, std::move(resp));
    }
    return McpToolResult::Ok(std::move(resp));
}

} // namespace

void RegisterParityTools(McpProtocolRouter& router, McpServerContext& ctx) {
    // 38. cuadernu_comando — Acceso completo a RegistroComandos con permisos y bitacora
    router.RegisterTool({
        "cuadernu_comando",
        "Ejecuta, busca, lista y describe cualquiera de los 339+ comandos del registro unico de CuadernU con verificacion de permisos, confirmacion y deshacer.",
        MakeToolSchema(
            { "ejecutar", "listar", "buscar", "describir" },
            {
                { "session_id", { { "type", "string" } } },
                { "id", { { "type", "string" }, { "description", "ID canonico del comando (ej. pagina.duplicar, tinta.trazar)." } } },
                { "command_id", { { "type", "integer" }, { "description", "ID numerico heredado opcional (CmdId)." } } },
                { "params", { { "type", "object" }, { "description", "Argumentos tipados del comando." } } },
                { "consulta", { { "type", "string" } } },
                { "categoria", { { "type", "string" } } },
                { "incluir_experimentales", { { "type", "boolean" } } },
                { "actor_id", { { "type", "string" } } },
                { "token", { { "type", "string" } } },
                { "ambitos", { { "type", "array" }, { "items", { { "type", "string" } } } } },
                { "confirmado_por_usuario", { { "type", "boolean" } } }
            }),
        [&ctx](const json& args, const McpRequestContext&) -> McpToolResult {
            const std::string action = args.value("action", "");
            return DispatchWithSession(ctx, "comando." + action, args);
        }
    });

    // 39. cuadernu_ajuste — Lectura, escritura validada y restauracion reversible de RegistroAjustes
    router.RegisterTool({
        "cuadernu_ajuste",
        "Lee, modifica y restaura cualquier ajuste o personalizacion de CuadernU (tema, tinta, plumas favoritas, barra, accesibilidad, atajos) de forma reversible.",
        MakeToolSchema(
            { "leer", "escribir", "listar", "crear_respaldo", "restaurar" },
            {
                { "session_id", { { "type", "string" } } },
                { "clave", { { "type", "string" }, { "description", "Clave canonica del ajuste (ej. apariencia.tema, tinta.estabilizacion)." } } },
                { "valor", { { "description", "Nuevo valor tipado." } } },
                { "punto_id", { { "type", "string" } } },
                { "etiqueta", { { "type", "string" } } },
                { "actor_id", { { "type", "string" } } },
                { "token", { { "type", "string" } } },
                { "ambitos", { { "type", "array" }, { "items", { { "type", "string" } } } } },
                { "confirmado_por_usuario", { { "type", "boolean" } } }
            }),
        [&ctx](const json& args, const McpRequestContext&) -> McpToolResult {
            const std::string action = args.value("action", "");
            return DispatchWithSession(ctx, "ajuste." + action, args);
        }
    });

    // 40. cuadernu_interfaz — Navegacion humano-equivalente de menus, submenus, barras y dialogos
    router.RegisterTool({
        "cuadernu_interfaz",
        "Inspecciona el arbol de menus, submenus, barras y dialogos de CuadernU, y los opera paso a paso igual que una persona.",
        MakeToolSchema(
            { "describir", "abrir_menu", "activar", "elegir", "dialogo_abrir", "dialogo_llenar", "dialogo_confirmar" },
            {
                { "session_id", { { "type", "string" } } },
                { "ruta", { { "type", "string" }, { "description", "Ruta jerarquica (ej. menu.mas/tinta/grosor/fino)." } } },
                { "opcion", { { "type", "string" } } },
                { "valor", { { "description", "Valor opcional para elementos de ajuste." } } },
                { "params", { { "type", "object" } } },
                { "dialogo_id", { { "type", "string" } } },
                { "campos", { { "type", "object" } } },
                { "actor_id", { { "type", "string" } } },
                { "token", { { "type", "string" } } },
                { "ambitos", { { "type", "array" }, { "items", { { "type", "string" } } } } },
                { "confirmado_por_usuario", { { "type", "boolean" } } }
            }),
        [&ctx](const json& args, const McpRequestContext&) -> McpToolResult {
            const std::string action = args.value("action", "");
            if (action == "dialogo_abrir") return DispatchWithSession(ctx, "dialogo.abrir", args);
            if (action == "dialogo_llenar") return DispatchWithSession(ctx, "dialogo.llenar", args);
            if (action == "dialogo_confirmar") return DispatchWithSession(ctx, "dialogo.confirmar", args);
            return DispatchWithSession(ctx, "interfaz." + action, args);
        }
    });

    // 41. cuadernu_estado — Estado estructurado, flujo de eventos y trabajos en 2o plano
    router.RegisterTool({
        "cuadernu_estado",
        "Devuelve el estado estructurado completo de la sesion (pagina, herramienta, seleccion, capas, deshacer), eventos recientes y trabajos en segundo plano.",
        MakeToolSchema(
            { "describir", "leer_eventos", "trabajos_listar", "trabajos_estado", "trabajos_cancelar" },
            {
                { "session_id", { { "type", "string" } } },
                { "desde_secuencia", { { "type", "integer" } } },
                { "limite", { { "type", "integer" } } },
                { "trabajo_id", { { "type", "integer" } } },
                { "actor_id", { { "type", "string" } } },
                { "token", { { "type", "string" } } },
                { "ambitos", { { "type", "array" }, { "items", { { "type", "string" } } } } }
            }),
        [&ctx](const json& args, const McpRequestContext&) -> McpToolResult {
            const std::string action = args.value("action", "");
            if (action == "leer_eventos") return DispatchWithSession(ctx, "eventos.leer", args);
            if (action == "trabajos_listar") return DispatchWithSession(ctx, "trabajos.listar", args);
            if (action == "trabajos_estado") return DispatchWithSession(ctx, "trabajos.estado", args);
            if (action == "trabajos_cancelar") return DispatchWithSession(ctx, "trabajos.cancelar", args);
            return DispatchWithSession(ctx, "estado.describir", args);
        }
    });

    // 42. cuadernu_bitacora — Bitacora unificada de acciones de agentes
    router.RegisterTool({
        "cuadernu_bitacora",
        "Consulta la bitacora unificada de comandos, cambios de ajustes, navegacion de interfaz y rechazos de permisos.",
        MakeToolSchema(
            { "leer" },
            {
                { "session_id", { { "type", "string" } } },
                { "limite", { { "type", "integer" } } },
                { "actor_id", { { "type", "string" } } },
                { "token", { { "type", "string" } } },
                { "ambitos", { { "type", "array" }, { "items", { { "type", "string" } } } } }
            }),
        [&ctx](const json& args, const McpRequestContext&) -> McpToolResult {
            return DispatchWithSession(ctx, "bitacora.leer", args);
        }
    });

    // 43. cuadernu_permisos — Gestion de tokens con ambitos y caducidad para agentes externos
    router.RegisterTool({
        "cuadernu_permisos",
        "Emite, lista y revoca tokens con ambitos y caducidad para agentes externos (requiere confirmacion explicita del usuario para emitir o revocar).",
        MakeToolSchema(
            { "emitir_token", "listar_tokens", "revocar_token" },
            {
                { "session_id", { { "type", "string" } } },
                { "nombre", { { "type", "string" } } },
                { "ambitos", { { "type", "array" }, { "items", { { "type", "string" } } } } },
                { "ttl_segundos", { { "type", "integer" } } },
                { "token_id", { { "type", "string" } } },
                { "actor_id", { { "type", "string" } } },
                { "token", { { "type", "string" } } },
                { "confirmado_por_usuario", { { "type", "boolean" } } }
            }),
        [&ctx](const json& args, const McpRequestContext&) -> McpToolResult {
            const std::string action = args.value("action", "");
            return DispatchWithSession(ctx, "permisos." + action, args);
        }
    });
}

} // namespace DocStudio::Mcp
