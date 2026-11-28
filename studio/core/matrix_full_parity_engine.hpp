#pragma once

#include "audio_timeline.hpp"
#include "command_stack.hpp"
#include "doc_types.hpp"
#include "document_model.hpp"
#include "../pdf/winrt_adapters.hpp"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace DocStudio {
class AiProviderVault;
}

namespace DocStudio::ParityEngine {

// ============================================================================
// 2A. Notebook Custom Covers & Draw-On-Cover (GN-ORG-002, NF-ORG-003, NS-ORG-002..004, FX-EDIT-058)
// ============================================================================

struct NotebookCoverSpec {
    std::string presetIdUtf8 = "porcelana_ingenieria"; // porcelana_ingenieria, grafito, botanico, terracota, imagen
    std::string titleUtf8 = "Cuaderno de Ingenieria";
    std::string subtitleUtf8;
    DocColor primaryColor = DocColor::RGBA(36, 99, 235, 255);
    DocColor accentColor = DocColor::RGBA(244, 246, 250, 255);
    std::vector<std::uint8_t> customImagePng;
    std::vector<AnnotationObject> coverInkStrokes; // Draw-on-cover support (NS-ORG-004)
};

RasterImageBgra32 RenderNotebookCoverPreview(const NotebookCoverSpec& cover, int widthPx = 240, int heightPx = 320);

// ============================================================================
// 2B. Page Reordering, Cross-Section Move, Merge/Duplicate & Editable PDF Outline
//     (FX-EDIT-056, ON-ORG-006..007, FX-ORG-012, FX-PDF-044, FX-PDF-046, NT-ORG-009)
// ============================================================================

bool ReorderDocumentPage(DocumentModel& doc, std::size_t fromIdx, std::size_t toIdx);
bool MovePageBetweenDocuments(DocumentModel& srcDoc, std::size_t srcPageIdx, DocumentModel& dstDoc, std::size_t dstInsertIdx);
bool MergeDocuments(DocumentModel& dstDoc, const DocumentModel& srcDoc);
DocumentModel DuplicateDocumentDeep(const DocumentModel& srcDoc, const std::string& newTitleUtf8);
bool UpsertEditableBookmarkOutline(DocumentModel& doc, const std::string& titleUtf8, std::size_t pageIdx0, int level = 0);
bool RenameBookmarkOutline(DocumentModel& doc, std::size_t bookmarkIdx, const std::string& newTitleUtf8);

// ============================================================================
// 2C. Handwritten Spellcheck (ES/EN Levenshtein) & Per-Note Language (GN-INK-021, MS-UI-084..085)
// ============================================================================

struct SpellSuggestion {
    std::string originalWordUtf8;
    bool misspelled = false;
    std::vector<std::string> suggestions;
};

class HandwritingSpellchecker {
public:
    static std::vector<SpellSuggestion> CheckText(
        const std::string& textUtf8,
        const std::string& noteLanguageCode = "es-CR",
        bool recognizeEnglishAlongside = true);
    static int LevenshteinDistance(const std::string& a, const std::string& b);
};

// ============================================================================
// 2D. Live Markdown Block Editor & Round-Trip (OB-EDIT-021, OB-ORG-003, NO-EDIT-015..022)
// ============================================================================

std::size_t ImportMarkdownBlocksIntoDocument(
    DocumentModel& doc,
    CommandStack& cmdStack,
    ObjectTarget target,
    const std::string& markdownUtf8);
std::string ExportDocumentToMarkdownBlocks(const DocumentModel& doc);

// ============================================================================
// 3. Multi-Speaker Audio Diarization, WASAPI Loopback Probe & Meeting Notes
//    (NT-AUD-055, NT-AUD-058, NO-AUD-072, GN-AUD-056..059, AP-AUD-063)
// ============================================================================

struct DiarizedSpeakerTurn {
    std::string speakerLabelUtf8; // "Hablante 1", "Hablante 2", ...
    std::uint64_t startMs = 0;
    std::uint64_t endMs = 0;
    double meanZeroCrossRate = 0.0;
    std::string transcriptUtf8;
};

struct MeetingSummaryReport {
    std::string titleUtf8;
    std::string summaryUtf8;
    std::vector<std::string> actionItemsUtf8;
    std::vector<DiarizedSpeakerTurn> turns;
    std::string icsCalendarUtf8;
};

std::vector<DiarizedSpeakerTurn> DiarizeMonoPcm16MultiSpeaker(
    const std::vector<std::int16_t>& pcm,
    std::uint32_t sampleRateHz,
    int maxSpeakers = 4);
bool ProbeWasapiLoopbackAvailable(std::string* outDetail = nullptr);
MeetingSummaryReport BuildMeetingNotesFromTranscript(
    const std::string& meetingTitleUtf8,
    const std::vector<DiarizedSpeakerTurn>& turns,
    const std::string& dateIso = "2026-11-28");

// ============================================================================
// 4. Custom Reusable AI Agent Skills, Event Triggers, AI Workflows & Credit Ledger
//    (GN-AI-070..071, ON-AI-065..069, NO-AI-076..085, MS-AI-063..066)
// ============================================================================

struct CustomAgentSkill {
    std::string skillIdUtf8;
    std::string nameUtf8;
    std::string triggerEventUtf8; // "manual", "on_page_save", "on_pdf_import", "on_audio_stop"
    std::string workflowActionUtf8; // "summarize", "tasks", "study_plan", "rewrite", "proofread", "quiz", "diagram"
    bool enabled = true;
};

struct AiWorkflowOutput {
    bool ok = false;
    std::string workflowIdUtf8;
    std::string resultMarkdownUtf8;
    std::vector<std::string> extractedItems;
    std::vector<std::uint8_t> synthesizedDiagramPng;
    std::uint32_t creditsUsed = 0;
    std::string providerModeUtf8; // "local_spellcheck" | "cloud_configured" | "unconfigured"
};

class CustomAgentSkillsEngine {
public:
    CustomAgentSkillsEngine();

