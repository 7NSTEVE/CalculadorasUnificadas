#include "phase3_parity_extensions.hpp"
#include "zip_container.hpp"
#include "../pdf/pdf_parser.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iomanip>
#include <regex>
#include <sstream>
#include <unordered_set>

using json = nlohmann::json;

namespace DocStudio::Phase3Ext {

// ============================================================================
// 3.3 NotebookHierarchyManager
// ============================================================================

void NotebookHierarchyManager::AddNotebook(HierarchyNotebook nb) {
    notebooks_.push_back(std::move(nb));
}

bool NotebookHierarchyManager::AddSection(const std::string& notebookId, HierarchySection sec) {
    for (auto& nb : notebooks_) {
        if (nb.notebookId == notebookId) {
            nb.sections.push_back(std::move(sec));
            return true;
        }
    }
    return false;
}

bool NotebookHierarchyManager::AddPageOrSubpage(
    const std::string& notebookId,
    const std::string& sectionId,
    HierarchyPage page)
{
    for (auto& nb : notebooks_) {
        if (nb.notebookId != notebookId) continue;
        for (auto& sec : nb.sections) {
            if (sec.sectionId == sectionId) {
                sec.pages.push_back(std::move(page));
                return true;
            }
        }
    }
    return false;
}

bool NotebookHierarchyManager::SoftDeletePageToTrash(const std::string& pageId) {
    for (auto& nb : notebooks_) {
        for (auto& sec : nb.sections) {
            for (auto& pg : sec.pages) {
                if (pg.pageId == pageId) {
                    pg.inTrash = true;
                    return true;
                }
            }
        }
    }
    return false;
}

bool NotebookHierarchyManager::RestorePageFromTrash(const std::string& pageId) {
    for (auto& nb : notebooks_) {
        for (auto& sec : nb.sections) {
            for (auto& pg : sec.pages) {
                if (pg.pageId == pageId && pg.inTrash) {
                    pg.inTrash = false;
                    return true;
                }
            }
        }
    }
    return false;
}

std::vector<HierarchyPage> NotebookHierarchyManager::FindPagesByNestedTagPrefix(const std::string& tagPrefixUtf8) const {
    std::vector<HierarchyPage> out;
    for (const auto& nb : notebooks_) {
        for (const auto& sec : nb.sections) {
            for (const auto& pg : sec.pages) {
                if (pg.inTrash) continue;
                for (const auto& t : pg.nestedTags) {
                    if (t == tagPrefixUtf8 ||
                        (t.size() > tagPrefixUtf8.size() &&
                         t.compare(0, tagPrefixUtf8.size(), tagPrefixUtf8) == 0 &&
                         t[tagPrefixUtf8.size()] == '/')) {
                        out.push_back(pg);
                        break;
                    }
                }
            }
        }
    }
    return out;
}

std::vector<HierarchyPage> NotebookHierarchyManager::Favorites() const {
    std::vector<HierarchyPage> out;
    for (const auto& nb : notebooks_)
        for (const auto& sec : nb.sections)
            for (const auto& pg : sec.pages)
                if (!pg.inTrash && pg.favorite) out.push_back(pg);
    return out;
}

std::vector<HierarchyPage> NotebookHierarchyManager::Recents(std::size_t maxCount) const {
    std::vector<HierarchyPage> out;
    for (const auto& nb : notebooks_)
        for (const auto& sec : nb.sections)
            for (const auto& pg : sec.pages)
                if (!pg.inTrash) out.push_back(pg);
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) {
        return a.lastAccessedEpochSec > b.lastAccessedEpochSec;
    });
    if (out.size() > maxCount) out.resize(maxCount);
    return out;
}

std::vector<HierarchyPage> NotebookHierarchyManager::TrashItems() const {
    std::vector<HierarchyPage> out;
    for (const auto& nb : notebooks_)
        for (const auto& sec : nb.sections)
            for (const auto& pg : sec.pages)
                if (pg.inTrash) out.push_back(pg);
    return out;
}

std::size_t NotebookHierarchyManager::TotalActivePages() const {
    std::size_t count = 0;
    for (const auto& nb : notebooks_)
        for (const auto& sec : nb.sections)
            for (const auto& pg : sec.pages)
                if (!pg.inTrash) ++count;
    return count;
}

