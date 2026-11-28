#pragma once

#include <nlohmann/json.hpp>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace CuadernU::Core {

enum class EstadoTrabajo {
    EnCola = 0,
    Ejecutando,
    Completado,
    Cancelado,
    Fallido
};

std::string EstadoTrabajoToString(EstadoTrabajo e);

struct TokenCancelacion {
    std::shared_ptr<std::atomic<bool>> flag = std::make_shared<std::atomic<bool>>(false);
    void Cancelar() const noexcept {
        if (flag) flag->store(true, std::memory_order_release);
    }
    bool Cancelado() const noexcept {
        return flag && flag->load(std::memory_order_acquire);
    }
};

struct InfoTrabajo {
    std::uint64_t id = 0;
    std::string nombre;
    std::string categoria; // "ia" | "audio" | "ocr" | "pdf" | "exportar" | "general"
    EstadoTrabajo estado = EstadoTrabajo::EnCola;
    double progreso = 0.0; // 0.0 .. 1.0
    std::string mensajeEstado;
    std::string error;
    nlohmann::json resultado = nlohmann::json::object();
    std::uint64_t iniciadoMs = 0;
    std::uint64_t terminadoMs = 0;

    nlohmann::json ToJson() const;
};

struct ContextoEjecucionTrabajo {
    std::uint64_t jobId = 0;
    TokenCancelacion cancelacion;
    std::function<void(double progreso01, const std::string& mensaje)> reportarProgreso;

    bool Cancelado() const noexcept { return cancelacion.Cancelado(); }
};

struct ResultadoTrabajo {
    bool ok = true;
    bool cancelado = false;
    std::string mensaje;
    std::string error;
    nlohmann::json datos = nlohmann::json::object();
};

// Pool de trabajos en segundo plano cancelable y de 0% CPU en reposo (workers perezosos + condition_variable)
class ServicioTrabajos {
public:
    using TrabajoFn = std::function<ResultadoTrabajo(const ContextoEjecucionTrabajo&)>;
    using CompletadoCb = std::function<void(const InfoTrabajo&)>;

    explicit ServicioTrabajos(std::size_t maxWorkers = 2);
    ~ServicioTrabajos();

    ServicioTrabajos(const ServicioTrabajos&) = delete;
    ServicioTrabajos& operator=(const ServicioTrabajos&) = delete;

    std::uint64_t Enviar(
        std::string nombre,
        std::string categoria,
        TrabajoFn fn,
        CompletadoCb alCompletar = nullptr);

    bool Cancelar(std::uint64_t jobId);
    void CancelarTodos();
    void DetenerYEsperar();

    std::optional<InfoTrabajo> ObtenerEstado(std::uint64_t jobId) const;
    std::vector<InfoTrabajo> Listar(std::size_t limite = 64) const;
    std::size_t Activos() const;

    // Espera hasta que el trabajo termine o expire timeoutMs. Devuelve true si termino.
    bool Esperar(std::uint64_t jobId, std::uint32_t timeoutMs = 15000);

private:
    struct RegistroTrabajo {
        InfoTrabajo info;
        TokenCancelacion cancelacion;
        TrabajoFn fn;
        CompletadoCb alCompletar;
    };

    void AsegurarWorkersLocked();
    void BucleWorker();

    std::size_t maxWorkers_ = 2;
    mutable std::mutex mtx_;
    std::condition_variable cvQueue_;
    std::condition_variable cvDone_;
    bool stopping_ = false;
    bool workersStarted_ = false;
    std::uint64_t nextJobId_ = 1;
    std::deque<std::uint64_t> queue_;
    std::unordered_map<std::uint64_t, std::shared_ptr<RegistroTrabajo>> jobs_;
    std::vector<std::uint64_t> order_;
    std::vector<std::thread> workers_;
};

} // namespace CuadernU::Core
