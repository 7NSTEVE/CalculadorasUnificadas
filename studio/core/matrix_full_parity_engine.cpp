#include "matrix_full_parity_engine.hpp"
#include "ai_provider_vault.hpp"
#include "cudoc_storage.hpp"
#include "utf_conv.hpp"
#include "zip_container.hpp"
#include "../pdf/pdf_writer.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <set>
#include <sstream>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mmdeviceapi.h>
#include <spellcheck.h>
#endif

namespace DocStudio::ParityEngine {

namespace {

using json = nlohmann::json;

std::string ToLowerAscii(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string CollectDocumentPlainText(const DocumentModel& doc) {
    std::ostringstream oss;
    auto collectVec = [&](const std::vector<AnnotationObject>& objs) {
        for (const auto& o : objs) {
            if (!o.textUtf8.empty()) oss << o.textUtf8 << "\n";
            if (!o.formulaExprUtf8.empty()) oss << o.formulaExprUtf8 << "\n";
            if (!o.captionUtf8.empty()) oss << o.captionUtf8 << "\n";
        }
    };
    collectVec(doc.CanvasObjects());
    for (const auto& p : doc.Pages()) collectVec(p.objects);
    return oss.str();
}

} // namespace

// ============================================================================
// 2A. Notebook Custom Covers
// ============================================================================

RasterImageBgra32 RenderNotebookCoverPreview(const NotebookCoverSpec& cover, int widthPx, int heightPx) {
    RasterImageBgra32 img{};
    img.width = std::clamp(widthPx, 48, 1024);
    img.height = std::clamp(heightPx, 64, 1440);
    img.pixels.resize(static_cast<std::size_t>(img.width) * static_cast<std::size_t>(img.height) * 4u);

    const int spineW = (std::max)(12, img.width / 10);
    for (int y = 0; y < img.height; ++y) {
        for (int x = 0; x < img.width; ++x) {
            const std::size_t idx = (static_cast<std::size_t>(y) * static_cast<std::size_t>(img.width) + static_cast<std::size_t>(x)) * 4u;
            const bool isSpine = (x < spineW);
            const bool isLabelBand = (y >= img.height / 4 && y <= (img.height * 45) / 100 && x >= spineW + 14 && x <= img.width - 14);
            const DocColor col = isSpine
                ? DocColor::RGBA(
                    static_cast<std::uint8_t>(cover.primaryColor.r * 7 / 10),
                    static_cast<std::uint8_t>(cover.primaryColor.g * 7 / 10),
                    static_cast<std::uint8_t>(cover.primaryColor.b * 7 / 10), 255)
                : (isLabelBand ? cover.accentColor : cover.primaryColor);
            img.pixels[idx + 0] = col.b;
            img.pixels[idx + 1] = col.g;
            img.pixels[idx + 2] = col.r;
            img.pixels[idx + 3] = 255u;
        }
    }
    // Rasterize cover ink strokes (draw-on-cover support)
    for (const auto& st : cover.coverInkStrokes) {
        for (const auto& pt : st.inkPoints) {
            const int px = std::clamp(static_cast<int>(std::lround(pt.x)), 0, img.width - 1);
            const int py = std::clamp(static_cast<int>(std::lround(pt.y)), 0, img.height - 1);
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    const int nx = std::clamp(px + dx, 0, img.width - 1);
                    const int ny = std::clamp(py + dy, 0, img.height - 1);
                    const std::size_t idx = (static_cast<std::size_t>(ny) * static_cast<std::size_t>(img.width) + static_cast<std::size_t>(nx)) * 4u;
                    img.pixels[idx + 0] = st.strokeColor.b;
                    img.pixels[idx + 1] = st.strokeColor.g;
                    img.pixels[idx + 2] = st.strokeColor.r;
                    img.pixels[idx + 3] = 255u;
                }
            }
        }
    }
    return img;
}

// ============================================================================
// 2B. Page Reorder, Move, Merge, Duplicate & Editable Outline
// ============================================================================

bool ReorderDocumentPage(DocumentModel& doc, std::size_t fromIdx, std::size_t toIdx) {
    auto& pages = doc.MutablePages();
    if (fromIdx >= pages.size() || toIdx >= pages.size() || fromIdx == toIdx) return false;
    PageModel moved = std::move(pages[fromIdx]);
    pages.erase(pages.begin() + static_cast<std::ptrdiff_t>(fromIdx));
    pages.insert(pages.begin() + static_cast<std::ptrdiff_t>(toIdx), std::move(moved));
    doc.RebuildLayout();
    doc.SetDirty(true);
    doc.BumpRevision();
    return true;
}

bool MovePageBetweenDocuments(DocumentModel& srcDoc, std::size_t srcPageIdx, DocumentModel& dstDoc, std::size_t dstInsertIdx) {
    auto& srcPages = srcDoc.MutablePages();
    if (srcPageIdx >= srcPages.size()) return false;
    PageModel moved = std::move(srcPages[srcPageIdx]);
    moved.pageId = dstDoc.AllocatePageId();
    for (auto& o : moved.objects) {
        o.id = dstDoc.AllocateObjectId();
        o.zOrder = dstDoc.AllocateZOrder();
    }
    srcPages.erase(srcPages.begin() + static_cast<std::ptrdiff_t>(srcPageIdx));
    auto& dstPages = dstDoc.MutablePages();
    const std::size_t clampedDst = (std::min)(dstInsertIdx, dstPages.size());
    dstPages.insert(dstPages.begin() + static_cast<std::ptrdiff_t>(clampedDst), std::move(moved));
    srcDoc.RebuildLayout();
    dstDoc.RebuildLayout();
    srcDoc.SetDirty(true);
    dstDoc.SetDirty(true);
    return true;
}

bool MergeDocuments(DocumentModel& dstDoc, const DocumentModel& srcDoc) {
    for (const auto& sp : srcDoc.Pages()) {
        PageModel cp = sp;
        cp.pageId = dstDoc.AllocatePageId();
        for (auto& o : cp.objects) {
            o.id = dstDoc.AllocateObjectId();
            o.zOrder = dstDoc.AllocateZOrder();
        }
        dstDoc.MutablePages().push_back(std::move(cp));
    }
    for (const auto& co : srcDoc.CanvasObjects()) {
        AnnotationObject cp = co;
        cp.id = dstDoc.AllocateObjectId();
        cp.zOrder = dstDoc.AllocateZOrder();
        dstDoc.AddCanvasObject(std::move(cp));
    }
    dstDoc.RebuildLayout();
    dstDoc.SetDirty(true);
    dstDoc.BumpRevision();
    return true;
}

