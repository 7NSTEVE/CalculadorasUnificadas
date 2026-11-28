#include "../core/cudoc_v2/cudoc_v2.hpp"
#include "../core/global_fts_index.hpp"
#include "../core/utf_conv.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

namespace fs = std::filesystem;
using namespace DocStudio;

namespace {

int g_fail = 0;

void Check(bool cond, const std::string& msg) {
    if (!cond) {
        std::cerr << "[FAIL] " << msg << "\n";
        ++g_fail;
    }
}

} // namespace

int main() {
    const fs::path tmpDir = fs::temp_directory_path() / "cuadernu_global_fts5_test";
    const fs::path libDir = tmpDir / "biblioteca";
    const fs::path dbPath = tmpDir / "global_index.sqlite3";
    std::error_code ec;
    fs::remove_all(tmpDir, ec);
    fs::create_directories(libDir, ec);

    // 1. Create two CLOSED .cudoc v2 notebooks on disk containing handwritten HTR, accented PDF text,
    //    whiteboard image OCR, audio transcript & typed text
    const fs::path nb1Path = libDir / "fisica3_ondas.cudoc";
    const fs::path nb2Path = libDir / "calculo_laplace.cudoc";
    {
        DocumentModel nb1;
        nb1.ResetToBlank(DocumentMode::PaginatedPdf);
        nb1.SetTitle("Fisica III - Laboratorio");
        auto& pg = nb1.MutablePages()[0];
        pg.extractedTextUtf8 = "Ecuaci\xC3\xB3n diferencial de propagaci\xC3\xB3n de ondas";
        pg.ocrTextUtf8 = "Pizarra aula B3: Ley de Faraday e inducci\xC3\xB3n";

        AnnotationObject hwStroke{};
        hwStroke.id = nb1.AllocateObjectId();
        hwStroke.kind = ObjectKind::InkStroke;
        hwStroke.inkPoints = { { 10, 10, 0.7f, 0, 0, 1 }, { 90, 25, 0.8f, 0, 0, 10 } };
        hwStroke.htrRecognizedTextUtf8 = "termocupla calibrada tipo K";
        hwStroke.RecomputeBounds();
        pg.objects.push_back(std::move(hwStroke));

        nb1.SetExtensionPayload("audio_transcript.txt", "Profesor explica la resonancia arm\xC3\xB3nica en tubos cerrados.");
        std::string err;
        Check(CudocV2Storage::SaveIncremental(nb1Path.wstring(), nb1, nullptr, &err), "Saved closed notebook 1 (.cudoc v2): " + err);
    }
    {
        DocumentModel nb2;
        nb2.ResetToBlank(DocumentMode::PaginatedPdf);
        nb2.SetTitle("Calculo Avanzado");
        AnnotationObject tb{};
        tb.id = nb2.AllocateObjectId();
        tb.kind = ObjectKind::TextBox;
        tb.textUtf8 = "Transformada bilateral de Laplace y convoluci\xC3\xB3n";
        nb2.AddPageObject(0, std::move(tb));
        std::string err;
        Check(CudocV2Storage::SaveIncremental(nb2Path.wstring(), nb2, nullptr, &err), "Saved closed notebook 2 (.cudoc v2): " + err);
    }

    // 2. Sync the closed library directory into SQLite FTS5, then CLOSE the index completely
    {
        GlobalFtsIndex idx;
        std::string err;
        Check(idx.Open(dbPath.wstring(), &err), "Open persistent SQLite FTS5 DB succeeds: " + err);
        const std::size_t synced = idx.SyncLibraryDirectory(libDir, &err);
        Check(synced == 2u, "Synced both closed .cudoc v2 notebooks from disk (synced=" + std::to_string(synced) + ")");
        const auto st = idx.Stats();
        Check(st.indexedDocuments == 2u && st.handwritingEntries >= 1u &&
              st.pdfEntries >= 1u && st.audioEntries >= 1u && st.ocrEntries >= 1u,
              "Stats confirm typed, PDF, handwriting, audio & OCR indexed across closed notebooks");
        idx.Close();
    }

    // 3. Reopen SQLite FTS5 from disk in a brand-new instance (zero open notebooks in RAM!)
    {
        GlobalFtsIndex idx2;
        std::string err;
        Check(idx2.Open(dbPath.wstring(), &err), "Reopen persisted SQLite FTS5 DB from disk succeeds");

        // Phase 2 Gate: a handwritten word in a CLOSED notebook MUST appear on search!
        const auto hwHits = idx2.Search("termocupla", 10, "handwriting");
        Check(hwHits.size() == 1u &&
              hwHits[0].docPathUtf8 == WideToUtf8(nb1Path.wstring()) &&
              hwHits[0].pageIndex0 == 0 &&
              hwHits[0].sourceKindUtf8 == "handwriting",
              "Phase 2 Gate: handwritten word 'termocupla' found in CLOSED notebook on disk");

        // Diacritic-insensitive Spanish search: 'ecuacion' finds 'Ecuación' in PDF text
        const auto pdfHits = idx2.Search("ecuacion", 10, "pdf");
        Check(pdfHits.size() == 1u && pdfHits[0].sourceKindUtf8 == "pdf",
              "Diacritic-insensitive search 'ecuacion' finds accented PDF text");

        // Audio transcript search ('armonica' finds 'armónica')
        const auto audHits = idx2.Search("armonica", 10, "audio");
        Check(audHits.size() == 1u && audHits[0].sourceKindUtf8 == "audio",
              "Audio transcript word 'armonica' found across closed notebooks");

        // Whiteboard image OCR search
        const auto ocrHits = idx2.Search("Faraday", 10, "ocr");
        Check(ocrHits.size() == 1u && ocrHits[0].sourceKindUtf8 == "ocr",
              "Image/whiteboard OCR word 'Faraday' found across closed notebooks");

        // Typed text in second closed notebook
        const auto lapHits = idx2.Search("Laplace", 10);
        Check(lapHits.size() == 1u && lapHits[0].docTitleUtf8 == "Calculo Avanzado",
              "Typed text 'Laplace' found in second closed notebook");

        // Delete notebook 2 from disk and resync -> must prune deleted doc from FTS5!
        fs::remove(nb2Path, ec);
        idx2.SyncLibraryDirectory(libDir, &err);
        const auto lapAfterDelete = idx2.Search("Laplace", 10);
        Check(lapAfterDelete.empty() && idx2.Stats().indexedDocuments == 1u,
              "Deleting closed notebook prunes its FTS5 entries on resync");
        idx2.Close();
    }

    // 4. Negative test: corrupt non-SQLite database file rejected cleanly
    {
        const fs::path badDb = tmpDir / "corrupt.sqlite3";
        {
            std::ofstream ofs(badDb, std::ios::binary | std::ios::trunc);
            ofs << "THIS IS NOT A VALID SQLITE DATABASE HEADER!!";
        }
        GlobalFtsIndex badIdx;
        std::string err;
        Check(!badIdx.Open(badDb.wstring(), &err) && !badIdx.IsOpen(),
              "Negative: corrupt SQLite file rejected cleanly via PRAGMA quick_check");
    }

    fs::remove_all(tmpDir, ec);
    if (g_fail == 0) {
        std::cout << "[PASS] GlobalFtsIndexTest: persistent SQLite FTS5 finds handwriting/PDF/audio/OCR in closed notebooks, diacritic-insensitive & prunes deleted files.\n";
        return 0;
    }
    std::cerr << "[SUMMARY] GlobalFtsIndexTest FAILED with " << g_fail << " failure(s).\n";
    return 1;
}