    void RegisterSkill(CustomAgentSkill skill);
    const std::vector<CustomAgentSkill>& Skills() const noexcept { return skills_; }
    std::vector<AiWorkflowOutput> FireTrigger(
        const std::string& triggerEventUtf8,
        const DocumentModel& doc,
        const AiProviderVault* vault = nullptr);

    AiWorkflowOutput RunWorkflow(
        const std::string& workflowActionUtf8,
        const DocumentModel& doc,
        const std::string& userPromptUtf8 = "",
        const AiProviderVault* vault = nullptr);

    std::uint32_t MonthlyCreditLimit() const noexcept { return monthlyCreditLimit_; }
    std::uint32_t CreditsConsumed() const noexcept { return creditsConsumed_; }
    void SetMonthlyCreditLimit(std::uint32_t lim) noexcept { monthlyCreditLimit_ = lim; }

    static bool SynthesizeProceduralDiagramPng(
        const std::string& titleUtf8,
        int widthPx,
        int heightPx,
        std::vector<std::uint8_t>& outPng);

private:
    std::vector<CustomAgentSkill> skills_;
    std::uint32_t monthlyCreditLimit_ = 1000u;
    std::uint32_t creditsConsumed_ = 0u;
};

// ============================================================================
// 5. Annotations-Only PDF Export, Native Format Archives, Graph OneNote & Plugin Sandbox
//    (GN-EXT-085, FX-EXT-082, NF-EXT-060, ON-EXT-092..097, OB-EXT-100)
// ============================================================================

bool ExportAnnotationsOnlyPdf(const DocumentModel& doc, std::vector<std::uint8_t>& outPdfBytes, std::string* outErr = nullptr);
bool ExportNativeCompatPackage(const DocumentModel& doc, const std::string& formatExt, std::vector<std::uint8_t>& outBytes, std::string* outErr = nullptr);
bool ImportNativeCompatPackage(const std::vector<std::uint8_t>& bytes, const std::string& formatExt, DocumentModel& outDoc, std::string* outErr = nullptr);
std::string BuildOneNoteGraphPageHtml(const DocumentModel& doc);
std::string BuildOneNoteGraphEndpointUrl(const std::string& resourceKind, const std::string& idUtf8 = "");

struct PluginManifest {
    std::string idUtf8;
    std::string nameUtf8;
    std::string versionUtf8;
    std::vector<std::string> requestedPermissions;
    bool sandboxApproved = false;
};

class SandboxedPluginRegistry {
public:
    bool RegisterPluginManifestJson(const std::string& manifestJsonUtf8, std::string* outErr = nullptr);
    const std::vector<PluginManifest>& Plugins() const noexcept { return plugins_; }
private:
    std::vector<PluginManifest> plugins_;
};

// ============================================================================
// 6. Team Workspaces, RBAC, Public Gallery, Version Snapshots, Offline Sync Policy & Biometrics
//    (COL + SYNC + Quick Note)
// ============================================================================

enum class CollabRole : std::uint8_t { Viewer = 0, Commenter = 1, Editor = 2, Owner = 3 };

struct WorkspaceMember {
    std::string userIdUtf8;
    std::string displayNameUtf8;
    CollabRole role = CollabRole::Viewer;
};

struct GalleryTemplateItem {
    std::string templateIdUtf8;
    std::string titleUtf8;
    std::string authorUtf8;
    std::string categoryUtf8;
    std::vector<std::uint8_t> cudocSnapshotBytes;
};

struct VersionSnapshotEntry {
    std::string snapshotIdUtf8;
    std::string labelUtf8;
    std::uint64_t timestampSec = 0;
    std::vector<std::uint8_t> cudocBytes;
};

struct SyncPolicyConfig {
    bool wifiOnly = false;
    bool e2eeEnabled = false;
    bool offlineCacheEnabled = true;
    std::vector<std::string> excludedNotebooks;
};

class CollabWorkspaceManager {
public:
    void SetMemberRole(const std::string& userIdUtf8, const std::string& displayNameUtf8, CollabRole role);
    bool CanUserPerform(const std::string& userIdUtf8, const std::string& actionUtf8) const noexcept;
    const std::vector<WorkspaceMember>& Members() const noexcept { return members_; }

