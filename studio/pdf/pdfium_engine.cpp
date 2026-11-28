#include "pdfium_engine.hpp"
#include "../core/utf_conv.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <list>
#include <mutex>
#include <unordered_map>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace DocStudio {

namespace {

// Minimal exact C ABI declarations for PDFium (BSD-3-Clause / Apache-2.0)
using FPDF_DOCUMENT = void*;
using FPDF_PAGE = void*;
using FPDF_BITMAP = void*;
using FPDF_TEXTPAGE = void*;
using FPDF_LINK = void*;
using FPDF_DEST = void*;
using FPDF_ACTION = void*;
using FPDF_BOOKMARK = void*;
using FPDF_BOOL = int;

struct FS_RECTF {
    float left;
    float top;
    float right;
    float bottom;
};

struct FS_MATRIX {
    float a;
    float b;
    float c;
    float d;
    float e;
    float f;
};

constexpr int kFpdfBitmapBgra = 4;
constexpr int kFpdfAnnot = 0x01;
constexpr int kFpdfLcdText = 0x02;
constexpr unsigned long kPdfActionGoto = 1;
constexpr unsigned long kPdfActionUri = 3;

struct PdfiumDynApi {
    bool available = false;
    std::wstring dllPath;
    std::mutex apiMtx; // PDFium is NOT internally thread-safe: serialize all FPDF_* calls cleanly!

#ifdef _WIN32
    HMODULE hDll = nullptr;
#endif
    void(*InitLibrary)() = nullptr;
    void(*DestroyLibrary)() = nullptr;
    FPDF_DOCUMENT(*LoadDocument)(const char*, const char*) = nullptr;
    FPDF_DOCUMENT(*LoadMemDocument)(const void*, int, const char*) = nullptr;
    void(*CloseDocument)(FPDF_DOCUMENT) = nullptr;
    int(*GetPageCount)(FPDF_DOCUMENT) = nullptr;
    FPDF_PAGE(*LoadPage)(FPDF_DOCUMENT, int) = nullptr;
    void(*ClosePage)(FPDF_PAGE) = nullptr;
    float(*GetPageWidthF)(FPDF_PAGE) = nullptr;
    float(*GetPageHeightF)(FPDF_PAGE) = nullptr;
    FPDF_BITMAP(*BitmapCreateEx)(int, int, int, void*, int) = nullptr;
    void(*BitmapDestroy)(FPDF_BITMAP) = nullptr;
    void(*BitmapFillRect)(FPDF_BITMAP, int, int, int, int, unsigned long) = nullptr;
    void(*RenderPageBitmap)(FPDF_BITMAP, FPDF_PAGE, int, int, int, int, int, int) = nullptr;
    void(*RenderPageBitmapWithMatrix)(FPDF_BITMAP, FPDF_PAGE, const FS_MATRIX*, const FS_RECTF*, int) = nullptr;
    FPDF_TEXTPAGE(*TextLoadPage)(FPDF_PAGE) = nullptr;
    void(*TextClosePage)(FPDF_TEXTPAGE) = nullptr;
    int(*TextCountChars)(FPDF_TEXTPAGE) = nullptr;
    unsigned int(*TextGetUnicode)(FPDF_TEXTPAGE, int) = nullptr;
    FPDF_BOOL(*TextGetCharBox)(FPDF_TEXTPAGE, int, double*, double*, double*, double*) = nullptr;
    FPDF_BOOL(*LinkEnumerate)(FPDF_PAGE, int*, FPDF_LINK*) = nullptr;
    FPDF_BOOL(*LinkGetAnnotRect)(FPDF_LINK, FS_RECTF*) = nullptr;
    FPDF_DEST(*LinkGetDest)(FPDF_DOCUMENT, FPDF_LINK) = nullptr;
    FPDF_ACTION(*LinkGetAction)(FPDF_LINK) = nullptr;
    unsigned long(*ActionGetType)(FPDF_ACTION) = nullptr;
    FPDF_DEST(*ActionGetDest)(FPDF_DOCUMENT, FPDF_ACTION) = nullptr;
    unsigned long(*ActionGetUriPath)(FPDF_DOCUMENT, FPDF_ACTION, void*, unsigned long) = nullptr;
    int(*DestGetDestPageIndex)(FPDF_DOCUMENT, FPDF_DEST) = nullptr;
    FPDF_BOOKMARK(*BookmarkGetFirstChild)(FPDF_DOCUMENT, FPDF_BOOKMARK) = nullptr;
    FPDF_BOOKMARK(*BookmarkGetNextSibling)(FPDF_DOCUMENT, FPDF_BOOKMARK) = nullptr;
    unsigned long(*BookmarkGetTitle)(FPDF_BOOKMARK, void*, unsigned long) = nullptr;
    FPDF_DEST(*BookmarkGetDest)(FPDF_DOCUMENT, FPDF_BOOKMARK) = nullptr;