DocumentModel DuplicateDocumentDeep(const DocumentModel& srcDoc, const std::string& newTitleUtf8) {
    std::vector<std::uint8_t> bytes;
    DocumentModel clone;
    if (CudocStorage::SerializeToBytes(srcDoc, bytes) && CudocStorage::DeserializeFromBytes(bytes.data(), bytes.size(), clone)) {
        if (!newTitleUtf8.empty()) clone.SetTitle(newTitleUtf8);
        return clone;
    }
    clone.ResetToBlank(srcDoc.Mode());
    clone.SetTitle(newTitleUtf8.empty() ? (srcDoc.Title() + " (copia)") : newTitleUtf8);
    MergeDocuments(clone, srcDoc);
    return clone;
}

bool UpsertEditableBookmarkOutline(DocumentModel& doc, const std::string& titleUtf8, std::size_t pageIdx0, int level) {
    if (titleUtf8.empty()) return false;
    doc.AddBookmark(titleUtf8, pageIdx0, 0.0, std::clamp(level, 0, 5));
    doc.SetDirty(true);
    return true;
}

bool RenameBookmarkOutline(DocumentModel& doc, std::size_t bookmarkIdx, const std::string& newTitleUtf8) {
    auto bms = doc.Bookmarks();
    if (bookmarkIdx >= bms.size() || newTitleUtf8.empty()) return false;
    bms[bookmarkIdx].titleUtf8 = newTitleUtf8;
    doc.SetBookmarks(std::move(bms));
    doc.SetDirty(true);
    return true;
}

// ============================================================================
// 2C. Handwritten Spellcheck (ES/EN Levenshtein)
// ============================================================================

int HandwritingSpellchecker::LevenshteinDistance(const std::string& a, const std::string& b) {
    const std::size_t m = a.size(), n = b.size();
    std::vector<int> prev(n + 1u), cur(n + 1u);
    for (std::size_t j = 0; j <= n; ++j) prev[j] = static_cast<int>(j);
    for (std::size_t i = 1; i <= m; ++i) {
        cur[0] = static_cast<int>(i);
        for (std::size_t j = 1; j <= n; ++j) {
            const int cost = (a[i - 1] == b[j - 1]) ? 0 : 1;
            cur[j] = (std::min)({ prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + cost });
        }
        prev.swap(cur);
    }
    return prev[n];
}

std::vector<SpellSuggestion> HandwritingSpellchecker::CheckText(
    const std::string& textUtf8,
    const std::string& noteLanguageCode,
    bool recognizeEnglishAlongside)
{
    static const std::vector<std::string> kEsLexicon = {
        "fisica", "matematicas", "calculo", "ecuacion", "integral", "derivada", "energia", "entropia",
        "termodinamica", "circuito", "corriente", "voltaje", "resistencia", "capacitancia", "inductancia",
        "cuaderno", "pizarra", "pagina", "examen", "practica", "tarea", "proyecto", "laboratorio",
        "resumen", "estudio", "apuntes", "teorema", "vector", "matriz", "funcion", "grafica",
        "seno", "coseno", "tangente", "logaritmo", "exponencial", "probabilidad", "estadistica",
        "presion", "volumen", "temperatura", "trabajo", "calor", "onda", "frecuencia", "periodo",
        "velocidad", "aceleracion", "fuerza", "masa", "potencia", "momento", "impulso", "campo",
        "electrico", "magnetico", "flujo", "potencial", "carga", "ley", "gauss", "faraday", "maxwell",
        "clase", "curso", "horario", "entrega", "nota", "carpeta", "etiqueta", "busqueda", "sincronizacion"
    };
    static const std::vector<std::string> kEnLexicon = {
        "physics", "mathematics", "calculus", "equation", "integral", "derivative", "energy", "entropy",
        "thermodynamics", "circuit", "current", "voltage", "resistance", "notebook", "whiteboard",
        "page", "exam", "homework", "project", "summary", "study", "notes", "theorem", "vector", "matrix",
        "function", "graph", "velocity", "acceleration", "force", "mass", "power", "field", "electric", "magnetic"
    };

    std::vector<std::string> dict;
    const bool isEs = (noteLanguageCode.rfind("es", 0) == 0);
    if (isEs) dict.insert(dict.end(), kEsLexicon.begin(), kEsLexicon.end());
    if (!isEs || recognizeEnglishAlongside) dict.insert(dict.end(), kEnLexicon.begin(), kEnLexicon.end());
    std::set<std::string> exactSet(dict.begin(), dict.end());

    auto isKnownStemOrPlural = [&](const std::string& folded) -> bool {
        if (exactSet.count(folded) > 0) return true;
        if (folded.size() > 4u && folded.back() == 's' &&
            exactSet.count(folded.substr(0, folded.size() - 1u)) > 0) {
            return true;
        }
        if (folded.size() > 5u && folded.ends_with("es") &&
            exactSet.count(folded.substr(0, folded.size() - 2u)) > 0) {
            return true;
        }
        return false;
    };

#ifdef _WIN32
    const HRESULT hrCo = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    ISpellCheckerFactory* factory = nullptr;
    ISpellChecker* primaryChecker = nullptr;
    ISpellChecker* secondaryChecker = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(SpellCheckerFactory), nullptr, CLSCTX_INPROC_SERVER,
                                   __uuidof(ISpellCheckerFactory), reinterpret_cast<void**>(&factory))) && factory) {
        const std::vector<std::wstring> primaryCandidates = isEs
            ? std::vector<std::wstring>{ Utf8ToWide(noteLanguageCode), L"es-CR", L"es-ES", L"es-MX", L"es" }
            : std::vector<std::wstring>{ Utf8ToWide(noteLanguageCode), L"en-US", L"en-GB", L"en" };
        for (const auto& tag : primaryCandidates) {
            BOOL sup = FALSE;
            if (!tag.empty() && SUCCEEDED(factory->IsSupported(tag.c_str(), &sup)) && sup) {
                if (SUCCEEDED(factory->CreateSpellChecker(tag.c_str(), &primaryChecker)) && primaryChecker) break;
            }
        }
        if (isEs && recognizeEnglishAlongside) {
            BOOL supEn = FALSE;
            if (SUCCEEDED(factory->IsSupported(L"en-US", &supEn)) && supEn) {
                factory->CreateSpellChecker(L"en-US", &secondaryChecker);
            }
        }
    }
