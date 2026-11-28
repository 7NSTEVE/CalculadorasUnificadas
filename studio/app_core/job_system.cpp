#include "job_system.hpp"

#include <algorithm>
#include <chrono>

namespace CuadernU::Core {

namespace {

std::uint64_t NowSteadyMs() {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count());
}

} // namespace

std::string EstadoTrabajoToString(EstadoTrabajo e) {
    switch (e) {
    case EstadoTrabajo::EnCola:     return "en_cola";
    case EstadoTrabajo::Ejecutando: return "ejecutando";
    case EstadoTrabajo::Completado: return "completado";
    case EstadoTrabajo::Cancelado:  return "cancelado";
    case EstadoTrabajo::Fallido:    return "fallido";
    }
    return "desconocido";
}

nlohmann::json InfoTrabajo::ToJson() const {
    return nlohmann::json{
        { "id", id },
        { "nombre", nombre },
        { "categoria", categoria },
        { "estado", EstadoTrabajoToString(estado) },
        { "progreso", progreso },
        { "mensaje", mensajeEstado },
        { "error", error },
        { "resultado", resultado },
        { "iniciado_ms", iniciadoMs },
        { "terminado_ms", terminadoMs }
    };
}

ServicioTrabajos::ServicioTrabajos(std::size_t maxWorkers)
    : maxWorkers_(std::clamp<std::size_t>(maxWorkers, 1u, 8u)) {}

ServicioTrabajos::~ServicioTrabajos() {
    DetenerYEsperar();
}

void ServicioTrabajos::AsegurarWorkersLocked() {
    if (workersStarted_ || stopping_) return;
    workersStarted_ = true;
    workers_.reserve(maxWorkers_);
    for (std::size_t i = 0; i < maxWorkers_; ++i) {
        workers_.emplace_back([this]() { BucleWorker(); });
    }
}

std::uint64_t ServicioTrabajos::Enviar(
    std::string nombre,
    std::string categoria,
    TrabajoFn fn,
    CompletadoCb alCompletar)
{
    std::lock_guard<std::mutex> lk(mtx_);
    if (stopping_) return 0;
    AsegurarWorkersLocked();

    auto rec = std::make_shared<RegistroTrabajo>();
    const std::uint64_t id = nextJobId_++;
    rec->info.id = id;
    rec->info.nombre = nombre.empty() ? ("trabajo_" + std::to_string(id)) : std::move(nombre);
    rec->info.categoria = categoria.empty() ? "general" : std::move(categoria);
    rec->info.estado = EstadoTrabajo::EnCola;
    rec->info.progreso = 0.0;
    rec->info.mensajeEstado = "En cola";
    rec->info.iniciadoMs = NowSteadyMs();
    rec->fn = std::move(fn);
    rec->alCompletar = std::move(alCompletar);

    jobs_[id] = rec;
    order_.push_back(id);
    // Keep bounded metadata history of completed jobs
    while (order_.size() > 256u) {
        const std::uint64_t oldId = order_.front();
        auto it = jobs_.find(oldId);
        if (it != jobs_.end() &&
            (it->second->info.estado == EstadoTrabajo::EnCola ||
             it->second->info.estado == EstadoTrabajo::Ejecutando)) {
            break;
        }
        order_.erase(order_.begin());
        if (it != jobs_.end()) jobs_.erase(it);
    }

    queue_.push_back(id);
    cvQueue_.notify_one();
    return id;
}

bool ServicioTrabajos::Cancelar(std::uint64_t jobId) {
    CompletadoCb cbCopy;
    InfoTrabajo infoCopy;
    bool notifyNow = false;

    {
        std::lock_guard<std::mutex> lk(mtx_);
        auto it = jobs_.find(jobId);
        if (it == jobs_.end()) return false;
        auto& rec = it->second;
        if (rec->info.estado == EstadoTrabajo::Completado ||
            rec->info.estado == EstadoTrabajo::Cancelado ||
            rec->info.estado == EstadoTrabajo::Fallido) {
            return false;
        }
        rec->cancelacion.Cancelar();
        if (rec->info.estado == EstadoTrabajo::EnCola) {
            rec->info.estado = EstadoTrabajo::Cancelado;
            rec->info.mensajeEstado = "Cancelado antes de iniciar";
            rec->info.terminadoMs = NowSteadyMs();
            queue_.erase(std::remove(queue_.begin(), queue_.end(), jobId), queue_.end());
            cbCopy = rec->alCompletar;
            infoCopy = rec->info;
            notifyNow = true;
            cvDone_.notify_all();
        } else {
            rec->info.mensajeEstado = "Cancelando...";
        }
    }

    if (notifyNow && cbCopy) {
        cbCopy(infoCopy);
    }
    return true;
}

void ServicioTrabajos::CancelarTodos() {
    std::vector<std::uint64_t> ids;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        for (const auto& kv : jobs_) {
            if (kv.second->info.estado == EstadoTrabajo::EnCola ||
                kv.second->info.estado == EstadoTrabajo::Ejecutando) {
                ids.push_back(kv.first);
            }
        }
    }
    for (std::uint64_t id : ids) Cancelar(id);
}

