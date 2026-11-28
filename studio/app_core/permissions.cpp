#include "permissions.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <random>

namespace CuadernU::Core {

namespace {

std::uint64_t NowEpochSec() {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch()).count());
}

std::string LowerAscii(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// Pure portable SHA-256 (FIPS 180-4) so permissions.cpp stays 100% OS-independent
std::array<std::uint8_t, 32> ComputeSha256(const std::uint8_t* data, std::size_t len) {
    static constexpr std::uint32_t k[64] = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
        0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
        0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
        0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
        0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
        0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
        0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
        0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
    };
    auto rotr = [](std::uint32_t x, std::uint32_t n) noexcept -> std::uint32_t {
        return (x >> n) | (x << (32u - n));
    };

    std::uint32_t h[8] = {
        0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
        0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u
    };

    std::vector<std::uint8_t> msg(data, data + len);
    const std::uint64_t bitLen = static_cast<std::uint64_t>(len) * 8ull;
    msg.push_back(0x80u);
    while ((msg.size() % 64u) != 56u) msg.push_back(0x00u);
    for (int i = 7; i >= 0; --i) {
        msg.push_back(static_cast<std::uint8_t>((bitLen >> (i * 8)) & 0xFFu));
    }

    for (std::size_t off = 0; off < msg.size(); off += 64u) {
        std::uint32_t w[64]{};
        for (int i = 0; i < 16; ++i) {
            w[i] = (static_cast<std::uint32_t>(msg[off + i * 4 + 0]) << 24) |
                   (static_cast<std::uint32_t>(msg[off + i * 4 + 1]) << 16) |
                   (static_cast<std::uint32_t>(msg[off + i * 4 + 2]) << 8) |
                   (static_cast<std::uint32_t>(msg[off + i * 4 + 3]));
        }
        for (int i = 16; i < 64; ++i) {
            const std::uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const std::uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        std::uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; ++i) {
            const std::uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
            const std::uint32_t ch = (e & f) ^ ((~e) & g);
            const std::uint32_t temp1 = hh + S1 + ch + k[i] + w[i];
            const std::uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
            const std::uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const std::uint32_t temp2 = S0 + maj;
            hh = g; g = f; f = e; e = d + temp1;
            d = c; c = b; b = a; a = temp1 + temp2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d;
        h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
    }

    std::array<std::uint8_t, 32> out{};
    for (int i = 0; i < 8; ++i) {
        out[i * 4 + 0] = static_cast<std::uint8_t>((h[i] >> 24) & 0xFFu);
        out[i * 4 + 1] = static_cast<std::uint8_t>((h[i] >> 16) & 0xFFu);
        out[i * 4 + 2] = static_cast<std::uint8_t>((h[i] >> 8) & 0xFFu);
        out[i * 4 + 3] = static_cast<std::uint8_t>(h[i] & 0xFFu);
    }
    return out;
}

std::string RandomTokenHex24() {
    std::random_device rd;
    std::mt19937_64 gen(
        (static_cast<std::uint64_t>(rd()) << 32) ^
        static_cast<std::uint64_t>(rd()) ^
        static_cast<std::uint64_t>(std::chrono::high_resolution_clock::now().time_since_epoch().count()));
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(48);
    for (int i = 0; i < 3; ++i) {
        const std::uint64_t v = gen();
        for (int s = 60; s >= 0; s -= 4) {
            out.push_back(kHex[(v >> s) & 0xFu]);
        }
    }
    return out;
}

bool ConstantTimeEquals(const std::string& a, const std::string& b) noexcept {
    if (a.size() != b.size()) return false;
    unsigned char diff = 0;
    for (std::size_t i = 0; i < a.size(); ++i) {
        diff |= static_cast<unsigned char>(a[i] ^ b[i]);
    }
    return diff == 0;
}

} // namespace

std::string AmbitoPermisoToString(AmbitoPermiso a) {
    switch (a) {
    case AmbitoPermiso::Ninguno:             return "ninguno";
    case AmbitoPermiso::Leer:                return "leer";
    case AmbitoPermiso::EditarContenido:     return "editar_contenido";
    case AmbitoPermiso::CambiarAjustes:      return "cambiar_ajustes";
    case AmbitoPermiso::OrganizarBiblioteca: return "organizar_biblioteca";
    case AmbitoPermiso::ExportarYCompartir:  return "exportar_y_compartir";
    case AmbitoPermiso::RedEIa:              return "red_e_ia";
    case AmbitoPermiso::CuentaYSeguridad:    return "cuenta_y_seguridad";
    case AmbitoPermiso::Todos:               return "todos";
    }
    return "desconocido";
}