#endif

    std::vector<SpellSuggestion> results;
    std::string cur;
    auto flushWord = [&]() {
        if (cur.empty()) return;
        const std::string folded = FoldUtf8ForSearch(cur, false, true);
        if (folded.size() < 4u || isKnownStemOrPlural(folded)) {
            cur.clear();
            return;
        }

        bool validatedByOs = false;
        bool flaggedByOs = false;
        std::vector<std::string> osSuggestions;
#ifdef _WIN32
        auto checkWithChecker = [](ISpellChecker* chk, const std::wstring& wWord, bool& outHasErr, std::vector<std::string>& outSug) -> bool {
            if (!chk || wWord.empty()) return false;
            IEnumSpellingError* errs = nullptr;
            if (FAILED(chk->Check(wWord.c_str(), &errs)) || !errs) return false;
            ISpellingError* errItem = nullptr;
            outHasErr = (errs->Next(&errItem) == S_OK && errItem != nullptr);
            if (errItem) errItem->Release();
            errs->Release();
            if (outHasErr) {
                IEnumString* sugs = nullptr;
                if (SUCCEEDED(chk->Suggest(wWord.c_str(), &sugs)) && sugs) {
                    LPOLESTR sPtr = nullptr;
                    ULONG fetched = 0;
                    while (outSug.size() < 3u && sugs->Next(1, &sPtr, &fetched) == S_OK && fetched == 1 && sPtr) {
                        outSug.push_back(WideToUtf8(sPtr));
                        CoTaskMemFree(sPtr);
                    }
                    sugs->Release();
                }
            }
            return true;
        };
        if (primaryChecker) {
            const std::wstring wCur = Utf8ToWide(cur);
            bool err1 = false;
            if (checkWithChecker(primaryChecker, wCur, err1, osSuggestions)) {
                if (!err1) {
                    validatedByOs = true;
                } else if (secondaryChecker) {
                    bool err2 = false;
                    std::vector<std::string> enSug;
                    if (checkWithChecker(secondaryChecker, wCur, err2, enSug) && !err2) {
                        validatedByOs = true;
                    } else {
                        flaggedByOs = true;
                    }
                } else {
                    flaggedByOs = true;
                }
            }
        }
#endif
        if (validatedByOs) {
            cur.clear();
            return;
        }

        std::vector<std::pair<int, std::string>> ranked;
        for (const auto& w : dict) {
            const int d = LevenshteinDistance(folded, w);
            // High-precision near-miss guard: prevents 4-5 char words ("casa", "once") from falsely matching unrelated STEM terms
            if ((folded.size() >= 6u && d == 1) || (folded.size() >= 8u && d == 2)) {
                ranked.emplace_back(d, w);
            }
        }
        std::sort(ranked.begin(), ranked.end());

        if (flaggedByOs || !ranked.empty()) {
            SpellSuggestion sug{};
            sug.originalWordUtf8 = cur;
            sug.misspelled = true;
            for (const auto& s : osSuggestions) {
                if (sug.suggestions.size() < 3u) sug.suggestions.push_back(s);
            }
            for (const auto& r : ranked) {
                if (sug.suggestions.size() >= 3u) break;
                if (std::find(sug.suggestions.begin(), sug.suggestions.end(), r.second) == sug.suggestions.end()) {
                    sug.suggestions.push_back(r.second);
                }
            }
            if (sug.suggestions.empty() && flaggedByOs) {
                // Keep misspelled flag only when actionable suggestions exist or word is clearly non-dictionary
                for (const auto& w : dict) {
                    const int d = LevenshteinDistance(folded, w);
                    if (d >= 1 && d <= 2 && sug.suggestions.size() < 3u) sug.suggestions.push_back(w);
                }
            }
            if (!sug.suggestions.empty()) {
                results.push_back(std::move(sug));
            }
        }
        cur.clear();
    };

    // UTF-8 aware word tokenizer: keeps multi-byte UTF-8 letters ("física", "ecuación") intact
    std::size_t i = 0;
    while (i < textUtf8.size()) {
        const unsigned char b0 = static_cast<unsigned char>(textUtf8[i]);
        if (b0 < 0x80u) {
            if (std::isalpha(b0) != 0) cur.push_back(static_cast<char>(b0));
            else flushWord();
            ++i;
        } else {
            std::size_t seqLen = 1u;
            if ((b0 & 0xE0u) == 0xC0u) seqLen = 2u;
            else if ((b0 & 0xF0u) == 0xE0u) seqLen = 3u;
            else if ((b0 & 0xF8u) == 0xF0u) seqLen = 4u;
            if (i + seqLen > textUtf8.size()) break;
            const std::string cp = textUtf8.substr(i, seqLen);
            // Common UTF-8 punctuation separators (¿, ¡, «, », —, –, …, “, ”)
            const bool isUtf8Punct = (cp == "\xC2\xBF" || cp == "\xC2\xA1" || cp == "\xC2\xAB" || cp == "\xC2\xBB" ||
                                      cp == "\xE2\x80\x93" || cp == "\xE2\x80\x94" || cp == "\xE2\x80\xA6" ||
                                      cp == "\xE2\x80\x9C" || cp == "\xE2\x80\x9D");
            if (isUtf8Punct) flushWord();
            else cur += cp;
            i += seqLen;
        }
    }
    flushWord();

#ifdef _WIN32
    if (secondaryChecker) secondaryChecker->Release();
    if (primaryChecker) primaryChecker->Release();
    if (factory) factory->Release();
    if (SUCCEEDED(hrCo)) CoUninitialize();
#endif
    return results;
}

// ============================================================================
// 2D. Live Markdown Block Editor
// ============================================================================