    struct CachedDoc {
        std::wstring path;
        FPDF_DOCUMENT doc = nullptr;
        int pageCount = 0;
    };
    std::list<CachedDoc> openDocs; // Bounded LRU of max 4 open PDFs to keep RAM tight

    static PdfiumDynApi& Instance() {
        static PdfiumDynApi inst;
        return inst;
    }

    FPDF_DOCUMENT AcquireDocLocked(const std::wstring& path, int* outPageCount = nullptr, std::string* outErr = nullptr) {
        for (auto it = openDocs.begin(); it != openDocs.end(); ++it) {
            if (it->path == path && it->doc != nullptr) {
                openDocs.splice(openDocs.begin(), openDocs, it);
                if (outPageCount) *outPageCount = it->pageCount;
                return it->doc;
            }
        }
        const std::string utf8Path = WideToUtf8(path);
        FPDF_DOCUMENT doc = LoadDocument(utf8Path.c_str(), nullptr);
        if (!doc) {
            if (outErr) *outErr = "PDFium no pudo abrir el documento: " + utf8Path;
            return nullptr;
        }
        const int count = GetPageCount(doc);
        if (count <= 0) {
            CloseDocument(doc);
            if (outErr) *outErr = "Documento PDF sin paginas validas.";
            return nullptr;
        }
        openDocs.push_front({ path, doc, count });
        while (openDocs.size() > 4u) {
            if (openDocs.back().doc) CloseDocument(openDocs.back().doc);
            openDocs.pop_back();
        }
        if (outPageCount) *outPageCount = count;
        return doc;
    }

