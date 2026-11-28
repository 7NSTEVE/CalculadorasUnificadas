#include "studio_casio_real_panel.hpp"
#include "studio_app_state.hpp"

#include "calcemu.h"
#include "casio_cw2.h"
#include "cg50_native_core.h"

#include "../../apps/windows/classwiz_keys_exact.h"
#include "../../apps/windows/gray_keys_exact.h"
#include "../../apps/windows/cg50_keys_exact.h"
#include "../../apps/windows/cg50_official_ipc.h"
#include "../../apps/windows/cw2_keys_exact.h"
#include "../../apps/windows/lcd_indicators.h"

#include <gdiplus.h>
#include <windowsx.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace DocStudio::App {

namespace {

constexpr UINT_PTR kRealCasioStepTimerId = 0x5CA5;
constexpr UINT kRealCasioTickMs = 33;

constexpr COLORREF kClrLcdCwBg = RGB(213, 226, 213);
constexpr COLORREF kClrLcdCwFg = RGB(28, 38, 56);
constexpr COLORREF kClrLcdEsBg = RGB(214, 227, 214);
constexpr COLORREF kClrLcdEsFg = RGB(25, 35, 50);

constexpr std::uint32_t kCw2GrayPalette[4] = {
    0xFFE4EBE4u, // level 0: ClassWiz II sage LCD glass
    0xFFA4B3A8u, // level 1: light gray
    0xFF5A6D72u, // level 2: mid-dark slate
    0xFF14243Au  // level 3: crisp dark ink
};

struct Cw2IndicatorSpec {
    int bit;
    const wchar_t* text;
};

constexpr Cw2IndicatorSpec kCw2Indicators[] = {
    {  0, L"S" }, {  1, L"Math" }, {  2, L"D" }, {  3, L"R" }, {  4, L"G" },
    {  5, L"FIX" }, {  6, L"SCI" }, {  7, L"f(x)" }, {  8, L"E" }, {  9, L"i" },
    { 10, L"\u2220" }, { 11, L"\u25BC" }, { 12, L"VRFY" }, { 13, L"g(x)" },
    { 14, L"\u25C0" }, { 15, L"\u25BC" }, { 16, L"\u25B2" }, { 17, L"\u25B6" },
    { 18, L"\u23F8" }, { 19, L"\u2600" }
};

struct SkinMeta {
    const wchar_t* skinFile;
    int skinW;
    int skinH;
    RECT cropRect;   // Exact physical Casio casing bounds (trims baked gray PNG borders)
    RECT lcdRect;    // LCD rect in original full-skin coordinates
    float cornerFrac; // Rounded outer bezel clip fraction for non-alpha skins
};

constexpr SkinMeta kSkinMeta[4] = {
    { L"caratula_classwiz.png", 644, 1250, { 44, 37, 599, 1219 }, { 130, 235, 514, 385 }, 0.085f },
    { L"caratula_esplus.png",   405,  816, {  2,  3, 403,  814 }, {  61, 132, 349, 243 }, 0.075f },
    { L"caratula_cg50.png",     664, 1364, { 10,  7, 654, 1357 }, {  92, 153, 572, 403 }, 0.085f },
    { L"caratula_cw2.png",      992, 2082, {  0,  0, 992, 2082 }, { 112, 318, 880, 610 }, 0.000f }
};

fs::path GetExeDir() {
    std::wstring buf(MAX_PATH, L'\0');
    for (;;) {
        const DWORD n = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
        if (n == 0) return fs::current_path();
        if (n < buf.size() - 1) {
            buf.resize(n);
            return fs::path(buf).parent_path();
        }
        buf.resize(buf.size() * 2);
    }
}

fs::path ResolveAssetFile(const wchar_t* subDir, const wchar_t* fileName) {
    std::vector<fs::path> roots;
    fs::path cur = GetExeDir();
    for (int i = 0; i < 6 && !cur.empty(); ++i) {
        roots.push_back(cur);
        if (cur == cur.parent_path()) break;
        cur = cur.parent_path();
    }
    roots.push_back(fs::current_path());
#ifdef CASIO_MONOREPO_ROOT
    roots.emplace_back(CASIO_MONOREPO_ROOT);
#endif
    std::error_code ec;
    for (const auto& r : roots) {
        const fs::path p1 = r / L"assets" / subDir / fileName;
        if (fs::is_regular_file(p1, ec) && !ec) return p1;
        ec.clear();
        const fs::path p2 = r / subDir / fileName;
        if (fs::is_regular_file(p2, ec) && !ec) return p2;
        ec.clear();
    }
    return {};
}

bool ReadFileBytes(const fs::path& p, std::vector<std::uint8_t>& out) {
    std::error_code ec;
    if (p.empty() || !fs::is_regular_file(p, ec) || ec) return false;
    const auto sz = fs::file_size(p, ec);
    if (ec || sz == 0 || sz > (64ull << 20)) return false;
    std::ifstream ifs(p, std::ios::binary);
    if (!ifs) return false;
    out.resize(static_cast<std::size_t>(sz));
    ifs.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(out.size()));
    return ifs.good() || static_cast<std::size_t>(ifs.gcount()) == out.size();
}

inline std::uint32_t Rgb565ToBgra32(std::uint16_t px) noexcept {
    const std::uint32_t r5 = (px >> 11) & 0x1Fu;
    const std::uint32_t g6 = (px >> 5) & 0x3Fu;
    const std::uint32_t b5 = px & 0x1Fu;
    const std::uint32_t r = (r5 << 3) | (r5 >> 2);
    const std::uint32_t g = (g6 << 2) | (g6 >> 4);
    const std::uint32_t b = (b5 << 3) | (b5 >> 2);
    return 0xFF000000u | (r << 16) | (g << 8) | b;
}

void ComputeNxIndAndDotRects(int idx, const RECT& dstLcd, RECT& outIndRect, RECT& outDotRect) noexcept {
    const int dstLcdH = dstLcd.bottom - dstLcd.top;
    const int nativeIndH   = (idx == 1) ? 12 : 8;
    const int nativePadTop = (idx == 1) ? 2  : 1;
    const int nativeGapY   = (idx == 1) ? 3  : 2;
    const int nativeTotalH = (idx == 1) ? 111 : 75;
    const int rows         = (idx == 1) ? 31 : 63;

    int padTop = MulDiv(nativePadTop, dstLcdH, nativeTotalH);
    int indH   = (std::max)(nativeIndH, MulDiv(nativeIndH, dstLcdH, nativeTotalH));
    int gapY   = (std::max)(1, MulDiv(nativeGapY, dstLcdH, nativeTotalH));
    int padBot = MulDiv(1, dstLcdH, nativeTotalH);
    if (padTop + indH + gapY + rows > dstLcdH) {
        padTop = (std::max)(0, dstLcdH / nativeTotalH);
        indH   = (std::max)(6, MulDiv(nativeIndH, dstLcdH, nativeTotalH));
        gapY   = (std::max)(1, MulDiv(nativeGapY, dstLcdH, nativeTotalH));
        padBot = 0;
    }
    outIndRect = { dstLcd.left, dstLcd.top + padTop, dstLcd.right, dstLcd.top + padTop + indH };
    outDotRect = { dstLcd.left, outIndRect.bottom + gapY, dstLcd.right, (std::max)(outIndRect.bottom + gapY + 1, dstLcd.bottom - padBot) };
}

struct KeyRectInfo {
    int cx = 0, cy = 0, w = 0, h = 0;
    std::uint16_t matrixCode = 0;
    const wchar_t* name = L"";
};

int GetKeyCountForModel(int idx) noexcept {
    if (idx == 0) return NUM_CW_KEYS;
    if (idx == 1) return NUM_GRAY_KEYS;
    if (idx == 2) return NUM_CG50_KEYS;
    if (idx == 3) return NUM_CW2_KEYS;
    return 0;
}

bool GetKeyInfoForModel(int idx, int keyId, KeyRectInfo& out) noexcept {
    if (keyId < 0) return false;
    if (idx == 0 && keyId < NUM_CW_KEYS) {
        const auto& k = g_classwizExactKeys[keyId];
        out = { k.cx, k.cy, k.w, k.h, k.matrixCode, k.name };
        return true;
    }
    if (idx == 1 && keyId < NUM_GRAY_KEYS) {
        const auto& k = g_grayExactKeys[keyId];
        out = { k.cx, k.cy, k.w, k.h, k.matrixCode, k.name };
        return true;
    }
    if (idx == 2 && keyId < NUM_CG50_KEYS) {
        const auto& k = g_cg50ExactKeys[keyId];
        out = { k.cx, k.cy, k.w, k.h, k.matrixCode, k.name };
        return true;
    }
    if (idx == 3 && keyId < NUM_CW2_KEYS) {
        const auto& k = g_cw2ExactKeys[keyId];
        out = { k.cx, k.cy, k.w, k.h, k.matrixCode, k.name };
        return true;
    }
    return false;
}

int FindKeyIdByName(int idx, const wchar_t* targetName) noexcept {
    const int n = GetKeyCountForModel(idx);
    for (int i = 0; i < n; ++i) {
        KeyRectInfo k{};
        if (GetKeyInfoForModel(idx, i, k) && k.name && wcscmp(k.name, targetName) == 0) {
            return i;
        }
    }
    return -1;
}

