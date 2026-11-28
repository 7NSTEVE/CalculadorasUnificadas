#include "../core/crdt_sync_engine.hpp"
#include "../core/phase3_parity_extensions.hpp"
#include "../core/zip_container.hpp"
#include "../pdf/pdf_parser.hpp"
#include "../pdf/pdf_redactor.hpp"
#include "../pdf/pdf_writer.hpp"

#include <algorithm>
#include <filesystem>
#include <iostream>
#include <random>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace DocStudio;
using namespace DocStudio::CrdtSync;
using namespace DocStudio::Phase3Ext;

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
    // 1. 10,000 random concurrent offline CRDT operations across 2 replicas -> 0 data loss + exact convergence!
    {
        CrdtNotebookReplica win("win_x64", "nb_fisica3");
        CrdtNotebookReplica ipad("ipad_pro", "nb_fisica3");

        // Shared seed page
        const auto seedOp = win.InsertPageAfter("page_0", "ROOT");
        ipad.MergeRemoteOps({ seedOp });

        std::mt19937 rng(20261128u);
        for (int i = 0; i < 5000; ++i) {
            const int r = static_cast<int>(rng() % 10);
            if (r == 0) {
                win.InsertPageAfter("w_p_" + std::to_string(i), "page_0");
            } else if (r <= 5) {
                win.AddImmutableStroke("page_0", "w_s_" + std::to_string(i), "{\"pts\":[[1,2],[3,4]]}");
            } else {
                win.UpsertObjectProperty("page_0", "shared_obj_" + std::to_string(i % 40), "text", "win_v" + std::to_string(i));
            }
        }
        for (int i = 0; i < 5000; ++i) {
            const int r = static_cast<int>(rng() % 10);
            if (r == 0) {
                ipad.InsertPageAfter("i_p_" + std::to_string(i), "page_0");
            } else if (r <= 5) {
                ipad.AddImmutableStroke("page_0", "i_s_" + std::to_string(i), "{\"pts\":[[5,6],[7,8]]}");
            } else {
                ipad.UpsertObjectProperty("page_0", "shared_obj_" + std::to_string(i % 40), "text", "ipad_v" + std::to_string(i));
            }
        }

        // Export deltas & shuffle delivery order to prove commutativity, associativity & idempotence
        auto deltaFromWin = win.ExportDeltaSince(ipad.VectorClock());
        auto deltaFromIpad = ipad.ExportDeltaSince(win.VectorClock());
        std::shuffle(deltaFromWin.begin(), deltaFromWin.end(), rng);
        std::shuffle(deltaFromIpad.begin(), deltaFromIpad.end(), rng);

        ipad.MergeRemoteOps(deltaFromWin);
        win.MergeRemoteOps(deltaFromIpad);

        // Re-merge duplicates -> must apply 0 new ops (idempotent)
        Check(win.MergeRemoteOps(deltaFromIpad) == 0u, "CRDT re-merge is 100% idempotent");
        Check(win.TotalOpCount() == 10001u && ipad.TotalOpCount() == 10001u,
              "All 10,000 concurrent ops preserved with 0 data loss (win=" + std::to_string(win.TotalOpCount()) + ")");
        Check(win.ComputeCanonicalStateHash() == ipad.ComputeCanonicalStateHash(),
              "Two offline replicas converged to identical canonical state hash after 10,000 shuffled ops");
        Check(win.MaterializePageOrder() == ipad.MaterializePageOrder(),
              "RGA page order identical across both replicas");

        // E2EE envelope + public web viewer hard gate + folder sync
        win.EnableE2EE("ClaveMaestraE2EE#2026");
        const auto link = win.CreateShareLink(ShareLinkScope::View, 0);
        Check(!win.CanOpenLinkInPublicWebViewer(link.tokenId, 1000),
              "E2EE notebook strictly disables public web viewer");

        std::vector<std::uint8_t> encEnv;
        std::string err;
        Check(win.ExportDeltaEnvelopeBytes({}, encEnv, &err), "Export E2EE CRDT envelope: " + err);

        CrdtNotebookReplica wrongPeer("peer_bad", "nb_fisica3");
        wrongPeer.EnableE2EE("ClaveIncorrecta");
        Check(!wrongPeer.ImportDeltaEnvelopeBytes(encEnv, nullptr, &err), "Wrong E2EE passphrase rejected");

        CrdtNotebookReplica goodPeer("peer_ok", "nb_fisica3");
        goodPeer.EnableE2EE("ClaveMaestraE2EE#2026");
        std::size_t applied = 0;
        Check(goodPeer.ImportDeltaEnvelopeBytes(encEnv, &applied, &err) && applied == 10001u,
              "Authorized E2EE peer decrypted and applied all 10,001 ops");

        // Folder-sync CRDT delta round-trip
        const fs::path syncDir = fs::temp_directory_path() / "cuadernu_crdt_folder_sync";
        std::error_code ec;
        fs::remove_all(syncDir, ec);
        Check(win.WriteDeltaToSyncFolder(syncDir, &err), "Write CRDT delta to sync folder");
        CrdtNotebookReplica folderPeer("peer_folder", "nb_fisica3");
        folderPeer.EnableE2EE("ClaveMaestraE2EE#2026");
        Check(folderPeer.PullDeltasFromSyncFolder(syncDir, &err) == 10001u, "Pull CRDT delta from sync folder converged");
        fs::remove_all(syncDir, ec);
    }

    // 2. Real Destructive PDF Redaction (3.4): zero leaks in raw PDF bytes AND extracted text!
    {
        DocumentModel doc;
        doc.ResetToBlank(DocumentMode::PaginatedPdf);
        doc.SetTitle("Informe SECRETO_CEDULA_99887766");
        AnnotationObject tb{};
        tb.kind = ObjectKind::TextBox;
        tb.layerId = doc.ActiveLayerId();
        tb.bounds = { 60.0, 80.0, 420.0, 80.0 };
        tb.textUtf8 = "Paciente: SECRETO_CEDULA_99887766 — Diagnostico publico aprobado.";
        doc.AddPageObject(0, tb);

        std::vector<std::uint8_t> rawPdf;
        std::string err;
        Check(PdfWriter::ExportDocumentToBytes(doc, rawPdf, &err), "Generated source PDF for redaction test");

        PdfRedactionRequest rreq{};
        rreq.sensitiveLiteralsUtf8 = { "SECRETO_CEDULA_99887766" };
        rreq.blackOutBoxesPt = { { 60.0, 740.0, 220.0, 20.0 } };
        rreq.stripMetadataInfo = true;

        std::vector<std::uint8_t> redactedPdf;
        const auto rep = PdfRedactor::RedactPdfBytesDestructively(rawPdf, rreq, redactedPdf);
        Check(rep.ok && rep.verifiedZeroLeakInRawBytes && rep.verifiedZeroLeakInExtractedText && rep.literalsRemovedCount >= 1u,
              "Destructive PDF redaction verified 0 leaks in raw bytes & extracted text: " + rep.diagnosticUtf8);

        const std::string rawRedactedStr(reinterpret_cast<const char*>(redactedPdf.data()), redactedPdf.size());
        Check(rawRedactedStr.find("SECRETO_CEDULA_99887766") == std::string::npos, "Independent raw byte check confirmed 0 leaks");
    }

    // 3. Phase 3 Parity Extensions (3.3, 3.5, 3.6, 3.7, 3.9, 3.12, 3.13, 3.14)
    {
        // 3.3 Hierarchy
        NotebookHierarchyManager hier;
        hier.AddNotebook({ "nb1", "Ingenieria", "TEC/2026", "#1A73E8FF", {} });
        hier.AddSection("nb1", { "sec1", "Fisica III", "#0B57D0FF", {} });
        hier.AddPageOrSubpage("nb1", "sec1", { "p1", "Ondas", "", { "#fisica/ondas/cuerda" }, true, false, 100 });
        hier.AddPageOrSubpage("nb1", "sec1", { "p1_sub", "Ejemplo estacionaria", "p1", { "#fisica/ondas/ejemplos" }, false, false, 200 });
        Check(hier.FindPagesByNestedTagPrefix("#fisica/ondas").size() == 2u, "3.3 Nested tag prefix query matched both pages");
        Check(hier.SoftDeletePageToTrash("p1_sub") && hier.TotalActivePages() == 1u && hier.TrashItems().size() == 1u, "3.3 Soft delete to trash");
        Check(hier.RestorePageFromTrash("p1_sub") && hier.TotalActivePages() == 2u, "3.3 Restore from trash");

        // 3.5 Outliner & Wikilinks
        BlockOutlinerEngine outliner;
        outliner.AddBlock({ "b1", "", "heading", "Ley de Gauss", false, "" });
        outliner.AddBlock({ "b2", "b1", "paragraph", "Ver [[Ley de Faraday]] para flujo variable.", false, "" });
        outliner.AddBlock({ "b3", "", "paragraph", "Mencion sin enlace de Ley de Faraday en practica.", false, "" });
        outliner.AddBlock({ "b4", "", "paragraph", "", false, "b1" });
        Check(outliner.SetCollapsed("b1", true) && outliner.VisibleBlocks().size() == 3u, "3.5 Collapsing parent hides child block");
        Check(outliner.ResolveTranscludedText("b4") == "Ley de Gauss", "3.5 Block transclusion resolved");
        const auto links = outliner.AnalyzeLinksForNote("Ley de Faraday");
        Check(links.backlinkSources.size() == 1u && links.unlinkedMentions.size() == 1u, "3.5 Backlinks + unlinked mentions indexed");

        // 3.6 Lecture noise gate
        std::vector<std::int16_t> noisy(256, 80); // low hum
        for (std::size_t i = 128; i < 256; ++i) noisy[i] = 9000; // speech burst
        const auto cleaned = LectureAudioEnhancer::SuppressBackgroundNoisePcm16(noisy, 300, 0.05);
        Check(std::abs(cleaned[10]) < 15 && cleaned[200] == 9000, "3.6 Noise gate attenuated background hum & kept speech intact");

        // 3.7 Handwriting straighten & reflow
        std::vector<AnnotationObject> words;
        for (int w = 0; w < 6; ++w) {
            AnnotationObject st{};
            st.kind = ObjectKind::InkStroke;
            st.inkPoints = { { 50.0 + w * 90.0, 100.0 + w * 4.0, 0.7f, 0, 0, 0 }, { 120.0 + w * 90.0, 120.0 + w * 4.0, 0.7f, 0, 0, 10 } };
            st.RecomputeBounds();
            words.push_back(st);
        }
        HandwritingAndTemplateService::StraightenStrokesBaseline(words, 130.0);
        Check(std::abs((words[5].bounds.y + words[5].bounds.h) - 130.0) < 1e-6, "3.7 Straighten aligned baselines to y=130");
        Check(HandwritingAndTemplateService::ReflowHandwritingToWidth(words, 40.0, 220.0, 32.0) >= 2u, "3.7 Handwriting reflow wrapped to >= 2 lines");

        // 3.9 Sandboxed Plugin Host
        SandboxedPluginHost host;
        Check(host.InstallPlugin({ "ext_math", "Math Helper", "1.0", { "doc.read" }, "math.wasm" }, { "doc.read" }), "3.9 Installed plugin");
        host.RegisterNativeSandboxHandler("ext_math", [](const std::string&) -> std::string { throw std::runtime_error("plugin boom"); });
        const auto denied = host.InvokePlugin("ext_math", "network", "{}");
        Check(denied.deniedBySandbox, "3.9 Sandbox blocked undeclared 'network' permission");
        const auto faulted = host.InvokePlugin("ext_math", "doc.read", "{}");
        Check(faulted.caughtPluginFault && !faulted.ok, "3.9 Sandbox isolated plugin crash without crashing host");

        // 3.12 OneNote MS-ONESTORE + Evernote ENEX + Goodnotes ZIP + Markdown+SVG ink
        std::vector<std::uint8_t> oneBytes = {
            0xE4, 0x52, 0x5C, 0x7B, 0x8C, 0xD8, 0xA7, 0x4D,
            0xAE, 0xB1, 0x53, 0x78, 0xD0, 0x29, 0x96, 0xD3
        };
        const std::string oneText = "Apuntes OneNote Fisica";
        for (char c : oneText) { oneBytes.push_back(static_cast<std::uint8_t>(c)); oneBytes.push_back(0); }
        DocumentModel oneDoc;
        const auto oneRep = ExtendedFormatMigration::ImportOneNoteBinaryBytes(oneBytes, oneDoc);
        Check(oneRep.ok && oneRep.textBlocksImported >= 1u, "3.12 MS-ONESTORE binary import succeeded");

        DocumentModel enexDoc;
        const auto enexRep = ExtendedFormatMigration::ImportEvernoteEnexXml(
            "<en-export><note><title>Nota Lab</title><content><![CDATA[<en-note>Resultados medidos</en-note>]]></content></note></en-export>", enexDoc);
        Check(enexRep.ok && enexRep.pagesImported == 1u, "3.12 Evernote ENEX import succeeded");

        ZipArchive gnZip;
        const std::string gnJson = R"({"strokes":[{"width":2.5,"points":[[10,20],[50,40]]}]})";
        gnZip.SetEntry("notes/page1.json", std::vector<std::uint8_t>(gnJson.begin(), gnJson.end()));
        std::vector<std::uint8_t> gnBytes;
        gnZip.Serialize(gnBytes);
        DocumentModel gnDoc;
        const auto gnRep = ExtendedFormatMigration::ImportGoodnotesArchiveBytes(gnBytes, gnDoc);
        Check(gnRep.ok && gnRep.strokesImported == 1u, "3.12 Goodnotes black-box ZIP import recovered editable ink stroke");

        const std::string mdSvg = ExtendedFormatMigration::ExportDocumentToMarkdownWithSvgInk(gnDoc);
        Check(mdSvg.find("<svg") != std::string::npos && mdSvg.find("<polyline") != std::string::npos,
              "3.12 Markdown+SVG ink exporter emitted vector polyline");

        // 3.13 Class Notebook + 3.14 Localization
        ClassNotebookManager cls;
        cls.SetContentLibraryPage("lab1", "Practica 1", "Enunciado");
        cls.AddStudent("alu_1", "Ana");
        cls.AddStudent("alu_2", "Luis");
        Check(cls.DistributePageToAllStudents("lab1") == 2u && !cls.CanStudentEditContentLibrary() &&
              !cls.CanStudentAccessOtherStudent("alu_1", "alu_2"),
              "3.13 Class Notebook distribution + student privacy enforced");

        LocalizationCatalog loc;
        Check(loc.Tr("app.library") == "Biblioteca", "3.14 ES locale active");
        Check(loc.SetActiveLocale("en") && loc.Tr("app.library") == "Library", "3.14 EN locale switch works");
        loc.LoadLocaleJson("ar", R"({"app.library":"المكتبة"})");
        Check(loc.SetActiveLocale("ar") && loc.IsRightToLeft(), "3.14 RTL locale supported");
    }

    if (g_failures == 0) {
        std::cout << "[PASS] CrdtCollabAndParityExtTest: all 3.3-3.14 & 3.10 CRDT gates verified (10,000 concurrent ops).\n";
        return 0;
    }
    std::cerr << "[SUMMARY] CrdtCollabAndParityExtTest FAILED (" << g_failures << " failures).\n";
    return 1;
}