// ============================================================================
// 3.5 BlockOutlinerEngine
// ============================================================================

void BlockOutlinerEngine::AddBlock(OutlineBlock b) {
    blocks_.push_back(std::move(b));
}

bool BlockOutlinerEngine::SetCollapsed(const std::string& blockId, bool collapsed) {
    for (auto& b : blocks_) {
        if (b.blockId == blockId) {
            b.collapsed = collapsed;
            return true;
        }
    }
    return false;
}

std::string BlockOutlinerEngine::ResolveTranscludedText(const std::string& blockId) const {
    std::unordered_set<std::string> visited;
    std::string curId = blockId;
    for (int depth = 0; depth < 32 && !curId.empty(); ++depth) {
        if (!visited.insert(curId).second) {
            // Cycle detected in block transclusion graph -> fail closed without recursion
            return {};
        }
        const OutlineBlock* found = nullptr;
        for (const auto& b : blocks_) {
            if (b.blockId == curId) {
                found = &b;
                break;
            }
        }
        if (!found) return {};
        if (!found->transcludeTargetBlockId.empty() && found->transcludeTargetBlockId != curId) {
            curId = found->transcludeTargetBlockId;
            continue;
        }
        return found->contentUtf8;
    }
    return {};
}

WikilinkIndexResult BlockOutlinerEngine::AnalyzeLinksForNote(const std::string& noteTitleUtf8) const {
    WikilinkIndexResult res{};
    const std::regex linkRe(R"(\[\[([^\]|]+)(?:\|[^\]]+)?\]\])");
    const std::string exactLink = "[[" + noteTitleUtf8 + "]]";
    for (const auto& b : blocks_) {
        std::smatch m;
        std::string s = b.contentUtf8;
        bool hasExplicitLinkToNote = false;
        while (std::regex_search(s, m, linkRe)) {
            const std::string target = m[1].str();
            res.outgoingTargets.push_back(target);
            if (target == noteTitleUtf8) {
                res.backlinkSources.push_back(b.blockId);
                hasExplicitLinkToNote = true;
            }
            s = m.suffix();
        }
        if (!hasExplicitLinkToNote && !noteTitleUtf8.empty() &&
            b.contentUtf8.find(noteTitleUtf8) != std::string::npos &&
            b.contentUtf8.find(exactLink) == std::string::npos) {
            res.unlinkedMentions.push_back(b.blockId);
        }
    }
    return res;
}

std::vector<OutlineBlock> BlockOutlinerEngine::VisibleBlocks() const {
    std::unordered_map<std::string, bool> collapsedMap;
    std::unordered_map<std::string, std::string> parentMap;
    for (const auto& b : blocks_) {
        collapsedMap[b.blockId] = b.collapsed;
        parentMap[b.blockId] = b.parentBlockId;
    }
    std::vector<OutlineBlock> out;
    for (const auto& b : blocks_) {
        bool hidden = false;
        std::string p = b.parentBlockId;
        int guard = 0;
        while (!p.empty() && guard++ < 64) {
            if (collapsedMap[p]) { hidden = true; break; }
            p = parentMap[p];
        }
        if (!hidden) out.push_back(b);
    }
    return out;
}

// ============================================================================
// 3.6 LectureAudioEnhancer
// ============================================================================

std::vector<std::int16_t> LectureAudioEnhancer::SuppressBackgroundNoisePcm16(
    const std::vector<std::int16_t>& input,
    std::int16_t noiseFloorThreshold,
    double attenuationFactor)
{
    std::vector<std::int16_t> out(input.size(), 0);
    const std::size_t frame = 128u;
    for (std::size_t i = 0; i < input.size(); i += frame) {
        const std::size_t end = (std::min)(input.size(), i + frame);
        double energy = 0.0;
        for (std::size_t j = i; j < end; ++j) {
            energy += std::abs(static_cast<double>(input[j]));
        }
        const double meanAbs = energy / static_cast<double>(end - i);
        const double gain = (meanAbs < static_cast<double>(noiseFloorThreshold))
            ? std::clamp(attenuationFactor, 0.0, 1.0)
            : 1.0;
        for (std::size_t j = i; j < end; ++j) {
            out[j] = static_cast<std::int16_t>(std::round(static_cast<double>(input[j]) * gain));
        }
    }
    return out;
}

