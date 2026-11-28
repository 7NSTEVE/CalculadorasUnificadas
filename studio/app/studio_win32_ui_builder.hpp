#pragma once

#include "studio_app_state.hpp"

#include <string>
#include <unordered_map>

namespace DocStudio::App {

// Construye un HMENU Win32 directamente desde RegistroInterfaz + RegistroComandos (fuente unica de verdad).
// Cuando un comando nuevo de Fase 1 tiene legacyCmdId == 0, le asigna un ID temporal >= 62000 y registra
// el mapeo en outDynamicCmdMap para ejecutarlo por ID canonico en RegistroComandos.
HMENU BuildWin32MenuFromRegistry(
    StudioAppState* st,
    const std::string& surfaceId,
    std::unordered_map<UINT, std::string>* outDynamicCmdMap = nullptr);

// Genera los botones de la barra de herramientas desde RegistroInterfaz ("barra.principal").
void RebuildToolbarButtonsFromRegistry(StudioAppState* st);

// Sincroniza la paleta Ctrl+K desde RegistroComandos.
void SyncPaletteFromRegistry(StudioAppState* st);

} // namespace DocStudio::App