    void ClearCacheLocked() {
        for (auto& c : openDocs) {
            if (c.doc && CloseDocument) CloseDocument(c.doc);
        }
        openDocs.clear();
    }

private:
    PdfiumDynApi() {
#ifdef _WIN32
        std::vector<std::wstring> candidates;
        wchar_t exeBuf[MAX_PATH]{};
        if (GetModuleFileNameW(nullptr, exeBuf, MAX_PATH) > 0) {
            const std::filesystem::path exeDir = std::filesystem::path(exeBuf).parent_path();
            candidates.push_back((exeDir / L"pdfium.dll").wstring());
            candidates.push_back((exeDir.parent_path() / L"pdfium.dll").wstring());
        }
        candidates.push_back(L"pdfium.dll");
        candidates.push_back(L"D:\\DevTools\\Python311\\Lib\\site-packages\\pypdfium2_raw\\pdfium.dll");

        for (const auto& cand : candidates) {
            HMODULE m = LoadLibraryW(cand.c_str());
            if (m) {
                hDll = m;
                wchar_t modPath[MAX_PATH]{};
                if (GetModuleFileNameW(m, modPath, MAX_PATH) > 0) dllPath = modPath;
                else dllPath = cand;
                break;
            }
        }
        if (!hDll) return;

        auto sym = [&]<typename Fn>(const char* name, Fn& out) {
            out = reinterpret_cast<Fn>(GetProcAddress(hDll, name));
        };
        sym("FPDF_InitLibrary", InitLibrary);
        sym("FPDF_DestroyLibrary", DestroyLibrary);
        sym("FPDF_LoadDocument", LoadDocument);
        sym("FPDF_LoadMemDocument", LoadMemDocument);
        sym("FPDF_CloseDocument", CloseDocument);
        sym("FPDF_GetPageCount", GetPageCount);
        sym("FPDF_LoadPage", LoadPage);
        sym("FPDF_ClosePage", ClosePage);
        sym("FPDF_GetPageWidthF", GetPageWidthF);
        sym("FPDF_GetPageHeightF", GetPageHeightF);
        sym("FPDFBitmap_CreateEx", BitmapCreateEx);
        sym("FPDFBitmap_Destroy", BitmapDestroy);
        sym("FPDFBitmap_FillRect", BitmapFillRect);
        sym("FPDF_RenderPageBitmap", RenderPageBitmap);
        sym("FPDF_RenderPageBitmapWithMatrix", RenderPageBitmapWithMatrix);
        sym("FPDFText_LoadPage", TextLoadPage);
        sym("FPDFText_ClosePage", TextClosePage);
        sym("FPDFText_CountChars", TextCountChars);
        sym("FPDFText_GetUnicode", TextGetUnicode);
        sym("FPDFText_GetCharBox", TextGetCharBox);
        sym("FPDFLink_Enumerate", LinkEnumerate);
        sym("FPDFLink_GetAnnotRect", LinkGetAnnotRect);
        sym("FPDFLink_GetDest", LinkGetDest);
        sym("FPDFLink_GetAction", LinkGetAction);
        sym("FPDFAction_GetType", ActionGetType);
        sym("FPDFAction_GetDest", ActionGetDest);
        sym("FPDFAction_GetURIPath", ActionGetUriPath);
        sym("FPDFDest_GetDestPageIndex", DestGetDestPageIndex);
        sym("FPDFBookmark_GetFirstChild", BookmarkGetFirstChild);
        sym("FPDFBookmark_GetNextSibling", BookmarkGetNextSibling);
        sym("FPDFBookmark_GetTitle", BookmarkGetTitle);
        sym("FPDFBookmark_GetDest", BookmarkGetDest);

        if (InitLibrary && LoadDocument && CloseDocument && GetPageCount &&
            LoadPage && ClosePage && GetPageWidthF && GetPageHeightF &&
            BitmapCreateEx && BitmapDestroy && BitmapFillRect && RenderPageBitmap)
        {
            InitLibrary();
            available = true;
        }
#endif
    }

    ~PdfiumDynApi() {
        ClearCacheLocked();
        // Intentionally do not FreeLibrary during CRT teardown to avoid static-destructor order crashes
    }
};

void AppendUtf8Codepoint(std::string& out, std::uint32_t cp) {
    if (cp == 0) return;
    if (cp < 0x80u) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800u) {
        out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp < 0x10000u) {
        out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0x10FFFFu) {
        out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    }
}

void WalkBookmarksRecursive(
    PdfiumDynApi& api,
    FPDF_DOCUMENT doc,
    FPDF_BOOKMARK parent,
    int level,
    std::uint64_t& nextId,
    std::vector<DocumentBookmark>& out,
    int maxDepth = 8)
{
    if (level > maxDepth || !api.BookmarkGetFirstChild || !api.BookmarkGetNextSibling) return;
    FPDF_BOOKMARK bm = api.BookmarkGetFirstChild(doc, parent);
    int guard = 0;
    while (bm && guard++ < 2000) {
        DocumentBookmark item{};
        item.id = ++nextId;
        item.level = level;
        if (api.BookmarkGetTitle) {
            const unsigned long bytesNeeded = api.BookmarkGetTitle(bm, nullptr, 0);
            if (bytesNeeded >= 2 && bytesNeeded <= 4096) {
                std::vector<wchar_t> buf(bytesNeeded / 2 + 1, L'\0');
                api.BookmarkGetTitle(bm, buf.data(), bytesNeeded);
                item.titleUtf8 = WideToUtf8(std::wstring(buf.data()));
            }
        }
        if (api.BookmarkGetDest && api.DestGetDestPageIndex) {
            FPDF_DEST dest = api.BookmarkGetDest(doc, bm);
            if (dest) {
                const int idx = api.DestGetDestPageIndex(doc, dest);
                if (idx >= 0) item.pageIndex = static_cast<std::size_t>(idx);
            }
        }
        if (!item.titleUtf8.empty()) {
            out.push_back(std::move(item));
        }
        WalkBookmarksRecursive(api, doc, bm, level + 1, nextId, out, maxDepth);
        bm = api.BookmarkGetNextSibling(doc, bm);
    }
}

} // namespace