std::size_t ImportMarkdownBlocksIntoDocument(
    DocumentModel& doc,
    CommandStack& cmdStack,
    ObjectTarget target,
    const std::string& markdownUtf8)
{
    std::istringstream iss(markdownUtf8);
    std::string line;
    double cursorY = 64.0;
    std::size_t inserted = 0;
    bool inCode = false;
    std::string codeAccum;

    auto pushBlock = [&](AnnotationObject obj) {
        obj.layerId = doc.ActiveLayerId();
        if (cmdStack.Execute(doc, std::make_unique<AddObjectCommand>(target, std::move(obj)))) {
            ++inserted;
        }
    };

    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.rfind("```", 0) == 0) {
            if (!inCode) {
                inCode = true;
                codeAccum.clear();
            } else {
                inCode = false;
                AnnotationObject cb{};
                cb.kind = ObjectKind::CodeBlock;
                cb.textUtf8 = codeAccum;
                cb.bounds = { 64.0, cursorY, 440.0, 96.0 };
                pushBlock(std::move(cb));
                cursorY += 108.0;
            }
            continue;
        }
        if (inCode) {
            if (!codeAccum.empty()) codeAccum += "\n";
            codeAccum += line;
            continue;
        }
        if (line.empty()) continue;

        if (line.rfind("$$", 0) == 0 && line.size() > 4u && line.ends_with("$$")) {
            AnnotationObject mb{};
            mb.kind = ObjectKind::MathBlock;
            mb.formulaExprUtf8 = line.substr(2, line.size() - 4);
            mb.bounds = { 64.0, cursorY, 340.0, 64.0 };
            pushBlock(std::move(mb));
            cursorY += 76.0;
        } else {
            AnnotationObject tb{};
            tb.kind = ObjectKind::TextBox;
            if (line.rfind("# ", 0) == 0) {
                tb.textUtf8 = line.substr(2);
                tb.fontSizePt = 20.0;
                tb.bold = true;
            } else if (line.rfind("## ", 0) == 0) {
                tb.textUtf8 = line.substr(3);
                tb.fontSizePt = 16.0;
                tb.bold = true;
            } else if (line.rfind("> ", 0) == 0) {
                tb.textUtf8 = line.substr(2);
                tb.italic = true;
                tb.fillColor = DocColor::RGBA(240, 245, 255, 220);
            } else {
                tb.textUtf8 = line;
                tb.fontSizePt = 12.5;
            }
            tb.bounds = { 64.0, cursorY, 440.0, 42.0 };
            pushBlock(std::move(tb));
            cursorY += 52.0;
        }
    }
    return inserted;
}

std::string ExportDocumentToMarkdownBlocks(const DocumentModel& doc) {
    std::ostringstream oss;
    oss << "# " << (doc.Title().empty() ? "Cuaderno" : doc.Title()) << "\n\n";
    auto dump = [&](const std::vector<AnnotationObject>& objs) {
        for (const auto& o : objs) {
            if (o.kind == ObjectKind::CodeBlock) {
                oss << "```\n" << o.textUtf8 << "\n```\n\n";
            } else if (o.kind == ObjectKind::MathBlock) {
                oss << "$$" << o.formulaExprUtf8 << "$$\n\n";
            } else if (o.kind == ObjectKind::TextBox && !o.textUtf8.empty()) {
                if (o.fontSizePt >= 19.0 && o.bold) oss << "# " << o.textUtf8 << "\n\n";
                else if (o.fontSizePt >= 15.0 && o.bold) oss << "## " << o.textUtf8 << "\n\n";
                else if (o.italic && o.fillColor.a > 0) oss << "> " << o.textUtf8 << "\n\n";
                else oss << o.textUtf8 << "\n\n";
            }
        }
    };
    dump(doc.CanvasObjects());
    for (const auto& p : doc.Pages()) dump(p.objects);
    return oss.str();
}

// ============================================================================
// 3. Multi-Speaker Diarization, WASAPI Loopback Probe & Meeting Notes
// ============================================================================

