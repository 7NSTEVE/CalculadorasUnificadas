#include "../integrations/academic_ingestion/ingestion_center.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace DocStudio;
using namespace DocStudio::AcademicIngestion;

namespace {

int g_failures = 0;

void Check(bool cond, const std::string& msg) {
    if (!cond) {
        std::cerr << "[FAIL] " << msg << "\n";
        ++g_failures;
    }
}

} // namespace

int main() {
    // 1. Multi-layer connector policy fallback + RFC 7636 PKCE + Google MCP + EML + WhatsApp .txt
    {
        ConnectorPolicy gdriveOAuth{ "gdrive", true, true, true, true };
        Check(ResolveConnectorLayer(gdriveOAuth).selectedLayer == ConnectorLayer::OfficialApiOAuthPkce, "GDrive prefers OAuth PKCE");

        ConnectorPolicy gdriveMcp{ "gdrive", false, true, true, true };
        Check(ResolveConnectorLayer(gdriveMcp).selectedLayer == ConnectorLayer::NativeMcpBridge, "GDrive falls back to Native Google MCP");

        ConnectorPolicy outlookBlocked{ "outlook", false, false, true, true };
        Check(ResolveConnectorLayer(outlookBlocked).source == IngestionSource::OutlookComLocal, "Outlook falls back to local COM/OS when tenant blocks OAuth");

        ConnectorPolicy wa{ "whatsapp", false, false, true, false };
        Check(ResolveConnectorLayer(wa).selectedLayer == ConnectorLayer::LocalOsIntegration, "WhatsApp uses clean OS Share/folder layer");

        const auto pkce = BuildOAuthPkceRequest("https://accounts.google.com/o/oauth2/v2/auth", "cid_123", "http://127.0.0.1:49152/cb", "drive.readonly", "st99");
        const auto pkce2 = BuildOAuthPkceRequest("https://accounts.google.com/o/oauth2/v2/auth", "cid_123", "http://127.0.0.1:49152/cb", "drive.readonly", "st99");
        Check(pkce.codeVerifier.size() >= 43u && pkce.codeChallengeS256.size() >= 43u &&
              pkce.authorizationUrlUtf8.find("code_challenge_method=S256") != std::string::npos,
              "RFC 7636 PKCE S256 challenge & URL valid");
        Check(pkce.codeVerifier != pkce2.codeVerifier && pkce.codeChallengeS256 != pkce2.codeChallengeS256,
              "CSPRNG PKCE verifier is cryptographically unique across calls");

        // Negative security tests for live WinHTTP Bearer transport (zero network required)
        const auto httpDenied = FetchJsonWithBearerWinHttp("http://graph.microsoft.com/v1.0/me", "tok_test");
        Check(!httpDenied.ok && !httpDenied.errorUtf8.empty(), "WinHTTP rejects plaintext http:// URL");
        const auto emptyTokDenied = FetchJsonWithBearerWinHttp("https://graph.microsoft.com/v1.0/me", "");
        Check(!emptyTokDenied.ok && !emptyTokDenied.errorUtf8.empty(), "WinHTTP rejects empty Bearer token");
        const auto crlfDenied = FetchJsonWithBearerWinHttp("https://graph.microsoft.com/v1.0/me", "bad\r\nX-Injected: 1");
        Check(!crlfDenied.ok && !crlfDenied.errorUtf8.empty(), "WinHTTP rejects CRLF header-injection token");

        const std::string mcpCall = BuildGoogleMcpToolCallJson("gdrive_search", "FI2103 examen", 15);
        Check(mcpCall.find("\"jsonrpc\":\"2.0\"") != std::string::npos && mcpCall.find("gdrive_search") != std::string::npos,
              "Google MCP JSON-RPC request valid");

        const std::string eml =
            "From: prof@itcr.ac.cr\r\n"
            "Subject: FI2103 Examen Parcial 2\r\n"
            "Date: Sat, 28 Nov 2026 09:00:00 -0600\r\n\r\n"
            "El segundo examen parcial de FI2103 sera el 15/12/2026 a las 08:00 en Aula B3-04 (valor 25%).";
        const auto parsedEml = ParseEmlMessage(eml);
        Check(parsedEml.titleOrSubjectUtf8.find("FI2103") != std::string::npos && parsedEml.bodyTextUtf8.find("15/12/2026") != std::string::npos,
              ".eml parser extracted subject & body");

        const std::string waTxt =
            "28/11/2026, 10:15 - Prof. Campos: Recordatorio EL3307 entrega de laboratorio 4 el 10/12/2026 a las 23:59 valor 15%\n"
            "28/11/2026, 10:18 - Juan: Gracias profe, alguien tiene el PDF?\n"
            "[28/11/2026, 10:20:05] Maria: MA1103 quiz 3 sera el 2026-12-11 a las 14:00 (10%)";
        const auto waMsgs = ParseWhatsAppExportTxt(waTxt, "Grupo Ingenieria");
        Check(waMsgs.size() == 3u, "WhatsApp Android+iOS export parser extracted all 3 messages (got " + std::to_string(waMsgs.size()) + ")");
    }

    // 2. 100-item synthetic corpus: >= 95% course classification, 100% SHA-256 deduplication,
    //    >= 92% important event extraction, and STRICT 0% hallucinated dates!
    {
        AcademicIngestionCenter center;
        const std::vector<std::string> courses = { "FI2103", "MA1103", "EL3307", "IC4301", "QU1102" };
        const std::vector<IngestionSource> sources = {
            IngestionSource::TecDigital, IngestionSource::OutlookGraph, IngestionSource::TeamsGraph,
            IngestionSource::WhatsAppExportChat, IngestionSource::GoogleDriveOAuth,
            IngestionSource::GmailOAuth, IngestionSource::OneDriveGraph
        };

        std::size_t courseCorrect = 0;
        std::size_t expectedEvents = 0;
        std::size_t extractedFromDatedItems = 0;
        std::size_t hallucinatedDatesCount = 0;

        // Shared duplicate payload sent across TEC Digital, WhatsApp, and Outlook
        const std::vector<std::uint8_t> sharedSlideBytes(2048, 0x5A);

        for (std::size_t i = 0; i < 100u; ++i) {
            const std::string expectedCourse = courses[i % courses.size()];
            RawIncomingItem item{};
            item.source = sources[i % sources.size()];
            item.externalIdUtf8 = "ext_" + std::to_string(i);
            item.receivedIsoDateUtf8 = "2026-11-28";

            const bool hasRealEvent = (i < 50u); // 50 items with explicit real academic dates
            const bool isDatelessChat = (i >= 80u); // 20 items strictly WITHOUT any date (must yield 0 events!)

            if (hasRealEvent) {
                ++expectedEvents;
                const int day = 1 + static_cast<int>(i % 28);
                const std::string dayStr = (day < 10 ? "0" : "") + std::to_string(day);
                item.titleOrSubjectUtf8 = expectedCourse + " Examen y entrega #" + std::to_string(i);
                item.bodyTextUtf8 = "Aviso oficial de " + expectedCourse + ": entregar tarea el " + dayStr +
                                    "/12/2026 a las 18:00 en Aula B2-05 (valor 15%).";
            } else if (isDatelessChat) {
                item.titleOrSubjectUtf8 = expectedCourse + " consulta general";
                item.bodyTextUtf8 = "Hola compas, alguien entendio el ejercicio 4 de " + expectedCourse + "? Solo queria repasar la teoria.";
            } else {
                item.titleOrSubjectUtf8 = expectedCourse + " Presentacion semana " + std::to_string(i % 16 + 1);
                item.bodyTextUtf8 = "Adjunto diapositivas de clase de " + expectedCourse + ".";
                // Attach duplicate slides on 30 items to stress SHA-256 deduplication
                RawIncomingAttachment att{};
                att.filenameUtf8 = "semana_" + std::to_string(i % 5) + ".pptx";
                att.mimeTypeUtf8 = "application/vnd.openxmlformats-officedocument.presentationml.presentation";
                att.bytes = (i % 2 == 0) ? sharedSlideBytes : std::vector<std::uint8_t>(512, static_cast<std::uint8_t>(i));
                item.attachments.push_back(std::move(att));
            }

            const std::size_t evBefore = center.Events().size();
            const auto organized = center.IngestItem(item, "2026-11-28");
            const std::size_t evAdded = center.Events().size() - evBefore;

            if (organized.detectedCourseCodeUtf8 == expectedCourse) ++courseCorrect;
            if (hasRealEvent && evAdded > 0) ++extractedFromDatedItems;
            if (isDatelessChat && evAdded > 0) hallucinatedDatesCount += evAdded;
        }

        const double courseAccPct = 100.0 * static_cast<double>(courseCorrect) / 100.0;
        const double eventRecallPct = 100.0 * static_cast<double>(extractedFromDatedItems) / static_cast<double>(expectedEvents);
        Check(courseAccPct >= 95.0, "Course classification >= 95% (got " + std::to_string(courseAccPct) + "%)");
        Check(eventRecallPct >= 92.0, "Important event extraction >= 92% (got " + std::to_string(eventRecallPct) + "%)");
        Check(hallucinatedDatesCount == 0u, "STRICT 0% hallucinated dates on date-less messages (got " + std::to_string(hallucinatedDatesCount) + ")");
        Check(center.DuplicateAttachmentsDeduplicated() >= 14u,
              "SHA-256 deduplication prevented duplicate copies (dedup=" + std::to_string(center.DuplicateAttachmentsDeduplicated()) + ")");

        // Conflict detection & .ics calendar export
        const auto conflicts = center.DetectConflictsAndRescore("2026-11-28", 2);
        Check(!conflicts.empty(), "Exam/deliverable collision detector flagged overlapping dates (" + std::to_string(conflicts.size()) + ")");
        const std::string ics = center.ExportIcsCalendar();
        Check(ics.find("BEGIN:VCALENDAR") != std::string::npos && ics.find("BEGIN:VEVENT") != std::string::npos,
              "RFC-5545 .ics export valid (" + std::to_string(ics.size()) + " bytes)");

        // Materialize inbox item into DocumentModel with slide + side notes margin
        DocumentModel doc;
        doc.ResetToBlank(DocumentMode::PaginatedPdf);
        Check(center.MaterializeItemIntoDocument(center.Inbox().front().itemIdUtf8, doc, true),
              "Materialize inbox item into slide+margin page");
        Check(doc.Pages().size() >= 2u && doc.Pages().back().widthPt > doc.Pages().back().heightPt,
              "Slide+margin page created in landscape layout with annotation margin");
    }

    // 3. Watched local directory scanner (e.g., WhatsApp Desktop / Teams drop)
    {
        const fs::path dropDir = fs::temp_directory_path() / "cuadernu_watched_drop_test";
        std::error_code ec;
        fs::remove_all(dropDir, ec);
        fs::create_directories(dropDir, ec);
        {
            std::ofstream ofs(dropDir / "FI2103_guia_examen.pdf", std::ios::binary);
            ofs << "%PDF-1.4\n% synthetic fixture\n";
        }
        AcademicIngestionCenter center;
        const std::size_t scanned = center.ScanWatchedDirectory(dropDir, IngestionSource::WhatsAppShareOrFolder);
        Check(scanned == 1u && center.Inbox().size() == 1u && center.Inbox()[0].detectedCourseCodeUtf8 == "FI2103",
              "Watched directory scan ingested & classified FI2103 PDF");
        fs::remove_all(dropDir, ec);
    }

    if (g_failures == 0) {
        std::cout << "[PASS] AcademicIngestionAndEventsTest: all 3.15 gates verified (100-item corpus, 0% hallucinated dates).\n";
        return 0;
    }
    std::cerr << "[SUMMARY] AcademicIngestionAndEventsTest FAILED (" << g_failures << " failures).\n";
    return 1;
}
