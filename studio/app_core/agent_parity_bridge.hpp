#pragma once

#include "command_registry.hpp"
#include "permissions.hpp"
#include "session.hpp"
#include "settings_registry.hpp"
#include "ui_registry.hpp"

#include <nlohmann/json.hpp>

#include <string>

namespace CuadernU::Core {

// Punto unificado de paridad persona-agente: usado por MCP, CLI (--run/--script), tuberia GUI y agentes integrados
class PuenteParidadAgente {
public:
    PuenteParidadAgente();
    explicit PuenteParidadAgente(SesionDocumento* sesionExterna);

    SesionDocumento& Sesion() noexcept { return *sesionPtr_; }
    const SesionDocumento& Sesion() const noexcept { return *sesionPtr_; }

    RegistroComandos& Comandos() noexcept { return regComandos_; }
    const RegistroComandos& Comandos() const noexcept { return regComandos_; }

    RegistroAjustes& Ajustes() noexcept { return regAjustes_; }
    const RegistroAjustes& Ajustes() const noexcept { return regAjustes_; }

    RegistroInterfaz& Interfaz() noexcept { return regInterfaz_; }
    const RegistroInterfaz& Interfaz() const noexcept { return regInterfaz_; }

    NavegadorInterfaz& Navegador() noexcept { return navegador_; }
    const NavegadorInterfaz& Navegador() const noexcept { return navegador_; }

    void ReenlazarSesion(SesionDocumento* sesionExterna) noexcept;

    // cuadernu.capacidades(): autodescubrimiento completo bilingue (comandos, ajustes, interfaz, permisos)
    nlohmann::json CapacidadesJson(
        bool incluirEsquemas = true,
        const std::string& filtroConsulta = "") const;

    // Despacho unificado JSON:
    //   "cuadernu.capacidades"
    //   "comando.ejecutar" | "comando.listar" | "comando.buscar" | "comando.describir" | "comando.habilitado"
    //   "ajuste.leer" | "ajuste.escribir" | "ajuste.listar" | "ajuste.crear_respaldo" | "ajuste.restaurar"
    //   "interfaz.describir" | "interfaz.abrir_menu" | "interfaz.activar" | "interfaz.elegir"
    //   "dialogo.abrir" | "dialogo.llenar" | "dialogo.confirmar"
    //   "estado.describir" | "eventos.leer"
    //   "bitacora.leer"
    //   "permisos.emitir_token" | "permisos.listar_tokens" | "permisos.revocar_token" | "permisos.verificar"
    //   "trabajos.listar" | "trabajos.estado" | "trabajos.cancelar"
    nlohmann::json DespacharJson(const nlohmann::json& solicitud, const IdentidadAgente& actor);

    // Genera docs/agentes/CATALOGO.md directamente desde los tres registros
    std::string GenerarCatalogoMarkdown() const;

private:
    std::unique_ptr<SesionDocumento> sesionPropia_;
    SesionDocumento* sesionPtr_ = nullptr;
    RegistroComandos regComandos_;
    RegistroAjustes regAjustes_;
    RegistroInterfaz regInterfaz_;
    NavegadorInterfaz navegador_;
};

} // namespace CuadernU::Core