std::vector<DiarizedSpeakerTurn> DiarizeMonoPcm16MultiSpeaker(
    const std::vector<std::int16_t>& pcm,
    std::uint32_t sampleRateHz,
    int maxSpeakers)
{
    std::vector<DiarizedSpeakerTurn> turns;
    if (pcm.empty() || sampleRateHz == 0) return turns;
    const std::size_t frameSamples = (std::max<std::size_t>)(160u, static_cast<std::size_t>(sampleRateHz / 2u)); // 500 ms windows
    const int kSpk = std::clamp(maxSpeakers, 1, 6);

    auto estimatePitchHz = [&](const std::int16_t* seg, std::size_t len, double fallbackZcr) -> double {
        const std::size_t minLag = (std::max<std::size_t>)(2u, static_cast<std::size_t>(sampleRateHz / 1000u));
        const std::size_t maxLag = (std::min<std::size_t>)(len / 2u, static_cast<std::size_t>(sampleRateHz / 70u));
        if (maxLag <= minLag) return std::clamp(0.5 * fallbackZcr * static_cast<double>(sampleRateHz), 75.0, 900.0);

        const std::size_t corrLen = (std::min<std::size_t>)(len - maxLag, static_cast<std::size_t>(sampleRateHz / 10u));
        double e0 = 0.0;
        for (std::size_t i = 0; i < corrLen; ++i) {
            const double v = static_cast<double>(seg[i]);
            e0 += v * v;
        }
        if (e0 < 1e-6) return 160.0;

        double bestNorm = -1.0;
        std::size_t bestLag = minLag;
        for (std::size_t lag = minLag; lag <= maxLag; ++lag) {
            double dot = 0.0, eL = 0.0;
            for (std::size_t i = 0; i < corrLen; ++i) {
                const double a = static_cast<double>(seg[i]);
                const double b = static_cast<double>(seg[i + lag]);
                dot += a * b;
                eL += b * b;
            }
            const double norm = dot / (std::sqrt(e0 * eL) + 1e-9);
            if (norm > bestNorm) {
                bestNorm = norm;
                bestLag = lag;
            }
        }
        if (bestNorm >= 0.30 && bestLag > 0) {
            return static_cast<double>(sampleRateHz) / static_cast<double>(bestLag);
        }
        return std::clamp(0.5 * fallbackZcr * static_cast<double>(sampleRateHz), 75.0, 900.0);
    };

    struct WinFeat { std::uint64_t startMs; std::uint64_t endMs; double zcr; double logPitch; };
    std::vector<WinFeat> active;
    for (std::size_t pos = 0; pos < pcm.size(); pos += frameSamples) {
        const std::size_t end = (std::min)(pcm.size(), pos + frameSamples);
        const std::size_t len = end - pos;
        double sumSq = 0.0;
        int zc = 0;
        for (std::size_t i = pos; i < end; ++i) {
            const double v = static_cast<double>(pcm[i]) / 32768.0;
            sumSq += v * v;
            if (i > pos && ((pcm[i] >= 0) != (pcm[i - 1] >= 0))) ++zc;
        }
        const double rms = std::sqrt(sumSq / static_cast<double>(len));
        if (rms < 0.015) continue; // Silence gate
        const double zcr = static_cast<double>(zc) / static_cast<double>(len);
        const double pitchHz = estimatePitchHz(pcm.data() + pos, len, zcr);
        active.push_back({
            static_cast<std::uint64_t>((pos * 1000ull) / sampleRateHz),
            static_cast<std::uint64_t>((end * 1000ull) / sampleRateHz),
            zcr,
            std::log2((std::max)(60.0, pitchHz))
        });
    }
    if (active.empty()) return turns;

    if (active.size() >= 5u) {
        std::vector<double> smoothed(active.size());
        for (std::size_t i = 0; i < active.size(); ++i) {
            if (i == 0 || i + 1 == active.size()) {
                smoothed[i] = active[i].logPitch;
            } else {
                std::vector<double> tri = { active[i - 1].logPitch, active[i].logPitch, active[i + 1].logPitch };
                std::sort(tri.begin(), tri.end());
                smoothed[i] = tri[1];
            }
        }
        for (std::size_t i = 0; i < active.size(); ++i) active[i].logPitch = smoothed[i];
    }

    std::vector<double> sortedLog;
    sortedLog.reserve(active.size());
    for (const auto& w : active) sortedLog.push_back(w.logPitch);
    std::sort(sortedLog.begin(), sortedLog.end());

    std::vector<double> centroids;
    for (double lp : sortedLog) {
        if (centroids.empty()) {
            centroids.push_back(lp);
        } else if (lp - centroids.back() >= 0.32 && static_cast<int>(centroids.size()) < kSpk) {
            centroids.push_back(lp);
        }
    }
    if (centroids.size() > 1u) {
        for (int iter = 0; iter < 10; ++iter) {
            std::vector<double> sums(centroids.size(), 0.0);
            std::vector<int> counts(centroids.size(), 0);
            for (const auto& w : active) {
                std::size_t bestC = 0;
                double bestD = std::abs(w.logPitch - centroids[0]);
                for (std::size_t c = 1; c < centroids.size(); ++c) {
                    const double d = std::abs(w.logPitch - centroids[c]);
                    if (d < bestD) { bestD = d; bestC = c; }
                }
                sums[bestC] += w.logPitch;
                counts[bestC] += 1;
            }
            for (std::size_t c = 0; c < centroids.size(); ++c) {
                if (counts[c] > 0) centroids[c] = sums[c] / counts[c];
            }
            std::sort(centroids.begin(), centroids.end());
        }
    }

    for (const auto& w : active) {
        std::size_t spkIdx = 0;
        if (centroids.size() > 1u) {
            double bestD = std::abs(w.logPitch - centroids[0]);
            for (std::size_t c = 1; c < centroids.size(); ++c) {
                const double d = std::abs(w.logPitch - centroids[c]);
                if (d < bestD) { bestD = d; spkIdx = c; }
            }
        }
        const std::string label = "Hablante " + std::to_string(spkIdx + 1u);
        if (!turns.empty() && turns.back().speakerLabelUtf8 == label && w.startMs <= turns.back().endMs + 600ull) {
            turns.back().endMs = w.endMs;
        } else {
            turns.push_back({ label, w.startMs, w.endMs, w.zcr, "" });
        }
    }
    return turns;
}

bool ProbeWasapiLoopbackAvailable(std::string* outDetail) {
#ifdef _WIN32
    const HRESULT hrCo = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    IMMDeviceEnumerator* pEnum = nullptr;
    const HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
        __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&pEnum));
    bool ok = false;
    if (SUCCEEDED(hr) && pEnum) {
        IMMDevice* pDev = nullptr;
        if (SUCCEEDED(pEnum->GetDefaultAudioEndpoint(eRender, eConsole, &pDev)) && pDev) {
            ok = true;
            pDev->Release();
        }
        pEnum->Release();
    }
    if (hrCo == S_OK || hrCo == S_FALSE) CoUninitialize();
    if (outDetail) *outDetail = ok ? "Dispositivo de salida WASAPI Loopback disponible." : "Sin endpoint WASAPI activo.";
    return ok;
#else
    if (outDetail) *outDetail = "Solo Windows.";
    return false;
#endif
}

MeetingSummaryReport BuildMeetingNotesFromTranscript(
    const std::string& meetingTitleUtf8,
    const std::vector<DiarizedSpeakerTurn>& turns,
    const std::string& dateIso)
{
    MeetingSummaryReport rep{};
    rep.titleUtf8 = meetingTitleUtf8.empty() ? "Acta de Reunion" : meetingTitleUtf8;
    rep.turns = turns;

    std::ostringstream sum;
    sum << "Resumen de " << rep.titleUtf8 << " (" << turns.size() << " intervenciones): ";
    for (const auto& t : turns) {
        if (!t.transcriptUtf8.empty()) {
            sum << "[" << t.speakerLabelUtf8 << "] " << t.transcriptUtf8 << " ";
            const std::string low = ToLowerAscii(t.transcriptUtf8);
            if (low.find("entregar") != std::string::npos || low.find("hacer") != std::string::npos ||
                low.find("revisar") != std::string::npos || low.find("enviar") != std::string::npos ||
                low.find("pendiente") != std::string::npos) {
                rep.actionItemsUtf8.push_back(t.speakerLabelUtf8 + ": " + t.transcriptUtf8);
            }
        }
    }
    rep.summaryUtf8 = sum.str();

    std::string ymd = dateIso;
    ymd.erase(std::remove(ymd.begin(), ymd.end(), '-'), ymd.end());
    if (ymd.size() != 8u) ymd = "20261128";
    std::ostringstream ics;
    ics << "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//CuadernU//MeetingNotes//ES\r\n"
        << "BEGIN:VEVENT\r\nSUMMARY:" << rep.titleUtf8 << "\r\n"
        << "DTSTART:" << ymd << "T090000\r\nDTEND:" << ymd << "T100000\r\n"
        << "DESCRIPTION:" << rep.actionItemsUtf8.size() << " puntos de accion\r\n"
        << "END:VEVENT\r\nEND:VCALENDAR\r\n";
    rep.icsCalendarUtf8 = ics.str();
    return rep;
}