    std::string PublishToGallery(const DocumentModel& doc, const std::string& authorUtf8, const std::string& categoryUtf8);
    bool InstantiateFromGallery(const std::string& templateIdUtf8, DocumentModel& outDoc) const;
    const std::vector<GalleryTemplateItem>& Gallery() const noexcept { return gallery_; }

    std::string CreateVersionSnapshot(const DocumentModel& doc, const std::string& labelUtf8);
    bool RestoreVersionSnapshot(const std::string& snapshotIdUtf8, DocumentModel& outDoc) const;
    const std::vector<VersionSnapshotEntry>& Snapshots() const noexcept { return snapshots_; }

    SyncPolicyConfig& SyncPolicy() noexcept { return syncPolicy_; }
    const SyncPolicyConfig& SyncPolicy() const noexcept { return syncPolicy_; }
    bool ShouldSyncNow(const std::string& notebookIdUtf8, bool onMeteredCellular) const noexcept;

    static bool ProbeWindowsBiometricHelloAvailable(std::string* outDetail = nullptr);

private:
    std::vector<WorkspaceMember> members_;
    std::vector<GalleryTemplateItem> gallery_;
    std::vector<VersionSnapshotEntry> snapshots_;
    SyncPolicyConfig syncPolicy_{};
    std::uint64_t seq_ = 1;
};

} // namespace DocStudio::ParityEngine
