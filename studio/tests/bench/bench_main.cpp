#include "bench_common.hpp"
#include "../../core/utf_conv.hpp"

#include <nlohmann/json.hpp>
#include <objbase.h>
#include <roapi.h>

#include <cmath>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

json StatsToJson(const CuadernuBench::LatencyStats& s) {
    return json{
        { "samples", s.samples },
        { "min", s.minVal },
        { "p50", s.p50 },
        { "p95", s.p95 },
        { "p99", s.p99 },
        { "max", s.maxVal },
        { "mean", s.mean }
    };
}

std::string CurrentUtcIso8601() {
    std::time_t now = std::time(nullptr);
    std::tm gmt{};
    gmtime_s(&gmt, &now);
    char buf[32]{};
    std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &gmt);
    return buf;
}

struct CompareMetric {
    std::string label;
    std::string jsonPtr;
    double noiseFloorAbs; // minimum absolute delta before flagging regression
};

double ReadPtrOrNaN(const json& doc, const std::string& ptr) {
    try {
        const json& v = doc.at(json::json_pointer(ptr));
        if (v.is_number()) return v.get<double>();
    } catch (...) {
    }
    return std::nan("");
}

struct RegressionReport {
    int compared = 0;
    int regressed = 0;
    std::vector<std::string> lines;
};

RegressionReport CompareAgainstBaseline(const json& baseline, const json& current, double thresholdPct) {
    static const std::vector<CompareMetric> kMetrics = {
        { "ink_sw_p95_ms",            "/ink_latency/software_full_frame_ms/p95",  1.5 },
        { "ink_hw_p95_ms",            "/ink_latency/hardware_full_frame_ms/p95",  1.5 },
        { "ink_smooth_p95_us",        "/ink_latency/ink_smooth_predict_us/p95",  40.0 },
        { "idle_cpu_total_pct",       "/resources/idle_cpu_percent_total",        0.5 },
        { "idle_private_ram_mb",      "/resources/idle_private_ram_mb",           8.0 },
        { "pdf_500p_load_ms",         "/resources/pdf_500p_load_extract_ms",     50.0 },
        { "pdf_500p_page0_ms",        "/resources/pdf_500p_first_page_render_ms", 15.0 },
        { "pdf_500p_private_ram_mb",  "/resources/pdf_500p_private_ram_mb",      15.0 },
        { "canvas_quadtree_query_us", "/resources/canvas_quadtree_query_us",     15.0 },
        { "startup_warm_p50_ms",      "/startup/warm_runs_ms/p50",               40.0 },
        { "startup_private_ram_mb",   "/startup/ready_private_ram_mb",            8.0 }
    };

    RegressionReport rep{};
    for (const auto& m : kMetrics) {
        const double b = ReadPtrOrNaN(baseline, m.jsonPtr);
        const double c = ReadPtrOrNaN(current, m.jsonPtr);
        if (std::isnan(b) || std::isnan(c) || b <= 0.0) continue;
        ++rep.compared;
        const double delta = c - b;
        const double pct = (delta / b) * 100.0;
        const bool isReg = (pct > thresholdPct) && (delta > m.noiseFloorAbs);
        if (isReg) ++rep.regressed;

        std::ostringstream oss;
        oss << std::fixed << std::setprecision(2)
            << (isReg ? "[REGRESSION] " : "[OK]         ")
            << std::left << std::setw(26) << m.label
            << " base=" << std::setw(9) << b
            << " curr=" << std::setw(9) << c
            << " delta=" << (delta >= 0.0 ? "+" : "") << delta
            << " (" << (pct >= 0.0 ? "+" : "") << pct << "%)";
        rep.lines.push_back(oss.str());
    }
    return rep;
}

