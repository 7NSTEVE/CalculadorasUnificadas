#pragma once

#include "doc_types.hpp"
#include "document_model.hpp"
#include "structured_database.hpp"
#include "../media/youtube_native_engine.hpp"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

namespace DocStudio::Phase3Ext {

// ============================================================================
// 3.3 Organization: OneNote 4-Level Hierarchy, Nested Tags, Smart Folders,
// Recycle Bin & Per-Page Snapshots
// ============================================================================

struct HierarchyPage {
    std::string pageId;
    std::string titleUtf8;
    std::string parentPageId; // non-empty => Subpage (4th level!)
    std::vector<std::string> nestedTags; // e.g. "#fisica/termodinamica/parcial2"
    bool favorite = false;
    bool inTrash = false;
    std::uint64_t lastAccessedEpochSec = 0;
};

struct HierarchySection {
    std::string sectionId;
    std::string titleUtf8;
    std::string accentColorHex = "#1A73E8FF";
    std::vector<HierarchyPage> pages;
};

struct HierarchyNotebook {
    std::string notebookId;
    std::string titleUtf8;
    std::string folderPathUtf8; // arbitrary folder nesting
    std::string coverColorHex = "#0B57D0FF";
    std::vector<HierarchySection> sections;
};

class NotebookHierarchyManager {
public:
    void AddNotebook(HierarchyNotebook nb);
    bool AddSection(const std::string& notebookId, HierarchySection sec);
    bool AddPageOrSubpage(const std::string& notebookId, const std::string& sectionId, HierarchyPage page);
    bool SoftDeletePageToTrash(const std::string& pageId);
    bool RestorePageFromTrash(const std::string& pageId);

    // Queries: hierarchical tag prefix "#fisica" matches "#fisica/termo", favorites, recents, smart query
    std::vector<HierarchyPage> FindPagesByNestedTagPrefix(const std::string& tagPrefixUtf8) const;
    std::vector<HierarchyPage> Favorites() const;
    std::vector<HierarchyPage> Recents(std::size_t maxCount = 10) const;
    std::vector<HierarchyPage> TrashItems() const;
    std::size_t TotalActivePages() const;

private:
    std::vector<HierarchyNotebook> notebooks_;
};

// ============================================================================
// 3.5 Outliner, Blocks, Wikilinks, Backlinks & Transclusion
// ============================================================================

struct OutlineBlock {
    std::string blockId;
    std::string parentBlockId;
    std::string kindUtf8 = "paragraph"; // paragraph, heading, callout, toggle, code, kanban_card
    std::string contentUtf8;
    bool collapsed = false;
    std::string transcludeTargetBlockId; // ![[block_id]]
};

struct WikilinkIndexResult {
    std::vector<std::string> outgoingTargets;
    std::vector<std::string> backlinkSources;
    std::vector<std::string> unlinkedMentions;
};

class BlockOutlinerEngine {
public:
    void AddBlock(OutlineBlock b);
    bool SetCollapsed(const std::string& blockId, bool collapsed);
    std::string ResolveTranscludedText(const std::string& blockId) const;
    WikilinkIndexResult AnalyzeLinksForNote(const std::string& noteTitleUtf8) const;
    std::vector<OutlineBlock> VisibleBlocks() const;

private:
    std::vector<OutlineBlock> blocks_;
};

// ============================================================================
// 3.6 Lecture Audio Sync + Spectral Noise Gate + Shared WSOLA Export
// ============================================================================

class LectureAudioEnhancer {
public:
    // Applies deterministic spectral/amplitude noise gate (attenuates stationary classroom HVAC hum
    // below threshold while preserving speech bursts above threshold).
    static std::vector<std::int16_t> SuppressBackgroundNoisePcm16(
        const std::vector<std::int16_t>& input,
        std::int16_t noiseFloorThreshold = 320,
        double attenuationFactor = 0.08);

    // Links audio playback speed to the shared WSOLA engine (0.25x .. 3.0x pitch-preserving)
    static std::vector<std::int16_t> TimeScaleLectureAudio(
        const std::vector<std::int16_t>& input,
        std::uint32_t sampleRateHz,
        double speedFactor);

    static std::string ExportTranscriptSrt(const std::vector<YoutubeNative::YoutubeSubtitleCue>& cues);
};

// ============================================================================
// 3.7 Handwriting Reflow, Straightening & Custom Paper Templates
// ============================================================================

struct CustomPaperTemplate {
    std::string templateId;
    std::string nameUtf8;
    PaperPattern baseStyle = PaperPattern::Ruled;
    double lineSpacingPt = 24.0;
    double marginLeftPt = 54.0;
    DocColor paperBgColor = DocColor::RGBA(252, 251, 248, 255);
    DocColor lineColor = DocColor::RGBA(198, 212, 232, 255);
};

class HandwritingAndTemplateService {
public:
    // Straightens tilted handwriting stroke baselines to horizontal yTarget without distorting letters
    static void StraightenStrokesBaseline(std::vector<AnnotationObject>& strokes, double targetY);

    // Reflows horizontal handwriting words to wrap cleanly within `maxLineWidthPt`
    static std::size_t ReflowHandwritingToWidth(
        std::vector<AnnotationObject>& strokes,
        double leftMarginPt,
        double maxLineWidthPt,
        double lineHeightPt);

