#include "bench_common.hpp"

#include "../../core/camera.hpp"
#include "../../core/doc_types.hpp"
#include "../../core/document_model.hpp"
#include "../../core/utf_conv.hpp"
#include "../../pdf/pdf_parser.hpp"
#include "../../pdf/pdfium_engine.hpp"
#include "../../pdf/winrt_adapters.hpp"
#include "../../render/d2d_renderer.hpp"

#include <cmath>
#include <filesystem>
#include <sstream>
#include <vector>

namespace CuadernuBench {

ResourceBenchResult RunResourceBench(
    const std::filesystem::path& cuadernuExe,
    const std::filesystem::path& optionalPdfPath,
    int idleSeconds,
    bool quickMode)
{
    ResourceBenchResult res{};
    std::error_code ec;

    // -------------------------------------------------------------------------
    // 1. Live CuadernU.exe Idle CPU & RAM measurement
    // -------------------------------------------------------------------------
    if (!cuadernuExe.empty() && std::filesystem::exists(cuadernuExe, ec)) {
        const std::filesystem::path profDir =
            std::filesystem::temp_directory_path() /
            (L"cuadernu_bench_idle_" + std::to_wstring(GetCurrentProcessId()));
        std::filesystem::create_directories(profDir, ec);

        std::wstring cmd = L"\"" + cuadernuExe.wstring() + L"\" --profile-dir \"" +
            profDir.wstring() + L"\" --mode canvas";

        STARTUPINFOW si{};
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_SHOWNOACTIVATE;
        PROCESS_INFORMATION pi{};
        std::vector<wchar_t> cmdBuf(cmd.begin(), cmd.end());
        cmdBuf.push_back(L'\0');

        if (CreateProcessW(nullptr, cmdBuf.data(), nullptr, nullptr, FALSE, 0, nullptr,
                           cuadernuExe.parent_path().wstring().c_str(), &si, &pi)) {
            WaitForInputIdle(pi.hProcess, 8000);
            HWND mainHwnd = nullptr;
            const auto tWait0 = QpcNow();
            while (!mainHwnd && QpcDeltaMs(tWait0, QpcNow()) < 8000.0) {
                mainHwnd = FindVisibleMainWindowForPid(pi.dwProcessId);
                if (!mainHwnd) Sleep(40);
            }
            // Let initial startup settle before idle window
            Sleep(1500);

            bool cpuOk0 = false;
            bool cpuOk1 = false;
            const double cpu0 = QueryProcessCpuSeconds(pi.hProcess, &cpuOk0);
            const auto wall0 = QpcNow();
            const int waitSec = (idleSeconds > 0) ? idleSeconds : (quickMode ? 3 : 10);
            Sleep(static_cast<DWORD>(waitSec) * 1000u);
            const auto wall1 = QpcNow();
            const double cpu1 = QueryProcessCpuSeconds(pi.hProcess, &cpuOk1);
            const ProcessMemMb mem = QueryProcessMemoryMb(pi.hProcess);

            const double wallSec = QpcDeltaMs(wall0, wall1) / 1000.0;
            if (cpuOk0 && cpuOk1 && wallSec > 0.1 && mem.valid) {
                const double deltaCpu = (std::max)(0.0, cpu1 - cpu0);
                const double cores = static_cast<double>(LogicalProcessorCount());
                res.idleMeasured = true;
                res.idleDurationSec = wallSec;
                res.idleCpuPercentSingleCore = (deltaCpu / wallSec) * 100.0;
                res.idleCpuPercentTotal = (deltaCpu / (wallSec * cores)) * 100.0;
                res.idlePrivateRamMb = mem.privateUsageMb;
                res.idleWorkingSetMb = mem.workingSetMb;
            }

            TerminateGracefully(pi.hProcess, pi.dwProcessId, 6000);
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        }
        std::filesystem::remove_all(profDir, ec);
    }

    // -------------------------------------------------------------------------
    // 2. 500-Page PDF load, text extraction, first page render, 800% zoom & RAM
    // -------------------------------------------------------------------------
    {
        std::filesystem::path pdfPath = optionalPdfPath;
        bool generatedTemp = false;
        if (pdfPath.empty() || !std::filesystem::exists(pdfPath, ec)) {
            pdfPath = std::filesystem::temp_directory_path() / L"cuadernu_bench_synthetic_500p.pdf";
            if (!std::filesystem::exists(pdfPath, ec) || std::filesystem::file_size(pdfPath, ec) < 100000u) {
                generatedTemp = GenerateSyntheticMultiPagePdf(pdfPath, 500);
            } else {
                generatedTemp = true;
            }
            res.pdfSource = "synthetic_500p_independent_pdf14";
        } else {
            res.pdfSource = pdfPath.filename().string();
        }

        if (std::filesystem::exists(pdfPath, ec)) {
            const ProcessMemMb memBefore = QueryProcessMemoryMb(GetCurrentProcess());

            DocStudio::PdfDocument parser;
            DocStudio::DocumentModel pdfDoc;
            std::string err;
            const auto tLoad0 = QpcNow();
            const bool loaded = parser.LoadFromFile(pdfPath.wstring(), &err);
            bool populated = false;
            if (loaded) {
                populated = parser.PopulateDocumentModel(pdfDoc, DocStudio::WideToUtf8(pdfPath.wstring()), &err);
            }
            const auto tLoad1 = QpcNow();

            if (loaded && populated && parser.PageCount() > 0) {
                res.pdfMeasured = true;
                res.pdfPageCount = static_cast<int>(parser.PageCount());
                res.pdfLoadAndExtractMs = QpcDeltaMs(tLoad0, tLoad1);

                DocStudio::RasterImageBgra32 img1200;
                const auto tR0 = QpcNow();
                bool usedPdfium = false;
                if (DocStudio::PdfiumEngine::IsAvailable()) {
                    usedPdfium = DocStudio::PdfiumEngine::RenderPageToBgra32(
                        pdfPath.wstring(), 0, 1200, 0, DocStudio::NormalizedCropRect{}, img1200, nullptr, &err);
                }
                if (!usedPdfium) {
                    (void)DocStudio::WinRtPdfRenderer::RenderPageToBgra32(
                        pdfPath.wstring(), 0, 1200, 0, DocStudio::NormalizedCropRect{}, img1200, nullptr, &err);
                }
                const auto tR1 = QpcNow();
                res.pdfFirstPageRenderMs = QpcDeltaMs(tR0, tR1);

                // 800% zoom on A4 (595 pt * 8 = 4760 px): PDFium renders crisp viewport tile
                // without allocating a 132 MB full-page 4833x6840 bitmap.
                res.pdfZoom800RequestedW = 4760;
                DocStudio::RasterImageBgra32 img800;
                const auto tZ0 = QpcNow();
                if (usedPdfium) {
                    DocStudio::NormalizedCropRect tileNorm{ 0.10, 0.05, 0.42, 0.32 };
                    (void)DocStudio::PdfiumEngine::RenderPageTileToBgra32(
                        pdfPath.wstring(), 0, res.pdfZoom800RequestedW, tileNorm, img800, 1600, &err);
                } else {
                    (void)DocStudio::WinRtPdfRenderer::RenderPageToBgra32(
                        pdfPath.wstring(), 0, res.pdfZoom800RequestedW, 0,
                        DocStudio::NormalizedCropRect{}, img800, nullptr, &err);
                }
                const auto tZ1 = QpcNow();
                res.pdfZoom800RenderMs = QpcDeltaMs(tZ0, tZ1);
                res.pdfZoom800ActualW = img800.width;
                res.pdfZoom800ActualH = img800.height;

                const ProcessMemMb memAfter = QueryProcessMemoryMb(GetCurrentProcess());
                res.pdfPrivateRamMb = memAfter.privateUsageMb;
                res.pdfRamDeltaMb = (std::max)(0.0, memAfter.privateUsageMb - memBefore.privateUsageMb);
                DocStudio::PdfiumEngine::ClearDocumentCache();
                DocStudio::WinRtPdfRenderer::ClearOpenDocumentCache();
            }
            (void)generatedTemp;
        }
    }

    // -------------------------------------------------------------------------
    // 3. Large Infinite Canvas (50,000 objects): Quadtree query + Viewport render
    // -------------------------------------------------------------------------
    {
        DocStudio::DocumentModel bigDoc;
        bigDoc.ResetToBlank(DocStudio::DocumentMode::InfiniteCanvas);
        const int count = quickMode ? 20000 : 50000;
        res.canvasObjectCount = count;
        for (int i = 0; i < count; ++i) {
            DocStudio::AnnotationObject obj{};
            obj.kind = DocStudio::ObjectKind::Shape;
            obj.shapeKind = DocStudio::ShapeKind::Rectangle;
            const int gx = i % 250;
            const int gy = i / 250;
            obj.bounds = { -25000.0 + gx * 200.0, -25000.0 + gy * 200.0, 48.0, 32.0 };
            obj.strokeColor = DocStudio::DocColor::RGBA(37, 99, 235, 255);
            bigDoc.AddCanvasObject(std::move(obj));
        }

        const DocStudio::DocRect q{ -600.0, -400.0, 1280.0, 720.0 };
        const int qIters = 100;
        const auto tQ0 = QpcNow();
        std::size_t hitsAcc = 0;
        for (int k = 0; k < qIters; ++k) {
            hitsAcc += bigDoc.QueryCanvasRect(q).size();
        }
        const auto tQ1 = QpcNow();
        (void)hitsAcc;
        res.canvasQuadtreeQueryUs = QpcDeltaUs(tQ0, tQ1) / static_cast<double>(qIters);

        DocStudio::D2DRenderer ren;
        DocStudio::Camera2D cam{};
        cam.panX = -600.0;
        cam.panY = -400.0;
        cam.zoom = 1.0;
        DocStudio::RasterImageBgra32 frame;
        const auto tV0 = QpcNow();
        (void)ren.RenderHwndViewportToOffscreen(bigDoc, cam, 1280, 720, nullptr, frame, nullptr);
        const auto tV1 = QpcNow();
        res.canvasViewportRenderMs = QpcDeltaMs(tV0, tV1);
    }

    res.notes = "GPU idle frame count requires PresentMon (not bundled); CPU/RAM measured via Win32 GetProcessTimes + GetProcessMemoryInfo.";
    return res;
}

} // namespace CuadernuBench