int RunComparatorSelfTest() {
    json base = {
        { "ink_latency", {
            { "software_full_frame_ms", { { "p95", 20.0 } } },
            { "hardware_full_frame_ms", { { "p95", 10.0 } } }
        } },
        { "resources", { { "idle_private_ram_mb", 80.0 } } }
    };
    json good = {
        { "ink_latency", {
            { "software_full_frame_ms", { { "p95", 20.8 } } }, // +4% -> OK
            { "hardware_full_frame_ms", { { "p95", 9.5 } } }   // improved -> OK
        } },
        { "resources", { { "idle_private_ram_mb", 82.0 } } }
    };
    json bad = {
        { "ink_latency", {
            { "software_full_frame_ms", { { "p95", 26.0 } } }, // +30% and +6ms -> REGRESSION
            { "hardware_full_frame_ms", { { "p95", 10.0 } } }
        } },
        { "resources", { { "idle_private_ram_mb", 110.0 } } }  // +37.5% and +30MB -> REGRESSION
    };

    const auto rGood = CompareAgainstBaseline(base, good, 10.0);
    const auto rBad = CompareAgainstBaseline(base, bad, 10.0);
    if (rGood.compared != 3 || rGood.regressed != 0) {
        std::cerr << "[FAIL] Self-test expected 0 regressions for +4% change.\n";
        return 1;
    }
    if (rBad.compared != 3 || rBad.regressed != 2) {
        std::cerr << "[FAIL] Self-test expected 2 regressions for +30%/+37.5% changes, got " << rBad.regressed << "\n";
        return 1;
    }
    std::cout << "[CuadernuBench --self-test] PASS (positive & negative regression detection verified)\n";
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    std::string outPath;
    std::string comparePath;
    std::string exePath;
    std::string pdfPath;
    double thresholdPct = 10.0;
    int idleSeconds = -1;
    bool quickMode = false;
    bool selfTestOnly = false;

    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--out" && i + 1 < argc) outPath = argv[++i];
        else if (a == "--compare" && i + 1 < argc) comparePath = argv[++i];
        else if (a == "--cuadernu-exe" && i + 1 < argc) exePath = argv[++i];
        else if (a == "--pdf" && i + 1 < argc) pdfPath = argv[++i];
        else if (a == "--threshold-pct" && i + 1 < argc) thresholdPct = std::stod(argv[++i]);
        else if (a == "--idle-seconds" && i + 1 < argc) idleSeconds = std::stoi(argv[++i]);
        else if (a == "--full-idle") idleSeconds = 60;
        else if (a == "--quick") quickMode = true;
        else if (a == "--self-test") selfTestOnly = true;
        else if (a == "--help" || a == "-h") {
            std::cout << "CuadernuBench - Banco de medicion real de CuadernU (Fase 0)\n"
                      << "  --out <path.json>        Guarda los resultados en JSON\n"
                      << "  --compare <base.json>    Compara contra linea base (falla si regresion > umbral)\n"
                      << "  --threshold-pct <N>      Umbral de regresion en % (default 10)\n"
                      << "  --cuadernu-exe <path>    Ruta a CuadernU.exe (default: junto a CuadernuBench.exe)\n"
                      << "  --pdf <path>             PDF externo opcional (default: sintetico de 500 paginas)\n"
                      << "  --idle-seconds <N>       Duracion de medicion en reposo (default 10; --quick=3; --full-idle=60)\n"
                      << "  --quick                  Ejecucion rapida para CI / CTest\n"
                      << "  --self-test              Valida el comparador con regresiones sinteticas\n";
            return 0;
        }
    }

    if (selfTestOnly) {
        return RunComparatorSelfTest();
    }

    const HRESULT hrCo = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const HRESULT hrRo = RoInitialize(RO_INIT_SINGLETHREADED);

    fs::path resolvedExe = exePath.empty()
        ? (fs::path(DocStudio::Utf8ToWide(argv[0])).parent_path() / L"CuadernU.exe")
        : fs::path(DocStudio::Utf8ToWide(exePath));
    std::error_code ec;
    if (!fs::exists(resolvedExe, ec)) {
        resolvedExe.clear();
    }

    const int effIdleSec = (idleSeconds > 0) ? idleSeconds : (quickMode ? 3 : 10);
    const int warmRuns = quickMode ? 2 : 3;

    const auto ink = CuadernuBench::RunInkLatencyBench(quickMode);
    const auto res = CuadernuBench::RunResourceBench(resolvedExe, pdfPath.empty() ? fs::path{} : fs::path(DocStudio::Utf8ToWide(pdfPath)), effIdleSec, quickMode);
    const auto st  = CuadernuBench::RunStartupBench(resolvedExe, warmRuns);

    MEMORYSTATUSEX ms{};
    ms.dwLength = sizeof(ms);
    GlobalMemoryStatusEx(&ms);

    json report = {
        { "schema_version", 1 },
        { "timestamp_utc", CurrentUtcIso8601() },
        { "mode", quickMode ? "quick" : "standard" },
        { "host", {
            { "logical_processors", CuadernuBench::LogicalProcessorCount() },
            { "total_phys_ram_gb", static_cast<double>(ms.ullTotalPhys) / (1024.0 * 1024.0 * 1024.0) },
            { "cuadernu_exe", DocStudio::WideToUtf8(resolvedExe.wstring()) }
        } },
        { "ink_latency", {
            { "method_software", ink.methodSoftware },
            { "method_hardware", ink.methodHardware },
            { "synthetic_pointer_api_used", ink.syntheticPointerApiUsed },
            { "background_strokes", ink.backgroundStrokeCount },
            { "viewport", { { "w", ink.viewportW }, { "h", ink.viewportH } } },
            { "software_full_frame_ms", StatsToJson(ink.softwareFullFrameMs) },
            { "hardware_full_frame_ms", StatsToJson(ink.hardwareFullFrameMs) },
            { "vitral_wet_ink_ms", StatsToJson(ink.vitralWetInkMs) },
            { "vitral_direct_composition_used", ink.vitralDirectCompositionUsed },
            { "ink_smooth_predict_us", StatsToJson(ink.inkSmoothPredictUs) },
            { "notes", ink.notes }
        } },
        { "resources", {
            { "idle_measured", res.idleMeasured },
            { "idle_duration_sec", res.idleDurationSec },
            { "idle_cpu_percent_total", res.idleCpuPercentTotal },
            { "idle_cpu_percent_single_core", res.idleCpuPercentSingleCore },
            { "idle_private_ram_mb", res.idlePrivateRamMb },
            { "idle_working_set_mb", res.idleWorkingSetMb },
            { "presentmon_available", res.presentMonAvailable },
            { "pdf_measured", res.pdfMeasured },
            { "pdf_source", res.pdfSource },
            { "pdf_page_count", res.pdfPageCount },
            { "pdf_500p_load_extract_ms", res.pdfLoadAndExtractMs },
            { "pdf_500p_first_page_render_ms", res.pdfFirstPageRenderMs },
            { "pdf_500p_zoom_800pct_render_ms", res.pdfZoom800RenderMs },
            { "pdf_500p_zoom_800pct_requested_w", res.pdfZoom800RequestedW },
            { "pdf_500p_zoom_800pct_actual_w", res.pdfZoom800ActualW },
            { "pdf_500p_zoom_800pct_actual_h", res.pdfZoom800ActualH },
            { "pdf_500p_private_ram_mb", res.pdfPrivateRamMb },
            { "pdf_500p_ram_delta_mb", res.pdfRamDeltaMb },
            { "canvas_object_count", res.canvasObjectCount },
            { "canvas_quadtree_query_us", res.canvasQuadtreeQueryUs },
            { "canvas_viewport_render_ms", res.canvasViewportRenderMs },
            { "notes", res.notes }
        } },
        { "startup", {
            { "measured", st.measured },
            { "first_run_ms", st.firstRunMs },
            { "warm_runs_ms", StatsToJson(st.warmRunsMs) },
            { "ready_private_ram_mb", st.readyPrivateRamMb },
            { "ready_working_set_mb", st.readyWorkingSetMb },
            { "notes", st.notes }
        } }
    };

    if (!outPath.empty()) {
        const fs::path p(DocStudio::Utf8ToWide(outPath));
        if (p.has_parent_path()) fs::create_directories(p.parent_path(), ec);
        std::ofstream ofs(p, std::ios::binary | std::ios::trunc);
        if (!ofs.is_open()) {
            std::cerr << "[ERROR] Cannot write benchmark output to " << outPath << "\n";
            if (SUCCEEDED(hrRo)) RoUninitialize();
            if (SUCCEEDED(hrCo)) CoUninitialize();
            return 2;
        }
        ofs << report.dump(2) << "\n";
    }

    std::cout << std::fixed << std::setprecision(2)
              << "=== CuadernuBench (" << (quickMode ? "quick" : "standard") << ") ===\n"
              << "Ink SW full-frame (" << ink.methodSoftware << "): p50=" << ink.softwareFullFrameMs.p50
              << " ms, p95=" << ink.softwareFullFrameMs.p95 << " ms (n=" << ink.softwareFullFrameMs.samples << ")\n"
              << "Ink HW full-frame (" << ink.methodHardware << "): p50=" << ink.hardwareFullFrameMs.p50
              << " ms, p95=" << ink.hardwareFullFrameMs.p95 << " ms (n=" << ink.hardwareFullFrameMs.samples << ")\n"
              << "Ink Vitral Wet-Ink Layer (dcomp=" << (ink.vitralDirectCompositionUsed ? "on" : "off")
              << "): p50=" << ink.vitralWetInkMs.p50 << " ms, p95=" << ink.vitralWetInkMs.p95
              << " ms (n=" << ink.vitralWetInkMs.samples << ")\n"
              << "Ink CPU smooth+predict: p50=" << ink.inkSmoothPredictUs.p50
              << " us, p95=" << ink.inkSmoothPredictUs.p95 << " us\n";
    if (res.idleMeasured) {
        std::cout << "Idle (" << res.idleDurationSec << "s): CPU=" << res.idleCpuPercentTotal
                  << "% total (" << res.idleCpuPercentSingleCore << "% 1-core), PrivateRAM="
                  << res.idlePrivateRamMb << " MB, WS=" << res.idleWorkingSetMb << " MB\n";
    }
    if (res.pdfMeasured) {
        std::cout << "PDF (" << res.pdfPageCount << "p, " << res.pdfSource << "): load+extract="
                  << res.pdfLoadAndExtractMs << " ms, page0=" << res.pdfFirstPageRenderMs
                  << " ms, zoom800=" << res.pdfZoom800RenderMs << " ms (actual="
                  << res.pdfZoom800ActualW << "x" << res.pdfZoom800ActualH << " vs reqW="
                  << res.pdfZoom800RequestedW << "), PrivateRAM=" << res.pdfPrivateRamMb
                  << " MB (delta +" << res.pdfRamDeltaMb << " MB)\n";
    }
    std::cout << "Canvas (" << res.canvasObjectCount << " objs): quadtree=" << res.canvasQuadtreeQueryUs
              << " us/query, render=" << res.canvasViewportRenderMs << " ms\n";
    if (st.measured) {
        std::cout << "Startup: first=" << st.firstRunMs << " ms, warm p50=" << st.warmRunsMs.p50
                  << " ms, p95=" << st.warmRunsMs.p95 << " ms, PrivateRAM=" << st.readyPrivateRamMb << " MB\n";
    }

    int exitCode = 0;
    if (!comparePath.empty()) {
        std::ifstream ifs(fs::path(DocStudio::Utf8ToWide(comparePath)), std::ios::binary);
        if (!ifs.is_open()) {
            std::cerr << "[ERROR] Cannot open baseline JSON: " << comparePath << "\n";
            exitCode = 2;
        } else {
            json baseJson;
            ifs >> baseJson;
            const auto cmp = CompareAgainstBaseline(baseJson, report, thresholdPct);
            std::cout << "\n--- Baseline Comparison (threshold=" << thresholdPct << "%) ---\n";
            for (const auto& ln : cmp.lines) std::cout << ln << "\n";
            if (cmp.regressed > 0) {
                std::cerr << "[FAIL] " << cmp.regressed << " metric(s) regressed beyond +"
                          << thresholdPct << "%.\n";
                exitCode = 1;
            } else {
                std::cout << "[PASS] " << cmp.compared << " metric(s) within budget.\n";
            }
        }
    }

    if (SUCCEEDED(hrRo)) RoUninitialize();
    if (SUCCEEDED(hrCo)) CoUninitialize();
    return exitCode;
}