std::atomic<std::uint32_t> g_cg50OfficialIpcSeq{ 1 };

fs::path FindOfficialCg50HelperExe() {
    const fs::path exeDir = GetExeDir();
    std::vector<fs::path> candidates = {
        exeDir / L"cg50_official_gcal_host32.exe",
        exeDir.parent_path() / L"cg50_official_gcal_host32.exe",
        exeDir.parent_path() / L"windows-gcal32" / L"Release" / L"cg50_official_gcal_host32.exe",
        exeDir.parent_path().parent_path() / L"windows-gcal32" / L"Release" / L"cg50_official_gcal_host32.exe",
        exeDir.parent_path().parent_path() / L"build" / L"windows-gcal32" / L"Release" / L"cg50_official_gcal_host32.exe",
        exeDir.parent_path().parent_path() / L"windows-x64" / L"Release" / L"cg50_official_gcal_host32.exe",
    };
#ifdef CASIO_MONOREPO_ROOT
    candidates.push_back(fs::path(CASIO_MONOREPO_ROOT) / L"build" / L"windows-gcal32" / L"Release" / L"cg50_official_gcal_host32.exe");
    candidates.push_back(fs::path(CASIO_MONOREPO_ROOT) / L"build" / L"windows-x64" / L"Release" / L"cg50_official_gcal_host32.exe");
#endif
    std::error_code ec;
    for (const auto& p : candidates) {
        if (fs::is_regular_file(p, ec) && !ec) return p;
        ec.clear();
    }
    return {};
}

struct OfficialCg50Ipc {
    static constexpr std::uint32_t kW = Cg50OfficialShmBlock::kMaxW;
    static constexpr std::uint32_t kH = Cg50OfficialShmBlock::kMaxH;
    static constexpr std::size_t   kPx = Cg50OfficialShmBlock::kMaxPixels;

    HANDLE hMap = nullptr;
    HANDLE hReq = nullptr;
    HANDLE hAck = nullptr;
    HANDLE hProcess = nullptr;
    Cg50OfficialShmBlock* shm = nullptr;
    bool initialized = false;
    bool ready = false;
    std::wstring diagnostic = L"DLL oficial Casio sin iniciar";
    std::vector<std::uint32_t> fb;

    ~OfficialCg50Ipc() { Shutdown(); }

    void Shutdown() {
        if (shm && hReq && hAck && hProcess &&
            WaitForSingleObject(hProcess, 0) == WAIT_TIMEOUT) {
            shm->cmd = Cg50OfficialShmBlock::CmdShutdown;
            SetEvent(hReq);
            WaitForSingleObject(hAck, 800);
            WaitForSingleObject(hProcess, 1000);
        }
        if (hProcess) {
            if (WaitForSingleObject(hProcess, 0) == WAIT_TIMEOUT) {
                TerminateProcess(hProcess, 0);
            }
            CloseHandle(hProcess);
            hProcess = nullptr;
        }
        if (shm) { UnmapViewOfFile(shm); shm = nullptr; }
        if (hAck) { CloseHandle(hAck); hAck = nullptr; }
        if (hReq) { CloseHandle(hReq); hReq = nullptr; }
        if (hMap) { CloseHandle(hMap); hMap = nullptr; }
        initialized = false;
        ready = false;
    }

    bool EnsureStarted() {
        if (initialized && hProcess && WaitForSingleObject(hProcess, 0) == WAIT_TIMEOUT) {
            return ready;
        }
        Shutdown();

        const fs::path helperExe = FindOfficialCg50HelperExe();
        if (helperExe.empty()) {
            diagnostic = L"No se encontro cg50_official_gcal_host32.exe (helper 32-bit de DLLs Casio)";
            return false;
        }

        const DWORD pid = GetCurrentProcessId();
        const std::uint32_t seq = g_cg50OfficialIpcSeq.fetch_add(1);
        const std::wstring shmName = L"Local\\CuadernUCg50OfficialShm_" + std::to_wstring(pid) + L"_" + std::to_wstring(seq);
        const std::wstring reqName = L"Local\\CuadernUCg50OfficialReq_" + std::to_wstring(pid) + L"_" + std::to_wstring(seq);
        const std::wstring ackName = L"Local\\CuadernUCg50OfficialAck_" + std::to_wstring(pid) + L"_" + std::to_wstring(seq);

        hMap = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
            static_cast<DWORD>(sizeof(Cg50OfficialShmBlock)), shmName.c_str());
        hReq = CreateEventW(nullptr, FALSE, FALSE, reqName.c_str());
        hAck = CreateEventW(nullptr, FALSE, FALSE, ackName.c_str());
        if (!hMap || !hReq || !hAck) {
            diagnostic = L"Error creando canal IPC para DLL oficial Casio";
            Shutdown();
            return false;
        }

        shm = static_cast<Cg50OfficialShmBlock*>(
            MapViewOfFile(hMap, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Cg50OfficialShmBlock)));
        if (!shm) {
            diagnostic = L"Error mapeando memoria compartida IPC";
            Shutdown();
            return false;
        }
        std::memset(shm, 0, sizeof(Cg50OfficialShmBlock));
        shm->magic = Cg50OfficialShmBlock::kMagic;
        shm->version = Cg50OfficialShmBlock::kVersion;

        std::wstring cmdLine = L"\"" + helperExe.wstring() + L"\" --shm " + shmName +
            L" --req " + reqName + L" --ack " + ackName + L" --ppid " + std::to_wstring(pid);
        std::vector<wchar_t> cmdBuf(cmdLine.begin(), cmdLine.end());
        cmdBuf.push_back(L'\0');

        STARTUPINFOW si{};
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;
        PROCESS_INFORMATION pi{};
        if (!CreateProcessW(helperExe.c_str(), cmdBuf.data(), nullptr, nullptr, FALSE,
                CREATE_NO_WINDOW, nullptr, helperExe.parent_path().c_str(), &si, &pi)) {
            diagnostic = L"No se pudo lanzar cg50_official_gcal_host32.exe (err=" +
                std::to_wstring(GetLastError()) + L")";
            Shutdown();
            return false;
        }
        CloseHandle(pi.hThread);
        hProcess = pi.hProcess;
        initialized = true;

        const bool ok = SendCommand(Cg50OfficialShmBlock::CmdInit, 0, 0, 25000);
        if (ok && ready) {
            // Pump official Casio DLSim32E until Casio OS 3.80 finishes cold boot (colorful Main Menu icons visible)
            for (int i = 0; i < 90; ++i) {
                SendCommand(Cg50OfficialShmBlock::CmdStep, 40000u, 0, 4000);
                if (fb.size() == kPx) {
                    int colorful = 0;
                    for (std::size_t p = 0; p < kPx; p += 7) {
                        const std::uint32_t px = fb[p];
                        const int r = static_cast<int>((px >> 16) & 0xFFu);
                        const int g = static_cast<int>((px >> 8) & 0xFFu);
                        const int b = static_cast<int>(px & 0xFFu);
                        if (std::abs(r - g) + std::abs(g - b) > 45) ++colorful;
                    }
                    if (colorful > 400) break;
                }
                Sleep(30);
            }
        }
        return ok && ready;
    }

    bool SendCommand(Cg50OfficialShmBlock::Command cmd, std::uint32_t a1, std::uint32_t a2, DWORD timeoutMs = 4000) {
        if (!shm || !hReq || !hAck || !hProcess) return false;
        if (WaitForSingleObject(hProcess, 0) != WAIT_TIMEOUT) {
            ready = false;
            diagnostic = L"El helper 32-bit de DLLs Casio finalizo inesperadamente";
            return false;
        }
        shm->cmd = static_cast<std::uint32_t>(cmd);
        shm->arg1 = a1;
        shm->arg2 = a2;
        ResetEvent(hAck);
        SetEvent(hReq);

        HANDLE waits[2] = { hAck, hProcess };
        const DWORD w = WaitForMultipleObjects(2, waits, FALSE, timeoutMs);
        if (w != WAIT_OBJECT_0) {
            ready = false;
            diagnostic = (w == WAIT_OBJECT_0 + 1)
                ? L"El helper 32-bit de DLLs Casio termino durante el comando"
                : L"Tiempo de espera agotado esperando respuesta de DLL oficial Casio";
            return false;
        }

        ready = (shm->state == 1);
        std::wstring d;
        for (std::size_t i = 0; i < 511 && shm->diagnosticUtf16[i] != 0; ++i) {
            d.push_back(static_cast<wchar_t>(shm->diagnosticUtf16[i]));
        }
        if (!d.empty()) diagnostic = d;
        if (shm->fbValid && shm->fbWidth == kW && shm->fbHeight == kH) {
            fb.assign(shm->pixels, shm->pixels + kPx);
        }
        return shm->cmdResult != 0;
    }
};

} // namespace

struct RealCasioPanelHost::Impl {
    // Skins (loaded lazily once from assets/skins/caratula_*.png)
    std::unique_ptr<Gdiplus::Bitmap> skins[4];
    bool initAttempted[4]{ false, false, false, false };
    bool ready[4]{ false, false, false, false };
    std::wstring diag[4];
    int pressedKeyId[4]{ -1, -1, -1, -1 };