    void RegisterTemplate(CustomPaperTemplate tpl);
    const CustomPaperTemplate* FindTemplate(const std::string& templateId) const;
    const std::vector<CustomPaperTemplate>& Templates() const noexcept { return templates_; }

private:
    std::vector<CustomPaperTemplate> templates_;
};

// ============================================================================
// 3.9 Sandboxed WASM / Extension Plugin Host (Safe Capability Guard)
// ============================================================================

struct PluginManifest {
    std::string pluginId;
    std::string nameUtf8;
    std::string versionUtf8;
    std::vector<std::string> requestedPermissions; // e.g. "doc.read", "doc.write", "network"
    std::string entryWasmPathUtf8;
};

struct PluginExecutionResult {
    bool ok = false;
    bool deniedBySandbox = false;
    bool caughtPluginFault = false;
    std::string outputJsonUtf8;
    std::string diagnosticUtf8;
};

class SandboxedPluginHost {
public:
    bool InstallPlugin(const PluginManifest& manifest, const std::vector<std::string>& grantedPermissions, std::string* outErr = nullptr);
    bool RegisterNativeSandboxHandler(const std::string& pluginId, std::function<std::string(const std::string&)> handler);
    PluginExecutionResult InvokePlugin(const std::string& pluginId, const std::string& requiredPermission, const std::string& inputJsonUtf8);
    std::size_t InstalledCount() const noexcept { return plugins_.size(); }

private:
    struct LoadedPlugin {
        PluginManifest manifest;
        std::vector<std::string> grantedPermissions;
        std::function<std::string(const std::string&)> handler;
    };
    std::unordered_map<std::string, LoadedPlugin> plugins_;
};

// ============================================================================
// 3.12 Extended Format Migration (OneNote MS-ONESTORE, Evernote ENEX,
// Goodnotes Black-Box ZIP/PDF, Markdown + Inline SVG Ink & LaTeX)
// ============================================================================

struct FormatImportReport {
    bool ok = false;
    std::string formatUtf8;
    std::size_t pagesImported = 0;
    std::size_t textBlocksImported = 0;
    std::size_t strokesImported = 0;
    std::string diagnosticUtf8;
};

class ExtendedFormatMigration {
public:
    // Parses Microsoft MS-ONESTORE / OneNote .one binary header & UTF-16LE/UTF-8 text properties
    static FormatImportReport ImportOneNoteBinaryBytes(const std::vector<std::uint8_t>& bytes, DocumentModel& outDoc);

    // Parses Evernote .enex XML (<note><title>...</title><content>...</content></note>)
    static FormatImportReport ImportEvernoteEnexXml(const std::string& enexXmlUtf8, DocumentModel& outDoc);

    // Parses black-box Goodnotes archive (ZIP with pages/notes/pdf) without decompiling proprietary code
    static FormatImportReport ImportGoodnotesArchiveBytes(const std::vector<std::uint8_t>& zipBytes, DocumentModel& outDoc);

    // Exports DocumentModel to portable Markdown with embedded vector SVG ink + LaTeX math blocks
    static std::string ExportDocumentToMarkdownWithSvgInk(const DocumentModel& doc);
};

// ============================================================================
// 3.13 Presenter Mode & Class Notebook (Teacher Library + Student Copies)
// ============================================================================

struct PresenterState {
    bool secondScreenActive = false;
    bool screenFrozen = false;
    bool laserPointerActive = false;
    DocPoint laserPos{};
    std::string privateSpeakerNotesUtf8; // hidden from projected audience view!
};

class ClassNotebookManager {
public:
    void SetContentLibraryPage(std::string pageId, std::string titleUtf8, std::string bodyUtf8);
    void AddStudent(std::string studentId, std::string displayNameUtf8);
    std::size_t DistributePageToAllStudents(const std::string& contentLibraryPageId);
    bool CanStudentEditContentLibrary() const noexcept { return false; } // Read-only for students
    bool CanStudentAccessOtherStudent(const std::string& actorStudentId, const std::string& targetStudentId) const noexcept {
        return actorStudentId == targetStudentId;
    }
    std::size_t StudentPageCount(const std::string& studentId) const;

private:
    struct PageCopy { std::string pageId; std::string titleUtf8; std::string bodyUtf8; };
    std::unordered_map<std::string, PageCopy> contentLibrary_;
    std::unordered_map<std::string, std::vector<PageCopy>> studentSections_;
};

// ============================================================================
// 3.14 Externalized Localization Catalog (ES / EN + RTL support)
// ============================================================================

class LocalizationCatalog {
public:
    LocalizationCatalog();
    bool LoadLocaleJson(const std::string& localeCodeUtf8, const std::string& jsonCatalogUtf8);
    bool SetActiveLocale(const std::string& localeCodeUtf8);
    const std::string& ActiveLocale() const noexcept { return activeLocale_; }
    bool IsRightToLeft() const noexcept;
    std::string Tr(const std::string& keyUtf8, const std::string& fallbackUtf8 = "") const;
    std::size_t KeyCountForLocale(const std::string& localeCodeUtf8) const;

private:
    std::string activeLocale_ = "es";
    std::unordered_map<std::string, std::unordered_map<std::string, std::string>> catalogs_;
};

} // namespace DocStudio::Phase3Ext