std::optional<AmbitoPermiso> ParseAmbitoPermiso(const std::string& s) {
    const std::string k = LowerAscii(s);
    if (k == "ninguno" || k == "none") return AmbitoPermiso::Ninguno;
    if (k == "leer" || k == "read") return AmbitoPermiso::Leer;
    if (k == "editar_contenido" || k == "edit_content") return AmbitoPermiso::EditarContenido;
    if (k == "cambiar_ajustes" || k == "change_settings") return AmbitoPermiso::CambiarAjustes;
    if (k == "organizar_biblioteca" || k == "organize_library") return AmbitoPermiso::OrganizarBiblioteca;
    if (k == "exportar_y_compartir" || k == "export_and_share") return AmbitoPermiso::ExportarYCompartir;
    if (k == "red_e_ia" || k == "network_and_ai") return AmbitoPermiso::RedEIa;
    if (k == "cuenta_y_seguridad" || k == "account_and_security") return AmbitoPermiso::CuentaYSeguridad;
    if (k == "todos" || k == "all") return AmbitoPermiso::Todos;
    return std::nullopt;
}

std::vector<std::string> AmbitosMaskToStrings(std::uint32_t mask) {
    static constexpr AmbitoPermiso kAll[] = {
        AmbitoPermiso::Leer,
        AmbitoPermiso::EditarContenido,
        AmbitoPermiso::CambiarAjustes,
        AmbitoPermiso::OrganizarBiblioteca,
        AmbitoPermiso::ExportarYCompartir,
        AmbitoPermiso::RedEIa,
        AmbitoPermiso::CuentaYSeguridad
    };
    std::vector<std::string> out;
    for (AmbitoPermiso a : kAll) {
        if (TieneAmbito(mask, a)) out.push_back(AmbitoPermisoToString(a));
    }
    return out;
}

std::uint32_t ParseAmbitosList(const std::vector<std::string>& nombres) {
    std::uint32_t m = 0;
    for (const auto& n : nombres) {
        if (auto p = ParseAmbitoPermiso(n); p.has_value()) {
            m |= MaskOf(*p);
        }
    }
    return m;
}

std::string CanalEjecucionToString(CanalEjecucion c) {
    switch (c) {
    case CanalEjecucion::UsuarioGui:       return "usuario_gui";
    case CanalEjecucion::AgenteIntegrado:  return "agente_integrado";
    case CanalEjecucion::McpStdio:         return "mcp_stdio";
    case CanalEjecucion::McpHttp:          return "mcp_http";
    case CanalEjecucion::Cli:              return "cli";
    case CanalEjecucion::TuberiaGui:       return "tuberia_gui";
    case CanalEjecucion::AccesibilidadUia: return "accesibilidad_uia";
    case CanalEjecucion::Prueba:           return "prueba";
    }
    return "desconocido";
}

CanalEjecucion ParseCanalEjecucion(const std::string& s) {
    const std::string k = LowerAscii(s);
    if (k == "agente_integrado") return CanalEjecucion::AgenteIntegrado;
    if (k == "mcp_stdio" || k == "mcp") return CanalEjecucion::McpStdio;
    if (k == "mcp_http") return CanalEjecucion::McpHttp;
    if (k == "cli") return CanalEjecucion::Cli;
    if (k == "tuberia_gui" || k == "pipe") return CanalEjecucion::TuberiaGui;
    if (k == "accesibilidad_uia" || k == "uia") return CanalEjecucion::AccesibilidadUia;
    if (k == "prueba" || k == "test") return CanalEjecucion::Prueba;
    return CanalEjecucion::UsuarioGui;
}

std::string GestorPermisos::Sha256Hex(const std::string& data) {
    const auto digest = ComputeSha256(reinterpret_cast<const std::uint8_t*>(data.data()), data.size());
    static constexpr char kHex[] = "0123456789abcdef";
    std::string hex;
    hex.reserve(64);
    for (std::uint8_t b : digest) {
        hex.push_back(kHex[(b >> 4) & 0xFu]);
        hex.push_back(kHex[b & 0xFu]);
    }
    return hex;
}