    // 0: fx-570LA X & 1: fx-570VN PLUS (core/casio_nx)
    CalcEmu* nxEmu[2]{ nullptr, nullptr };
    std::vector<std::uint8_t> nxRom[2];
    int nxLcdW[2]{ 0, 0 };
    int nxLcdH[2]{ 0, 0 };
    std::vector<std::uint8_t> nxPixels[2];
    std::vector<std::uint32_t> nxRgb[2];

    // 2: fx-CG50 PRIZM — Dual Selectable Engine:
    //    (a) NativeSh7305: core/casio_cg50 SH7305 + R61524 384x216 RGB565 (64-bit, zero Casio DLLs)
    //    (b) OfficialCasioDll: 32-bit isolated cg50_official_gcal_host32.exe (Casio official GCal/DLSim32E DLLs)
    Cg50EngineMode cg50Mode = Cg50EngineMode::NativeSh7305;
    bool cg50NativeAttempted = false;
    bool cg50NativeReady = false;
    std::wstring cg50NativeDiag = L"N\u00FAcleo propio SH7305 sin iniciar";
    std::unique_ptr<Cg50NativeCore> cg50;
    std::vector<std::uint32_t> cg50Fb;

    bool cg50OfficialAttempted = false;
    bool cg50OfficialReady = false;
    std::wstring cg50OfficialDiag = L"DLL oficial Casio sin iniciar";
    OfficialCg50Ipc cg50Official;
    std::uint16_t cg50PressedCode = 0;

    // 3: fx-991CW ClassWiz II (core/casio_cw2 192x63 4-level grayscale)
    CasioCw2Core* cw2 = nullptr;
    int cw2LcdW = 192;
    int cw2LcdH = 63;
    std::vector<std::uint8_t> cw2Gray;
    std::vector<std::uint32_t> cw2Bgra;
    std::uint32_t cw2Indicators = 0;

    void SyncCg50StatusFields() {
        if (cg50Mode == Cg50EngineMode::OfficialCasioDll) {
            ready[2] = cg50OfficialReady && cg50Official.ready;
            diag[2] = cg50Official.diagnostic.empty() ? cg50OfficialDiag : cg50Official.diagnostic;
        } else {
            ready[2] = cg50NativeReady && (cg50 != nullptr);
            diag[2] = cg50NativeDiag;
        }
    }

    const std::vector<std::uint32_t>& ActiveCg50Fb() const noexcept {
        return (cg50Mode == Cg50EngineMode::OfficialCasioDll) ? cg50Official.fb : cg50Fb;
    }

    bool InitCg50Native() {
        if (cg50NativeAttempted) {
            SyncCg50StatusFields();
            return cg50NativeReady;
        }
        cg50NativeAttempted = true;
        const fs::path sysPath = ResolveAssetFile(L"roms", L"SystemROM.raw");
        if (sysPath.empty()) {
            cg50NativeDiag = L"Falta ROM real: assets/roms/SystemROM.raw";
            SyncCg50StatusFields();
            return false;
        }
        const fs::path romsDir = sysPath.parent_path();
        std::vector<std::uint8_t> sysRom, userRom, c2Rom, ilramSeed;
        if (!ReadFileBytes(sysPath, sysRom)) {
            cg50NativeDiag = L"No se pudo leer SystemROM.raw";
            SyncCg50StatusFields();
            return false;
        }
        if (!ReadFileBytes(romsDir / L"UserROM_persist.raw", userRom)) {
            (void)ReadFileBytes(romsDir / L"UserROM.raw", userRom);
        }
        (void)ReadFileBytes(romsDir / L"C2ROM.raw", c2Rom);
        (void)ReadFileBytes(romsDir / L"official-ILRAM-FD800000-4000.bin", ilramSeed);

        auto core = std::make_unique<Cg50NativeCore>();
        if (!ilramSeed.empty()) core->SetIlramSeed(ilramSeed.data(), ilramSeed.size());
        if (!core->LoadFirmwareParts(sysRom.data(), sysRom.size(),
                userRom.empty() ? nullptr : userRom.data(), userRom.size())) {
            cg50NativeDiag = L"Error cargando firmware fx-CG50";
            SyncCg50StatusFields();
            return false;
        }
        if (!c2Rom.empty()) core->LoadC2Rom(c2Rom.data(), c2Rom.size());
        core->SetRtcVirtualClockEnabled(true);

        std::vector<std::uint8_t> warmBytes;
        bool warmOk = false;
        if (ReadFileBytes(romsDir / L"cg50_warm_state.bin", warmBytes) && !warmBytes.empty()) {
            warmOk = core->ImportState(warmBytes.data(), warmBytes.size());
        }
        if (warmOk) {
            for (int i = 0; i < 6; ++i) {
                if (core->GetState() == Cg50NativeCore::State::Running) core->RunInstructions(120000);
                else if (core->GetState() == Cg50NativeCore::State::Sleeping) core->AdvanceCycles(20000);
            }
        } else {
            for (int i = 0; i < 200; ++i) {
                if (core->GetState() == Cg50NativeCore::State::Running) core->RunInstructions(250000);
                else if (core->GetState() == Cg50NativeCore::State::Sleeping) core->AdvanceCycles(20000);
                if (core->Peripherals().Lcd().FramebufferAvailable() &&
                    core->GetState() == Cg50NativeCore::State::Sleeping) break;
            }
        }
        cg50 = std::move(core);
        CaptureCg50Fb();
        cg50NativeReady = true;
        cg50NativeDiag = L"N\u00FAcleo propio SH7305 fx-CG50 activo";
        SyncCg50StatusFields();
        return true;
    }

    bool InitCg50Official() {
        if (cg50OfficialAttempted) {
            SyncCg50StatusFields();
            return cg50OfficialReady && cg50Official.ready;
        }
        cg50OfficialAttempted = true;
        cg50OfficialReady = cg50Official.EnsureStarted();
        cg50OfficialDiag = cg50Official.diagnostic;
        SyncCg50StatusFields();
        return cg50OfficialReady;
    }

    void LoadSkinIfNeeded(int idx) {
        if (idx < 0 || idx > 3 || skins[idx]) return;
        const fs::path p = ResolveAssetFile(L"skins", kSkinMeta[idx].skinFile);
        if (p.empty()) return;
        auto bmp = std::make_unique<Gdiplus::Bitmap>(p.c_str());
        if (bmp && bmp->GetLastStatus() == Gdiplus::Ok && bmp->GetWidth() > 0 && bmp->GetHeight() > 0) {
            skins[idx] = std::move(bmp);
        }
    }

    void CaptureCg50Fb() {
        if (!cg50) return;
        const auto& lcd = cg50->Peripherals().Lcd();
        if (!lcd.FramebufferAvailable()) return;
        const std::uint16_t* src = lcd.FramebufferData();
        if (!src) return;
        constexpr std::uint32_t kW = static_cast<std::uint32_t>(cg50::R61524::kVisibleWidth);
        constexpr std::uint32_t kH = static_cast<std::uint32_t>(cg50::R61524::kVisibleHeight);
        if (cg50Fb.size() != static_cast<std::size_t>(kW) * kH) cg50Fb.assign(static_cast<std::size_t>(kW) * kH, 0xFFFFFFFFu);
        for (std::uint32_t y = 0; y < kH; ++y) {
            for (std::uint32_t x = 0; x < kW; ++x) {
                const std::uint16_t px = src[static_cast<std::size_t>(kH - 1u - y) * kW + (kW - 1u - x)];
                cg50Fb[static_cast<std::size_t>(y) * kW + x] = Rgb565ToBgra32(px);
            }
        }
    }

    void CaptureCw2Fb() {
        if (!cw2) return;
        cw2LcdW = casio_cw2_core_screen_width(cw2);
        cw2LcdH = casio_cw2_core_screen_height(cw2);
        const std::size_t pxCount = static_cast<std::size_t>((std::max)(0, cw2LcdW)) * static_cast<std::size_t>((std::max)(0, cw2LcdH));
        if (pxCount == 0) return;
        if (cw2Gray.size() != pxCount) cw2Gray.resize(pxCount);
        if (cw2Bgra.size() != pxCount) cw2Bgra.resize(pxCount);
        if (casio_cw2_core_copy_gray_levels(cw2, cw2Gray.data(), pxCount) == pxCount) {
            for (std::size_t i = 0; i < pxCount; ++i) {
                cw2Bgra[i] = kCw2GrayPalette[cw2Gray[i] & 0x03u];
            }
        }
        cw2Indicators = casio_cw2_core_indicators(cw2);
    }

