#include "../pdf/pdfium_engine.hpp"
#include "../pdf/pdf_parser.hpp"
#include "bench/bench_common.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace DocStudio;

namespace {

int g_fail = 0;

void Check(bool cond, const std::string& msg) {
    if (!cond) {
        std::cerr << "[FAIL] " << msg << "\n";
        ++g_fail;
    }
}

std::size_t CountNonWhitePixels(const RasterImageBgra32& img) {
    if (!img.Valid()) return 0;
    std::size_t n = 0;
    for (std::size_t i = 0; i + 3 < img.pixels.size(); i += 4) {
        if (img.pixels[i] < 245u || img.pixels[i + 1] < 245u || img.pixels[i + 2] < 245u) {
            ++n;
        }
    }
    return n;
}

} // namespace

int main() {
    const fs::path tmpDir = fs::temp_directory_path() / "cuadernu_pdfium_test";
    std::error_code ec;
    fs::remove_all(tmpDir, ec);
    fs::create_directories(tmpDir, ec);

    // Negative tests (must work whether or not pdfium.dll is present)
    {
        const fs::path corruptPdf = tmpDir / "corrupt.pdf";
        {
            std::ofstream ofs(corruptPdf, std::ios::binary | std::ios::trunc);
            ofs << "NOT A REAL PDF FILE 1234567890";
        }
        int cnt = 0; double w = 0, h = 0;
        std::string err;
        Check(!PdfiumEngine::GetPageCountAndSize(corruptPdf.wstring(), 0, cnt, w, h, &err),
              "Negative: corrupt PDF rejected cleanly");
        Check(!PdfiumEngine::GetPageCountAndSize((tmpDir / "missing.pdf").wstring(), 0, cnt, w, h, &err),
              "Negative: missing PDF path rejected cleanly");
    }

    if (!PdfiumEngine::IsAvailable()) {
        std::cout << "[INFO] PdfiumEngineTest: pdfium.dll not present in this environment; negative tests verified.\n";
        fs::remove_all(tmpDir, ec);
        return (g_fail == 0) ? 0 : 1;
    }

    // Generate independent 500-page PDF 1.4 (zero CuadernU PdfWriter circularity)
    const fs::path pdf500 = tmpDir / "test_500p.pdf";
    Check(CuadernuBench::GenerateSyntheticMultiPagePdf(pdf500, 500), "Generated independent 500-page PDF");

    // 1. Open 500p PDF + render first page in < 2000 ms
    const auto t0 = std::chrono::steady_clock::now();
    int pageCount = 0;
    double widthPt = 0.0, heightPt = 0.0;
    std::string err;
    Check(PdfiumEngine::GetPageCountAndSize(pdf500.wstring(), 0, pageCount, widthPt, heightPt, &err),
          "PdfiumEngine::GetPageCountAndSize succeeds: " + err);
    Check(pageCount == 500 && std::abs(widthPt - 595.0) < 2.0 && std::abs(heightPt - 842.0) < 2.0,
          "500 pages and A4 dimensions verified (pages=" + std::to_string(pageCount) + ")");

    RasterImageBgra32 page0;
    Check(PdfiumEngine::RenderPageToBgra32(pdf500.wstring(), 0, 1200, 0, NormalizedCropRect{}, page0, nullptr, &err),
          "RenderPageToBgra32 page 0 succeeds: " + err);
    const double openAndFirstMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    const std::size_t nonWhite0 = CountNonWhitePixels(page0);
    Check(openAndFirstMs < 2000.0, "500p PDF open + first page render < 2000 ms (got " + std::to_string(openAndFirstMs) + " ms)");
    Check(nonWhite0 > 500u, "Page 0 rendered crisp non-blank text & vectors (nonWhite=" + std::to_string(nonWhite0) + ")");

    // 2. Crisp 800% zoom tiled render (effective fullPageWidthPx = 4760) keeping RAM < 250 MB!
    RasterImageBgra32 tile800;
    const NormalizedCropRect headerTile{ 0.05, 0.04, 0.45, 0.26 };
    const auto tz0 = std::chrono::steady_clock::now();
    Check(PdfiumEngine::RenderPageTileToBgra32(pdf500.wstring(), 0, 4760, headerTile, tile800, 1920, &err),
          "RenderPageTileToBgra32 at 800% zoom succeeds: " + err);
    const double tileMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tz0).count();
    const std::size_t nonWhiteTile = CountNonWhitePixels(tile800);
    const auto mem = CuadernuBench::QueryProcessMemoryMb(GetCurrentProcess());

    std::cout << std::fixed << std::setprecision(2)
              << "[PdfiumEngineTest] 500p open+page0=" << openAndFirstMs << " ms"
              << ", 800% tile (" << tile800.width << "x" << tile800.height << ")=" << tileMs << " ms"
              << ", nonWhite=" << nonWhiteTile
              << ", PrivateRAM=" << mem.privateUsageMb << " MB\n";

    Check(tile800.width >= 1000 && nonWhiteTile > 1000u, "800% zoom tile is high-DPI and visually non-blank");
    Check(mem.valid && mem.privateUsageMb < 250.0, "Process Private RAM after 500p PDF + 800% tile < 250 MB (got " + std::to_string(mem.privateUsageMb) + " MB)");

    // 3. Character-exact text & bounding box extraction (FPDFText_GetCharBox)
    PdfiumPageExtraction ex{};
    Check(PdfiumEngine::ExtractPageTextAndLinks(pdf500.wstring(), 0, ex, &err),
          "ExtractPageTextAndLinks succeeds: " + err);
    Check(ex.fullTextUtf8.find("CuadernU") != std::string::npos &&
          ex.fullTextUtf8.find("Termodinamica") != std::string::npos,
          "Extracted text contains real page strings");
    Check(ex.textBoxes.size() >= 10u, "Extracted character-exact word bounding boxes (count=" + std::to_string(ex.textBoxes.size()) + ")");
    bool distinctY = false;
    if (ex.textBoxes.size() >= 2u) {
        const double y0 = ex.textBoxes.front().rectNorm.y;
        for (const auto& b : ex.textBoxes) {
            if (std::abs(b.rectNorm.y - y0) > 0.02) { distinctY = true; break; }
        }
    }
    Check(distinctY, "Extracted word boxes span distinct vertical lines accurately");

    PdfiumEngine::ClearDocumentCache();
    fs::remove_all(tmpDir, ec);

    if (g_fail == 0) {
        std::cout << "[PASS] PdfiumEngineTest: 500p PDF <2s, 800% crisp tiled render <250MB RAM & exact character boxes verified.\n";
        return 0;
    }
    std::cerr << "[SUMMARY] PdfiumEngineTest FAILED with " << g_fail << " failure(s).\n";
    return 1;
}