std::pair<std::string, std::string> GestorPermisos::EmitirToken(
    const std::string& nombre,
    std::uint32_t ambitos,
    std::uint64_t ttlSegundos)
{
    std::lock_guard<std::mutex> lk(mtx_);
    const std::uint64_t now = NowEpochSec();
    const std::string id = "tok_" + std::to_string(nextTokenSeq_++);
    const std::string secret = "cu_tok_" + RandomTokenHex24();

    TokenAccesoAgente rec{};
    rec.tokenId = id;
    rec.nombre = nombre.empty() ? id : nombre;
    rec.hashSha256Hex = Sha256Hex(secret);
    rec.ambitos = ambitos & MaskOf(AmbitoPermiso::Todos);
    rec.creadoEpochSec = now;
    rec.expiraEpochSec = (ttlSegundos > 0) ? (now + ttlSegundos) : 0ull;
    rec.revocado = false;
    tokens_.push_back(std::move(rec));
    return { id, secret };
}

bool GestorPermisos::RevocarToken(const std::string& tokenId) {
    std::lock_guard<std::mutex> lk(mtx_);
    for (auto& t : tokens_) {
        if (t.tokenId == tokenId) {
            t.revocado = true;
            return true;
        }
    }
    return false;
}

std::optional<IdentidadAgente> GestorPermisos::AutenticarToken(
    const std::string& secretoPlano,
    CanalEjecucion canal,
    bool confirmadoPorUsuario) const
{
    if (secretoPlano.empty()) return std::nullopt;
    const std::string hash = Sha256Hex(secretoPlano);
    const std::uint64_t now = NowEpochSec();
    std::lock_guard<std::mutex> lk(mtx_);
    for (const auto& t : tokens_) {
        if (!ConstantTimeEquals(t.hashSha256Hex, hash)) continue;
        if (t.revocado) return std::nullopt;
        if (t.expiraEpochSec > 0 && now >= t.expiraEpochSec) return std::nullopt;
        IdentidadAgente id{};
        id.actorId = t.nombre;
        id.canal = canal;
        id.ambitos = t.ambitos;
        id.tokenId = t.tokenId;
        id.confirmadoPorUsuario = confirmadoPorUsuario;
        return id;
    }
    return std::nullopt;
}

std::vector<TokenAccesoAgente> GestorPermisos::ListarTokens() const {
    std::lock_guard<std::mutex> lk(mtx_);
    return tokens_;
}

EvaluacionPermiso GestorPermisos::Evaluar(
    const IdentidadAgente& actor,
    AmbitoPermiso requerido,
    bool requiereConfirmacionExplicita,
    const std::string& descripcionAccion) const
{
    EvaluacionPermiso ev{};
    if (!TieneAmbito(actor.ambitos, requerido)) {
        ev.permitido = false;
        ev.permisoDenegado = true;
        ev.razon = "Permiso denegado para '" + actor.actorId + "': falta el ambito '" +
            AmbitoPermisoToString(requerido) + "' para " + descripcionAccion + ".";
        return ev;
    }
    if (requiereConfirmacionExplicita && !actor.confirmadoPorUsuario) {
        ev.permitido = false;
        ev.requiereConfirmacion = true;
        ev.razon = "Confirmacion explicita del usuario requerida antes de ejecutar: " + descripcionAccion + ".";
        return ev;
    }
    ev.permitido = true;
    return ev;
}

nlohmann::json GestorPermisos::ExportarTokensJson() const {
    std::lock_guard<std::mutex> lk(mtx_);
    nlohmann::json arr = nlohmann::json::array();
    for (const auto& t : tokens_) {
        arr.push_back({
            { "token_id", t.tokenId },
            { "nombre", t.nombre },
            { "hash_sha256", t.hashSha256Hex },
            { "ambitos", AmbitosMaskToStrings(t.ambitos) },
            { "creado_epoch_sec", t.creadoEpochSec },
            { "expira_epoch_sec", t.expiraEpochSec },
            { "revocado", t.revocado }
        });
    }
    return nlohmann::json{ { "version", 1 }, { "tokens", std::move(arr) } };
}