    bool InitModel(int idx) {
        if (idx < 0 || idx > 3) return false;
        LoadSkinIfNeeded(idx);
        if (idx == 2) {
            return (cg50Mode == Cg50EngineMode::OfficialCasioDll)
                ? InitCg50Official()
                : InitCg50Native();
        }
        if (initAttempted[idx]) return ready[idx];
        initAttempted[idx] = true;

        if (idx == 0 || idx == 1) {
            const wchar_t* romFile = (idx == 0) ? L"fx991lax.rom" : L"fx570vnplus.rom";
            const fs::path romPath = ResolveAssetFile(L"roms", romFile);
            if (!ReadFileBytes(romPath, nxRom[idx])) {
                diag[idx] = std::wstring(L"Falta ROM real: assets/roms/") + romFile;
                return false;
            }
            CalcEmuModel m{};
            m.hardware_id = (idx == 0) ? CALCEMU_HW_CLASSWIZ : CALCEMU_HW_ES_PLUS;
            m.real_hardware = 0;
            m.csr_mask = (idx == 0) ? 0x0003 : 0x0001;
            m.pd_value = (idx == 0) ? 0x00 : 0x08;
            nxEmu[idx] = calcemu_create(&m, nxRom[idx].data(), nxRom[idx].size());
            if (!nxEmu[idx]) {
                diag[idx] = L"Error al iniciar emulador nX-U8";
                return false;
            }
            calcemu_power_on(nxEmu[idx]);
            calcemu_advance(nxEmu[idx], 1800);
            nxLcdW[idx] = calcemu_screen_width(nxEmu[idx]);
            nxLcdH[idx] = calcemu_screen_rows(nxEmu[idx]);
            ready[idx] = true;
            diag[idx] = L"Emulador real Casio activo";
            return true;
        }

        if (idx == 2) {
            return (cg50Mode == Cg50EngineMode::OfficialCasioDll)
                ? InitCg50Official()
                : InitCg50Native();
        }

        // 3: fx-991CW (ClassWiz II)
        const fs::path romPath = ResolveAssetFile(L"roms", L"fx991cw_rom.bin");
        const fs::path ramPath = ResolveAssetFile(L"roms", L"fx991cw_default_en.ram");
        std::vector<std::uint8_t> rom, ram;
        if (!ReadFileBytes(romPath, rom)) {
            diag[3] = L"Falta ROM real: assets/roms/fx991cw_rom.bin";
            return false;
        }
        (void)ReadFileBytes(ramPath, ram);
        cw2 = casio_cw2_core_create(rom.data(), rom.size(), ram.empty() ? nullptr : ram.data(), ram.size());
        if (!cw2) {
            diag[3] = L"Error al iniciar emulador fx-991CW";
            return false;
        }
        casio_cw2_core_power_on(cw2);
        casio_cw2_core_advance(cw2, 800);
        // On real fx-991CW, cold boot lands on the HOME app grid; press OK (0x36) once to enter Calculate mode
        casio_cw2_core_tap_key(cw2, 0x36, 120, 200);
        casio_cw2_core_advance(cw2, 300);
        CaptureCw2Fb();
        ready[3] = true;
        diag[3] = L"Emulador real fx-991CW activo";
        return true;
    }

    void Cleanup() {
        for (int i = 0; i < 2; ++i) {
            if (nxEmu[i]) { calcemu_destroy(nxEmu[i]); nxEmu[i] = nullptr; }
        }
        if (cw2) { casio_cw2_core_destroy(cw2); cw2 = nullptr; }
        cg50Official.Shutdown();
        cg50.reset();
        cg50NativeAttempted = cg50NativeReady = false;
        cg50OfficialAttempted = cg50OfficialReady = false;
        for (int i = 0; i < 4; ++i) {
            skins[i].reset();
            ready[i] = false;
            initAttempted[i] = false;
        }
    }
};

RealCasioPanelHost::RealCasioPanelHost() : impl_(std::make_unique<Impl>()) {}
RealCasioPanelHost::~RealCasioPanelHost() { Shutdown(); }

Cg50EngineMode RealCasioPanelHost::GetCg50EngineMode() const noexcept {
    return impl_ ? impl_->cg50Mode : Cg50EngineMode::NativeSh7305;
}

void RealCasioPanelHost::SetCg50EngineMode(Cg50EngineMode mode) {
    if (!impl_) return;
    if (impl_->cg50Mode == mode) {
        if (mode == Cg50EngineMode::OfficialCasioDll && !impl_->cg50OfficialReady) {
            impl_->cg50OfficialAttempted = false;
        }
        impl_->SyncCg50StatusFields();
        return;
    }
    ReleasePhysicalKey(2);
    impl_->cg50Mode = mode;
    if (mode == Cg50EngineMode::OfficialCasioDll && !impl_->cg50OfficialReady) {
        impl_->cg50OfficialAttempted = false;
    }
    impl_->SyncCg50StatusFields();
}

void RealCasioPanelHost::Shutdown() {
    if (impl_) impl_->Cleanup();
}

bool RealCasioPanelHost::EnsureModelReady(int modelIdx) {
    return impl_ && impl_->InitModel(modelIdx);
}

bool RealCasioPanelHost::IsModelReady(int modelIdx) const noexcept {
    return impl_ && modelIdx >= 0 && modelIdx <= 3 && impl_->ready[modelIdx];
}

std::wstring RealCasioPanelHost::ModelDiagnostic(int modelIdx) const {
    if (!impl_ || modelIdx < 0 || modelIdx > 3) return L"Modelo invalido";
    return impl_->diag[modelIdx];
}

int RealCasioPanelHost::PressedKeyId(int modelIdx) const noexcept {
    if (!impl_ || modelIdx < 0 || modelIdx > 3) return -1;
    return impl_->pressedKeyId[modelIdx];
}

void RealCasioPanelHost::StepActiveModel(int modelIdx, std::uint32_t elapsedMs) {
    if (!EnsureModelReady(modelIdx) || elapsedMs == 0) return;
    if (modelIdx == 0 || modelIdx == 1) {
        if (impl_->nxEmu[modelIdx]) calcemu_advance(impl_->nxEmu[modelIdx], elapsedMs);
    } else if (modelIdx == 2) {
        if (impl_->cg50Mode == Cg50EngineMode::OfficialCasioDll) {
            if (impl_->cg50Official.ready) {
                impl_->cg50Official.SendCommand(Cg50OfficialShmBlock::CmdStep, elapsedMs * 1000u, 0, 2000);
                impl_->SyncCg50StatusFields();
            }
        } else if (impl_->cg50) {
            auto& c = *impl_->cg50;
            const std::uint64_t budget = static_cast<std::uint64_t>(elapsedMs) * 14000ull;
            if (c.GetState() == Cg50NativeCore::State::Running) c.RunInstructions(budget);
            if (c.GetState() == Cg50NativeCore::State::Sleeping) {
                std::uint64_t rem = budget / 2u;
                while (rem > 0) {
                    const std::uint64_t ch = (rem < 2048u) ? rem : 2048u;
                    if (c.AdvanceCycles(ch)) break;
                    rem -= ch;
                }
                if (c.GetState() == Cg50NativeCore::State::Running) c.RunInstructions(budget / 2u);
            }
            impl_->CaptureCg50Fb();
        }
    } else if (modelIdx == 3 && impl_->cw2) {
        casio_cw2_core_advance(impl_->cw2, elapsedMs);
        impl_->CaptureCw2Fb();
    }
}

void RealCasioPanelHost::PressPhysicalKey(int modelIdx, int keyId) {
    if (!EnsureModelReady(modelIdx)) return;
    KeyRectInfo k{};
    if (!GetKeyInfoForModel(modelIdx, keyId, k)) return;
    impl_->pressedKeyId[modelIdx] = keyId;

    if (modelIdx == 0 || modelIdx == 1) {
        auto* emu = impl_->nxEmu[modelIdx];
        if (!emu) return;
        if ((k.matrixCode & 0xFFu) == 0xFFu) {
            calcemu_power_on(emu);
            calcemu_advance(emu, 100);
        } else {
            calcemu_key_down(emu, static_cast<unsigned char>(k.matrixCode & 0xFFu));
            calcemu_advance(emu, 40);
        }
    } else if (modelIdx == 2) {
        impl_->cg50PressedCode = k.matrixCode;
        if (impl_->cg50Mode == Cg50EngineMode::OfficialCasioDll) {
            if (impl_->cg50Official.ready) {
                impl_->cg50Official.SendCommand(Cg50OfficialShmBlock::CmdKeyDown, k.matrixCode, 0, 2000);
                impl_->cg50Official.SendCommand(Cg50OfficialShmBlock::CmdStep, 40000u, 0, 2000);
                impl_->SyncCg50StatusFields();
            }
        } else if (impl_->cg50) {
            impl_->cg50->KeyDown(k.matrixCode);
            StepActiveModel(2, 40);
        }
    } else if (modelIdx == 3 && impl_->cw2) {
        if ((k.matrixCode & 0xFFu) == 0xFFu) {
            casio_cw2_core_power_on(impl_->cw2);
            casio_cw2_core_advance(impl_->cw2, 100);
        } else {
            casio_cw2_core_key_down(impl_->cw2, static_cast<std::uint8_t>(k.matrixCode & 0xFFu));
            casio_cw2_core_advance(impl_->cw2, 45);
        }
        impl_->CaptureCw2Fb();
    }
}