bool PdfiumEngine::IsAvailable() {
    return PdfiumDynApi::Instance().available;
}

std::wstring PdfiumEngine::LoadedDllPath() {
    return PdfiumDynApi::Instance().dllPath;
}

bool PdfiumEngine::GetPageCountAndSize(
    const std::wstring& pdfPath,
    int pageIndex0,
    int& outPageCount,
    double& outWidthPt,
    double& outHeightPt,
    std::string* outErr)
{
    auto& api = PdfiumDynApi::Instance();
    if (!api.available) {
        if (outErr) *outErr = "PDFium no disponible.";
        return false;
    }
    std::lock_guard<std::mutex> lk(api.apiMtx);
    int count = 0;
    FPDF_DOCUMENT doc = api.AcquireDocLocked(pdfPath, &count, outErr);
    if (!doc) return false;
    outPageCount = count;
    const int idx = std::clamp(pageIndex0, 0, count - 1);
    FPDF_PAGE page = api.LoadPage(doc, idx);
    if (!page) {
        if (outErr) *outErr = "PDFium no pudo cargar la pagina.";
        return false;
    }
    outWidthPt = static_cast<double>(api.GetPageWidthF(page));
    outHeightPt = static_cast<double>(api.GetPageHeightF(page));
    api.ClosePage(page);
    return outWidthPt > 0.0 && outHeightPt > 0.0;
}

bool PdfiumEngine::RenderPageToBgra32(
    const std::wstring& pdfPath,
    int pageIndex0,
    int targetWidthPx,
    int deltaRotationDeg,
    const NormalizedCropRect& crop,
    RasterImageBgra32& outImage,
    const std::atomic<bool>* cancelFlag,
    std::string* outErr)
{
    if (cancelFlag && cancelFlag->load(std::memory_order_acquire)) return false;
    auto& api = PdfiumDynApi::Instance();
    if (!api.available) {
        if (outErr) *outErr = "PDFium no disponible.";
        return false;
    }
    std::lock_guard<std::mutex> lk(api.apiMtx);
    int count = 0;
    FPDF_DOCUMENT doc = api.AcquireDocLocked(pdfPath, &count, outErr);
    if (!doc) return false;
    if (pageIndex0 < 0 || pageIndex0 >= count) {
        if (outErr) *outErr = "Indice de pagina fuera de rango.";
        return false;
    }
    FPDF_PAGE page = api.LoadPage(doc, pageIndex0);
    if (!page) {
        if (outErr) *outErr = "No se pudo cargar pagina PDFium.";
        return false;
    }

    const double pageW = (std::max)(1.0, static_cast<double>(api.GetPageWidthF(page)));
    const double pageH = (std::max)(1.0, static_cast<double>(api.GetPageHeightF(page)));
    const int rotSteps = (((deltaRotationDeg / 90) % 4) + 4) % 4;
    const bool swapped = (rotSteps == 1 || rotSteps == 3);
    const double effW = swapped ? pageH : pageW;
    const double effH = swapped ? pageW : pageH;

    NormalizedCropRect c = crop;
    c.Clamp();
    const double cropFracW = (std::max)(0.05, c.right - c.left);
    const double cropFracH = (std::max)(0.05, c.bottom - c.top);

    const int wPx = std::clamp(targetWidthPx, 16, 4096);
    const int hPx = std::clamp(static_cast<int>(std::lround(wPx * (effH * cropFracH) / (effW * cropFracW))), 16, 4096);

    outImage.width = wPx;
    outImage.height = hPx;
    outImage.pixels.assign(static_cast<std::size_t>(wPx) * static_cast<std::size_t>(hPx) * 4u, 0xFFu);

    FPDF_BITMAP bmp = api.BitmapCreateEx(wPx, hPx, kFpdfBitmapBgra, outImage.pixels.data(), wPx * 4);
    if (!bmp) {
        api.ClosePage(page);
        if (outErr) *outErr = "FPDFBitmap_CreateEx fallo.";
        return false;
    }
    api.BitmapFillRect(bmp, 0, 0, wPx, hPx, 0xFFFFFFFFul);

    const int fullW = static_cast<int>(std::lround(static_cast<double>(wPx) / cropFracW));
    const int fullH = static_cast<int>(std::lround(static_cast<double>(hPx) / cropFracH));
    const int startX = -static_cast<int>(std::lround(c.left * static_cast<double>(fullW)));
    const int startY = -static_cast<int>(std::lround(c.top * static_cast<double>(fullH)));

    api.RenderPageBitmap(bmp, page, startX, startY, fullW, fullH, rotSteps, kFpdfAnnot | kFpdfLcdText);
    api.BitmapDestroy(bmp);
    api.ClosePage(page);
    return outImage.Valid();
}

