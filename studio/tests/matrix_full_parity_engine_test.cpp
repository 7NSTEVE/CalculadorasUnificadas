#include "../core/matrix_full_parity_engine.hpp"
#include "../math/handwritten_math_engine.hpp"

#include <cmath>
#include <iostream>
#include <string>
#include <vector>

using namespace DocStudio;
using namespace DocStudio::MathHw;
using namespace DocStudio::ParityEngine;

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
    // 1. Handwritten Math Engine (fractions, summations, integrals, matrices, pre-eval correction, chemistry)
    {
        std::vector<std::string> fixes;
        const std::string corr = HandwrittenMathEngine::CorrectMathExpressionBeforeEval("2x + (3 \xC3\x97 4 =", &fixes);
        Check(corr == "2*x + (3 * 4)" && fixes.size() >= 3u, "Pre-eval math correction fixed unicode, implicit mul, trailing '=' and parens: " + corr);

        const auto rSum = HandwrittenMathEngine::RecognizeStrokesToMath({}, "sum(k^2, k=1..4)");
        Check(rSum.ok && rSum.kind == RecognizedMathKind::Summation && rSum.casVerified && rSum.casEvaluatedUtf8 == "30" &&
              rSum.latexUtf8.find("\\sum_{k=1}^{4}") != std::string::npos,
              "Summation recognized, converted to LaTeX & verified by CAS (sum=30, got " + rSum.casEvaluatedUtf8 + ")");

        const auto rInt = HandwrittenMathEngine::RecognizeStrokesToMath({}, "integrate(x^2, x)");
        Check(rInt.ok && rInt.kind == RecognizedMathKind::Integral && rInt.latexUtf8.find("\\int") != std::string::npos &&
              rInt.casEvaluatedUtf8.find("x^3/3") != std::string::npos,
              "Integral recognized & converted to LaTeX: " + rInt.latexUtf8);

        const auto rMat = HandwrittenMathEngine::RecognizeStrokesToMath({}, "[[3, 1], [2, 4]]");
        Check(rMat.ok && rMat.kind == RecognizedMathKind::Matrix && rMat.latexUtf8.find("\\begin{bmatrix}") != std::string::npos &&
              rMat.casEvaluatedUtf8.find("10") != std::string::npos,
              "Matrix recognized with determinant verification: " + rMat.casEvaluatedUtf8);

        const auto rFrac = HandwrittenMathEngine::RecognizeStrokesToMath({}, "(6 + 4) / (2)");
        Check(rFrac.ok && rFrac.kind == RecognizedMathKind::Fraction && rFrac.casVerified && rFrac.latexUtf8 == "\\frac{6 + 4}{2}",
              "Fraction converted to \\frac and evaluated: " + rFrac.casEvaluatedUtf8);

        // Chemistry stoichiometry positive & negative
        const auto chOk = HandwrittenMathEngine::ValidateChemicalFormulaOrReaction("2 H2 + O2 -> 2 H2O");
        Check(chOk.validSyntax && chOk.isReaction && chOk.balanced, "Balanced chemical reaction validated");
        const auto chBad = HandwrittenMathEngine::ValidateChemicalFormulaOrReaction("H2 + O2 -> H2O");
        Check(chBad.validSyntax && chBad.isReaction && !chBad.balanced, "Unbalanced chemical reaction caught honestly");

        // Convert ink stroke directly to MathBlock on DocumentModel (undoable)
        DocumentModel doc;
        doc.ResetToBlank(DocumentMode::PaginatedPdf);
        CommandStack st(0);
        AnnotationObject ink{};
        ink.kind = ObjectKind::InkStroke;
        ink.inkPoints = { { 40, 40, 0.7f, 0, 0, 0 }, { 140, 40, 0.7f, 0, 0, 20 } };
        ink.RecomputeBounds();
        auto addCmd = std::make_unique<AddObjectCommand>(ObjectTarget{ false, 0 }, ink);
        const std::uint64_t sid = addCmd->ObjectId();
        st.Execute(doc, std::move(addCmd));
        HandwrittenMathResult res{};
        const std::uint64_t mbId = HandwrittenMathEngine::ConvertSelectedInkToMathBlock(doc, st, { false, 0 }, { sid }, "5 * (2 + 3)", &res);
        Check(mbId != 0 && res.casVerified && res.casEvaluatedUtf8 == "25", "Selected ink converted to CAS-verified MathBlock (=25)");
    }

    // 2. Covers (draw-on-cover), Page Reorder, Move, Merge, Duplicate, Outline, Spellcheck & Markdown Blocks
    {
        NotebookCoverSpec cov{};
        cov.titleUtf8 = "Fisica III";
        AnnotationObject coverStroke{};
        coverStroke.kind = ObjectKind::InkStroke;
        coverStroke.strokeColor = DocColor::RGBA(255, 255, 255, 255);
        coverStroke.inkPoints = { { 40, 120, 0.8f, 0, 0, 0 }, { 160, 120, 0.8f, 0, 0, 10 } };
        cov.coverInkStrokes.push_back(coverStroke);
        const auto preview = RenderNotebookCoverPreview(cov, 180, 240);
        Check(preview.Valid() && preview.width == 180 && preview.height == 240, "Custom notebook cover + draw-on-cover rendered");

        DocumentModel d1, d2;
        d1.ResetToBlank(DocumentMode::PaginatedPdf);
        d1.SetTitle("Cuaderno A");
        for (int i = 0; i < 2; ++i) {
            PageModel p{}; p.pageId = d1.AllocatePageId(); p.widthPt = 595.0; p.heightPt = 842.0;
            d1.MutablePages().push_back(std::move(p));
        }
        const auto p0Id = d1.Pages()[0].pageId;
        Check(ReorderDocumentPage(d1, 0, 2) && d1.Pages()[2].pageId == p0Id, "Page reordered from 0 -> 2");
        Check(UpsertEditableBookmarkOutline(d1, "Capitulo 1", 0, 0) && RenameBookmarkOutline(d1, 0, "Capitulo 1 - Termodinamica") &&
              d1.Bookmarks()[0].titleUtf8 == "Capitulo 1 - Termodinamica",
              "Editable PDF outline bookmark added & renamed");

        d2.ResetToBlank(DocumentMode::PaginatedPdf);
        Check(MovePageBetweenDocuments(d1, 0, d2, 1) && d1.Pages().size() == 2u && d2.Pages().size() == 2u,
              "Page moved cleanly between sections/notebooks");
        const auto dup = DuplicateDocumentDeep(d2, "Copia Profunda");
        Check(dup.Title() == "Copia Profunda" && dup.Pages().size() == 2u, "Deep duplicate preserved pages");
        Check(MergeDocuments(d1, dup) && d1.Pages().size() == 4u, "Merged documents cleanly (4 pages)");

        const auto sp = HandwritingSpellchecker::CheckText("La ecuacion de fizica y entropi en cuaderno", "es-CR", true);
        Check(!sp.empty() && sp[0].misspelled && !sp[0].suggestions.empty(), "ES/EN Levenshtein spellcheck detected & suggested fixes");

        DocumentModel mdDoc;
        mdDoc.ResetToBlank(DocumentMode::PaginatedPdf);
        CommandStack mdSt(0);
        const std::size_t nBlk = ImportMarkdownBlocksIntoDocument(mdDoc, mdSt, { false, 0 },
            "# Titulo\n## Subtitulo\n> Cita clave\n```cpp\nint x = 1;\n```\n$$E = mc^2$$\n");
        const std::string exportedMd = ExportDocumentToMarkdownBlocks(mdDoc);
        Check(nBlk == 5u && exportedMd.find("# Titulo") != std::string::npos && exportedMd.find("$$E = mc^2$$") != std::string::npos,
              "Markdown blocks imported & round-tripped cleanly (" + std::to_string(nBlk) + " blocks)");
    }

    // 3. Multi-Speaker Audio Diarization + Meeting Notes + .ics
    {
        const std::uint32_t sr = 16000u;
        std::vector<std::int16_t> pcm(sr * 2u, 0);
        // First 1s: low-frequency speaker 1 (180 Hz); Second 1s: higher-frequency speaker 2 (680 Hz)
        for (std::size_t i = 0; i < sr; ++i) {
            pcm[i] = static_cast<std::int16_t>(12000.0 * std::sin(2.0 * 3.14159265 * 180.0 * i / sr));
            pcm[sr + i] = static_cast<std::int16_t>(12000.0 * std::sin(2.0 * 3.14159265 * 680.0 * i / sr));
        }
        auto turns = DiarizeMonoPcm16MultiSpeaker(pcm, sr, 2);
        Check(turns.size() >= 2u && turns.front().speakerLabelUtf8 != turns.back().speakerLabelUtf8,
              "Multi-speaker diarization separated distinct speakers (" + std::to_string(turns.size()) + " turns)");
        turns[0].transcriptUtf8 = "Debemos entregar el laboratorio el viernes.";
        turns[1].transcriptUtf8 = "Voy a revisar las graficas hoy.";
        const auto rep = BuildMeetingNotesFromTranscript("Reunion Proyecto", turns, "2026-11-28");
        Check(rep.actionItemsUtf8.size() == 2u && rep.icsCalendarUtf8.find("BEGIN:VEVENT") != std::string::npos,
              "Meeting notes extracted 2 action items & valid .ics calendar");
    }

    // 4. Custom Reusable AI Skills, Triggers, Spellcheck & Fail-Closed Unconfigured AI Check (Rule 14)
    {
        DocumentModel doc;
        doc.ResetToBlank(DocumentMode::PaginatedPdf);
        doc.SetTitle("Notas IA");
        AnnotationObject tb{}; tb.kind = ObjectKind::TextBox; tb.textUtf8 = "La ecuacion de fizica y flujo magnetico";
        doc.AddPageObject(0, tb);

        CustomAgentSkillsEngine ai;
        // Negative (Rule 14): generative AI workflow without configured provider vault MUST fail closed (no fake local_deterministic plan/quiz)
        const auto trigOuts = ai.FireTrigger("on_page_save", doc, nullptr);
        Check(trigOuts.size() == 1u && !trigOuts[0].ok && trigOuts[0].providerModeUtf8 == "unconfigured" && ai.CreditsConsumed() == 0u,
              "Unconfigured AI trigger failed closed honestly without fabricating output");

        const auto unconfQuiz = ai.RunWorkflow("quiz", doc, "", nullptr);
        Check(!unconfQuiz.ok && unconfQuiz.providerModeUtf8 == "unconfigured",
              "Unconfigured AI quiz failed closed honestly");

        // Positive: deterministic local spellcheck proofread works offline honestly
        const auto proof = ai.RunWorkflow("proofread", doc, "", nullptr);
        Check(proof.ok && proof.providerModeUtf8 == "local_spellcheck" && !proof.extractedItems.empty(),
              "Local Levenshtein proofread workflow succeeded honestly (" + std::to_string(proof.extractedItems.size()) + " suggestions)");

        std::vector<std::uint8_t> diagPng;
        Check(CustomAgentSkillsEngine::SynthesizeProceduralDiagramPng("Flujo", 320, 180, diagPng) && diagPng.size() > 64u,
              "Procedural diagram helper encoded valid PNG");
    }

    // 5. Annotations-Only PDF, Native Archive Compat, Graph OneNote HTML & Sandboxed Plugin Registry
    {
        DocumentModel doc;
        doc.ResetToBlank(DocumentMode::PaginatedPdf);
        doc.SetTitle("Anotaciones");
        AnnotationObject ink{};
        ink.kind = ObjectKind::InkStroke;
        ink.strokeColor = DocColor::RGBA(26, 115, 232, 255);
        ink.strokeWidth = 3.0;
        ink.inkPoints = { { 50, 50, 0.7f, 0, 0, 0 }, { 200, 120, 0.8f, 0, 0, 20 } };
        ink.RecomputeBounds();
        doc.AddPageObject(0, ink);

        std::vector<std::uint8_t> pdfBytes;
        std::string err;
        Check(ExportAnnotationsOnlyPdf(doc, pdfBytes, &err) && pdfBytes.size() > 200u,
              "Annotations-only vector PDF exported (" + std::to_string(pdfBytes.size()) + " bytes)");

        // Negative (Rule 14): reject masquerading proprietary external extensions
        std::vector<std::uint8_t> fakePkg;
        Check(!ExportNativeCompatPackage(doc, ".goodnotes", fakePkg, &err),
              "Masqueraded .goodnotes export rejected honestly (Rule 14)");

        // Positive: honest CuadernU package round-trip
        std::vector<std::uint8_t> pkg;
        DocumentModel imported;
        Check(ExportNativeCompatPackage(doc, ".cuadernu-pkg", pkg, &err) &&
              ImportNativeCompatPackage(pkg, ".cuadernu-pkg", imported, &err) &&
              imported.Pages().size() == 1u && imported.Pages()[0].objects.size() == 1u,
              "Honest .cuadernu-pkg archive round-tripped without stroke loss");

        Check(BuildOneNoteGraphEndpointUrl("pages", "sec_1").find("graph.microsoft.com") != std::string::npos &&
              BuildOneNoteGraphPageHtml(doc).find("<!DOCTYPE html>") != std::string::npos,
              "Microsoft Graph OneNote endpoint & HTML payload valid");

        SandboxedPluginRegistry plug;
        Check(plug.RegisterPluginManifestJson(R"({"id":"p1","name":"Exportador LaTeX","version":"1.0","permissions":["read_doc"]})", &err),
              "Safe plugin manifest accepted");
        Check(!plug.RegisterPluginManifestJson(R"({"id":"p2","name":"Malo","permissions":["shell_exec"]})", &err),
              "Unsafe shell_exec plugin rejected by sandbox");
    }

    // 6. Team Workspace RBAC, Public Gallery, Cloud Version Snapshots & Offline Sync Policy
    {
        CollabWorkspaceManager col;
        col.SetMemberRole("u_owner", "Docente", CollabRole::Owner);
        col.SetMemberRole("u_view", "Invitado", CollabRole::Viewer);
        Check(col.CanUserPerform("u_owner", "share") && col.CanUserPerform("u_view", "view") && !col.CanUserPerform("u_view", "edit"),
              "Workspace RBAC roles enforced");

        DocumentModel doc;
        doc.ResetToBlank(DocumentMode::PaginatedPdf);
        doc.SetTitle("Plantilla Cornell v1");
        const std::string tplId = col.PublishToGallery(doc, "Docente", "Ingenieria");
        const std::string snapId = col.CreateVersionSnapshot(doc, "v1");

        doc.SetTitle("Modificado v2");
        DocumentModel fromTpl, restored;
        Check(col.InstantiateFromGallery(tplId, fromTpl) && fromTpl.Title() == "Plantilla Cornell v1", "Gallery template instantiated");
        Check(col.RestoreVersionSnapshot(snapId, restored) && restored.Title() == "Plantilla Cornell v1", "Version snapshot restored");

        col.SyncPolicy().wifiOnly = true;
        Check(!col.ShouldSyncNow("nb_1", true) && col.ShouldSyncNow("nb_1", false), "Wi-Fi-only sync policy enforced on cellular");
    }

    if (g_failures == 0) {
        std::cout << "[PASS] MatrixFullParityEngineTest: all 6 parity engines (Handwritten Math, Covers/Pages/Spellcheck/MD, Multi-Speaker Audio, AI Skills/Credits, Interop/Sandbox, Collab/Sync) verified.\n";
        return 0;
    }
    std::cerr << "[SUMMARY] MatrixFullParityEngineTest FAILED (" << g_failures << " failures).\n";
    return 1;
}