void RealCasioPanelHost::ReleasePhysicalKey(int modelIdx) {
    if (!impl_ || modelIdx < 0 || modelIdx > 3) return;
    impl_->pressedKeyId[modelIdx] = -1;
    if (!impl_->ready[modelIdx]) return;

    if (modelIdx == 0 || modelIdx == 1) {
        if (impl_->nxEmu[modelIdx]) {
            calcemu_key_up(impl_->nxEmu[modelIdx]);
            calcemu_advance(impl_->nxEmu[modelIdx], 60);
        }
    } else if (modelIdx == 2) {
        if (impl_->cg50PressedCode != 0) {
            const std::uint16_t code = impl_->cg50PressedCode;
            impl_->cg50PressedCode = 0;
            if (impl_->cg50Mode == Cg50EngineMode::OfficialCasioDll) {
                if (impl_->cg50Official.ready) {
                    impl_->cg50Official.SendCommand(Cg50OfficialShmBlock::CmdKeyUp, code, 0, 2000);
                    impl_->cg50Official.SendCommand(Cg50OfficialShmBlock::CmdStep, 60000u, 0, 2000);
                    impl_->SyncCg50StatusFields();
                }
            } else if (impl_->cg50) {
                impl_->cg50->KeyUp(code);
                StepActiveModel(2, 60);
            }
        }
    } else if (modelIdx == 3 && impl_->cw2) {
        casio_cw2_core_key_up(impl_->cw2);
        casio_cw2_core_advance(impl_->cw2, 60);
        impl_->CaptureCw2Fb();
    }
}

bool RealCasioPanelHost::TapAsciiExpression(int modelIdx, const std::string& exprUtf8) {
    if (!EnsureModelReady(modelIdx)) return false;
    auto tapByName = [&](const wchar_t* name) {
        const int kid = FindKeyIdByName(modelIdx, name);
        if (kid < 0) return;
        KeyRectInfo k{};
        if (!GetKeyInfoForModel(modelIdx, kid, k)) return;
        if (modelIdx == 0 || modelIdx == 1) {
            if (impl_->nxEmu[modelIdx]) {
                calcemu_tap_key(impl_->nxEmu[modelIdx], static_cast<unsigned char>(k.matrixCode & 0xFFu), 400, 300);
            }
        } else if (modelIdx == 2) {
            if (impl_->cg50Mode == Cg50EngineMode::OfficialCasioDll) {
                if (impl_->cg50Official.ready) {
                    impl_->cg50Official.SendCommand(Cg50OfficialShmBlock::CmdKeyDown, k.matrixCode, 0, 2000);
                    impl_->cg50Official.SendCommand(Cg50OfficialShmBlock::CmdStep, 60000u, 0, 2000);
                    impl_->cg50Official.SendCommand(Cg50OfficialShmBlock::CmdKeyUp, k.matrixCode, 0, 2000);
                    impl_->cg50Official.SendCommand(Cg50OfficialShmBlock::CmdStep, 90000u, 0, 2000);
                    impl_->SyncCg50StatusFields();
                }
            } else if (impl_->cg50) {
                impl_->cg50->KeyDown(k.matrixCode);
                StepActiveModel(2, 60);
                impl_->cg50->KeyUp(k.matrixCode);
                StepActiveModel(2, 90);
            }
        } else if (modelIdx == 3 && impl_->cw2) {
            casio_cw2_core_tap_key(impl_->cw2, static_cast<std::uint8_t>(k.matrixCode & 0xFFu), 120, 160);
            impl_->CaptureCw2Fb();
        }
    };

    // Start cleanly with AC on scientific models (leave CG50 on its iconic OS 3.80 Menu if no digits)
    if (modelIdx == 0 || modelIdx == 1) tapByName(L"AC");
    else if (modelIdx == 3) {
        tapByName(L"AC");
        casio_cw2_core_advance(impl_->cw2, 200);
    }
    for (std::size_t i = 0; i < exprUtf8.size(); ++i) {
        const char ch = exprUtf8[i];
        if (ch >= '0' && ch <= '9') {
            wchar_t d[2] = { static_cast<wchar_t>(ch), L'\0' };
            tapByName(d);
        } else if (ch == '+') tapByName(L"MAS");
        else if (ch == '-') tapByName(L"MENOS");
        else if (ch == '*') tapByName(L"POR");
        else if (ch == '/') tapByName(L"ENTRE");
        else if (ch == '.') {
            if (modelIdx == 0) tapByName(L"COMA");
            else tapByName(L"PUNTO");
        } else if (ch == '(') tapByName((modelIdx == 2) ? L"PAREN_A" : L"PAREN_ABRE");
        else if (ch == ')') tapByName((modelIdx == 2) ? L"PAREN_C" : L"PAREN_CIERRA");
        else if (ch == '^') tapByName((modelIdx == 2) ? L"POT" : L"POTENCIA");
        else if (ch == '=') tapByName((modelIdx == 0 || modelIdx == 1) ? L"IGUAL" : L"EXE");
    }
    if (!exprUtf8.empty() && exprUtf8.back() != '=' && modelIdx != 2) {
        tapByName((modelIdx == 0 || modelIdx == 1) ? L"IGUAL" : L"EXE");
    }
    if ((modelIdx == 0 || modelIdx == 1) && impl_->nxEmu[modelIdx]) {
        calcemu_advance(impl_->nxEmu[modelIdx], 320);
    } else if (modelIdx == 3 && impl_->cw2) {
        casio_cw2_core_advance(impl_->cw2, 320);
        impl_->CaptureCw2Fb();
    }
    return true;
}

int RealCasioPanelHost::HitTestKey(int modelIdx, int clientX, int clientY, const RECT& drawnRect) const noexcept {
    if (modelIdx < 0 || modelIdx > 3) return -1;
    const int dstW = drawnRect.right - drawnRect.left;
    const int dstH = drawnRect.bottom - drawnRect.top;
    if (dstW <= 0 || dstH <= 0) return -1;
    if (clientX < drawnRect.left || clientX > drawnRect.right || clientY < drawnRect.top || clientY > drawnRect.bottom) {
        return -1;
    }
    const auto& cr = kSkinMeta[modelIdx].cropRect;
    const double cropW = static_cast<double>(cr.right - cr.left);
    const double cropH = static_cast<double>(cr.bottom - cr.top);
    const double sx = static_cast<double>(cr.left) + static_cast<double>(clientX - drawnRect.left) * cropW / static_cast<double>(dstW);
    const double sy = static_cast<double>(cr.top)  + static_cast<double>(clientY - drawnRect.top)  * cropH / static_cast<double>(dstH);

    const int n = GetKeyCountForModel(modelIdx);
    int bestId = -1;
    double bestDist2 = 1e18;
    for (int i = 0; i < n; ++i) {
        KeyRectInfo k{};
        if (!GetKeyInfoForModel(modelIdx, i, k)) continue;
        const double hw = k.w * 0.56;
        const double hh = k.h * 0.56;
        if (std::abs(sx - k.cx) <= hw && std::abs(sy - k.cy) <= hh) {
            const double d2 = (sx - k.cx) * (sx - k.cx) + (sy - k.cy) * (sy - k.cy);
            if (d2 < bestDist2) {
                bestDist2 = d2;
                bestId = i;
            }
        }
    }
    return bestId;
}