bool PdfiumEngine::RenderPageTileToBgra32(
    const std::wstring& pdfPath,
    int pageIndex0,
    int fullPageWidthPx,
    const NormalizedCropRect& tileRectNorm,
    RasterImageBgra32& outTile,
    int maxTileDimensionPx,
    std::string* outErr)
{
    auto& api = PdfiumDynApi::Instance();
    if (!api.available) {
        if (outErr) *outErr = "PDFium no disponible.";
        return false;
    }
    std::lock_guard<std::mutex> lk(api.apiMtx);
    int count = 0;
    FPDF_DOCUMENT doc = api.AcquireDocLocked(pdfPath, &count, outErr);
    if (!doc || pageIndex0 < 0 || pageIndex0 >= count) return false;

    FPDF_PAGE page = api.LoadPage(doc, pageIndex0);
    if (!page) return false;

    const double pageW = (std::max)(1.0, static_cast<double>(api.GetPageWidthF(page)));
    const double pageH = (std::max)(1.0, static_cast<double>(api.GetPageHeightF(page)));

    NormalizedCropRect tr = tileRectNorm;
    tr.left = std::clamp(tr.left, 0.0, 0.99);
    tr.top = std::clamp(tr.top, 0.0, 0.99);
    tr.right = std::clamp(tr.right, tr.left + 0.005, 1.0);
    tr.bottom = std::clamp(tr.bottom, tr.top + 0.005, 1.0);

    const double fullW = static_cast<double>((std::max)(32, fullPageWidthPx));
    const double fullH = fullW * (pageH / pageW);
    double tileW = fullW * (tr.right - tr.left);
    double tileH = fullH * (tr.bottom - tr.top);

    const int maxDim = std::clamp(maxTileDimensionPx, 64, 2048);
    if (tileW > maxDim || tileH > maxDim) {
        const double scale = static_cast<double>(maxDim) / (std::max)(tileW, tileH);
        tileW *= scale;
        tileH *= scale;
    }
    const int wPx = std::clamp(static_cast<int>(std::lround(tileW)), 16, maxDim);
    const int hPx = std::clamp(static_cast<int>(std::lround(tileH)), 16, maxDim);

    outTile.width = wPx;
    outTile.height = hPx;
    outTile.pixels.assign(static_cast<std::size_t>(wPx) * static_cast<std::size_t>(hPx) * 4u, 0xFFu);

    FPDF_BITMAP bmp = api.BitmapCreateEx(wPx, hPx, kFpdfBitmapBgra, outTile.pixels.data(), wPx * 4);
    if (!bmp) {
        api.ClosePage(page);
        return false;
    }
    api.BitmapFillRect(bmp, 0, 0, wPx, hPx, 0xFFFFFFFFul);

    const int effectiveFullW = static_cast<int>(std::lround(static_cast<double>(wPx) / (tr.right - tr.left)));
    const int effectiveFullH = static_cast<int>(std::lround(static_cast<double>(hPx) / (tr.bottom - tr.top)));
    const int startX = -static_cast<int>(std::lround(tr.left * static_cast<double>(effectiveFullW)));
    const int startY = -static_cast<int>(std::lround(tr.top * static_cast<double>(effectiveFullH)));

    api.RenderPageBitmap(bmp, page, startX, startY, effectiveFullW, effectiveFullH, 0, kFpdfAnnot | kFpdfLcdText);
    api.BitmapDestroy(bmp);
    api.ClosePage(page);
    return outTile.Valid();
}

