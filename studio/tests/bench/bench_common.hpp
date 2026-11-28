#pragma once

#define _WIN32_WINNT 0x0A00
#define WINVER 0x0A00
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <psapi.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <numeric>
#include <sstream>
#include <string>
#include <vector>

namespace CuadernuBench {

inline double QpcFrequencyHz() noexcept {
    static const double freq = []() {
        LARGE_INTEGER f{};
        QueryPerformanceFrequency(&f);
        return (f.QuadPart > 0) ? static_cast<double>(f.QuadPart) : 10000000.0;
    }();
    return freq;
}

inline std::int64_t QpcNow() noexcept {
    LARGE_INTEGER t{};
    QueryPerformanceCounter(&t);
    return t.QuadPart;
}

inline double QpcDeltaMs(std::int64_t start, std::int64_t end) noexcept {
    return static_cast<double>(end - start) * 1000.0 / QpcFrequencyHz();
}

inline double QpcDeltaUs(std::int64_t start, std::int64_t end) noexcept {
    return static_cast<double>(end - start) * 1000000.0 / QpcFrequencyHz();
}

struct LatencyStats {
    std::size_t samples = 0;
    double minVal = 0.0;
    double p50 = 0.0;
    double p95 = 0.0;
    double p99 = 0.0;
    double maxVal = 0.0;
    double mean = 0.0;
};

inline double PercentileSorted(const std::vector<double>& sorted, double pct) {
    if (sorted.empty()) return 0.0;
    if (sorted.size() == 1) return sorted[0];
    const double idx = (pct / 100.0) * static_cast<double>(sorted.size() - 1);
    const std::size_t lo = static_cast<std::size_t>(std::floor(idx));
    const std::size_t hi = static_cast<std::size_t>(std::ceil(idx));
    if (lo == hi) return sorted[lo];
    const double frac = idx - static_cast<double>(lo);
    return sorted[lo] * (1.0 - frac) + sorted[hi] * frac;
}

inline LatencyStats ComputeStats(std::vector<double> values) {
    LatencyStats st{};
    if (values.empty()) return st;
    std::sort(values.begin(), values.end());
    st.samples = values.size();
    st.minVal = values.front();
    st.p50 = PercentileSorted(values, 50.0);
    st.p95 = PercentileSorted(values, 95.0);
    st.p99 = PercentileSorted(values, 99.0);
    st.maxVal = values.back();
    const double sum = std::accumulate(values.begin(), values.end(), 0.0);
    st.mean = sum / static_cast<double>(values.size());
    return st;
}

struct ProcessMemMb {
    double privateUsageMb = 0.0;
    double workingSetMb = 0.0;
    bool valid = false;
};

inline ProcessMemMb QueryProcessMemoryMb(HANDLE hProc) {
    ProcessMemMb out{};
    PROCESS_MEMORY_COUNTERS_EX pmc{};
    pmc.cb = sizeof(pmc);
    if (GetProcessMemoryInfo(hProc, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof(pmc))) {
        out.privateUsageMb = static_cast<double>(pmc.PrivateUsage) / (1024.0 * 1024.0);
        out.workingSetMb = static_cast<double>(pmc.WorkingSetSize) / (1024.0 * 1024.0);
        out.valid = true;
    }
    return out;
}

inline double QueryProcessCpuSeconds(HANDLE hProc, bool* outOk = nullptr) {
    FILETIME createFt{}, exitFt{}, kernelFt{}, userFt{};
    if (!GetProcessTimes(hProc, &createFt, &exitFt, &kernelFt, &userFt)) {
        if (outOk) *outOk = false;
        return 0.0;
    }
    auto toU64 = [](const FILETIME& ft) -> std::uint64_t {
        return (static_cast<std::uint64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
    };
    const std::uint64_t total100Ns = toU64(kernelFt) + toU64(userFt);
    if (outOk) *outOk = true;
    return static_cast<double>(total100Ns) * 1e-7;
}

inline unsigned LogicalProcessorCount() noexcept {
    SYSTEM_INFO si{};
    GetSystemInfo(&si);
    return (si.dwNumberOfProcessors > 0) ? si.dwNumberOfProcessors : 1u;
}

inline HWND FindVisibleMainWindowForPid(DWORD pid) {
    struct SearchCtx {
        DWORD pid;
        HWND found;
    } ctx{ pid, nullptr };

    EnumWindows(
        [](HWND hwnd, LPARAM lp) -> BOOL {
            auto* c = reinterpret_cast<SearchCtx*>(lp);
            DWORD winPid = 0;
            GetWindowThreadProcessId(hwnd, &winPid);
            if (winPid != c->pid) return TRUE;
            if (!IsWindowVisible(hwnd)) return TRUE;
            if (GetWindow(hwnd, GW_OWNER) != nullptr) return TRUE;
            RECT rc{};
            if (!GetWindowRect(hwnd, &rc)) return TRUE;
            if ((rc.right - rc.left) < 200 || (rc.bottom - rc.top) < 150) return TRUE;
            c->found = hwnd;
            return FALSE;
        },
        reinterpret_cast<LPARAM>(&ctx));
    return ctx.found;
}

inline bool TerminateGracefully(HANDLE hProc, DWORD pid, DWORD timeoutMs = 6000) {
    if (HWND hwnd = FindVisibleMainWindowForPid(pid)) {
        PostMessageW(hwnd, WM_CLOSE, 0, 0);
    }
    if (WaitForSingleObject(hProc, timeoutMs) == WAIT_OBJECT_0) {
        return true;
    }
    TerminateProcess(hProc, 0);
    WaitForSingleObject(hProc, 3000);
    return false;
}

// Generates a valid standalone PDF 1.4 file with `pageCount` A4 pages (embedded text + vector lines)
// using zero CuadernU PDF writer code (avoids circular validation).
inline bool GenerateSyntheticMultiPagePdf(const std::filesystem::path& outPath, int pageCount) {
    if (pageCount <= 0) return false;
    std::ofstream ofs(outPath, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) return false;

    std::string buf;
    buf.reserve(static_cast<std::size_t>(pageCount) * 450u + 4096u);
    buf += "%PDF-1.4\n%\xE2\xE3\xCF\xD3\n";

    // Object numbering:
    //   1: Catalog
    //   2: Pages
    //   3: Font (Helvetica)
    //   4 + 2*i: Page i
    //   5 + 2*i: Content stream for Page i
    const int totalObjs = 3 + pageCount * 2;
    std::vector<std::size_t> offsets(static_cast<std::size_t>(totalObjs) + 1u, 0u);

    auto beginObj = [&](int id) {
        offsets[static_cast<std::size_t>(id)] = buf.size();
        buf += std::to_string(id) + " 0 obj\n";
    };

    beginObj(1);
    buf += "<< /Type /Catalog /Pages 2 0 R >>\nendobj\n";

    beginObj(2);
    buf += "<< /Type /Pages /Count " + std::to_string(pageCount) + " /Kids [";
    for (int i = 0; i < pageCount; ++i) {
        buf += std::to_string(4 + i * 2) + " 0 R ";
    }
    buf += "] >>\nendobj\n";

    beginObj(3);
    buf += "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>\nendobj\n";

    for (int i = 0; i < pageCount; ++i) {
        const int pageObj = 4 + i * 2;
        const int streamObj = 5 + i * 2;

        beginObj(pageObj);
        buf += "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 595 842] "
               "/Resources << /Font << /F1 3 0 R >> >> "
               "/Contents " + std::to_string(streamObj) + " 0 R >>\nendobj\n";

        std::ostringstream strm;
        strm << "BT /F1 18 Tf 56 770 Td (CuadernU Benchmark PDF - Pagina " << (i + 1) << " de " << pageCount << ") Tj ET\n"
             << "BT /F1 12 Tf 56 735 Td (Tema: Mecanica, Termodinamica y Electromagnetismo - Bloque " << (i + 1) << ") Tj ET\n"
             << "BT /F1 11 Tf 56 710 Td (Ecuacion de referencia: F = m * a, E = 0.5 * k * x^2, p * V = n * R * T) Tj ET\n"
             << "0.15 0.35 0.72 RG 1.2 w 56 690 m 539 690 l S\n"
             << "0.2 0.2 0.2 RG 0.75 w 56 540 483 120 re S\n";
        const std::string content = strm.str();

        beginObj(streamObj);
        buf += "<< /Length " + std::to_string(content.size()) + " >>\nstream\n";
        buf += content;
        buf += "endstream\nendobj\n";
    }

    const std::size_t xrefPos = buf.size();
    buf += "xref\n0 " + std::to_string(totalObjs + 1) + "\n";
    buf += "0000000000 65535 f \n";
    for (int id = 1; id <= totalObjs; ++id) {
        char line[32]{};
        std::snprintf(line, sizeof(line), "%010zu 00000 n \n", offsets[static_cast<std::size_t>(id)]);
        buf += line;
    }
    buf += "trailer\n<< /Size " + std::to_string(totalObjs + 1) + " /Root 1 0 R >>\n";
    buf += "startxref\n" + std::to_string(xrefPos) + "\n%%EOF\n";

    ofs.write(buf.data(), static_cast<std::streamsize>(buf.size()));
    return ofs.good();
}

// Forward declarations for modular bench units
struct InkLatencyBenchResult {
    std::string methodSoftware;
    std::string methodHardware;
    bool syntheticPointerApiUsed = false;
    int backgroundStrokeCount = 0;
    int viewportW = 1280;
    int viewportH = 720;
    LatencyStats softwareFullFrameMs{};
    LatencyStats hardwareFullFrameMs{};
    LatencyStats vitralWetInkMs{};
    bool vitralDirectCompositionUsed = false;
    LatencyStats inkSmoothPredictUs{};
    std::string notes;
};

struct ResourceBenchResult {
    bool idleMeasured = false;
    double idleDurationSec = 0.0;
    double idleCpuPercentTotal = 0.0;
    double idleCpuPercentSingleCore = 0.0;
    double idlePrivateRamMb = 0.0;
    double idleWorkingSetMb = 0.0;
    bool presentMonAvailable = false;

    bool pdfMeasured = false;
    std::string pdfSource;
    int pdfPageCount = 0;
    double pdfLoadAndExtractMs = 0.0;
    double pdfFirstPageRenderMs = 0.0;
    double pdfZoom800RenderMs = 0.0;
    int pdfZoom800RequestedW = 0;
    int pdfZoom800ActualW = 0;
    int pdfZoom800ActualH = 0;
    double pdfPrivateRamMb = 0.0;
    double pdfRamDeltaMb = 0.0;

    int canvasObjectCount = 0;
    double canvasQuadtreeQueryUs = 0.0;
    double canvasViewportRenderMs = 0.0;
    std::string notes;
};

struct StartupBenchResult {
    bool measured = false;
    double firstRunMs = 0.0;
    LatencyStats warmRunsMs{};
    double readyPrivateRamMb = 0.0;
    double readyWorkingSetMb = 0.0;
    std::string notes;
};

InkLatencyBenchResult RunInkLatencyBench(bool quickMode);
ResourceBenchResult RunResourceBench(
    const std::filesystem::path& cuadernuExe,
    const std::filesystem::path& optionalPdfPath,
    int idleSeconds,
    bool quickMode);
StartupBenchResult RunStartupBench(
    const std::filesystem::path& cuadernuExe,
    int warmRuns);

} // namespace CuadernuBench
