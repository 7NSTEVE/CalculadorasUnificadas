#pragma once

#include <nlohmann/json.hpp>

#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace CuadernU::Core {

// Ambitos de permisos por agente o token (Fase 1: paridad total persona-agente)
enum class AmbitoPermiso : std::uint32_t {
    Ninguno             = 0u,
    Leer                = 1u << 0,
    EditarContenido     = 1u << 1,
    CambiarAjustes      = 1u << 2,
    OrganizarBiblioteca = 1u << 3,
    ExportarYCompartir  = 1u << 4,
    RedEIa              = 1u << 5,
    CuentaYSeguridad    = 1u << 6,
    Todos               = 0x7Fu
};

constexpr std::uint32_t MaskOf(AmbitoPermiso a) noexcept {
    return static_cast<std::uint32_t>(a);
}

constexpr std::uint32_t operator|(AmbitoPermiso a, AmbitoPermiso b) noexcept {
    return MaskOf(a) | MaskOf(b);
}

constexpr std::uint32_t operator|(std::uint32_t a, AmbitoPermiso b) noexcept {
    return a | MaskOf(b);
}

constexpr bool TieneAmbito(std::uint32_t mask, AmbitoPermiso requerido) noexcept {
    return requerido == AmbitoPermiso::Ninguno || ((mask & MaskOf(requerido)) == MaskOf(requerido));
}

std::string AmbitoPermisoToString(AmbitoPermiso a);
std::optional<AmbitoPermiso> ParseAmbitoPermiso(const std::string& s);
std::vector<std::string> AmbitosMaskToStrings(std::uint32_t mask);
std::uint32_t ParseAmbitosList(const std::vector<std::string>& nombres);

enum class CanalEjecucion {
    UsuarioGui = 0,
    AgenteIntegrado,
    McpStdio,
    McpHttp,
    Cli,
    TuberiaGui,
    AccesibilidadUia,
    Prueba
};

std::string CanalEjecucionToString(CanalEjecucion c);
CanalEjecucion ParseCanalEjecucion(const std::string& s);

struct IdentidadAgente {
    std::string actorId = "usuario";
    CanalEjecucion canal = CanalEjecucion::UsuarioGui;
    std::uint32_t ambitos = MaskOf(AmbitoPermiso::Todos);
    std::string tokenId;
    bool confirmadoPorUsuario = false;

    static IdentidadAgente UsuarioLocal(bool confirmado = true) {
        IdentidadAgente id{};
        id.actorId = "usuario";
        id.canal = CanalEjecucion::UsuarioGui;
        id.ambitos = MaskOf(AmbitoPermiso::Todos);
        id.confirmadoPorUsuario = confirmado;
        return id;
    }

    static IdentidadAgente AgenteConAmbitos(
        std::string actor,
        CanalEjecucion canalExec,
        std::uint32_t mask,
        bool confirmado = false)
    {
        IdentidadAgente id{};
        id.actorId = actor.empty() ? "agente" : std::move(actor);
        id.canal = canalExec;
        id.ambitos = mask;
        id.confirmadoPorUsuario = confirmado;
        return id;
    }
};

struct TokenAccesoAgente {
    std::string tokenId;
    std::string nombre;
    std::string hashSha256Hex;
    std::uint32_t ambitos = MaskOf(AmbitoPermiso::Leer);
    std::uint64_t creadoEpochSec = 0;
    std::uint64_t expiraEpochSec = 0; // 0 = no expira
    bool revocado = false;
};

struct EvaluacionPermiso {
    bool permitido = false;
    bool requiereConfirmacion = false;
    bool permisoDenegado = false;
    std::string razon;
};

class GestorPermisos {
public:
    GestorPermisos() = default;

    // Emite un nuevo token y devuelve (tokenId, secretoPlanoUnaSolaVez)
    std::pair<std::string, std::string> EmitirToken(
        const std::string& nombre,
        std::uint32_t ambitos,
        std::uint64_t ttlSegundos = 0);

    bool RevocarToken(const std::string& tokenId);
    std::optional<IdentidadAgente> AutenticarToken(
        const std::string& secretoPlano,
        CanalEjecucion canal,
        bool confirmadoPorUsuario = false) const;

    std::vector<TokenAccesoAgente> ListarTokens() const;

    // Evalua ambitos + confirmacion obligatoria en operaciones destructivas/compartir/seguridad
    EvaluacionPermiso Evaluar(
        const IdentidadAgente& actor,
        AmbitoPermiso requerido,
        bool requiereConfirmacionExplicita,
        const std::string& descripcionAccion) const;

    nlohmann::json ExportarTokensJson() const;
    bool ImportarTokensJson(const nlohmann::json& j);

    static std::string Sha256Hex(const std::string& data);

private:
    mutable std::mutex mtx_;
    std::vector<TokenAccesoAgente> tokens_;
    std::uint64_t nextTokenSeq_ = 1;
};

struct EntradaBitacora {
    std::uint64_t secuencia = 0;
    std::uint64_t timestampEpochSec = 0;
    std::string actorId;
    CanalEjecucion canal = CanalEjecucion::UsuarioGui;
    std::string tipo; // "comando" | "ajuste" | "interfaz" | "permiso_denegado" | "trabajo"
    std::string objetivoId;
    nlohmann::json detalles = nlohmann::json::object();
    bool exito = true;
    std::string mensaje;
};

class BitacoraAgente {
public:
    explicit BitacoraAgente(std::size_t maxEntradas = 4096)
        : maxEntradas_(maxEntradas) {}

    std::uint64_t Registrar(
        const IdentidadAgente& actor,
        std::string tipo,
        std::string objetivoId,
        bool exito,
        std::string mensaje,
        nlohmann::json detalles = nlohmann::json::object());

    std::vector<EntradaBitacora> Consultar(
        std::uint64_t desdeSecuencia = 0,
        std::size_t limite = 100,
        const std::string& filtroActor = "",
        const std::string& filtroTipo = "") const;

    std::size_t TotalEntradas() const;
    void Limpiar();

    nlohmann::json ExportarJson(std::size_t limite = 200) const;

private:
    mutable std::mutex mtx_;
    std::vector<EntradaBitacora> entradas_;
    std::uint64_t nextSeq_ = 1;
    std::size_t maxEntradas_ = 4096;
};

} // namespace CuadernU::Core