void RealCasioPanelHost::RenderRealCalculator(HDC hdc, int modelIdx, const RECT& areaRect, RECT& outDrawnRect) {
    outDrawnRect = {};
    if (modelIdx < 0 || modelIdx > 3) return;
    EnsureModelReady(modelIdx);

    const int availW = (std::max)(1, static_cast<int>(areaRect.right - areaRect.left));
    const int availH = (std::max)(1, static_cast<int>(areaRect.bottom - areaRect.top));
    const auto& meta = kSkinMeta[modelIdx];
    const int cropL = meta.cropRect.left;
    const int cropT = meta.cropRect.top;
    const int cropW = (std::max)(1, static_cast<int>(meta.cropRect.right - meta.cropRect.left));
    const int cropH = (std::max)(1, static_cast<int>(meta.cropRect.bottom - meta.cropRect.top));

    // Preserve exact physical Casio casing aspect ratio (fit tightly with zero excess margins)
    int dstH = availH;
    int dstW = MulDiv(dstH, cropW, cropH);
    if (dstW > availW) {
        dstW = availW;
        dstH = MulDiv(dstW, cropH, cropW);
    }
    const int ox = areaRect.left + (availW - dstW) / 2;
    const int oy = areaRect.top + (availH - dstH) / 2;
    outDrawnRect = { ox, oy, ox + dstW, oy + dstH };

    Gdiplus::Graphics g(hdc);
    g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);

    // 1. Draw real photographic Casio casing tightly cropped (rounded clip removes outer gray corner triangles)
    if (impl_->skins[modelIdx]) {
        const auto savedClip = g.Save();
        if (meta.cornerFrac > 0.0f) {
            Gdiplus::GraphicsPath clipPath;
            const float rad = static_cast<float>(dstW) * meta.cornerFrac;
            UiGlass::AddRoundPath(clipPath, static_cast<float>(ox), static_cast<float>(oy),
                static_cast<float>(dstW), static_cast<float>(dstH), rad);
            g.SetClip(&clipPath, Gdiplus::CombineModeReplace);
        }
        g.DrawImage(impl_->skins[modelIdx].get(),
            Gdiplus::Rect(ox, oy, dstW, dstH),
            cropL, cropT, cropW, cropH,
            Gdiplus::UnitPixel);
        g.Restore(savedClip);
    } else {
        Gdiplus::SolidBrush missBr(Gdiplus::Color(255, 42, 46, 54));
        g.FillRectangle(&missBr, ox, oy, dstW, dstH);
    }

    // 2. Compute exact scaled LCD bezel rect relative to cropped casing
    const double scaleX = static_cast<double>(dstW) / static_cast<double>(cropW);
    const double scaleY = static_cast<double>(dstH) / static_cast<double>(cropH);
    RECT dstLcd{
        ox + static_cast<int>(std::lround((meta.lcdRect.left   - cropL) * scaleX)),
        oy + static_cast<int>(std::lround((meta.lcdRect.top    - cropT) * scaleY)),
        ox + static_cast<int>(std::lround((meta.lcdRect.right  - cropL) * scaleX)),
        oy + static_cast<int>(std::lround((meta.lcdRect.bottom - cropT) * scaleY))
    };
    const int lcdDstW = (std::max)(1, static_cast<int>(dstLcd.right - dstLcd.left));
    const int lcdDstH = (std::max)(1, static_cast<int>(dstLcd.bottom - dstLcd.top));

    // 3. Render real emulator LCD framebuffer pixel-exact inside dstLcd (FAIL-CLOSED if unavailable)
    if (!impl_->ready[modelIdx]) {
        HBRUSH brErr = CreateSolidBrush(RGB(32, 24, 28));
        FillRect(hdc, &dstLcd, brErr);
        DeleteObject(brErr);
        SetTextColor(hdc, RGB(255, 130, 120));
        SetBkMode(hdc, TRANSPARENT);
        DrawTextW(hdc, impl_->diag[modelIdx].c_str(), -1, &dstLcd, DT_CENTER | DT_VCENTER | DT_WORDBREAK);
        return;
    }

    if (modelIdx == 0 || modelIdx == 1) {
        auto* emu = impl_->nxEmu[modelIdx];
        const COLORREF bgCol = (modelIdx == 0) ? kClrLcdCwBg : kClrLcdEsBg;
        const COLORREF fgCol = (modelIdx == 0) ? kClrLcdCwFg : kClrLcdEsFg;
        HBRUSH brBg = CreateSolidBrush(bgCol);
        FillRect(hdc, &dstLcd, brBg);
        DeleteObject(brBg);

        if (emu && impl_->nxLcdW[modelIdx] > 0 && impl_->nxLcdH[modelIdx] > 0) {
            const int mode = calcemu_screen_mode(emu);
            if (mode == 4 || mode == 5 || mode == 6) {
                RECT indRect{}, dotRect{};
                ComputeNxIndAndDotRects(modelIdx, dstLcd, indRect, dotRect);
                const std::size_t rawSz = calcemu_screen_buffer_size(emu);
                std::vector<unsigned char> rawBuf(rawSz);
                const bool gotRaw = (rawSz > 0 && calcemu_screen_buffer(emu, rawBuf.data(), rawBuf.size()) == rawSz);
                if (gotRaw) {
                    CasioLcdIndicators::GlobalRenderer().Draw(
                        hdc, GetModuleHandleW(nullptr), modelIdx,
                        rawBuf.data(), rawBuf.size(), indRect, bgCol, fgCol, 255);
                }
                if (mode != 4) {
                    const int lw = impl_->nxLcdW[modelIdx];
                    const int lh = impl_->nxLcdH[modelIdx];
                    const std::size_t pxN = static_cast<std::size_t>(lw) * static_cast<std::size_t>(lh);
                    impl_->nxPixels[modelIdx].resize(pxN);
                    impl_->nxRgb[modelIdx].resize(pxN);
                    if (calcemu_screen_pixels(emu, impl_->nxPixels[modelIdx].data(), pxN) == pxN) {
                        const std::uint32_t bgRgb = (static_cast<std::uint32_t>(GetRValue(bgCol)) << 16) |
                            (static_cast<std::uint32_t>(GetGValue(bgCol)) << 8) | static_cast<std::uint32_t>(GetBValue(bgCol));
                        const std::uint32_t fgRgb = (static_cast<std::uint32_t>(GetRValue(fgCol)) << 16) |
                            (static_cast<std::uint32_t>(GetGValue(fgCol)) << 8) | static_cast<std::uint32_t>(GetBValue(fgCol));
                        for (int y = 0; y < lh; ++y) {
                            const int srcY = lh - 1 - y;
                            for (int x = 0; x < lw; ++x) {
                                impl_->nxRgb[modelIdx][static_cast<std::size_t>(y) * lw + x] =
                                    (impl_->nxPixels[modelIdx][static_cast<std::size_t>(srcY) * lw + x] != 0) ? fgRgb : bgRgb;
                            }
                        }
                        BITMAPINFO bmi{};
                        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
                        bmi.bmiHeader.biWidth = lw;
                        bmi.bmiHeader.biHeight = lh;
                        bmi.bmiHeader.biPlanes = 1;
                        bmi.bmiHeader.biBitCount = 32;
                        bmi.bmiHeader.biCompression = BI_RGB;
                        SetStretchBltMode(hdc, COLORONCOLOR);
                        StretchDIBits(hdc, dotRect.left, dotRect.top, lcdDstW,
                            (std::max)(1, static_cast<int>(dotRect.bottom - dotRect.top)),
                            0, 0, lw, lh, impl_->nxRgb[modelIdx].data(), &bmi, DIB_RGB_COLORS, SRCCOPY);
                    }
                }
            }
        }
    } else if (modelIdx == 2) {
        constexpr int kW = static_cast<int>(cg50::R61524::kVisibleWidth);
        constexpr int kH = static_cast<int>(cg50::R61524::kVisibleHeight);
        const auto& activeFb = impl_->ActiveCg50Fb();
        if (activeFb.size() == static_cast<std::size_t>(kW) * kH) {
            BITMAPINFO bmi{};
            bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bmi.bmiHeader.biWidth = kW;
            bmi.bmiHeader.biHeight = -kH;
            bmi.bmiHeader.biPlanes = 1;
            bmi.bmiHeader.biBitCount = 32;
            bmi.bmiHeader.biCompression = BI_RGB;
            SetStretchBltMode(hdc, COLORONCOLOR);
            StretchDIBits(hdc, dstLcd.left, dstLcd.top, lcdDstW, lcdDstH,
                0, 0, kW, kH, activeFb.data(), &bmi, DIB_RGB_COLORS, SRCCOPY);
        }
    } else if (modelIdx == 3) {
        impl_->CaptureCw2Fb();
        HBRUSH brBg = CreateSolidBrush(RGB(0xE4, 0xEB, 0xE4));
        FillRect(hdc, &dstLcd, brBg);
        DeleteObject(brBg);

        const int indH = (std::max)(10, MulDiv(lcdDstH, 16, 100));
        RECT indRc{ dstLcd.left + 2, dstLcd.top + 1, dstLcd.right - 2, dstLcd.top + indH };
        RECT dotRc{ dstLcd.left, dstLcd.top + indH + 1, dstLcd.right, dstLcd.bottom };

        // Draw active ClassWiz II indicator strip
        HFONT hIndFont = CreateFontW(-(std::max)(8, indH - 2), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
        HGDIOBJ oldF = SelectObject(hdc, hIndFont);
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, RGB(0x14, 0x24, 0x3A));
        int ix = indRc.left + 2;
        for (const auto& sp : kCw2Indicators) {
            if ((impl_->cw2Indicators & (1u << sp.bit)) == 0) continue;
            RECT tr{ ix, indRc.top, ix + 34, indRc.bottom };
            DrawTextW(hdc, sp.text, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            ix += (std::max)(14, static_cast<int>(wcslen(sp.text)) * 6 + 6);
            if (ix >= indRc.right - 8) break;
        }
        SelectObject(hdc, oldF);
        DeleteObject(hIndFont);

        if (!impl_->cw2Bgra.empty() && impl_->cw2LcdW > 0 && impl_->cw2LcdH > 0) {
            BITMAPINFO bmi{};
            bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bmi.bmiHeader.biWidth = impl_->cw2LcdW;
            bmi.bmiHeader.biHeight = -impl_->cw2LcdH;
            bmi.bmiHeader.biPlanes = 1;
            bmi.bmiHeader.biBitCount = 32;
            bmi.bmiHeader.biCompression = BI_RGB;
            SetStretchBltMode(hdc, COLORONCOLOR);
            StretchDIBits(hdc, dotRc.left, dotRc.top, lcdDstW,
                (std::max)(1, static_cast<int>(dotRc.bottom - dotRc.top)),
                0, 0, impl_->cw2LcdW, impl_->cw2LcdH, impl_->cw2Bgra.data(), &bmi, DIB_RGB_COLORS, SRCCOPY);
        }
    }

    // 4. Subtle tactile press feedback ring on pressed physical Casio key
    const int pk = impl_->pressedKeyId[modelIdx];
    if (pk >= 0) {
        KeyRectInfo k{};
        if (GetKeyInfoForModel(modelIdx, pk, k)) {
            const float rx = static_cast<float>(ox + (k.cx - cropL - k.w * 0.5) * scaleX);
            const float ry = static_cast<float>(oy + (k.cy - cropT - k.h * 0.5) * scaleY);
            const float rw = static_cast<float>(k.w * scaleX);
            const float rh = static_cast<float>(k.h * scaleY);
            Gdiplus::SolidBrush hl(Gdiplus::Color(90, 0, 122, 255));
            Gdiplus::Pen pn(Gdiplus::Color(210, 0, 122, 255), 1.6f);
            g.FillRectangle(&hl, rx, ry, rw, rh);
            g.DrawRectangle(&pn, rx, ry, rw, rh);
        }
    }
}

