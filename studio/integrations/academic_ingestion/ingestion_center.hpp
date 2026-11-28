#pragma once

#include "../../core/doc_types.hpp"
#include "../../core/document_model.hpp"

#include <cstdint>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

namespace DocStudio::AcademicIngestion {

enum class IngestionSource : std::uint8_t {
    TecDigital = 0,
    OutlookGraph = 1,
    OutlookComLocal = 2,
    TeamsGraph = 3,
    TeamsLocalFolder = 4,
    WhatsAppShareOrFolder = 5,
    WhatsAppExportChat = 6,
    GoogleDriveOAuth = 7,
    GoogleDriveMcp = 8,
    GmailOAuth = 9,
    GmailMcp = 10,
    OneDriveGraph = 11,
    OneDriveLocalFolder = 12,
    LocalDrop = 13
};

enum class ConnectorLayer : std::uint8_t {
    OfficialApiOAuthPkce = 1,
    NativeMcpBridge = 2,
    LocalOsIntegration = 3,
    AuthenticatedEndpoint = 4
};

struct ConnectorPolicy {
    std::string providerIdUtf8; // "tec_digital", "outlook", "teams", "whatsapp", "gdrive", "gmail", "onedrive"
    bool oauthAllowedByTenant = true;
    bool mcpBridgeConfigured = false;
    bool localIntegrationAvailable = true;
    bool authenticatedEndpointEnabled = true;
};

struct ConnectorSelection {
    ConnectorLayer selectedLayer = ConnectorLayer::LocalOsIntegration;
    IngestionSource source = IngestionSource::LocalDrop;
    std::string reasonUtf8;
};

struct RawIncomingAttachment {
    std::string filenameUtf8;
    std::string mimeTypeUtf8;
    std::vector<std::uint8_t> bytes;
};

struct RawIncomingItem {
    IngestionSource source = IngestionSource::LocalDrop;
    std::string externalIdUtf8;
    std::string senderUtf8;
    std::string titleOrSubjectUtf8;
    std::string bodyTextUtf8;
    std::string receivedIsoDateUtf8; // e.g. "2026-11-28"
    std::string sourceUrlUtf8;
    std::vector<RawIncomingAttachment> attachments;
};

struct RoutingRule {
    std::string ruleIdUtf8;
    std::string courseCodeFilterUtf8;   // e.g. "FI2103" or "*"
    std::string extensionFilterUtf8;    // e.g. ".pptx", ".pdf", "*"
    std::string keywordFilterUtf8;      // e.g. "practica", "parcial"
    std::string targetNotebookUtf8;
    std::string targetSectionUtf8;
    std::string applyTagUtf8;
};

struct StoredAttachmentRecord {
    std::string sha256Hex;
    std::string filenameUtf8;
    std::string mimeTypeUtf8;
    std::size_t sizeBytes = 0;
    std::vector<IngestionSource> provenanceSources;
};

struct OrganizedInboxItem {
    std::string itemIdUtf8;
    IngestionSource source = IngestionSource::LocalDrop;
    std::string detectedCourseCodeUtf8; // e.g. "FI2103", "MA1103", "EL3307", or "GENERAL"
    std::string detectedCategoryUtf8;   // "Examen", "Tarea", "Practica", "Diapositivas", "Laboratorio", "Proyecto", "Pizarra", "Aviso"
    std::string targetNotebookUtf8;
    std::string targetSectionUtf8;
    std::vector<std::string> appliedTags;
    std::string titleUtf8;
    std::string summaryExcerptUtf8;
    std::vector<std::string> attachmentSha256s;
    bool archived = false;
    bool wasDuplicateAttachment = false;
};

struct ImportantAcademicEvent {
    std::string eventIdUtf8;
    std::string titleUtf8;
    std::string courseCodeUtf8;
    std::string categoryUtf8;      // "Examen", "Entrega", "Quiz", "Laboratorio", "Proyecto", "Clase"
    std::string dueDateIsoUtf8;    // "YYYY-MM-DD" (strictly empty -> never created when no date exists!)
    std::string dueTimeHhMmUtf8;   // "HH:MM" (24h, optional)
    std::string locationOrLinkUtf8;
    double gradeWeightPct = 0.0;   // e.g. 20.0 for "20%"
    double studyProgressPct = 0.0; // 0..100
    double priorityScore = 0.0;    // 0..100 computed from daysRemaining + weight + progress
    IngestionSource source = IngestionSource::LocalDrop;
    std::string sourceExcerptUtf8; // Mandatory provenance quote preventing hallucinated dates!
    std::vector<std::string> associatedAssetShas;
    bool postponed = false;
};

struct EventConflictWarning {
    std::string weekLabelUtf8;
    std::vector<std::string> conflictingEventIds;
    std::string recommendationUtf8;
};

struct PkceAuthChallenge {
    std::string codeVerifier;
    std::string codeChallengeS256;
    std::string authorizationUrlUtf8;
};

struct LiveHttpResponse {
    bool ok = false;
    int statusCode = 0;
    std::string bodyUtf8;
    std::string errorUtf8;
};

// Pure helpers: OAuth 2.0 PKCE (RFC 7636 with CSPRNG), live HTTPS WinHTTP Bearer transport,
// Google MCP payload, .eml parser, WhatsApp .txt parser
ConnectorSelection ResolveConnectorLayer(const ConnectorPolicy& policy);
PkceAuthChallenge BuildOAuthPkceRequest(
    const std::string& authEndpointUtf8,
    const std::string& clientIdUtf8,
    const std::string& redirectUriUtf8,
    const std::string& scopeUtf8,
    const std::string& stateUtf8);
LiveHttpResponse FetchJsonWithBearerWinHttp(
    const std::string& httpsUrlUtf8,
    const std::string& bearerTokenUtf8,
    int timeoutMs = 8000);
std::string BuildGoogleMcpToolCallJson(const std::string& toolNameUtf8, const std::string& queryUtf8, int maxResults = 25);
RawIncomingItem ParseEmlMessage(const std::string& rawEmlUtf8, IngestionSource source = IngestionSource::OutlookComLocal);
std::vector<RawIncomingItem> ParseWhatsAppExportTxt(const std::string& rawChatTxtUtf8, const std::string& chatNameUtf8 = "Grupo");

// Unified Academic Ingestion Center, Course Organizer & Smart Important-Events Engine (3.15)
class AcademicIngestionCenter {
public:
    AcademicIngestionCenter();

