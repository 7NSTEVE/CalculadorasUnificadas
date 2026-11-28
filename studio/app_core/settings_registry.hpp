#pragma once

#include "permissions.hpp"
#include "session.hpp"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace CuadernU::Core {

enum class TipoAjuste {
    Booleano = 0,
    Entero,
    Decimal,
    Texto,
    Opcion,
    ColorHex
};

enum class AlcanceAjuste {
    Aplicacion = 0,
    Cuaderno,
    Pagina,
    Herramienta
};

std::string TipoAjusteToString(TipoAjuste t);
std::string AlcanceAjusteToString(AlcanceAjuste a);

struct DescriptorAjuste {
    std::string clave;
    std::string nombreEs;
    std::string nombreEn;
    std::string descripcionEs;
    std::string descripcionEn;
    std::string categoria;
    TipoAjuste tipo = TipoAjuste::Texto;
    AlcanceAjuste alcance = AlcanceAjuste::Aplicacion;
    nlohmann::json valorPorDefecto;
    std::optional<double> minimo;
    std::optional<double> maximo;
    std::vector<std::string> opcionesPermitidas;
    AmbitoPermiso ambitoPermiso = AmbitoPermiso::CambiarAjustes;
    bool requiereConfirmacion = false;

    std::function<nlohmann::json(const SesionDocumento&)> leer;
    std::function<bool(SesionDocumento&, const nlohmann::json&, std::string& outErr)> escribir;
};

struct ResultadoAjuste {
    bool ok = false;
    bool permisoDenegado = false;
    bool requiereConfirmacion = false;
    std::string clave;
    nlohmann::json valorAnterior;
    nlohmann::json valorActual;
    std::string mensaje;
};

struct PuntoRestauracionAjustes {
    std::string id;
    std::string etiqueta;
    std::string actorId;
    std::uint64_t timestampEpochSec = 0;
    nlohmann::json instantanea = nlohmann::json::object();
};

class RegistroAjustes {
public:
    RegistroAjustes() = default;

    void Registrar(DescriptorAjuste desc);
    void RegistrarAjustesDefault();

    const DescriptorAjuste* Buscar(const std::string& clave) const;
    const std::vector<DescriptorAjuste>& Todos() const noexcept { return ajustes_; }
    std::size_t Total() const noexcept { return ajustes_.size(); }

    ResultadoAjuste Leer(
        const SesionDocumento& sesion,
        const std::string& clave,
        const IdentidadAgente& actor) const;

    ResultadoAjuste Escribir(
        SesionDocumento& sesion,
        const std::string& clave,
        const nlohmann::json& valor,
        const IdentidadAgente& actor);

    // Captura y restauracion reversible de ajustes ("Restaurar mis ajustes de antes")
    nlohmann::json CapturarInstantanea(const SesionDocumento& sesion) const;
    std::string CrearPuntoRestauracion(
        const SesionDocumento& sesion,
        const std::string& etiqueta,
        const IdentidadAgente& actor);

    ResultadoAjuste RestaurarPunto(
        SesionDocumento& sesion,
        const std::string& puntoId,
        const IdentidadAgente& actor);

    ResultadoAjuste RestaurarAjustesPreviosUsuario(
        SesionDocumento& sesion,
        const IdentidadAgente& actor);

    const std::vector<PuntoRestauracionAjustes>& PuntosRestauracion() const noexcept { return puntos_; }

    nlohmann::json ExportarCatalogoJson(const SesionDocumento* sesionOpcional = nullptr) const;

private:
    bool ValidarValor(const DescriptorAjuste& d, const nlohmann::json& v, std::string& outErr) const;

    std::vector<DescriptorAjuste> ajustes_;
    std::unordered_map<std::string, std::size_t> indicePorClave_;
    std::vector<PuntoRestauracionAjustes> puntos_;
    std::uint64_t nextPuntoSeq_ = 1;
    bool respaldoAutomaticoPreAgenteCreado_ = false;
};

} // namespace CuadernU::Core