bool RealCasioPanelHost::CaptureActiveLcdPng(int modelIdx, std::vector<std::uint8_t>& outPng, int& outW, int& outH) {
    outPng.clear();
    outW = outH = 0;
    if (!EnsureModelReady(modelIdx)) return false;

    RasterImageBgra32 img;
    if (modelIdx == 2) {
        const int w = static_cast<int>(cg50::R61524::kVisibleWidth);
        const int h = static_cast<int>(cg50::R61524::kVisibleHeight);
        const auto& activeFb = impl_->ActiveCg50Fb();
        if (activeFb.size() != static_cast<std::size_t>(w) * h) return false;
        img.width = w;
        img.height = h;
        img.pixels.resize(static_cast<std::size_t>(w) * h * 4u);
        std::memcpy(img.pixels.data(), activeFb.data(), img.pixels.size());
    } else if (modelIdx == 3) {
        impl_->CaptureCw2Fb();
        if (impl_->cw2Bgra.empty()) return false;
        img.width = impl_->cw2LcdW;
        img.height = impl_->cw2LcdH;
        img.pixels.resize(static_cast<std::size_t>(img.width) * img.height * 4u);
        std::memcpy(img.pixels.data(), impl_->cw2Bgra.data(), img.pixels.size());
    } else {
        auto* emu = impl_->nxEmu[modelIdx];
        if (!emu) return false;
        const int w = impl_->nxLcdW[modelIdx];
        const int h = impl_->nxLcdH[modelIdx];
        const std::size_t pxN = static_cast<std::size_t>(w) * h;
        if (pxN == 0) return false;
        impl_->nxPixels[modelIdx].resize(pxN);
        if (calcemu_screen_pixels(emu, impl_->nxPixels[modelIdx].data(), pxN) != pxN) return false;
        const COLORREF bg = (modelIdx == 0) ? kClrLcdCwBg : kClrLcdEsBg;
        const COLORREF fg = (modelIdx == 0) ? kClrLcdCwFg : kClrLcdEsFg;
        img.width = w;
        img.height = h;
        img.pixels.resize(pxN * 4u);
        for (std::size_t i = 0; i < pxN; ++i) {
            const COLORREF c = (impl_->nxPixels[modelIdx][i] != 0) ? fg : bg;
            img.pixels[i * 4u + 0u] = GetBValue(c);
            img.pixels[i * 4u + 1u] = GetGValue(c);
            img.pixels[i * 4u + 2u] = GetRValue(c);
            img.pixels[i * 4u + 3u] = 255u;
        }
    }
    outW = img.width;
    outH = img.height;
    return WinRtPdfRenderer::EncodeBgra32ToPngBytes(img, outPng) && !outPng.empty();
}

int CasioModelToRealIndex(DocStudio::CalcBridge::CasioModel m) noexcept {
    using DocStudio::CalcBridge::CasioModel;
    switch (m) {
    case CasioModel::Fx570LaX:    return 0;
    case CasioModel::Fx570VnPlus: return 1;
    case CasioModel::FxCg50:      return 2;
    case CasioModel::Fx991Cw:     return 3;
    }
    return 0;
}

int ComputeFitCalcPanelWidth(int modelIdx, int panelH, UINT dpi) noexcept {
    const int idx = std::clamp(modelIdx, 0, 3);
    const auto& meta = kSkinMeta[idx];
    const int cropW = (std::max)(1, static_cast<int>(meta.cropRect.right - meta.cropRect.left));
    const int cropH = (std::max)(1, static_cast<int>(meta.cropRect.bottom - meta.cropRect.top));
    const int pad = DpiSc(3, dpi);
    const int gap = DpiSc(3, dpi);
    const int chipH = DpiSc(22, dpi);
    const int cg50SegH = (idx == 2) ? (DpiSc(20, dpi) + gap) : 0;
    const int actH = DpiSc(24, dpi);
    const int topOverhead = pad + chipH + gap + cg50SegH;
    const int botOverhead = gap + actH + pad;
    const int availCalcH = (std::max)(DpiSc(180, dpi), panelH - topOverhead - botOverhead);
    const int fitFaceW = MulDiv(availCalcH, cropW, cropH);
    // Exact fit around the cropped Casio faceplate (minimal 3px border, zero wasted whitespace)
    return (std::max)(DpiSc(188, dpi), fitFaceW + pad * 2);
}

