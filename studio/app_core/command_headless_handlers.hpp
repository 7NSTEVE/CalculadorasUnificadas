#pragma once

#include "command_registry.hpp"

#include <nlohmann/json.hpp>
#include <optional>

namespace CuadernU::Core::Detail {

// Ejecutor real sin ventana para todos los comandos estables extendidos
// (PDF, OpenXML, STEM, Objetos/Imagenes, Audio, Boveda/Conocimiento, Bases, Estudio, Medios, Tutor, Academico).
std::optional<ResultadoComando> ExecuteExtendedHeadlessCommand(
    const DescriptorComando& desc,
    ContextoComando& ctx,
    const nlohmann::json& args);

} // namespace CuadernU::Core::Detail
