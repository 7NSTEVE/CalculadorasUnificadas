#pragma once

#include "command_registry.hpp"
#include "permissions.hpp"
#include "session.hpp"
#include "settings_registry.hpp"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace CuadernU::Core {

enum class TipoElementoUi {
    Menu = 0,
    Submenu,
    Accion,
    Ajuste,
    Separador,
    BotonBarra,
    Panel,
    PestanaPanel,
    Dialogo,
    CampoDialogo
};

std::string TipoElementoUiToString(TipoElementoUi t);

struct ElementoUi {
    std::string id;           // segmento de ruta, ej. "archivo", "guardar", "grosor_fino"
    std::string etiquetaEs;
    std::string etiquetaEn;
    TipoElementoUi tipo = TipoElementoUi::Accion;
    std::string commandId;    // obligatorio para Accion / BotonBarra
    std::string settingKey;   // obligatorio para Ajuste / CampoDialogo (si edita ajuste)
    nlohmann::json argsFijos = nlohmann::json::object();
    std::string zonaBarra;    // Leading, CenterTools, CenterInk, CenterHub, TrailingUtility, TrailingProminent, StatusZoom
    std::string icono;
    int anchoPx = 32;
    bool tieneIcono = true;
    bool tieneEtiqueta = false;
    bool acento = false;
    bool esMuestraColor = false;
    std::uint32_t colorMuestraRgb = 0;

    // Estado dinamico evaluado en vivo sobre la sesion (sin depender de Win32)
    std::function<std::string(const SesionDocumento&)> etiquetaDinamicaEs;
    std::function<bool(const SesionDocumento&)> marcado;
    std::function<bool(const SesionDocumento&)> visible;
    std::function<bool(const SesionDocumento&)> habilitado;

    std::vector<ElementoUi> hijos;
};

struct CampoDialogoUi {
    std::string nombre;
    std::string etiquetaEs;
    std::string tipo; // "string" | "number" | "integer" | "boolean" | "enum"
    nlohmann::json valorPorDefecto;
    std::vector<std::string> opciones;
    bool requerido = false;
};

struct DescriptorDialogoUi {
    std::string id;           // ej. "dialogo.exportar_pdf", "dialogo.formula"
    std::string tituloEs;
    std::string tituloEn;
    std::string comandoConfirmarId;
    std::vector<CampoDialogoUi> campos;
};

struct ResultadoAuditoriaUi {
    std::size_t totalElementosInteractivos = 0;
    std::size_t elementosRegistrados = 0;
    std::vector<std::string> errores; // vacio => 0 elementos sin entrada en el registro
    bool Ok() const noexcept { return errores.empty(); }
};

class RegistroInterfaz {
public:
    RegistroInterfaz() = default;

    void RegistrarSuperficie(ElementoUi superficie);
    void RegistrarDialogo(DescriptorDialogoUi dialogo);
    void RegistrarInterfazDefault();

    const ElementoUi* BuscarSuperficie(const std::string& id) const;
    const ElementoUi* ResolverRuta(const std::string& ruta) const;
    const DescriptorDialogoUi* BuscarDialogo(const std::string& id) const;

    const std::vector<ElementoUi>& Superficies() const noexcept { return superficies_; }
    const std::vector<DescriptorDialogoUi>& Dialogos() const noexcept { return dialogos_; }

    // Verifica que 100% de los elementos interactivos apunten a un comando o ajuste registrado
    ResultadoAuditoriaUi AuditarCobertura(
        const RegistroComandos& regCmds,
        const RegistroAjustes& regAjustes) const;

    nlohmann::json ExportarArbolJson(
        const SesionDocumento& sesion,
        const RegistroComandos& regCmds,
        const RegistroAjustes& regAjustes,
        bool incluirExperimentales) const;

private:
    std::vector<ElementoUi> superficies_;
    std::unordered_map<std::string, std::size_t> indiceSuperficie_;
    std::vector<DescriptorDialogoUi> dialogos_;
    std::unordered_map<std::string, std::size_t> indiceDialogo_;
};

// Navegador humano-equivalente: permite a un agente abrir menus, recorrer submenus, activar elementos y llenar dialogos
class NavegadorInterfaz {
public:
    NavegadorInterfaz() = default;

    nlohmann::json DescribirInterfaz(
        const SesionDocumento& sesion,
        const RegistroInterfaz& regUi,
        const RegistroComandos& regCmds,
        const RegistroAjustes& regAjustes) const;

    nlohmann::json AbrirMenu(
        SesionDocumento& sesion,
        const RegistroInterfaz& regUi,
        const RegistroComandos& regCmds,
        const RegistroAjustes& regAjustes,
        const std::string& rutaMenu,
        const IdentidadAgente& actor);

    ResultadoComando ActivarElemento(
        SesionDocumento& sesion,
        const RegistroInterfaz& regUi,
        const RegistroComandos& regCmds,
        RegistroAjustes& regAjustes,
        const std::string& rutaElemento,
        const nlohmann::json& args,
        const IdentidadAgente& actor);

    ResultadoComando ElegirOpcion(
        SesionDocumento& sesion,
        const RegistroInterfaz& regUi,
        const RegistroComandos& regCmds,
        RegistroAjustes& regAjustes,
        const std::string& rutaOValor,
        const nlohmann::json& valor,
        const IdentidadAgente& actor);

    nlohmann::json AbrirDialogo(
        SesionDocumento& sesion,
        const RegistroInterfaz& regUi,
        const std::string& dialogoId,
        const IdentidadAgente& actor);

    nlohmann::json LlenarDialogo(
        SesionDocumento& sesion,
        const RegistroInterfaz& regUi,
        const std::string& dialogoId,
        const nlohmann::json& campos,
        const IdentidadAgente& actor);

    ResultadoComando ConfirmarDialogo(
        SesionDocumento& sesion,
        const RegistroInterfaz& regUi,
        const RegistroComandos& regCmds,
        RegistroAjustes& regAjustes,
        const std::string& dialogoId,
        const IdentidadAgente& actor);

    void CerrarMenuYDialogo() noexcept {
        menuAbiertoRuta_.clear();
        dialogoAbiertoId_.clear();
        camposDialogoActual_ = nlohmann::json::object();
    }

    const std::string& MenuAbiertoRuta() const noexcept { return menuAbiertoRuta_; }
    const std::string& DialogoAbiertoId() const noexcept { return dialogoAbiertoId_; }

private:
    std::string menuAbiertoRuta_;
    std::string dialogoAbiertoId_;
    nlohmann::json camposDialogoActual_ = nlohmann::json::object();
};

} // namespace CuadernU::Core