LRESULT CALLBACK RealCasioCalcPanelWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    StudioAppState* st = reinterpret_cast<StudioAppState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
    case WM_CREATE: {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        st = reinterpret_cast<StudioAppState*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
        return 0;
    }
    case WM_SHOWWINDOW: {
        if (wp) SetTimer(hwnd, kRealCasioStepTimerId, kRealCasioTickMs, nullptr);
        else KillTimer(hwnd, kRealCasioStepTimerId);
        return 0;
    }
    case WM_DESTROY: {
        KillTimer(hwnd, kRealCasioStepTimerId);
        return 0;
    }
    case WM_TIMER: {
        if (wp == kRealCasioStepTimerId && st && st->realCasioHost && IsWindowVisible(hwnd)) {
            const int mIdx = CasioModelToRealIndex(st->parity.Sesion().calcQuickPanel.ActiveModel());
            st->realCasioHost->StepActiveModel(mIdx, kRealCasioTickMs);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_LBUTTONDOWN: {
        if (!st) break;
        const POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        for (const auto& hit : st->calcPanelHits) {
            if (!PtInRect(&hit.rc, pt)) continue;
            if (hit.token == "__CG50_ENGINE_NATIVE__" && st->realCasioHost) {
                st->realCasioHost->SetCg50EngineMode(Cg50EngineMode::NativeSh7305);
                st->realCasioHost->EnsureModelReady(2);
                st->statusBannerUtf8 = "fx-CG50: Nucleo propio SH7305 activo";
                InvalidateViews(st);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (hit.token == "__CG50_ENGINE_OFFICIAL__" && st->realCasioHost) {
                st->realCasioHost->SetCg50EngineMode(Cg50EngineMode::OfficialCasioDll);
                const bool ok = st->realCasioHost->EnsureModelReady(2);
                st->statusBannerUtf8 = ok
                    ? "fx-CG50: DLL oficial Casio activa"
                    : ("fx-CG50 DLL oficial no disponible: " + WideToUtf8(st->realCasioHost->ModelDiagnostic(2)));
                InvalidateViews(st);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (hit.token == "__PASTE_REAL_LCD__" && st->realCasioHost) {
                const int mIdx = CasioModelToRealIndex(st->parity.Sesion().calcQuickPanel.ActiveModel());
                std::vector<std::uint8_t> png;
                int lw = 0, lh = 0;
                if (st->realCasioHost->CaptureActiveLcdPng(mIdx, png, lw, lh)) {
                    double px = 72.0, py = 96.0;
                    NextCardPlacement(st, px, py);
                    AnnotationObject obj{};
                    obj.kind = ObjectKind::Image;
                    obj.layerId = st->doc.ActiveLayerId();
                    obj.pngBytes = std::move(png);
                    obj.imagePixelW = lw;
                    obj.imagePixelH = lh;
                    const double dw = 240.0;
                    const double dh = dw * static_cast<double>((std::max)(1, lh)) / static_cast<double>((std::max)(1, lw));
                    obj.bounds = { px, py, dw, dh };
                    obj.captionUtf8 = "LCD real " + st->parity.Sesion().calcQuickPanel.ActiveSlot().session.modelIdUtf8;
                    st->cmdStack.Execute(st->doc, std::make_unique<AddObjectCommand>(CurrentTarget(st), std::move(obj)));
                    st->statusBannerUtf8 = "Captura del LCD real de Casio insertada en la pagina";
                    InvalidateViews(st);
                }
                return 0;
            }
            if (hit.cmdId != 0) {
                ExecuteToolbarCommand(st, hit.cmdId);
                return 0;
            }
        }
        // Physical Casio faceplate hit-test -> press real key in emulated Casio CPU!
        if (st->realCasioHost) {
            const int mIdx = CasioModelToRealIndex(st->parity.Sesion().calcQuickPanel.ActiveModel());
            const int keyId = st->realCasioHost->HitTestKey(mIdx, pt.x, pt.y, st->calcFaceplateRect);
            if (keyId >= 0) {
                SetCapture(hwnd);
                st->realCasioHost->PressPhysicalKey(mIdx, keyId);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
        }
        return 0;
    }
    case WM_LBUTTONUP:
    case WM_CAPTURECHANGED: {
        if (st && st->realCasioHost) {
            const int mIdx = CasioModelToRealIndex(st->parity.Sesion().calcQuickPanel.ActiveModel());
            if (st->realCasioHost->PressedKeyId(mIdx) >= 0) {
                st->realCasioHost->ReleasePhysicalKey(mIdx);
                if (msg == WM_LBUTTONUP && GetCapture() == hwnd) ReleaseCapture();
                InvalidateRect(hwnd, nullptr, FALSE);
            }
        }
        return 0;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        if (st) {
            RECT rc{};
            GetClientRect(hwnd, &rc);
            const int w = (std::max)(1, static_cast<int>(rc.right - rc.left));
            const int h = (std::max)(1, static_cast<int>(rc.bottom - rc.top));
            const UINT dpi = st->currentDpi;
            auto S = [&](int px) { return DpiSc(px, dpi); };

            HDC mem = CreateCompatibleDC(hdc);
            HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
            HGDIOBJ old = SelectObject(mem, bmp);
            Gdiplus::Graphics g(mem);
            g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            SetBkMode(mem, TRANSPARENT);

            const UiGlass::GlassPalette pal = UiGlass::GetPalette(st->glassSettings);
            Gdiplus::SolidBrush bg(UiGlass::ToGdip(pal.sidebarBg));
            g.FillRectangle(&bg, 0, 0, w, h);
            Gdiplus::Pen sep(UiGlass::ToGdip(pal.separator), 1.0f);
            g.DrawLine(&sep, 0.0f, 0.0f, 0.0f, static_cast<float>(h));

            st->calcPanelHits.clear();
            const int pad = S(3);
            const int chipGap = S(3);
            int y = pad;

            // Ultra-compact top bar: 4 Casio model tabs + close button (exact fit width)
            const auto& qp = st->parity.Sesion().calcQuickPanel;
            const auto activeM = qp.ActiveModel();
            const int activeIdx = CasioModelToRealIndex(activeM);

            const int closeW = S(20);
            const int chipH = S(22);
            const int chipsAvailW = (std::max)(S(120), w - pad * 2 - closeW - chipGap);
            const int chipW = (std::max)(S(30), (chipsAvailW - chipGap * 3) / 4);

            struct ModelChip { const wchar_t* label; DocStudio::CalcBridge::CasioModel model; WORD cmd; };
            const ModelChip chips[4] = {
                { L"570LA",  DocStudio::CalcBridge::CasioModel::Fx570LaX, CMD_CALC_SELECT_570LAX },
                { L"570VN",  DocStudio::CalcBridge::CasioModel::Fx570VnPlus, CMD_CALC_SELECT_570VN },
                { L"CG50",   DocStudio::CalcBridge::CasioModel::FxCg50, CMD_CALC_SELECT_CG50 },
                { L"991CW",  DocStudio::CalcBridge::CasioModel::Fx991Cw, CMD_CALC_SELECT_991CW }
            };
            SelectObject(mem, st->hUiSmallFont ? st->hUiSmallFont : st->hUiFont);
            for (int i = 0; i < 4; ++i) {
                RECT cr{ pad + i * (chipW + chipGap), y, pad + i * (chipW + chipGap) + chipW, y + chipH };
                st->calcPanelHits.push_back({ cr, "", chips[i].cmd });
                const bool sel = (chips[i].model == activeM);
                Gdiplus::GraphicsPath p;
                UiGlass::AddRoundPath(p, static_cast<float>(cr.left), static_cast<float>(cr.top),
                    static_cast<float>(cr.right - cr.left), static_cast<float>(cr.bottom - cr.top), static_cast<float>(S(5)));
                Gdiplus::SolidBrush br(UiGlass::ToGdip(sel ? pal.accentBlue : pal.contentCard));
                g.FillPath(&br, &p);
                Gdiplus::Pen pn(UiGlass::ToGdip(sel ? pal.accentBlue : pal.borderSubtle), 1.0f);
                g.DrawPath(&pn, &p);
                SetTextColor(mem, sel ? RGB(255, 255, 255) : pal.labelPrimary.ToColorRef());
                DrawTextW(mem, chips[i].label, -1, &cr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            }
            RECT closeRc{ w - pad - closeW, y, w - pad, y + chipH };
            st->calcPanelHits.push_back({ closeRc, "", CMD_TOGGLE_CALC_PANEL });
            {
                Gdiplus::GraphicsPath cp;
                UiGlass::AddRoundPath(cp, static_cast<float>(closeRc.left), static_cast<float>(closeRc.top),
                    static_cast<float>(closeRc.right - closeRc.left), static_cast<float>(closeRc.bottom - closeRc.top), static_cast<float>(S(5)));
                Gdiplus::SolidBrush cbr(UiGlass::ToGdip(pal.contentCard));
                g.FillPath(&cbr, &cp);
                Gdiplus::Pen cpn(UiGlass::ToGdip(pal.borderSubtle), 1.0f);
                g.DrawPath(&cpn, &cp);
                SetTextColor(mem, pal.labelSecondary.ToColorRef());
                DrawTextW(mem, L"\u00D7", -1, &closeRc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            }
            y += chipH + chipGap;

            if (!st->realCasioHost) {
                st->realCasioHost = std::make_unique<RealCasioPanelHost>();
            }

            // When fx-CG50 is active, crisp 2-segment engine switcher:
            //   "Núcleo propio" (SH7305 64-bit) | "DLL oficial" (Casio 32-bit helper IPC)
            if (activeIdx == 2) {
                const int segH = S(20);
                const int segTotalW = (std::max)(S(120), w - pad * 2);
                const int segW = (segTotalW - chipGap) / 2;
                const Cg50EngineMode mode = st->realCasioHost->GetCg50EngineMode();
                struct EngSeg { const wchar_t* label; const char* tok; bool active; };
                const EngSeg segs[2] = {
                    { L"N\u00FAcleo propio", "__CG50_ENGINE_NATIVE__", mode == Cg50EngineMode::NativeSh7305 },
                    { L"DLL oficial",        "__CG50_ENGINE_OFFICIAL__", mode == Cg50EngineMode::OfficialCasioDll }
                };
                for (int i = 0; i < 2; ++i) {
                    RECT sr{ pad + i * (segW + chipGap), y, pad + i * (segW + chipGap) + segW, y + segH };
                    st->calcPanelHits.push_back({ sr, segs[i].tok, 0 });
                    Gdiplus::GraphicsPath sp;
                    UiGlass::AddRoundPath(sp, static_cast<float>(sr.left), static_cast<float>(sr.top),
                        static_cast<float>(sr.right - sr.left), static_cast<float>(sr.bottom - sr.top), static_cast<float>(S(5)));
                    Gdiplus::SolidBrush sbr(UiGlass::ToGdip(segs[i].active ? pal.accentBlue : pal.contentCard));
                    g.FillPath(&sbr, &sp);
                    Gdiplus::Pen spn(UiGlass::ToGdip(segs[i].active ? pal.accentBlue : pal.borderSubtle), 1.0f);
                    g.DrawPath(&spn, &sp);
                    SetTextColor(mem, segs[i].active ? RGB(255, 255, 255) : pal.labelSecondary.ToColorRef());
                    DrawTextW(mem, segs[i].label, -1, &sr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                }
                y += segH + chipGap;
            }

            // Bottom action bar height (tight fit)
            const int actH = S(24);
            const int botAreaH = actH + chipGap + pad;

            // Center area: THE REAL CASIO HARDWARE CALCULATOR (exact tight fit, zero whitespace!)
            RECT calcArea{ pad, y, w - pad, (std::max)(y + S(160), h - botAreaH) };
            st->realCasioHost->RenderRealCalculator(mem, activeIdx, calcArea, st->calcFaceplateRect);

            // Bottom action bar: Pegar LCD + Tarjeta 2D
            const int ay = h - actH - pad;
            const int actW = (std::max)(S(68), (w - pad * 2 - chipGap) / 2);
            struct ActItem { const wchar_t* label; const char* tok; WORD cmd; bool primary; };
            const ActItem acts[2] = {
                { L"Pegar LCD", "__PASTE_REAL_LCD__", 0, true },
                { L"Tarjeta 2D", "", CMD_CALC_EMBED_CARD, false }
            };
            for (int i = 0; i < 2; ++i) {
                RECT ar{ pad + i * (actW + chipGap), ay, pad + i * (actW + chipGap) + actW, ay + actH };
                st->calcPanelHits.push_back({ ar, acts[i].tok, acts[i].cmd });
                Gdiplus::GraphicsPath ap;
                UiGlass::AddRoundPath(ap, static_cast<float>(ar.left), static_cast<float>(ar.top),
                    static_cast<float>(ar.right - ar.left), static_cast<float>(ar.bottom - ar.top), static_cast<float>(S(6)));
                Gdiplus::SolidBrush abr(UiGlass::ToGdip(acts[i].primary ? pal.accentBlue : pal.contentCard));
                g.FillPath(&abr, &ap);
                Gdiplus::Pen apn(UiGlass::ToGdip(acts[i].primary ? pal.accentBlue : pal.borderSubtle), 1.0f);
                g.DrawPath(&apn, &ap);
                SetTextColor(mem, acts[i].primary ? RGB(255, 255, 255) : pal.labelPrimary.ToColorRef());
                DrawTextW(mem, acts[i].label, -1, &ar, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            }

            BitBlt(hdc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
            SelectObject(mem, old);
            DeleteObject(bmp);
            DeleteDC(mem);
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    default:
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    return 0;
}

} // namespace DocStudio::App
