#pragma once

#include "../bridge/calc_bridge.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace DocStudio::App {

struct StudioAppState;

enum class Cg50EngineMode : std::uint8_t {
    NativeSh7305 = 0,
    OfficialCasioDll = 1
};

// Real in-process hardware emulator host for all 4 Casio calculators inside CuadernU.exe:
//   0: fx-570LA X (ClassWiz Blanca)  -> core/casio_nx (hw=4) + assets/roms/fx991lax.rom      + assets/skins/caratula_classwiz.png
//   1: fx-570VN PLUS (Gris)          -> core/casio_nx (hw=3) + assets/roms/fx570vnplus.rom   + assets/skins/caratula_esplus.png
//   2: fx-CG50 PRIZM (Color Graph)   -> dual selectable: core/casio_cg50 SH7305 OR Official Casio 32-bit DLL IPC helper
//   3: fx-991CW (ClassWiz II Negra)  -> core/casio_cw2       + assets/roms/fx991cw_rom.bin   + assets/skins/caratula_cw2.png
// Zero toy keypad, zero CPU/GPU when hidden.
class RealCasioPanelHost {
public:
    RealCasioPanelHost();
    ~RealCasioPanelHost();

    RealCasioPanelHost(const RealCasioPanelHost&) = delete;
    RealCasioPanelHost& operator=(const RealCasioPanelHost&) = delete;

    // Selectable CG50 backend: Native SH7305 (default, 64-bit) or Official Casio 32-bit DLL helper
    Cg50EngineMode GetCg50EngineMode() const noexcept;
    void SetCg50EngineMode(Cg50EngineMode mode);

    // Lazy initialization of the requested model (0..3) and its real faceplate skin + ROM
    bool EnsureModelReady(int modelIdx);
    bool IsModelReady(int modelIdx) const noexcept;
    std::wstring ModelDiagnostic(int modelIdx) const;

    // Advance only the active model when the panel is visible
    void StepActiveModel(int modelIdx, std::uint32_t elapsedMs);

    // Send a physical matrix key press/release or full tap sequence to the real Casio CPU
    void PressPhysicalKey(int modelIdx, int keyId);
    void ReleasePhysicalKey(int modelIdx);
    bool TapAsciiExpression(int modelIdx, const std::string& exprUtf8);

    // Render full real Casio faceplate + pixel-exact live LCD into dstRect (preserving aspect ratio)
    void RenderRealCalculator(HDC hdc, int modelIdx, const RECT& areaRect, RECT& outDrawnRect);

    // Hit-test point (client coords) against the 50/48 exact physical keys on the active faceplate
    int HitTestKey(int modelIdx, int clientX, int clientY, const RECT& drawnRect) const noexcept;

    // Capture a clean PNG of the active real Casio LCD to paste directly onto the notebook canvas
    bool CaptureActiveLcdPng(int modelIdx, std::vector<std::uint8_t>& outPng, int& outW, int& outH);

    int PressedKeyId(int modelIdx) const noexcept;
    void Shutdown();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// Map CasioModel enum -> canonical real index 0..3
int CasioModelToRealIndex(DocStudio::CalcBridge::CasioModel m) noexcept;

// Compute exact zero-whitespace fit panel width (in pixels) for the active Casio faceplate at panelH
int ComputeFitCalcPanelWidth(int modelIdx, int panelH, UINT dpi) noexcept;

// Real Win32 panel WndProc backed 100% by RealCasioPanelHost (replaces placeholder keypad)
LRESULT CALLBACK RealCasioCalcPanelWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

} // namespace DocStudio::App