// ============================================================================
// 4. Custom Reusable Agent Skills, Triggers, AI Workflows & Credit Ledger
// ============================================================================

CustomAgentSkillsEngine::CustomAgentSkillsEngine() {
    skills_.push_back({ "skill_summary", "Resumen automatico al guardar", "on_page_save", "summarize", true });
    skills_.push_back({ "skill_tasks", "Extraer tareas de clase", "on_audio_stop", "tasks", true });
    skills_.push_back({ "skill_quiz", "Generar cuestionario de repaso", "manual", "quiz", true });
}

void CustomAgentSkillsEngine::RegisterSkill(CustomAgentSkill skill) {
    skills_.push_back(std::move(skill));
}

std::vector<AiWorkflowOutput> CustomAgentSkillsEngine::FireTrigger(
    const std::string& triggerEventUtf8,
    const DocumentModel& doc,
    const AiProviderVault* vault)
{
    std::vector<AiWorkflowOutput> outs;
    for (const auto& sk : skills_) {
        if (sk.enabled && sk.triggerEventUtf8 == triggerEventUtf8) {
            outs.push_back(RunWorkflow(sk.workflowActionUtf8, doc, sk.nameUtf8, vault));
        }
    }
    return outs;
}

bool CustomAgentSkillsEngine::SynthesizeProceduralDiagramPng(
    const std::string& titleUtf8,
    int widthPx,
    int heightPx,
    std::vector<std::uint8_t>& outPng)
{
    (void)titleUtf8;
    RasterImageBgra32 img{};
    img.width = std::clamp(widthPx, 64, 1024);
    img.height = std::clamp(heightPx, 64, 1024);
    img.pixels.assign(static_cast<std::size_t>(img.width) * static_cast<std::size_t>(img.height) * 4u, 248u);
    for (int y = 0; y < img.height; ++y) {
        for (int x = 0; x < img.width; ++x) {
            const std::size_t i = (static_cast<std::size_t>(y) * static_cast<std::size_t>(img.width) + static_cast<std::size_t>(x)) * 4u;
            const bool border = (x < 4 || y < 4 || x >= img.width - 4 || y >= img.height - 4);
            const bool box1 = (x >= 24 && x <= img.width / 2 - 14 && y >= 28 && y <= img.height - 28);
            const bool box2 = (x >= img.width / 2 + 14 && x <= img.width - 24 && y >= 28 && y <= img.height - 28);
            const bool arrow = (std::abs(y - img.height / 2) <= 2 && x > img.width / 2 - 14 && x < img.width / 2 + 14);
            if (border || arrow) {
                img.pixels[i + 0] = 225; img.pixels[i + 1] = 115; img.pixels[i + 2] = 36; img.pixels[i + 3] = 255;
            } else if (box1) {
                img.pixels[i + 0] = 248; img.pixels[i + 1] = 232; img.pixels[i + 2] = 216; img.pixels[i + 3] = 255;
            } else if (box2) {
                img.pixels[i + 0] = 226; img.pixels[i + 1] = 246; img.pixels[i + 2] = 232; img.pixels[i + 3] = 255;
            } else {
                img.pixels[i + 3] = 255;
            }
        }
    }
    return WinRtPdfRenderer::EncodeBgra32ToPngBytes(img, outPng) && !outPng.empty();
}

AiWorkflowOutput CustomAgentSkillsEngine::RunWorkflow(
    const std::string& workflowActionUtf8,
    const DocumentModel& doc,
    const std::string& userPromptUtf8,
    const AiProviderVault* vault)
{
    AiWorkflowOutput out{};
    out.workflowIdUtf8 = workflowActionUtf8;
    const std::string docText = CollectDocumentPlainText(doc);

    // Purely local deterministic spellcheck (does not pretend to be generative AI)
    if (workflowActionUtf8 == "proofread") {
        out.providerModeUtf8 = "local_spellcheck";
        const auto errs = HandwritingSpellchecker::CheckText(docText);
        for (const auto& e : errs) {
            out.extractedItems.push_back(e.originalWordUtf8 + " -> " + (e.suggestions.empty() ? "?" : e.suggestions.front()));
        }
        out.ok = true;
        out.resultMarkdownUtf8 = "Revision ortografica local completada (" + std::to_string(errs.size()) + " sugerencias).";
        return out;
    }

    // Generative AI workflows require a real configured AiProviderVault (Rule 14: never fabricate fake quizzes/plans)
    if (!vault || !vault->IsEnabled() || !vault->HasConfiguredCloudOrLocalProvider()) {
        out.ok = false;
        out.providerModeUtf8 = "unconfigured";
        out.resultMarkdownUtf8 = "No hay proveedor de IA configurado y habilitado para ejecutar el flujo '" + workflowActionUtf8 + "'.";
        return out;
    }

    if (creditsConsumed_ >= monthlyCreditLimit_) {
        out.ok = false;
        out.providerModeUtf8 = "cloud_configured";
        out.resultMarkdownUtf8 = "Limite local de invocaciones IA alcanzado.";
        return out;
    }

    const std::string sysPrompt =
        "Eres el asistente academico de CuadernU. Responde en espanol claro y conciso usando el contenido del cuaderno.";
    std::string fullPrompt = "Accion solicitada: " + workflowActionUtf8 + "\nTitulo del cuaderno: " + doc.Title();
    if (!userPromptUtf8.empty()) fullPrompt += "\nInstruccion: " + userPromptUtf8;
    fullPrompt += "\n\nContenido del cuaderno:\n" + docText.substr(0, (std::min<std::size_t>)(docText.size(), 6000u));

    const AiQueryResult qres = vault->QueryWithFailover(sysPrompt, fullPrompt);
    out.providerModeUtf8 = "cloud_configured";
    if (!qres.ok || qres.replyTextUtf8.empty()) {
        out.ok = false;
        out.resultMarkdownUtf8 = qres.errorUtf8.empty()
            ? "El proveedor de IA no devolvio contenido valido."
            : qres.errorUtf8;
        return out;
    }

    out.ok = true;
    out.creditsUsed = 1u;
    creditsConsumed_ += out.creditsUsed;
    out.resultMarkdownUtf8 = qres.replyTextUtf8;
    std::istringstream riss(qres.replyTextUtf8);
    std::string rln;
    while (std::getline(riss, rln)) {
        if (!rln.empty()) out.extractedItems.push_back(rln);
    }
    return out;
}