std::vector<std::int16_t> LectureAudioEnhancer::TimeScaleLectureAudio(
    const std::vector<std::int16_t>& input,
    std::uint32_t sampleRateHz,
    double speedFactor)
{
    return YoutubeNative::WsolaTimeScaler::TimeScaleMonoPcm16(input, sampleRateHz, speedFactor);
}

std::string LectureAudioEnhancer::ExportTranscriptSrt(const std::vector<YoutubeNative::YoutubeSubtitleCue>& cues) {
    auto fmt = [](std::uint64_t ms) {
        const std::uint64_t h = ms / 3600000ULL;
        const std::uint64_t m = (ms % 3600000ULL) / 60000ULL;
        const std::uint64_t s = (ms % 60000ULL) / 1000ULL;
        const std::uint64_t r = ms % 1000ULL;
        std::ostringstream o;
        o << std::setfill('0') << std::setw(2) << h << ":" << std::setw(2) << m << ":"
          << std::setw(2) << s << "," << std::setw(3) << r;
        return o.str();
    };
    std::ostringstream oss;
    for (std::size_t i = 0; i < cues.size(); ++i) {
        oss << (i + 1u) << "\n" << fmt(cues[i].startMs) << " --> " << fmt(cues[i].endMs) << "\n"
            << cues[i].textUtf8 << "\n\n";
    }
    return oss.str();
}

// ============================================================================
// 3.7 HandwritingAndTemplateService
// ============================================================================

void HandwritingAndTemplateService::StraightenStrokesBaseline(std::vector<AnnotationObject>& strokes, double targetY) {
    for (auto& st : strokes) {
        if (st.kind != ObjectKind::InkStroke || st.inkPoints.empty()) continue;
        st.RecomputeBounds();
        const double baselineY = st.bounds.y + st.bounds.h;
        const double dy = targetY - baselineY;
        for (auto& pt : st.inkPoints) pt.y += dy;
        st.RecomputeBounds();
    }
}

std::size_t HandwritingAndTemplateService::ReflowHandwritingToWidth(
    std::vector<AnnotationObject>& strokes,
    double leftMarginPt,
    double maxLineWidthPt,
    double lineHeightPt)
{
    double curX = leftMarginPt;
    double curY = lineHeightPt;
    std::size_t linesUsed = 1;
    const double gap = 8.0;
    for (auto& st : strokes) {
        if (st.kind != ObjectKind::InkStroke || st.inkPoints.empty()) continue;
        st.RecomputeBounds();
        if (curX > leftMarginPt && (curX + st.bounds.w) > (leftMarginPt + maxLineWidthPt)) {
            curX = leftMarginPt;
            curY += lineHeightPt;
            ++linesUsed;
        }
        const double dx = curX - st.bounds.x;
        const double dy = (curY - st.bounds.h) - st.bounds.y;
        for (auto& pt : st.inkPoints) {
            pt.x += dx;
            pt.y += dy;
        }
        st.RecomputeBounds();
        curX += st.bounds.w + gap;
    }
    return linesUsed;
}

void HandwritingAndTemplateService::RegisterTemplate(CustomPaperTemplate tpl) {
    templates_.push_back(std::move(tpl));
}

const CustomPaperTemplate* HandwritingAndTemplateService::FindTemplate(const std::string& templateId) const {
    for (const auto& t : templates_) {
        if (t.templateId == templateId) return &t;
    }
    return nullptr;
}

// ============================================================================
// 3.9 SandboxedPluginHost
// ============================================================================

bool SandboxedPluginHost::InstallPlugin(
    const PluginManifest& manifest,
    const std::vector<std::string>& grantedPermissions,
    std::string* outErr)
{
    if (manifest.pluginId.empty() || manifest.nameUtf8.empty()) {
        if (outErr) *outErr = "Plugin manifest requires pluginId and name.";
        return false;
    }
    LoadedPlugin lp{};
    lp.manifest = manifest;
    lp.grantedPermissions = grantedPermissions;
    plugins_[manifest.pluginId] = std::move(lp);
    return true;
}

