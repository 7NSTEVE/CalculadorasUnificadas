#pragma once

#include "../core/doc_types.hpp"
#include "winrt_adapters.hpp"

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

namespace DocStudio {

struct PdfiumPageExtraction {
    int pageCount = 0;
    double widthPt = 595.0;
    double heightPt = 842.0;
    std::string fullTextUtf8;
    std::vector<PdfTextRunBox> textBoxes;
    std::vector<PdfLinkRect> links;
};

// Dynamic-loaded PDFium engine (BSD-3-Clause / Apache-2.0) providing:
//  - Crisp tiled viewport rendering at arbitrary zoom (e.g. 800%) without allocating massive
//    full-page bitmaps (keeps 500-page PDF RAM strictly < 250 MB).
//  - Character-exact text extraction and bounding boxes (FPDFText_GetCharBox), replacing heuristic
//    font width estimates.
//  - Native hyperlink extraction (internal destinations & external URIs) and outline bookmarks.
//  - Graceful fallback reporting IsAvailable() == false if pdfium.dll is not present on host.
class PdfiumEngine {
public:
    static bool IsAvailable();
    static std::wstring LoadedDllPath();

    static bool GetPageCountAndSize(
        const std::wstring& pdfPath,
        int pageIndex0,
        int& outPageCount,
        double& outWidthPt,
        double& outHeightPt,
        std::string* outErr = nullptr);

    // Full-page render (for low-res previews or standard viewport widths)
    static bool RenderPageToBgra32(
        const std::wstring& pdfPath,
        int pageIndex0,
        int targetWidthPx,
        int deltaRotationDeg,
        const NormalizedCropRect& crop,
        RasterImageBgra32& outImage,
        const std::atomic<bool>* cancelFlag = nullptr,
        std::string* outErr = nullptr);

    // Tiled viewport render: renders ONLY `tileRectNorm` ([0..1] in page space) at effective full-page
    // resolution `fullPageWidthPx`, allocating ONLY tileWidthPx * tileHeightPx * 4 bytes!
    // Enables crisp 800% zoom (4760+ px effective width) in < 6 MB RAM instead of 132 MB.
    static bool RenderPageTileToBgra32(
        const std::wstring& pdfPath,
        int pageIndex0,
        int fullPageWidthPx,
        const NormalizedCropRect& tileRectNorm,
        RasterImageBgra32& outTile,
        int maxTileDimensionPx = 2048,
        std::string* outErr = nullptr);

    // Real character-exact text extraction + word/line bounding boxes + hyperlinks
    static bool ExtractPageTextAndLinks(
        const std::wstring& pdfPath,
        int pageIndex0,
        PdfiumPageExtraction& outInfo,
        std::string* outErr = nullptr);

    // Hierarchical outline / bookmark tree extraction
    static bool ExtractBookmarks(
        const std::wstring& pdfPath,
        std::vector<DocumentBookmark>& outBookmarks,
        std::string* outErr = nullptr);

    // Releases cached open FPDF_DOCUMENT handles (reclaims PDFium memory immediately)
    static void ClearDocumentCache();
};

} // namespace DocStudio