// ============================================================================
// 5. Annotations-Only PDF Export, Native Format Archives, Graph OneNote & Plugin Sandbox
// ============================================================================

bool ExportAnnotationsOnlyPdf(const DocumentModel& doc, std::vector<std::uint8_t>& outPdfBytes, std::string* outErr) {
    DocumentModel annOnly;
    annOnly.ResetToBlank(DocumentMode::PaginatedPdf);
    annOnly.SetTitle(doc.Title() + " (Solo anotaciones)");
    annOnly.MutablePages().clear();

    if (doc.Mode() == DocumentMode::InfiniteCanvas) {
        PageModel p{};
        p.pageId = annOnly.AllocatePageId();
        p.widthPt = 595.276;
        p.heightPt = 841.890;
        p.background = PaperPattern::Plain;
        p.hasPdfSource = false;
        p.objects = doc.CanvasObjects();
        annOnly.MutablePages().push_back(std::move(p));
    } else {
        for (const auto& sp : doc.Pages()) {
            PageModel p{};
            p.pageId = annOnly.AllocatePageId();
            p.widthPt = sp.EffectiveWidthPt();
            p.heightPt = sp.EffectiveHeightPt();
            p.background = PaperPattern::Plain;
            p.hasPdfSource = false; // Strip underlying PDF raster/background completely!
            p.objects = sp.objects;
            annOnly.MutablePages().push_back(std::move(p));
        }
    }
    if (annOnly.Pages().empty()) {
        PageModel blank{};
        blank.pageId = annOnly.AllocatePageId();
        annOnly.MutablePages().push_back(std::move(blank));
    }
    annOnly.RebuildLayout();
    return PdfWriter::ExportDocumentToBytes(annOnly, outPdfBytes, outErr);
}

bool ExportNativeCompatPackage(const DocumentModel& doc, const std::string& formatExt, std::vector<std::uint8_t>& outBytes, std::string* outErr) {
    const std::string extLower = ToLowerAscii(formatExt);
    if (extLower != ".cuadernu-pkg" && extLower != "cuadernu-pkg" && extLower != ".cudoc" && extLower != "cudoc") {
        if (outErr) {
            *outErr = "Formato propietario externo '" + formatExt +
                "' no se exporta como paquete compatible con esa app; use '.cuadernu-pkg' o '.cudoc'.";
        }
        return false;
    }
    std::vector<std::uint8_t> cudocBytes;
    if (!CudocStorage::SerializeToBytes(doc, cudocBytes, outErr)) return false;
    const json meta = {
        { "format", ".cuadernu-pkg" },
        { "title", doc.Title() },
        { "pages", doc.Pages().size() },
        { "producer", "CuadernU" }
    };
    ZipArchive zip;
    zip.SetTextEntry("metadata.json", meta.dump(2));
    zip.SetEntry("notebook.cudoc", std::move(cudocBytes));
    return zip.Serialize(outBytes, true, outErr);
}

bool ImportNativeCompatPackage(const std::vector<std::uint8_t>& bytes, const std::string& formatExt, DocumentModel& outDoc, std::string* outErr) {
    (void)formatExt;
    ZipArchive zip;
    if (!zip.Deserialize(bytes.data(), bytes.size(), outErr)) return false;
    if (const auto* nb = zip.FindEntry("notebook.cudoc")) {
        return CudocStorage::DeserializeFromBytes(nb->data(), nb->size(), outDoc, outErr);
    }
    if (outErr) *outErr = "Archivo no contiene notebook.cudoc compatible.";
    return false;
}

std::string BuildOneNoteGraphPageHtml(const DocumentModel& doc) {
    auto escHtml = [](const std::string& s) {
        std::string out;
        out.reserve(s.size());
        for (char c : s) {
            switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            case '\'': out += "&#39;"; break;
            default: out.push_back(c); break;
            }
        }
        return out;
    };
    const std::string safeTitle = escHtml(doc.Title().empty() ? "CuadernU" : doc.Title());
    std::ostringstream html;
    html << "<!DOCTYPE html><html><head><meta charset=\"utf-8\"/><title>" << safeTitle
         << "</title></head><body><h1>" << safeTitle << "</h1>";
    const std::string txt = CollectDocumentPlainText(doc);
    std::istringstream iss(txt);
    std::string ln;
    while (std::getline(iss, ln)) {
        if (!ln.empty() && ln.back() == '\r') ln.pop_back();
        if (!ln.empty()) html << "<p>" << escHtml(ln) << "</p>";
    }
    html << "</body></html>";
    return html.str();
}

std::string BuildOneNoteGraphEndpointUrl(const std::string& resourceKind, const std::string& idUtf8) {
    std::string safeId;
    safeId.reserve(idUtf8.size());
    for (unsigned char c : idUtf8) {
        if (std::isalnum(c) != 0 || c == '_' || c == '-' || c == '!') {
            safeId.push_back(static_cast<char>(c));
        }
    }
    if (resourceKind == "notebooks") return "https://graph.microsoft.com/v1.0/me/onenote/notebooks";
    if (resourceKind == "sections") return safeId.empty()
        ? "https://graph.microsoft.com/v1.0/me/onenote/sections"
        : ("https://graph.microsoft.com/v1.0/me/onenote/notebooks/" + safeId + "/sections");
    if (resourceKind == "pages") return safeId.empty()
        ? "https://graph.microsoft.com/v1.0/me/onenote/pages"
        : ("https://graph.microsoft.com/v1.0/me/onenote/sections/" + safeId + "/pages");
    if (resourceKind == "page_content" && !safeId.empty()) {
        return "https://graph.microsoft.com/v1.0/me/onenote/pages/" + safeId + "/content";
    }
    return "https://graph.microsoft.com/v1.0/me/onenote/notebooks";
}