bool SandboxedPluginHost::RegisterNativeSandboxHandler(
    const std::string& pluginId,
    std::function<std::string(const std::string&)> handler)
{
    auto it = plugins_.find(pluginId);
    if (it == plugins_.end()) return false;
    it->second.handler = std::move(handler);
    return true;
}

PluginExecutionResult SandboxedPluginHost::InvokePlugin(
    const std::string& pluginId,
    const std::string& requiredPermission,
    const std::string& inputJsonUtf8)
{
    PluginExecutionResult res{};
    auto it = plugins_.find(pluginId);
    if (it == plugins_.end()) {
        res.diagnosticUtf8 = "Plugin not installed.";
        return res;
    }
    if (!requiredPermission.empty()) {
        const auto& perms = it->second.grantedPermissions;
        if (std::find(perms.begin(), perms.end(), requiredPermission) == perms.end()) {
            res.deniedBySandbox = true;
            res.diagnosticUtf8 = "Sandbox denied permission: " + requiredPermission;
            return res;
        }
    }
    if (!it->second.handler) {
        res.ok = true;
        res.outputJsonUtf8 = "{}";
        return res;
    }
    try {
        res.outputJsonUtf8 = it->second.handler(inputJsonUtf8);
        res.ok = true;
    } catch (const std::exception& ex) {
        res.caughtPluginFault = true;
        res.diagnosticUtf8 = std::string("Isolated plugin fault: ") + ex.what();
    } catch (...) {
        res.caughtPluginFault = true;
        res.diagnosticUtf8 = "Isolated unknown plugin fault.";
    }
    return res;
}

// ============================================================================
// 3.12 ExtendedFormatMigration
// ============================================================================

FormatImportReport ExtendedFormatMigration::ImportOneNoteBinaryBytes(
    const std::vector<std::uint8_t>& bytes,
    DocumentModel& outDoc)
{
    FormatImportReport rep{};
    rep.formatUtf8 = "MS-ONESTORE";
    // Official MS-ONESTORE GUID magic: E4 52 5C 7B 8C D8 A7 4D AE B1 53 78 D0 29 96 D3
    static constexpr std::uint8_t kOneStoreGuid[16] = {
        0xE4, 0x52, 0x5C, 0x7B, 0x8C, 0xD8, 0xA7, 0x4D,
        0xAE, 0xB1, 0x53, 0x78, 0xD0, 0x29, 0x96, 0xD3
    };
    if (bytes.size() < 16 || std::memcmp(bytes.data(), kOneStoreGuid, 16) != 0) {
        rep.diagnosticUtf8 = "Not a valid MS-ONESTORE (.one) binary header.";
        return rep;
    }

    // Extract printable UTF-16LE text segments from OneNote property chunks
    std::vector<std::string> extractedStrings;
    std::string cur;
    for (std::size_t i = 16; i + 1 < bytes.size(); i += 2) {
        const std::uint16_t ch = static_cast<std::uint16_t>(bytes[i]) |
                                 (static_cast<std::uint16_t>(bytes[i + 1]) << 8);
        if (ch >= 0x20 && ch <= 0x7E) {
            cur.push_back(static_cast<char>(ch));
        } else {
            if (cur.size() >= 6u) extractedStrings.push_back(cur);
            cur.clear();
        }
    }
    if (cur.size() >= 6u) extractedStrings.push_back(cur);

    outDoc.ResetToBlank(DocumentMode::PaginatedPdf);
    outDoc.SetTitle("Importado de OneNote");
    double y = 60.0;
    for (const auto& txt : extractedStrings) {
        AnnotationObject tb{};
        tb.kind = ObjectKind::TextBox;
        tb.layerId = outDoc.ActiveLayerId();
        tb.bounds = { 56.0, y, 480.0, 44.0 };
        tb.textUtf8 = txt;
        outDoc.AddPageObject(0, std::move(tb));
        y += 52.0;
        ++rep.textBlocksImported;
    }
    rep.pagesImported = 1;
    rep.ok = true;
    rep.diagnosticUtf8 = "Imported MS-ONESTORE payload with " + std::to_string(rep.textBlocksImported) + " text blocks.";
    return rep;
}

