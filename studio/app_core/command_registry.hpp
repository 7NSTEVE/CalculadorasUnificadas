#pragma once

#include "permissions.hpp"
#include "session.hpp"
#include "settings_registry.hpp"

#include "../core/knowledge_graph.hpp"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace CuadernU::Core {

enum class Madurez {
    Estable = 0,
    Experimental = 1,
    Oculta = 2
};

std::string MadurezToString(Madurez m);

struct ContextoComando {
    SesionDocumento& sesion;
    RegistroAjustes* ajustes = nullptr;
    const IdentidadAgente& actor;
};

struct ResultadoComando {
    bool ok = false;
    bool permisoDenegado = false;
    bool requiereConfirmacion = false;
    bool experimentalBloqueado = false;
    // true cuando el comando necesita la ventana (dialogo, selector de archivo, vista en vivo) y NO tuvo
    // efecto en modo sin ventana. Nunca se informa ok=true sin efecto real ("que no dane ni mienta").
    bool requiereInterfaz = false;
    std::string comandoId;
    std::uint16_t legacyCmdId = 0;
    std::string mensaje;
    nlohmann::json datos = nlohmann::json::object();
    std::uint64_t trabajoId = 0;

    nlohmann::json ToJson() const;
};

struct DescriptorComando {
    std::string id;                // ej. "tinta.lazo.recolorear", "archivo.abrir"
    std::uint16_t legacyCmdId = 0; // correspondencia 1:1 con DocStudio::CmdIds::CmdId (0 si es comando nuevo)
    std::string slashTrigger;      // ej. "/abrir"
    std::string nombreEs;
    std::string nombreEn;
    std::string descripcionEs;
    std::string descripcionEn;
    std::string categoria;
    std::string icono;
    std::string atajo;
    std::string palabrasClave;
    Madurez madurez = Madurez::Estable;
    AmbitoPermiso ambitoPermiso = AmbitoPermiso::EditarContenido;
    bool destructivo = false;
    bool requiereConfirmacion = false;
    nlohmann::json esquemaArgs = nlohmann::json{ { "type", "object" }, { "properties", nlohmann::json::object() } };
    std::vector<std::string> idsMatriz;

    std::function<bool(const ContextoComando&)> habilitado;
    std::function<ResultadoComando(ContextoComando&, const nlohmann::json&)> ejecutar;
};

class RegistroComandos {
public:
    RegistroComandos() = default;

    void Registrar(DescriptorComando desc);
    void RegistrarTodosLosComandosDefault();

    const DescriptorComando* BuscarPorId(const std::string& id) const;
    const DescriptorComando* BuscarPorLegacyId(std::uint16_t legacyCmdId) const;
    const DescriptorComando* BuscarPorSlash(const std::string& slashTrigger) const;

    const std::vector<DescriptorComando>& Todos() const noexcept { return comandos_; }
    std::size_t Total() const noexcept { return comandos_.size(); }

    std::vector<const DescriptorComando*> Filtrar(
        const std::string& consulta = "",
        const std::string& categoria = "",
        bool incluirExperimentales = false,
        bool incluirOcultas = false) const;

    bool EstaHabilitado(const std::string& id, const ContextoComando& ctx, std::string* outRazon = nullptr) const;

    ResultadoComando Ejecutar(
        const std::string& id,
        ContextoComando& ctx,
        const nlohmann::json& args = nlohmann::json::object()) const;

    ResultadoComando EjecutarPorLegacyId(
        std::uint16_t legacyCmdId,
        ContextoComando& ctx,
        const nlohmann::json& args = nlohmann::json::object()) const;

    // Genera automaticamente la paleta de comandos Ctrl+K desde el registro unico
    void PoblarPaletaComandos(
        DocStudio::CommandPaletteRegistry& palette,
        bool incluirExperimentales) const;

    nlohmann::json ExportarCatalogoJson(
        bool incluirEsquemas = true,
        bool incluirExperimentales = true,
        const std::string& consulta = "") const;

private:
    std::vector<DescriptorComando> comandos_;
    std::unordered_map<std::string, std::size_t> porId_;
    std::unordered_map<std::uint16_t, std::size_t> porLegacyId_;
    std::unordered_map<std::string, std::size_t> porSlash_;
};

} // namespace CuadernU::Core