bool PdfiumEngine::ExtractPageTextAndLinks(
    const std::wstring& pdfPath,
    int pageIndex0,
    PdfiumPageExtraction& outInfo,
    std::string* outErr)
{
    outInfo = {};
    auto& api = PdfiumDynApi::Instance();
    if (!api.available) {
        if (outErr) *outErr = "PDFium no disponible.";
        return false;
    }
    std::lock_guard<std::mutex> lk(api.apiMtx);
    int count = 0;
    FPDF_DOCUMENT doc = api.AcquireDocLocked(pdfPath, &count, outErr);
    if (!doc || pageIndex0 < 0 || pageIndex0 >= count) return false;
    outInfo.pageCount = count;

    FPDF_PAGE page = api.LoadPage(doc, pageIndex0);
    if (!page) return false;
    outInfo.widthPt = static_cast<double>(api.GetPageWidthF(page));
    outInfo.heightPt = static_cast<double>(api.GetPageHeightF(page));
    const double invW = (outInfo.widthPt > 1e-6) ? (1.0 / outInfo.widthPt) : 1.0;
    const double invH = (outInfo.heightPt > 1e-6) ? (1.0 / outInfo.heightPt) : 1.0;

    // 1. Character-exact text + word bounding boxes via FPDFText_GetCharBox
    if (api.TextLoadPage && api.TextClosePage && api.TextCountChars && api.TextGetUnicode && api.TextGetCharBox) {
        FPDF_TEXTPAGE tp = api.TextLoadPage(page);
        if (tp) {
            const int nChars = api.TextCountChars(tp);
            std::string curWord;
            bool hasWordBox = false;
            double wL = 1e18, wR = -1e18, wB = 1e18, wT = -1e18;

            auto flushWord = [&]() {
                if (!curWord.empty() && hasWordBox && wR > wL && wT > wB) {
                    PdfTextRunBox box{};
                    box.textUtf8 = curWord;
                    // PDF coordinates are bottom-left origin -> normalize to top-left [0..1]
                    const double nx = std::clamp(wL * invW, 0.0, 1.0);
                    const double ny = std::clamp((outInfo.heightPt - wT) * invH, 0.0, 1.0);
                    const double nw = std::clamp((wR - wL) * invW, 0.001, 1.0 - nx);
                    const double nh = std::clamp((wT - wB) * invH, 0.001, 1.0 - ny);
                    box.rectNorm = { nx, ny, nw, nh };
                    outInfo.textBoxes.push_back(std::move(box));
                }
                curWord.clear();
                hasWordBox = false;
                wL = 1e18; wR = -1e18; wB = 1e18; wT = -1e18;
            };

            for (int i = 0; i < nChars; ++i) {
                const unsigned int cp = api.TextGetUnicode(tp, i);
                if (cp == 0) continue;
                AppendUtf8Codepoint(outInfo.fullTextUtf8, cp);
                const bool isSpace = (cp == ' ' || cp == '\t' || cp == '\r' || cp == '\n');
                if (isSpace) {
                    flushWord();
                    continue;
                }
                double l = 0, r = 0, b = 0, t = 0;
                if (api.TextGetCharBox(tp, i, &l, &r, &b, &t)) {
                    wL = (std::min)(wL, l);
                    wR = (std::max)(wR, r);
                    wB = (std::min)(wB, b);
                    wT = (std::max)(wT, t);
                    hasWordBox = true;
                }
                AppendUtf8Codepoint(curWord, cp);
            }
            flushWord();
            api.TextClosePage(tp);
        }
    }

    // 2. Real hyperlinks (internal page jumps + external URIs)
    if (api.LinkEnumerate && api.LinkGetAnnotRect) {
        int startPos = 0;
        FPDF_LINK lnk = nullptr;
        int guard = 0;
        while (api.LinkEnumerate(page, &startPos, &lnk) && lnk && guard++ < 2000) {
            FS_RECTF ar{};
            if (!api.LinkGetAnnotRect(lnk, &ar)) continue;
            PdfLinkRect lr{};
            const double nx = std::clamp(static_cast<double>(ar.left) * invW, 0.0, 1.0);
            const double ny = std::clamp((outInfo.heightPt - static_cast<double>(ar.top)) * invH, 0.0, 1.0);
            const double nw = std::clamp(static_cast<double>(ar.right - ar.left) * invW, 0.0, 1.0 - nx);
            const double nh = std::clamp(static_cast<double>(ar.top - ar.bottom) * invH, 0.0, 1.0 - ny);
            lr.rectNorm = { nx, ny, nw, nh };

            if (api.LinkGetDest && api.DestGetDestPageIndex) {
                FPDF_DEST dest = api.LinkGetDest(doc, lnk);
                if (dest) lr.targetPage0 = api.DestGetDestPageIndex(doc, dest);
            }
            if (api.LinkGetAction && api.ActionGetType) {
                FPDF_ACTION act = api.LinkGetAction(lnk);
                if (act) {
                    const unsigned long atype = api.ActionGetType(act);
                    if (atype == kPdfActionGoto && api.ActionGetDest && api.DestGetDestPageIndex) {
                        FPDF_DEST d = api.ActionGetDest(doc, act);
                        if (d) lr.targetPage0 = api.DestGetDestPageIndex(doc, d);
                    } else if (atype == kPdfActionUri && api.ActionGetUriPath) {
                        const unsigned long need = api.ActionGetUriPath(doc, act, nullptr, 0);
                        if (need > 1 && need <= 8192) {
                            std::string uri(need, '\0');
                            api.ActionGetUriPath(doc, act, uri.data(), need);
                            while (!uri.empty() && uri.back() == '\0') uri.pop_back();
                            lr.uriUtf8 = std::move(uri);
                        }
                    }
                }
            }
            if (lr.targetPage0 >= 0 || !lr.uriUtf8.empty()) {
                outInfo.links.push_back(std::move(lr));
            }
        }
    }

    api.ClosePage(page);
    return true;
}

bool PdfiumEngine::ExtractBookmarks(
    const std::wstring& pdfPath,
    std::vector<DocumentBookmark>& outBookmarks,
    std::string* outErr)
{
    outBookmarks.clear();
    auto& api = PdfiumDynApi::Instance();
    if (!api.available) {
        if (outErr) *outErr = "PDFium no disponible.";
        return false;
    }
    std::lock_guard<std::mutex> lk(api.apiMtx);
    FPDF_DOCUMENT doc = api.AcquireDocLocked(pdfPath, nullptr, outErr);
    if (!doc) return false;
    std::uint64_t nextId = 0;
    WalkBookmarksRecursive(api, doc, nullptr, 0, nextId, outBookmarks);
    return true;
}

void PdfiumEngine::ClearDocumentCache() {
    auto& api = PdfiumDynApi::Instance();
    if (!api.available) return;
    std::lock_guard<std::mutex> lk(api.apiMtx);
    api.ClearCacheLocked();
}

} // namespace DocStudio