    void AddRoutingRule(RoutingRule rule);
    const std::vector<RoutingRule>& RoutingRules() const noexcept { return rules_; }

    // Ingests an item from any connector, deduplicates attachments by SHA-256, classifies course &
    // category, routes to notebook/section, and extracts zero-hallucination important events.
    OrganizedInboxItem IngestItem(const RawIncomingItem& item, const std::string& referenceTodayIso = "2026-11-28");

    // Scans a watched local folder (e.g. WhatsApp Desktop downloads / Teams synced folder / Outlook drop)
    std::size_t ScanWatchedDirectory(
        const std::filesystem::path& dir,
        IngestionSource source,
        const std::string& referenceTodayIso = "2026-11-28");

    bool ArchiveInboxItem(const std::string& itemIdUtf8);
    bool PostponeEvent(const std::string& eventIdUtf8, int addDays);
    std::string AddManualEvent(ImportantAcademicEvent ev, const std::string& referenceTodayIso = "2026-11-28");

    const std::vector<OrganizedInboxItem>& Inbox() const noexcept { return inbox_; }
    const std::unordered_map<std::string, StoredAttachmentRecord>& BlobStore() const noexcept { return blobs_; }
    const std::vector<ImportantAcademicEvent>& Events() const noexcept { return events_; }

    std::size_t TotalAttachmentsIngested() const noexcept { return totalAttachmentsSeen_; }
    std::size_t UniqueBlobsStored() const noexcept { return blobs_.size(); }
    std::size_t DuplicateAttachmentsDeduplicated() const noexcept { return duplicateBlobsSkipped_; }

    // Recomputes priority scores & detects exam/deliverable collisions within `windowDays`
    std::vector<EventConflictWarning> DetectConflictsAndRescore(const std::string& referenceTodayIso, int windowDays = 2);

    // Exports all extracted important events as RFC-5545 .ics calendar (compatible with Google/Outlook Calendar)
    std::string ExportIcsCalendar() const;

    // Converts a slide/document item into annotatable pages inside DocumentModel
    // (with optional "slide + side notes margin" layout!)
    bool MaterializeItemIntoDocument(
        const std::string& itemIdUtf8,
        DocumentModel& doc,
        bool slideWithSideNotesMargin = true) const;

    // Direct standalone event extractor for unit testing
    static std::vector<ImportantAcademicEvent> ExtractImportantEventsFromText(
        const std::string& titleUtf8,
        const std::string& bodyUtf8,
        const std::string& detectedCourseUtf8,
        IngestionSource source,
        const std::string& referenceTodayIso);

    static std::string DetectCourseCode(const std::string& textUtf8);
    static std::string DetectCategory(const std::string& textUtf8, const std::string& filenameUtf8 = "");

private:
    std::vector<RoutingRule> rules_;
    std::vector<OrganizedInboxItem> inbox_;
    std::unordered_map<std::string, StoredAttachmentRecord> blobs_;
    std::unordered_map<std::string, std::vector<std::uint8_t>> blobPayloads_;
    std::vector<ImportantAcademicEvent> events_;
    std::uint64_t nextItemSeq_ = 1;
    std::uint64_t nextEventSeq_ = 1;
    std::size_t totalAttachmentsSeen_ = 0;
    std::size_t duplicateBlobsSkipped_ = 0;
};

} // namespace DocStudio::AcademicIngestion