FormatImportReport ExtendedFormatMigration::ImportEvernoteEnexXml(
    const std::string& enexXmlUtf8,
    DocumentModel& outDoc)
{
    FormatImportReport rep{};
    rep.formatUtf8 = "ENEX";
    if (enexXmlUtf8.find("<en-export") == std::string::npos || enexXmlUtf8.find("<note>") == std::string::npos) {
        rep.diagnosticUtf8 = "Invalid Evernote ENEX XML.";
        return rep;
    }
    outDoc.ResetToBlank(DocumentMode::PaginatedPdf);
    outDoc.SetTitle("Importado de Evernote (.enex)");

    const std::regex noteRe(R"(<note>([\s\S]*?)</note>)");
    const std::regex titleRe(R"(<title>([\s\S]*?)</title>)");
    const std::regex contentRe(R"(<content>([\s\S]*?)</content>)");
    const std::regex tagStripRe(R"(<[^>]+>)");

    std::size_t idx = 0;
    for (std::sregex_iterator it(enexXmlUtf8.begin(), enexXmlUtf8.end(), noteRe), end; it != end; ++it) {
        if (idx > 0) {
            PageModel np{};
            np.pageId = outDoc.AllocatePageId();
            np.widthPt = 595.276;
            np.heightPt = 841.890;
            outDoc.MutablePages().push_back(std::move(np));
        }
        const std::string block = (*it)[1].str();
        std::smatch tm, cm;
        std::string title = std::regex_search(block, tm, titleRe) ? tm[1].str() : ("Nota " + std::to_string(idx + 1));
        std::string body = std::regex_search(block, cm, contentRe) ? cm[1].str() : "";
        body = std::regex_replace(body, std::regex(R"(<!\[CDATA\[|\]\]>)"), "");
        body = std::regex_replace(body, tagStripRe, " ");

        AnnotationObject tb{};
        tb.id = outDoc.AllocateObjectId();
        tb.zOrder = outDoc.AllocateZOrder();
        tb.kind = ObjectKind::TextBox;
        tb.layerId = outDoc.ActiveLayerId();
        tb.bounds = { 54.0, 60.0, 485.0, 180.0 };
        tb.textUtf8 = title + "\n" + body;
        outDoc.AddPageObject(idx, std::move(tb));
        ++rep.textBlocksImported;
        ++idx;
    }
    rep.pagesImported = idx;
    rep.ok = idx > 0;
    rep.diagnosticUtf8 = "Imported " + std::to_string(idx) + " Evernote notes.";
    return rep;
}