bool GestorPermisos::ImportarTokensJson(const nlohmann::json& j) {
    if (!j.is_object() || !j.contains("tokens") || !j["tokens"].is_array()) return false;
    std::lock_guard<std::mutex> lk(mtx_);
    tokens_.clear();
    for (const auto& item : j["tokens"]) {
        if (!item.is_object()) continue;
        TokenAccesoAgente rec{};
        rec.tokenId = item.value("token_id", "");
        rec.nombre = item.value("nombre", "");
        rec.hashSha256Hex = item.value("hash_sha256", "");
        if (item.contains("ambitos") && item["ambitos"].is_array()) {
            std::vector<std::string> names;
            for (const auto& s : item["ambitos"]) {
                if (s.is_string()) names.push_back(s.get<std::string>());
            }
            rec.ambitos = ParseAmbitosList(names);
        }
        rec.creadoEpochSec = item.value("creado_epoch_sec", std::uint64_t{ 0 });
        rec.expiraEpochSec = item.value("expira_epoch_sec", std::uint64_t{ 0 });
        rec.revocado = item.value("revocado", false);
        if (!rec.tokenId.empty() && !rec.hashSha256Hex.empty()) {
            tokens_.push_back(std::move(rec));
        }
    }
    nextTokenSeq_ = tokens_.size() + 1u;
    return true;
}

std::uint64_t BitacoraAgente::Registrar(
    const IdentidadAgente& actor,
    std::string tipo,
    std::string objetivoId,
    bool exito,
    std::string mensaje,
    nlohmann::json detalles)
{
    std::lock_guard<std::mutex> lk(mtx_);
    EntradaBitacora e{};
    e.secuencia = nextSeq_++;
    e.timestampEpochSec = NowEpochSec();
    e.actorId = actor.actorId.empty() ? "desconocido" : actor.actorId;
    e.canal = actor.canal;
    e.tipo = std::move(tipo);
    e.objetivoId = std::move(objetivoId);
    e.exito = exito;
    e.mensaje = std::move(mensaje);
    e.detalles = std::move(detalles);
    entradas_.push_back(std::move(e));
    if (maxEntradas_ > 0 && entradas_.size() > maxEntradas_) {
        const std::size_t drop = entradas_.size() - maxEntradas_;
        entradas_.erase(entradas_.begin(), entradas_.begin() + static_cast<std::ptrdiff_t>(drop));
    }
    return nextSeq_ - 1u;
}

std::vector<EntradaBitacora> BitacoraAgente::Consultar(
    std::uint64_t desdeSecuencia,
    std::size_t limite,
    const std::string& filtroActor,
    const std::string& filtroTipo) const
{
    std::lock_guard<std::mutex> lk(mtx_);
    std::vector<EntradaBitacora> out;
    for (const auto& e : entradas_) {
        if (e.secuencia < desdeSecuencia) continue;
        if (!filtroActor.empty() && e.actorId != filtroActor) continue;
        if (!filtroTipo.empty() && e.tipo != filtroTipo) continue;
        out.push_back(e);
    }
    if (limite > 0 && out.size() > limite) {
        out.erase(out.begin(), out.end() - static_cast<std::ptrdiff_t>(limite));
    }
    return out;
}

std::size_t BitacoraAgente::TotalEntradas() const {
    std::lock_guard<std::mutex> lk(mtx_);
    return entradas_.size();
}

void BitacoraAgente::Limpiar() {
    std::lock_guard<std::mutex> lk(mtx_);
    entradas_.clear();
}

nlohmann::json BitacoraAgente::ExportarJson(std::size_t limite) const {
    const auto list = Consultar(0, limite);
    nlohmann::json arr = nlohmann::json::array();
    for (const auto& e : list) {
        arr.push_back({
            { "secuencia", e.secuencia },
            { "timestamp_epoch_sec", e.timestampEpochSec },
            { "actor", e.actorId },
            { "canal", CanalEjecucionToString(e.canal) },
            { "tipo", e.tipo },
            { "objetivo", e.objetivoId },
            { "exito", e.exito },
            { "mensaje", e.mensaje },
            { "detalles", e.detalles }
        });
    }
    return nlohmann::json{
        { "total", TotalEntradas() },
        { "entradas", std::move(arr) }
    };
}

} // namespace CuadernU::Core