void ServicioTrabajos::DetenerYEsperar() {
    CancelarTodos();
    {
        std::lock_guard<std::mutex> lk(mtx_);
        if (stopping_) return;
        stopping_ = true;
        cvQueue_.notify_all();
        cvDone_.notify_all();
    }
    for (auto& t : workers_) {
        if (t.joinable()) t.join();
    }
    workers_.clear();
    workersStarted_ = false;
}

std::optional<InfoTrabajo> ServicioTrabajos::ObtenerEstado(std::uint64_t jobId) const {
    std::lock_guard<std::mutex> lk(mtx_);
    auto it = jobs_.find(jobId);
    if (it == jobs_.end()) return std::nullopt;
    return it->second->info;
}

std::vector<InfoTrabajo> ServicioTrabajos::Listar(std::size_t limite) const {
    std::lock_guard<std::mutex> lk(mtx_);
    std::vector<InfoTrabajo> out;
    const std::size_t start = (limite > 0 && order_.size() > limite) ? (order_.size() - limite) : 0;
    for (std::size_t i = start; i < order_.size(); ++i) {
        auto it = jobs_.find(order_[i]);
        if (it != jobs_.end()) out.push_back(it->second->info);
    }
    return out;
}

std::size_t ServicioTrabajos::Activos() const {
    std::lock_guard<std::mutex> lk(mtx_);
    std::size_t n = 0;
    for (const auto& kv : jobs_) {
        if (kv.second->info.estado == EstadoTrabajo::EnCola ||
            kv.second->info.estado == EstadoTrabajo::Ejecutando) {
            ++n;
        }
    }
    return n;
}

bool ServicioTrabajos::Esperar(std::uint64_t jobId, std::uint32_t timeoutMs) {
    std::unique_lock<std::mutex> lk(mtx_);
    auto isTerminal = [&]() -> bool {
        auto it = jobs_.find(jobId);
        if (it == jobs_.end()) return true;
        const auto st = it->second->info.estado;
        return st == EstadoTrabajo::Completado || st == EstadoTrabajo::Cancelado || st == EstadoTrabajo::Fallido;
    };
    if (isTerminal()) return true;
    return cvDone_.wait_for(lk, std::chrono::milliseconds(timeoutMs), isTerminal);
}

void ServicioTrabajos::BucleWorker() {
    for (;;) {
        std::shared_ptr<RegistroTrabajo> rec;
        {
            std::unique_lock<std::mutex> lk(mtx_);
            cvQueue_.wait(lk, [this]() { return stopping_ || !queue_.empty(); });
            if (stopping_ && queue_.empty()) return;
            const std::uint64_t id = queue_.front();
            queue_.pop_front();
            auto it = jobs_.find(id);
            if (it == jobs_.end()) continue;
            rec = it->second;
            if (rec->cancelacion.Cancelado()) {
                rec->info.estado = EstadoTrabajo::Cancelado;
                rec->info.terminadoMs = NowSteadyMs();
                cvDone_.notify_all();
                continue;
            }
            rec->info.estado = EstadoTrabajo::Ejecutando;
            rec->info.iniciadoMs = NowSteadyMs();
            rec->info.mensajeEstado = "Ejecutando...";
        }

        ContextoEjecucionTrabajo ctx{};
        ctx.jobId = rec->info.id;
        ctx.cancelacion = rec->cancelacion;
        ctx.reportarProgreso = [this, rec](double p, const std::string& msg) {
            std::lock_guard<std::mutex> lk(mtx_);
            rec->info.progreso = std::clamp(p, 0.0, 1.0);
            if (!msg.empty()) rec->info.mensajeEstado = msg;
        };

        ResultadoTrabajo res{};
        try {
            if (rec->fn) {
                res = rec->fn(ctx);
            } else {
                res.ok = true;
            }
        } catch (const std::exception& ex) {
            res.ok = false;
            res.error = ex.what();
        } catch (...) {
            res.ok = false;
            res.error = "Excepcion desconocida en trabajo en segundo plano.";
        }

        CompletadoCb cb;
        InfoTrabajo snap;
        {
            std::lock_guard<std::mutex> lk(mtx_);
            if (res.cancelado || rec->cancelacion.Cancelado()) {
                rec->info.estado = EstadoTrabajo::Cancelado;
                rec->info.mensajeEstado = res.mensaje.empty() ? "Cancelado" : res.mensaje;
            } else if (res.ok) {
                rec->info.estado = EstadoTrabajo::Completado;
                rec->info.progreso = 1.0;
                rec->info.mensajeEstado = res.mensaje.empty() ? "Completado" : res.mensaje;
                rec->info.resultado = std::move(res.datos);
            } else {
                rec->info.estado = EstadoTrabajo::Fallido;
                rec->info.error = res.error.empty() ? "Error de ejecucion" : res.error;
                rec->info.mensajeEstado = rec->info.error;
            }
            rec->info.terminadoMs = NowSteadyMs();
            cb = rec->alCompletar;
            snap = rec->info;
            cvDone_.notify_all();
        }

        if (cb) {
            try {
                cb(snap);
            } catch (...) {}
        }
    }
}

} // namespace CuadernU::Core