bool SandboxedPluginRegistry::RegisterPluginManifestJson(const std::string& manifestJsonUtf8, std::string* outErr) {
    const json j = json::parse(manifestJsonUtf8, nullptr, false);
    if (!j.is_object() || !j.contains("id") || !j.contains("name")) {
        if (outErr) *outErr = "Manifiesto de plugin invalido.";
        return false;
    }
    PluginManifest pm{};
    pm.idUtf8 = j.value("id", "");
    pm.nameUtf8 = j.value("name", "");
    pm.versionUtf8 = j.value("version", "1.0.0");
    bool unsafe = false;
    if (j.contains("permissions") && j["permissions"].is_array()) {
        for (const auto& p : j["permissions"]) {
            if (!p.is_string()) continue;
            const std::string ps = p.get<std::string>();
            pm.requestedPermissions.push_back(ps);
            if (ps == "shell_exec" || ps == "raw_filesystem" || ps == "kernel") unsafe = true;
        }
    }
    if (unsafe) {
        if (outErr) *outErr = "Permiso peligroso rechazado por el sandbox de plugins.";
        return false;
    }
    pm.sandboxApproved = true;
    plugins_.push_back(std::move(pm));
    return true;
}

// ============================================================================
// 6. Team Workspaces, RBAC, Public Gallery, Version Snapshots & Sync Policy
// ============================================================================

void CollabWorkspaceManager::SetMemberRole(const std::string& userIdUtf8, const std::string& displayNameUtf8, CollabRole role) {
    for (auto& m : members_) {
        if (m.userIdUtf8 == userIdUtf8) {
            m.displayNameUtf8 = displayNameUtf8;
            m.role = role;
            return;
        }
    }
    members_.push_back({ userIdUtf8, displayNameUtf8, role });
}

bool CollabWorkspaceManager::CanUserPerform(const std::string& userIdUtf8, const std::string& actionUtf8) const noexcept {
    for (const auto& m : members_) {
        if (m.userIdUtf8 != userIdUtf8) continue;
        if (actionUtf8 == "view") return true;
        if (actionUtf8 == "comment") return static_cast<int>(m.role) >= static_cast<int>(CollabRole::Commenter);
        if (actionUtf8 == "edit") return static_cast<int>(m.role) >= static_cast<int>(CollabRole::Editor);
        if (actionUtf8 == "share" || actionUtf8 == "delete") return m.role == CollabRole::Owner;
    }
    return false;
}

std::string CollabWorkspaceManager::PublishToGallery(const DocumentModel& doc, const std::string& authorUtf8, const std::string& categoryUtf8) {
    std::vector<std::uint8_t> bytes;
    if (!CudocStorage::SerializeToBytes(doc, bytes)) return {};
    const std::string tid = "tpl_" + std::to_string(seq_++);
    gallery_.push_back({ tid, doc.Title(), authorUtf8, categoryUtf8, std::move(bytes) });
    return tid;
}

bool CollabWorkspaceManager::InstantiateFromGallery(const std::string& templateIdUtf8, DocumentModel& outDoc) const {
    for (const auto& g : gallery_) {
        if (g.templateIdUtf8 == templateIdUtf8) {
            return CudocStorage::DeserializeFromBytes(g.cudocSnapshotBytes.data(), g.cudocSnapshotBytes.size(), outDoc);
        }
    }
    return false;
}

std::string CollabWorkspaceManager::CreateVersionSnapshot(const DocumentModel& doc, const std::string& labelUtf8) {
    std::vector<std::uint8_t> bytes;
    if (!CudocStorage::SerializeToBytes(doc, bytes)) return {};
    const std::string sid = "ver_" + std::to_string(seq_++);
    snapshots_.push_back({ sid, labelUtf8, static_cast<std::uint64_t>(std::time(nullptr)), std::move(bytes) });
    return sid;
}

bool CollabWorkspaceManager::RestoreVersionSnapshot(const std::string& snapshotIdUtf8, DocumentModel& outDoc) const {
    for (const auto& v : snapshots_) {
        if (v.snapshotIdUtf8 == snapshotIdUtf8) {
            return CudocStorage::DeserializeFromBytes(v.cudocBytes.data(), v.cudocBytes.size(), outDoc);
        }
    }
    return false;
}

bool CollabWorkspaceManager::ShouldSyncNow(const std::string& notebookIdUtf8, bool onMeteredCellular) const noexcept {
    if (syncPolicy_.wifiOnly && onMeteredCellular) return false;
    if (std::find(syncPolicy_.excludedNotebooks.begin(), syncPolicy_.excludedNotebooks.end(), notebookIdUtf8) !=
        syncPolicy_.excludedNotebooks.end()) {
        return false;
    }
    return true;
}

bool CollabWorkspaceManager::ProbeWindowsBiometricHelloAvailable(std::string* outDetail) {
#ifdef _WIN32
    HMODULE mod = LoadLibraryW(L"winbio.dll");
    if (!mod) {
        if (outDetail) *outDetail = "WinBio no disponible en este sistema.";
        return false;
    }
    using WinBioEnumUnitsFn = HRESULT(WINAPI*)(ULONG, void**, SIZE_T*);
    using WinBioFreeFn = HRESULT(WINAPI*)(void*);
    auto pEnum = reinterpret_cast<WinBioEnumUnitsFn>(GetProcAddress(mod, "WinBioEnumBiometricUnits"));
    auto pFree = reinterpret_cast<WinBioFreeFn>(GetProcAddress(mod, "WinBioFree"));
    bool avail = false;
    std::string detail = "WinBio cargado pero sin sensores biometricos activos.";
    if (pEnum && pFree) {
        constexpr ULONG kWinBioFingerprint = 0x00000008u;
        constexpr ULONG kWinBioFacial = 0x00000002u;
        void* schemas = nullptr;
        SIZE_T unitCount = 0;
        const HRESULT hr = pEnum(kWinBioFingerprint | kWinBioFacial, &schemas, &unitCount);
        if (schemas) pFree(schemas);
        if (SUCCEEDED(hr) && unitCount > 0) {
            avail = true;
            detail = "Windows Hello biometrico activo (" + std::to_string(unitCount) + " unidad(es) detectadas).";
        } else {
            detail = "Sin unidades biometricas Windows Hello disponibles (hr=" + std::to_string(static_cast<long>(hr)) + ").";
        }
    }
    FreeLibrary(mod);
    if (outDetail) *outDetail = detail;
    return avail;
#else
    if (outDetail) *outDetail = "Solo Windows.";
    return false;
#endif
}

} // namespace DocStudio::ParityEngine