FormatImportReport ExtendedFormatMigration::ImportGoodnotesArchiveBytes(
    const std::vector<std::uint8_t>& zipBytes,
    DocumentModel& outDoc)
{
    FormatImportReport rep{};
    rep.formatUtf8 = "Goodnotes";
    ZipArchive zip;
    if (!zip.Deserialize(zipBytes.data(), zipBytes.size())) {
        rep.diagnosticUtf8 = "Invalid Goodnotes ZIP container.";
        return rep;
    }
    outDoc.ResetToBlank(DocumentMode::PaginatedPdf);
    outDoc.SetTitle("Importado de Goodnotes");

    std::size_t pageIdx = 0;
    for (const auto& name : zip.ListEntries()) {
        const auto* dataPtr = zip.FindEntry(name);
        if (!dataPtr || dataPtr->empty()) continue;
        const auto& data = *dataPtr;

        if (name.find(".json") != std::string::npos) {
            try {
                const json j = json::parse(data.begin(), data.end());
                if (j.contains("strokes") && j["strokes"].is_array()) {
                    if (pageIdx > 0) {
                        PageModel np{};
                        np.pageId = outDoc.AllocatePageId();
                        np.widthPt = 595.276;
                        np.heightPt = 841.890;
                        outDoc.MutablePages().push_back(std::move(np));
                    }
                    for (const auto& s : j["strokes"]) {
                        AnnotationObject st{};
                        st.id = outDoc.AllocateObjectId();
                        st.zOrder = outDoc.AllocateZOrder();
                        st.kind = ObjectKind::InkStroke;
                        st.layerId = outDoc.ActiveLayerId();
                        st.strokeWidth = s.value("width", 2.4);
                        if (s.contains("points") && s["points"].is_array()) {
                            for (const auto& pt : s["points"]) {
                                if (pt.is_array() && pt.size() >= 2) {
                                    st.inkPoints.push_back({ pt[0].get<double>(), pt[1].get<double>(), 0.7f, 0.0f, 0.0f, 0 });
                                }
                            }
                        }
                        if (st.inkPoints.size() >= 2u) {
                            st.RecomputeBounds();
                            outDoc.AddPageObject(pageIdx, std::move(st));
                            ++rep.strokesImported;
                        }
                    }
                    ++pageIdx;
                }
            } catch (...) {}
        } else if (name.find(".pdf") != std::string::npos) {
            PdfDocument pdf;
            if (pdf.LoadFromBytes(data)) {
                for (std::size_t p = 0; p < pdf.Pages().size(); ++p) {
                    const auto& pi = pdf.Pages()[p];
                    if (pageIdx > 0) {
                        PageModel np{};
                        np.pageId = outDoc.AllocatePageId();
                        np.widthPt = pi.mediaBox.w > 1.0 ? pi.mediaBox.w : 595.276;
                        np.heightPt = pi.mediaBox.h > 1.0 ? pi.mediaBox.h : 841.890;
                        outDoc.MutablePages().push_back(std::move(np));
                    }
                    if (!pi.extractedTextUtf8.empty()) {
                        AnnotationObject tb{};
                        tb.id = outDoc.AllocateObjectId();
                        tb.zOrder = outDoc.AllocateZOrder();
                        tb.kind = ObjectKind::TextBox;
                        tb.layerId = outDoc.ActiveLayerId();
                        tb.bounds = { 48.0, 48.0, 480.0, 120.0 };
                        tb.textUtf8 = pi.extractedTextUtf8;
                        outDoc.AddPageObject(pageIdx, std::move(tb));
                        ++rep.textBlocksImported;
                    }
                    ++pageIdx;
                }
            }
        }
    }
    rep.pagesImported = (std::max)(std::size_t{ 1 }, pageIdx);
    rep.ok = (rep.strokesImported > 0 || rep.textBlocksImported > 0);
    rep.diagnosticUtf8 = "Goodnotes black-box import complete: strokes=" + std::to_string(rep.strokesImported) +
                         ", textBlocks=" + std::to_string(rep.textBlocksImported);
    return rep;
}

std::string ExtendedFormatMigration::ExportDocumentToMarkdownWithSvgInk(const DocumentModel& doc) {
    std::ostringstream oss;
    oss << "# " << doc.Title() << "\n\n";
    for (std::size_t p = 0; p < doc.Pages().size(); ++p) {
        const auto& pg = doc.Pages()[p];
        oss << "## Pagina " << (p + 1u) << "\n\n";
        bool hasInk = false;
        for (const auto& o : pg.objects) {
            if (o.kind == ObjectKind::TextBox && !o.textUtf8.empty()) {
                oss << o.textUtf8 << "\n\n";
            } else if (o.kind == ObjectKind::MathBlock && !o.formulaExprUtf8.empty()) {
                oss << "$$\n" << o.formulaExprUtf8 << "\n$$\n\n";
            } else if (o.kind == ObjectKind::InkStroke && o.inkPoints.size() >= 2u) {
                hasInk = true;
            }
        }
        if (hasInk) {
            oss << "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 "
                << pg.widthPt << " " << pg.heightPt << "\" width=\"600\">\n";
            for (const auto& o : pg.objects) {
                if (o.kind != ObjectKind::InkStroke || o.inkPoints.size() < 2u) continue;
                oss << "  <polyline fill=\"none\" stroke=\"rgb("
                    << static_cast<int>(o.strokeColor.r) << ","
                    << static_cast<int>(o.strokeColor.g) << ","
                    << static_cast<int>(o.strokeColor.b) << ")\" stroke-width=\""
                    << o.strokeWidth << "\" points=\"";
                for (const auto& pt : o.inkPoints) oss << pt.x << "," << pt.y << " ";
                oss << "\"/>\n";
            }
            oss << "</svg>\n\n";
        }
    }
    return oss.str();
}

// ============================================================================
// 3.13 ClassNotebookManager
// ============================================================================

