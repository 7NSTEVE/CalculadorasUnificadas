#include "agent_parity_bridge.hpp"

#include <algorithm>
#include <map>
#include <sstream>

namespace CuadernU::Core {

PuenteParidadAgente::PuenteParidadAgente()
    : sesionPropia_(std::make_unique<SesionDocumento>())
    , sesionPtr_(sesionPropia_.get())
{
    regComandos_.RegistrarTodosLosComandosDefault();
    regAjustes_.RegistrarAjustesDefault();
    regInterfaz_.RegistrarInterfazDefault();
}

PuenteParidadAgente::PuenteParidadAgente(SesionDocumento* sesionExterna)
    : sesionPtr_(sesionExterna)
{
    if (!sesionPtr_) {
        sesionPropia_ = std::make_unique<SesionDocumento>();
        sesionPtr_ = sesionPropia_.get();
    }
    regComandos_.RegistrarTodosLosComandosDefault();
    regAjustes_.RegistrarAjustesDefault();
    regInterfaz_.RegistrarInterfazDefault();
}

void PuenteParidadAgente::ReenlazarSesion(SesionDocumento* sesionExterna) noexcept {
    if (sesionExterna) {
        sesionPtr_ = sesionExterna;
    } else if (sesionPropia_) {
        sesionPtr_ = sesionPropia_.get();
    }
}

nlohmann::json PuenteParidadAgente::CapacidadesJson(
    bool incluirEsquemas,
    const std::string& filtroConsulta) const
{
    const auto audit = regInterfaz_.AuditarCobertura(regComandos_, regAjustes_);
    std::size_t estables = 0;
    std::size_t experimentales = 0;
    for (const auto& c : regComandos_.Todos()) {
        if (c.madurez == Madurez::Estable) ++estables;
        else if (c.madurez == Madurez::Experimental) ++experimentales;
    }

    return nlohmann::json{
        { "ok", true },
        { "version_contrato", "1.0" },
        { "principio", "paridad_total_persona_agente" },
        { "resumen", {
            { "total_comandos", regComandos_.Total() },
            { "comandos_estables", estables },
            { "comandos_experimentales", experimentales },
            { "total_ajustes", regAjustes_.Total() },
            { "total_superficies_ui", regInterfaz_.Superficies().size() },
            { "total_dialogos_ui", regInterfaz_.Dialogos().size() },
            { "elementos_ui_interactivos", audit.totalElementosInteractivos },
            { "elementos_ui_sin_registro", audit.errores.size() }
        } },
        { "ambitos_permiso", {
            "leer", "editar_contenido", "cambiar_ajustes", "organizar_biblioteca",
            "exportar_y_compartir", "red_e_ia", "cuenta_y_seguridad"
        } },
        { "canales", {
            "usuario_gui", "agente_integrado", "mcp_stdio", "mcp_http",
            "cli", "tuberia_gui", "accesibilidad_uia"
        } },
        { "comandos", regComandos_.ExportarCatalogoJson(incluirEsquemas, true, filtroConsulta) },
        { "ajustes", regAjustes_.ExportarCatalogoJson(sesionPtr_) },
        { "interfaz", regInterfaz_.ExportarArbolJson(*sesionPtr_, regComandos_, regAjustes_, sesionPtr_->showExperimental) },
        { "estado_actual", sesionPtr_->DescribirEstadoJson() }
    };
}

nlohmann::json PuenteParidadAgente::DespacharJson(
    const nlohmann::json& solicitud,
    const IdentidadAgente& actor)
{
    if (!solicitud.is_object()) {
        return nlohmann::json{ { "ok", false }, { "error", "La solicitud debe ser un objeto JSON." } };
    }
    const std::string op = solicitud.value("operacion", solicitud.value("action", ""));
    const nlohmann::json args = solicitud.contains("argumentos") && solicitud["argumentos"].is_object()
        ? solicitud["argumentos"]
        : (solicitud.contains("args") && solicitud["args"].is_object() ? solicitud["args"] : solicitud);

    if (op == "cuadernu.capacidades" || op == "capacidades") {
        const auto ev = sesionPtr_->gestorPermisos.Evaluar(actor, AmbitoPermiso::Leer, false, "consultar capacidades");
        if (!ev.permitido) {
            return nlohmann::json{ { "ok", false }, { "permiso_denegado", true }, { "error", ev.razon } };
        }
        return CapacidadesJson(args.value("incluir_esquemas", true), args.value("consulta", ""));
    }

    if (op == "comando.ejecutar") {
        ContextoComando ctx{ *sesionPtr_, &regAjustes_, actor };
        if (args.contains("id") && args["id"].is_string()) {
            return regComandos_.Ejecutar(args["id"].get<std::string>(), ctx, args.contains("params") ? args["params"] : args).ToJson();
        }
        if (args.contains("command_id") && args["command_id"].is_number_integer()) {
            return regComandos_.EjecutarPorLegacyId(
                static_cast<std::uint16_t>(args["command_id"].get<int>()),
                ctx,
                args.contains("params") ? args["params"] : args).ToJson();
        }
        return nlohmann::json{ { "ok", false }, { "error", "Falta 'id' o 'command_id' en comando.ejecutar." } };
    }

    if (op == "comando.listar" || op == "comando.buscar") {
        const auto ev = sesionPtr_->gestorPermisos.Evaluar(actor, AmbitoPermiso::Leer, false, "listar comandos");
        if (!ev.permitido) {
            return nlohmann::json{ { "ok", false }, { "permiso_denegado", true }, { "error", ev.razon } };
        }
        const std::string q = args.value("consulta", args.value("query", ""));
        const std::string cat = args.value("categoria", "");
        const bool incExp = args.value("incluir_experimentales", sesionPtr_->showExperimental);
        const auto hits = regComandos_.Filtrar(q, cat, incExp, false);
        nlohmann::json arr = nlohmann::json::array();
        for (const auto* c : hits) {
            arr.push_back({
                { "id", c->id },
                { "legacy_cmd_id", c->legacyCmdId },
                { "slash", c->slashTrigger },
                { "nombre_es", c->nombreEs },
                { "nombre_en", c->nombreEn },
                { "categoria", c->categoria },
                { "atajo", c->atajo },
                { "madurez", MadurezToString(c->madurez) },
                { "ambito_permiso", AmbitoPermisoToString(c->ambitoPermiso) },
                { "destructivo", c->destructivo },
                { "requiere_confirmacion", c->requiereConfirmacion }
            });
        }
        return nlohmann::json{ { "ok", true }, { "total", arr.size() }, { "comandos", std::move(arr) } };
    }

    if (op == "comando.describir") {
        const std::string id = args.value("id", "");
        const auto* c = regComandos_.BuscarPorId(id);
        if (!c) return nlohmann::json{ { "ok", false }, { "error", "Comando desconocido: " + id } };
        ContextoComando ctx{ *sesionPtr_, &regAjustes_, actor };
        std::string razon;
        const bool hab = regComandos_.EstaHabilitado(id, ctx, &razon);
        return nlohmann::json{
            { "ok", true },
            { "id", c->id },
            { "legacy_cmd_id", c->legacyCmdId },
            { "slash", c->slashTrigger },
            { "nombre_es", c->nombreEs },
            { "nombre_en", c->nombreEn },
            { "descripcion_es", c->descripcionEs },
            { "descripcion_en", c->descripcionEn },
            { "categoria", c->categoria },
            { "atajo", c->atajo },
            { "madurez", MadurezToString(c->madurez) },
            { "ambito_permiso", AmbitoPermisoToString(c->ambitoPermiso) },
            { "destructivo", c->destructivo },
            { "requiere_confirmacion", c->requiereConfirmacion },
            { "habilitado", hab },
            { "razon_deshabilitado", razon },
            { "esquema_args", c->esquemaArgs }
        };
    }

    if (op == "ajuste.leer") {
        const auto r = regAjustes_.Leer(*sesionPtr_, args.value("clave", ""), actor);
        return nlohmann::json{
            { "ok", r.ok },
            { "permiso_denegado", r.permisoDenegado },
            { "clave", r.clave },
            { "valor", r.valorActual },
            { "mensaje", r.mensaje }
        };
    }

    if (op == "ajuste.escribir") {
        if (!args.contains("clave") || !args.contains("valor")) {
            return nlohmann::json{ { "ok", false }, { "error", "ajuste.escribir requiere 'clave' y 'valor'." } };
        }
        const auto r = regAjustes_.Escribir(*sesionPtr_, args["clave"].get<std::string>(), args["valor"], actor);
        return nlohmann::json{
            { "ok", r.ok },
            { "permiso_denegado", r.permisoDenegado },
            { "requiere_confirmacion", r.requiereConfirmacion },
            { "clave", r.clave },
            { "valor_anterior", r.valorAnterior },
            { "valor_actual", r.valorActual },
            { "mensaje", r.mensaje }
        };
    }

    if (op == "ajuste.listar") {
        const auto ev = sesionPtr_->gestorPermisos.Evaluar(actor, AmbitoPermiso::Leer, false, "listar ajustes");
        if (!ev.permitido) {
            return nlohmann::json{ { "ok", false }, { "permiso_denegado", true }, { "error", ev.razon } };
        }
        return nlohmann::json{
            { "ok", true },
            { "total", regAjustes_.Total() },
            { "ajustes", regAjustes_.ExportarCatalogoJson(sesionPtr_) }
        };
    }

    if (op == "ajuste.crear_respaldo") {
        const auto ev = sesionPtr_->gestorPermisos.Evaluar(actor, AmbitoPermiso::CambiarAjustes, false, "crear respaldo de ajustes");
        if (!ev.permitido) {
            return nlohmann::json{ { "ok", false }, { "permiso_denegado", true }, { "error", ev.razon } };
        }
        const std::string pid = regAjustes_.CrearPuntoRestauracion(*sesionPtr_, args.value("etiqueta", "Respaldo manual"), actor);
        return nlohmann::json{ { "ok", true }, { "punto_id", pid } };
    }

    if (op == "ajuste.restaurar") {
        const std::string pid = args.value("punto_id", "");
        const auto r = pid.empty()
            ? regAjustes_.RestaurarAjustesPreviosUsuario(*sesionPtr_, actor)
            : regAjustes_.RestaurarPunto(*sesionPtr_, pid, actor);
        return nlohmann::json{
            { "ok", r.ok },
            { "permiso_denegado", r.permisoDenegado },
            { "mensaje", r.mensaje },
            { "datos", r.valorActual }
        };
    }

    if (op == "interfaz.describir") {
        const auto ev = sesionPtr_->gestorPermisos.Evaluar(actor, AmbitoPermiso::Leer, false, "describir interfaz");
        if (!ev.permitido) {
            return nlohmann::json{ { "ok", false }, { "permiso_denegado", true }, { "error", ev.razon } };
        }
        return navegador_.DescribirInterfaz(*sesionPtr_, regInterfaz_, regComandos_, regAjustes_);
    }

    if (op == "interfaz.abrir_menu") {
        return navegador_.AbrirMenu(*sesionPtr_, regInterfaz_, regComandos_, regAjustes_, args.value("ruta", ""), actor);
    }

    if (op == "interfaz.activar") {
        const nlohmann::json params = args.contains("params") && args["params"].is_object() ? args["params"] : args;
        return navegador_.ActivarElemento(*sesionPtr_, regInterfaz_, regComandos_, regAjustes_, args.value("ruta", ""), params, actor).ToJson();
    }

    if (op == "interfaz.elegir") {
        return navegador_.ElegirOpcion(
            *sesionPtr_, regInterfaz_, regComandos_, regAjustes_,
            args.value("ruta", args.value("opcion", "")),
            args.contains("valor") ? args["valor"] : nlohmann::json(nullptr),
            actor).ToJson();
    }

    if (op == "dialogo.abrir") {
        return navegador_.AbrirDialogo(*sesionPtr_, regInterfaz_, args.value("dialogo_id", ""), actor);
    }

    if (op == "dialogo.llenar") {
        const nlohmann::json campos = args.contains("campos") && args["campos"].is_object() ? args["campos"] : nlohmann::json::object();
        return navegador_.LlenarDialogo(*sesionPtr_, regInterfaz_, args.value("dialogo_id", ""), campos, actor);
    }

    if (op == "dialogo.confirmar") {
        return navegador_.ConfirmarDialogo(*sesionPtr_, regInterfaz_, regComandos_, regAjustes_, args.value("dialogo_id", ""), actor).ToJson();
    }

    if (op == "estado.describir") {
        const auto ev = sesionPtr_->gestorPermisos.Evaluar(actor, AmbitoPermiso::Leer, false, "describir estado");
        if (!ev.permitido) {
            return nlohmann::json{ { "ok", false }, { "permiso_denegado", true }, { "error", ev.razon } };
        }
        return nlohmann::json{ { "ok", true }, { "estado", sesionPtr_->DescribirEstadoJson() } };
    }

    if (op == "eventos.leer") {
        const auto ev = sesionPtr_->gestorPermisos.Evaluar(actor, AmbitoPermiso::Leer, false, "leer eventos");
        if (!ev.permitido) {
            return nlohmann::json{ { "ok", false }, { "permiso_denegado", true }, { "error", ev.razon } };
        }
        const auto list = sesionPtr_->LeerEventosDesde(args.value("desde_secuencia", std::uint64_t{ 0 }), args.value("limite", std::size_t{ 64 }));
        nlohmann::json arr = nlohmann::json::array();
        for (const auto& e : list) {
            arr.push_back({ { "secuencia", e.secuencia }, { "timestamp_ms", e.timestampMs }, { "tipo", e.tipo }, { "datos", e.datos } });
        }
        return nlohmann::json{ { "ok", true }, { "total", arr.size() }, { "eventos", std::move(arr) } };
    }

    if (op == "bitacora.leer") {
        const auto ev = sesionPtr_->gestorPermisos.Evaluar(actor, AmbitoPermiso::Leer, false, "leer bitacora");
        if (!ev.permitido) {
            return nlohmann::json{ { "ok", false }, { "permiso_denegado", true }, { "error", ev.razon } };
        }
        return nlohmann::json{
            { "ok", true },
            { "bitacora", sesionPtr_->bitacora.ExportarJson(args.value("limite", std::size_t{ 100 })) }
        };
    }

    if (op == "permisos.emitir_token") {
        const auto ev = sesionPtr_->gestorPermisos.Evaluar(actor, AmbitoPermiso::CuentaYSeguridad, true, "emitir token de acceso para agente");
        if (!ev.permitido) {
            return nlohmann::json{ { "ok", false }, { "permiso_denegado", ev.permisoDenegado }, { "requiere_confirmacion", ev.requiereConfirmacion }, { "error", ev.razon } };
        }
        std::vector<std::string> ambList;
        if (args.contains("ambitos") && args["ambitos"].is_array()) {
            for (const auto& s : args["ambitos"]) if (s.is_string()) ambList.push_back(s.get<std::string>());
        }
        const std::uint32_t mask = ambList.empty() ? MaskOf(AmbitoPermiso::Leer) : ParseAmbitosList(ambList);
        const auto [tid, secret] = sesionPtr_->gestorPermisos.EmitirToken(
            args.value("nombre", "Agente externo"), mask, args.value("ttl_segundos", std::uint64_t{ 0 }));
        sesionPtr_->bitacora.Registrar(actor, "permisos", tid, true, "Token emitido", { { "ambitos", AmbitosMaskToStrings(mask) } });
        return nlohmann::json{ { "ok", true }, { "token_id", tid }, { "token_secreto", secret }, { "ambitos", AmbitosMaskToStrings(mask) } };
    }

    if (op == "permisos.listar_tokens") {
        const auto ev = sesionPtr_->gestorPermisos.Evaluar(actor, AmbitoPermiso::Leer, false, "listar tokens");
        if (!ev.permitido) {
            return nlohmann::json{ { "ok", false }, { "permiso_denegado", true }, { "error", ev.razon } };
        }
        return nlohmann::json{ { "ok", true }, { "tokens", sesionPtr_->gestorPermisos.ExportarTokensJson()["tokens"] } };
    }

    if (op == "permisos.revocar_token") {
        const auto ev = sesionPtr_->gestorPermisos.Evaluar(actor, AmbitoPermiso::CuentaYSeguridad, true, "revocar token de agente");
        if (!ev.permitido) {
            return nlohmann::json{ { "ok", false }, { "permiso_denegado", ev.permisoDenegado }, { "requiere_confirmacion", ev.requiereConfirmacion }, { "error", ev.razon } };
        }
        const std::string tid = args.value("token_id", "");
        const bool ok = sesionPtr_->gestorPermisos.RevocarToken(tid);
        return nlohmann::json{ { "ok", ok }, { "token_id", tid } };
    }

    if (op == "trabajos.listar") {
        const auto list = sesionPtr_->trabajos.Listar(args.value("limite", std::size_t{ 32 }));
        nlohmann::json arr = nlohmann::json::array();
        for (const auto& j : list) arr.push_back(j.ToJson());
        return nlohmann::json{ { "ok", true }, { "activos", sesionPtr_->trabajos.Activos() }, { "trabajos", std::move(arr) } };
    }

    if (op == "trabajos.estado") {
        const auto jid = args.value("trabajo_id", std::uint64_t{ 0 });
        const auto info = sesionPtr_->trabajos.ObtenerEstado(jid);
        if (!info.has_value()) return nlohmann::json{ { "ok", false }, { "error", "Trabajo no encontrado." } };
        return nlohmann::json{ { "ok", true }, { "trabajo", info->ToJson() } };
    }

    if (op == "trabajos.cancelar") {
        const auto jid = args.value("trabajo_id", std::uint64_t{ 0 });
        const bool ok = sesionPtr_->trabajos.Cancelar(jid);
        return nlohmann::json{ { "ok", ok }, { "trabajo_id", jid } };
    }

    return nlohmann::json{ { "ok", false }, { "error", "Operacion de paridad desconocida: " + op } };
}

std::string PuenteParidadAgente::GenerarCatalogoMarkdown() const {
    std::ostringstream oss;
    oss << "# Cat\xC3\xA1logo de Capacidades para Agentes de IA (CuadernU)\n\n";
    oss << "> Generado autom\xC3\xA1ticamente desde `RegistroComandos`, `RegistroAjustes` y `RegistroInterfaz`.\n";
    oss << "> **Principio:** paridad total entre persona y agente de IA por MCP, CLI, tuber\xC3\xAD""a local y accesibilidad.\n\n";

    std::size_t estables = 0, experimentales = 0;
    for (const auto& c : regComandos_.Todos()) {
        if (c.madurez == Madurez::Estable) ++estables;
        else if (c.madurez == Madurez::Experimental) ++experimentales;
    }
    const auto audit = regInterfaz_.AuditarCobertura(regComandos_, regAjustes_);

    oss << "## Resumen\n\n";
    oss << "| Registro | Cantidad |\n";
    oss << "|---|---:|\n";
    oss << "| Comandos totales (`RegistroComandos`) | " << regComandos_.Total() << " |\n";
    oss << "| Comandos estables | " << estables << " |\n";
    oss << "| Comandos experimentales | " << experimentales << " |\n";
    oss << "| Ajustes y personalizaciones (`RegistroAjustes`) | " << regAjustes_.Total() << " |\n";
    oss << "| Superficies de interfaz (`RegistroInterfaz`) | " << regInterfaz_.Superficies().size() << " |\n";
    oss << "| Di\xC3\xA1logos interactivos | " << regInterfaz_.Dialogos().size() << " |\n";
    oss << "| Elementos interactivos auditados sin registro | " << audit.errores.size() << " |\n\n";

    oss << "## \xC3\x81mbitos de Permisos\n\n";
    oss << "- `leer`: consultar estado, documento, men\xC3\xBAs, bit\xC3\xA1""cora y b\xC3\xBAsquedas.\n";
    oss << "- `editar_contenido`: dibujar trazos, insertar objetos, editar p\xC3\xA1ginas, capas y bloques STEM.\n";
    oss << "- `cambiar_ajustes`: temas, herramientas, plumas favoritas, accesibilidad y atajos (siempre reversibles).\n";
    oss << "- `organizar_biblioteca`: notas diarias, b\xC3\xB3veda, etiquetas, pesta\xC3\xB1""as y versiones.\n";
    oss << "- `exportar_y_compartir`: exportar PDF/DOCX/SVG/Markdown, publicar o activar servidor local.\n";
    oss << "- `red_e_ia`: consultas a modelos configurados y sincronizaci\xC3\xB3n con servicios externos.\n";
    oss << "- `cuenta_y_seguridad`: cifrado, bloqueo por contrase\xC3\xB1""a, claves API y tokens de acceso.\n\n";

    oss << "## Comandos Registrados (`RegistroComandos`)\n\n";
    std::map<std::string, std::vector<const DescriptorComando*>> byCat;
    for (const auto& c : regComandos_.Todos()) {
        byCat[c.categoria].push_back(&c);
    }
    for (const auto& kv : byCat) {
        oss << "### " << kv.first << " (" << kv.second.size() << ")\n\n";
        oss << "| ID | Nombre (ES) | Name (EN) | Atajo | Madurez | \xC3\x81mbito | Confirmaci\xC3\xB3n |\n";
        oss << "|---|---|---|---|---|---|---|\n";
        for (const auto* c : kv.second) {
            oss << "| `" << c->id << "` | " << c->nombreEs << " | " << c->nombreEn
                << " | " << (c->atajo.empty() ? "-" : ("`" + c->atajo + "`"))
                << " | " << MadurezToString(c->madurez)
                << " | `" << AmbitoPermisoToString(c->ambitoPermiso) << "`"
                << " | " << ((c->destructivo || c->requiereConfirmacion) ? "S\xC3\xAD" : "No") << " |\n";
        }
        oss << "\n";
    }

    oss << "## Ajustes y Personalizaciones (`RegistroAjustes`)\n\n";
    oss << "| Clave | Nombre (ES) | Tipo | Alcance | \xC3\x81mbito | Confirmaci\xC3\xB3n |\n";
    oss << "|---|---|---|---|---|---|\n";
    for (const auto& a : regAjustes_.Todos()) {
        oss << "| `" << a.clave << "` | " << a.nombreEs << " | `" << TipoAjusteToString(a.tipo)
            << "` | `" << AlcanceAjusteToString(a.alcance) << "` | `"
            << AmbitoPermisoToString(a.ambitoPermiso) << "` | "
            << (a.requiereConfirmacion ? "S\xC3\xAD" : "No") << " |\n";
    }
    oss << "\n";

    oss << "## Superficies y Men\xC3\xBAs (`RegistroInterfaz`)\n\n";
    for (const auto& surf : regInterfaz_.Superficies()) {
        oss << "- **`" << surf.id << "`** (" << surf.etiquetaEs << "): " << surf.hijos.size() << " elementos de primer nivel.\n";
    }
    oss << "\n### Di\xC3\xA1logos Automatizables\n\n";
    for (const auto& dlg : regInterfaz_.Dialogos()) {
        oss << "- **`" << dlg.id << "`** (" << dlg.tituloEs << ") -> confirma con `" << dlg.comandoConfirmarId << "` (" << dlg.campos.size() << " campos).\n";
    }
    oss << "\n";
    return oss.str();
}

} // namespace CuadernU::Core