void ClassNotebookManager::SetContentLibraryPage(std::string pageId, std::string titleUtf8, std::string bodyUtf8) {
    contentLibrary_[pageId] = PageCopy{ pageId, std::move(titleUtf8), std::move(bodyUtf8) };
}

void ClassNotebookManager::AddStudent(std::string studentId, std::string /*displayNameUtf8*/) {
    studentSections_.try_emplace(std::move(studentId), std::vector<PageCopy>{});
}

std::size_t ClassNotebookManager::DistributePageToAllStudents(const std::string& contentLibraryPageId) {
    const auto it = contentLibrary_.find(contentLibraryPageId);
    if (it == contentLibrary_.end()) return 0;
    std::size_t distributed = 0;
    for (auto& kv : studentSections_) {
        kv.second.push_back(it->second);
        ++distributed;
    }
    return distributed;
}

std::size_t ClassNotebookManager::StudentPageCount(const std::string& studentId) const {
    const auto it = studentSections_.find(studentId);
    return (it == studentSections_.end()) ? 0u : it->second.size();
}

// ============================================================================
// 3.14 LocalizationCatalog
// ============================================================================

LocalizationCatalog::LocalizationCatalog() {
    catalogs_["es"] = {
        { "app.library", "Biblioteca" },
        { "app.editor", "Editor" },
        { "app.search", "Buscar" },
        { "app.study", "Estudiar" },
        { "app.share", "Compartir" },
        { "app.settings", "Ajustes" },
        { "action.save", "Guardar" },
        { "action.undo", "Deshacer" },
        { "action.redo", "Rehacer" },
        { "panel.calculator", "Calculadora" },
        { "panel.inbox", "Lleg\xC3\xB3 nuevo" },
        { "panel.today", "Hoy" }
    };
    catalogs_["en"] = {
        { "app.library", "Library" },
        { "app.editor", "Editor" },
        { "app.search", "Search" },
        { "app.study", "Study" },
        { "app.share", "Share" },
        { "app.settings", "Settings" },
        { "action.save", "Save" },
        { "action.undo", "Undo" },
        { "action.redo", "Redo" },
        { "panel.calculator", "Calculator" },
        { "panel.inbox", "New arrivals" },
        { "panel.today", "Today" }
    };
}

bool LocalizationCatalog::LoadLocaleJson(const std::string& localeCodeUtf8, const std::string& jsonCatalogUtf8) {
    if (localeCodeUtf8.empty()) return false;
    try {
        const json j = json::parse(jsonCatalogUtf8);
        if (!j.is_object()) return false;
        auto& dst = catalogs_[localeCodeUtf8];
        for (auto it = j.begin(); it != j.end(); ++it) {
            if (it.value().is_string()) dst[it.key()] = it.value().get<std::string>();
        }
        return true;
    } catch (...) {
        return false;
    }
}

bool LocalizationCatalog::SetActiveLocale(const std::string& localeCodeUtf8) {
    if (catalogs_.find(localeCodeUtf8) == catalogs_.end()) return false;
    activeLocale_ = localeCodeUtf8;
    return true;
}

bool LocalizationCatalog::IsRightToLeft() const noexcept {
    return activeLocale_.rfind("ar", 0) == 0 || activeLocale_.rfind("he", 0) == 0;
}

std::string LocalizationCatalog::Tr(const std::string& keyUtf8, const std::string& fallbackUtf8) const {
    const auto locIt = catalogs_.find(activeLocale_);
    if (locIt != catalogs_.end()) {
        const auto kit = locIt->second.find(keyUtf8);
        if (kit != locIt->second.end()) return kit->second;
    }
    const auto esIt = catalogs_.find("es");
    if (esIt != catalogs_.end()) {
        const auto kit = esIt->second.find(keyUtf8);
        if (kit != esIt->second.end()) return kit->second;
    }
    return fallbackUtf8.empty() ? keyUtf8 : fallbackUtf8;
}

std::size_t LocalizationCatalog::KeyCountForLocale(const std::string& localeCodeUtf8) const {
    const auto it = catalogs_.find(localeCodeUtf8);
    return (it == catalogs_.end()) ? 0u : it->second.size();
}

} // namespace DocStudio::Phase3Ext
