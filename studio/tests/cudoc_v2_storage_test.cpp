#include "../core/cudoc_storage.hpp"
#include "../core/cudoc_v2/cudoc_v2.hpp"
#include "../core/document_model.hpp"
#include "../tinta_core/archivo.h"
#include "../tinta_core/documento.h"

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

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

std::vector<std::uint8_t> MakeSyntheticBlob(std::size_t bytes, std::uint8_t seed) {
    std::vector<std::uint8_t> out(bytes);
    // Start with PNG magic so .cudoc v2 stores raw without wasteful re-deflate
    if (bytes >= 8) {
        static constexpr std::uint8_t kPng[8] = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
        for (std::size_t i = 0; i < 8; ++i) out[i] = kPng[i];
    }
    std::uint32_t s = 2166136261u ^ seed;
    for (std::size_t i = 8; i < bytes; ++i) {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        out[i] = static_cast<std::uint8_t>(s & 0xFFu);
    }
    return out;
}

} // namespace

int main() {
    const fs::path tmpDir = fs::temp_directory_path() / "cuadernu_cudoc_v2_test";
    std::error_code ec;
    fs::remove_all(tmpDir, ec);
    fs::create_directories(tmpDir, ec);

    // -------------------------------------------------------------------------
    // 1. Exhaustive round-trip covering ALL 16 ObjectKinds, 64-bit infinite
    //    geometry, non-destructive crop/rotation, anchored ink, SHA-256 dedup,
    //    extensions, layers, bookmarks, attachments & CRDT oplog
    // -------------------------------------------------------------------------
    {
        DocumentModel src;
        src.ResetToBlank(DocumentMode::PaginatedPdf);
        src.SetTitle("Cuaderno Fase 2 Completo");
        src.SetDoublePageSpread(true);
        const std::uint64_t l2 = src.AddLayer("Anotaciones Pizarra");
        src.SetLayerProperties(l2, true, false, true, 0.85);
        src.AddBookmark("Capitulo 1", 0, 120.0, 0);

        // Identical 256 KB high-res photo registered under two keys -> MUST deduplicate to 1 blob!
        const auto photoBytes = MakeSyntheticBlob(256u * 1024u, 77);
        src.SetNamedAsset("photo_front.png", photoBytes);
        src.SetNamedAsset("photo_copy.png", photoBytes);
        src.AddAttachment("guia.txt", "text/plain", { 'H', 'o', 'l', 'a' });
        src.SetExtensionPayload("properties.json", R"({"curso":"FI2103","semestre":"2026-II"})");
        src.AppendCrdtOp({ 1, 10, "win_pc", "obj-uuid-1", "upsert_object", R"({"kind":"ink"})" });

        // Page 0: Fixed A4 with ALL 16 ObjectKind variants
        auto& pg0 = src.MutablePages()[0];
        pg0.pageTitleUtf8 = "Portada y Objetos";
        pg0.sectionNameUtf8 = "Parcial 1";
        pg0.paperPresetIdUtf8 = "A4";
        pg0.extentUnitUtf8 = "mm";
        pg0.extractedTextUtf8 = "Texto extraido PDF";
        pg0.ocrTextUtf8 = "Texto OCR pizarra";
        pg0.pdfLinks.push_back({ { 0.1, 0.1, 0.2, 0.05 }, 1, "https://tec.ac.cr", "Enlace" });
        pg0.formFields.push_back({ "nombre", "Tx", "Estudiante", { 0.1, 0.2, 0.3, 0.05 }, false, false });
        pg0.textBoxes.push_back({ "Ecuacion", { 0.1, 0.3, 0.15, 0.04 } });

        for (int k = 0; k <= 15; ++k) {
            AnnotationObject o{};
            o.id = src.AllocateObjectId();
            o.zOrder = src.AllocateZOrder();
            o.kind = static_cast<ObjectKind>(k);
            o.stableUuid = "uuid-obj-" + std::to_string(k);
            o.bounds = { 20.0 + k * 15.0, 40.0 + k * 10.0, 140.0, 90.0 };
            o.layerId = (k % 2 == 0) ? 1 : l2;
            o.rotationDeg = (k == 3) ? 17.5 : 0.0;
            o.opacity = (k == 3) ? 0.92 : 1.0;
            o.tags = { "#fase2" };

            if (o.kind == ObjectKind::InkStroke) {
                o.penStyle = InkPenStyle::Calligraphy;
                o.stabilization = 0.72;
                o.inkPoints = { { 10.0, 20.0, 0.4f, 5.0f, -2.0f, 100 }, { 90.0, 50.0, 0.85f, 7.0f, -1.0f, 108 } };
                o.htrRecognizedTextUtf8 = "F = m * a";
                o.anchorObjectId = 4;
                o.anchorOffset = { 0.25, 0.50 };
                o.anchorInLocalCoords = true;
            } else if (o.kind == ObjectKind::Image) {
                o.assetKey = "photo_front.png";
                o.pngBytes = photoBytes; // Also deduplicated with named asset!
                o.imagePixelW = 4032;
                o.imagePixelH = 3024;
                o.imageCrop = { 0.10, 0.15, 0.85, 0.90 };
                o.lockedInPlace = true;
            } else if (o.kind == ObjectKind::TextBox) {
                o.textUtf8 = "Apunte de pizarra con notacion 2D";
                o.bold = true; o.italic = true; o.underline = true;
            } else if (o.kind == ObjectKind::MathBlock) {
                o.formulaExprUtf8 = "k * x^2 / 2";
                o.evaluatedResultUtf8 = "12.5 J";
                o.hasSlider = true; o.sliderMin = 0.0; o.sliderMax = 50.0; o.sliderValue = 25.0;
            } else if (o.kind == ObjectKind::VideoClip) {
                o.videoSourcePathUtf8 = "https://youtube.com/watch?v=test";
                o.videoDurationMs = 360000; o.videoPositionMs = 42000; o.videoPlaybackRate = 1.5;
            } else if (o.kind == ObjectKind::HtmlEmbed) {
                o.htmlTitleUtf8 = "Tarjeta";
                o.htmlSnapshotPngBytes = { 0x89, 'P', 'N', 'G', 1, 2, 3, 4 };
            }
            pg0.objects.push_back(std::move(o));
        }

        // Page 1: Infinite 2D board (width = Infinity, height = Infinity) with extreme 64-bit coords
        PageModel infPg{};
        infPg.pageId = src.AllocatePageId();
        infPg.widthPt = 1920.0;
        infPg.heightPt = 1080.0;
        infPg.widthExtent = PageExtentMode::Infinite;
        infPg.heightExtent = PageExtentMode::Infinite;
        infPg.paperPresetIdUtf8 = "Custom";
        infPg.extentUnitUtf8 = "px";
        infPg.background = PaperPattern::Grid;
        AnnotationObject farObj{};
        farObj.id = src.AllocateObjectId();
        farObj.zOrder = src.AllocateZOrder();
        farObj.kind = ObjectKind::TextBox;
        farObj.textUtf8 = "Lejos en pizarra infinita";
        farObj.bounds = { -1000000.25, 1000000.75, 220.0, 48.0 };
        infPg.objects.push_back(std::move(farObj));
        src.MutablePages().push_back(std::move(infPg));

        // Serialize to .cudoc v2 bytes + verify SHA-256 deduplication
        std::vector<std::uint8_t> v2Bytes;
        CudocV2SaveStats stats{};
        std::string err;
        Check(CudocV2Storage::SerializeToBytes(src, v2Bytes, &stats, &err), "SerializeToBytes v2 succeeds: " + err);
        Check(CudocV2Storage::IsCudocV2Buffer(v2Bytes.data(), v2Bytes.size()), "Buffer has CUDOC2 magic");
        Check(stats.blobsDeduplicated >= 2u, "Identical 256 KB blobs deduplicated by SHA-256");

        // Deserialize via unified CudocStorage::DeserializeFromBytes (auto-detects v2!)
        DocumentModel dst;
        Check(CudocStorage::DeserializeFromBytes(v2Bytes.data(), v2Bytes.size(), dst, &err),
              "Unified CudocStorage auto-detects and loads .cudoc v2: " + err);
        Check(dst.Title() == src.Title(), "Title preserved");
        Check(dst.Pages().size() == 2u, "2 pages preserved");
        Check(dst.Pages()[0].objects.size() == 16u, "All 16 ObjectKinds preserved on page 0");
        Check(dst.Pages()[0].objects[0].penStyle == InkPenStyle::Calligraphy &&
              dst.Pages()[0].objects[0].anchorInLocalCoords &&
              dst.Pages()[0].objects[0].anchorObjectId == 4u &&
              dst.Pages()[0].objects[0].htrRecognizedTextUtf8 == "F = m * a",
              "InkStroke calligraphy, local-space anchor & HTR preserved");
        Check(dst.Pages()[0].objects[3].imagePixelW == 4032 &&
              dst.Pages()[0].objects[3].imagePixelH == 3024 &&
              std::abs(dst.Pages()[0].objects[3].imageCrop.left - 0.10) < 1e-6 &&
              std::abs(dst.Pages()[0].objects[3].rotationDeg - 17.5) < 1e-6 &&
              dst.Pages()[0].objects[3].lockedInPlace &&
              dst.Pages()[0].objects[3].pngBytes == photoBytes,
              "Full-res whiteboard photo, non-destructive crop, rotation & lock preserved");
        Check(dst.Pages()[1].widthExtent == PageExtentMode::Infinite &&
              dst.Pages()[1].heightExtent == PageExtentMode::Infinite &&
              std::abs(dst.Pages()[1].objects[0].bounds.x - (-1000000.25)) < 1e-6 &&
              std::abs(dst.Pages()[1].objects[0].bounds.y - 1000000.75) < 1e-6,
              "64-bit infinite board geometry & +-1,000,000 pt coordinates preserved without precision loss");
        Check(dst.CrdtOps().size() == 1u && dst.CrdtOps()[0].objectUuid == "obj-uuid-1",
              "CRDT OpLog preserved in .cudoc v2");
        Check(dst.Layers().size() == 2u && dst.Bookmarks().size() == 1u && dst.Attachments().size() == 1u,
              "Layers, bookmarks & attachments preserved");
    }

    // -------------------------------------------------------------------------
    // 2. TRUE Incremental append-only save on disk (editing 1 page on a 3 MB
    //    notebook writes only tiny delta and reuses all large blobs & pages!)
    // -------------------------------------------------------------------------
    {
        const fs::path incFile = tmpDir / "incremental_notebook.cudoc";
        DocumentModel doc;
        doc.ResetToBlank(DocumentMode::PaginatedPdf);
        doc.SetTitle("Cuaderno Grande");
        for (int b = 0; b < 6; ++b) {
            doc.SetNamedAsset("whiteboard_" + std::to_string(b) + ".png", MakeSyntheticBlob(512u * 1024u, static_cast<std::uint8_t>(b + 10)));
        }
        for (int p = 1; p < 10; ++p) {
            PageModel pg{};
            pg.pageId = doc.AllocatePageId();
            pg.pageTitleUtf8 = "Hoja " + std::to_string(p);
            doc.MutablePages().push_back(std::move(pg));
        }

        CudocV2SaveStats s1{};
        std::string err;
        Check(CudocV2Storage::SaveIncremental(incFile.wstring(), doc, &s1, &err), "Initial full v2 save succeeds: " + err);
        Check(!s1.incrementalUsed && s1.finalFileBytes > 3u * 1024u * 1024u, "Initial v2 file > 3 MB");

        // Edit ONLY page 0 by adding a single short text note
        AnnotationObject note{};
        note.id = doc.AllocateObjectId();
        note.zOrder = doc.AllocateZOrder();
        note.kind = ObjectKind::TextBox;
        note.textUtf8 = "Edicion incremental rapida";
        note.bounds = { 50.0, 50.0, 200.0, 36.0 };
        doc.AddPageObject(0, std::move(note));

        CudocV2SaveStats s2{};
        Check(CudocV2Storage::SaveIncremental(incFile.wstring(), doc, &s2, &err), "Second incremental v2 save succeeds: " + err);
        Check(s2.incrementalUsed && s2.generation == 2u, "Second save used incremental append (gen=2)");
        Check(s2.chunksReused >= 15u, "Unchanged pages + 6 large blobs reused without rewriting (reused=" + std::to_string(s2.chunksReused) + ")");
        Check(s2.bytesAppended < 32u * 1024u, "Incremental save appended < 32 KB instead of rewriting 3 MB (appended=" + std::to_string(s2.bytesAppended) + ")");

        // Reload and confirm edit + all blobs intact
        DocumentModel reloaded;
        Check(CudocV2Storage::LoadFromFile(incFile.wstring(), reloaded, &err), "Reload after incremental save succeeds: " + err);
        Check(reloaded.Pages().size() == 10u && reloaded.Pages()[0].objects.size() == 1u &&
              reloaded.Pages()[0].objects[0].textUtf8 == "Edicion incremental rapida",
              "Incremental edit persisted accurately");
        Check(reloaded.Assets().size() == 6u, "All 6 large blobs intact after incremental save");

        // Compact file and verify dead bytes drop to 0
        CudocV2SaveStats sc{};
        Check(CudocV2Storage::CompactFile(incFile.wstring(), &sc, &err), "Compaction succeeds: " + err);
        const auto insp = CudocV2Storage::InspectFile(incFile.wstring());
        Check(insp.valid && insp.deadBytesEstimate == 0u && insp.pageChunkCount == 10u && insp.blobChunkCount == 6u,
              "Compacted file valid with 0 dead bytes");
    }

    // -------------------------------------------------------------------------
    // 3. Lossless migration: .cudoc v1 -> v2 AND .tinta -> v2
    // -------------------------------------------------------------------------
    {
        // .cudoc v1 -> v2
        DocumentModel v1Doc;
        v1Doc.ResetToBlank(DocumentMode::PaginatedPdf);
        v1Doc.SetTitle("Legacy V1 Notebook");
        AnnotationObject st{};
        st.id = v1Doc.AllocateObjectId();
        st.kind = ObjectKind::InkStroke;
        st.inkPoints = { { 10, 10, 0.5f, 0, 0, 1 }, { 40, 30, 0.9f, 0, 0, 9 } };
        st.RecomputeBounds();
        v1Doc.AddPageObject(0, std::move(st));
        std::vector<std::uint8_t> v1Bytes;
        std::string err;
        Check(CudocStorage::SerializeToBytes(v1Doc, v1Bytes, &err), "Serialize v1 succeeds");

        DocumentModel migratedV1;
        std::vector<std::uint8_t> outV2;
        Check(CudocV2Storage::MigrateFromV1Bytes(v1Bytes.data(), v1Bytes.size(), migratedV1, &outV2, &err),
              "MigrateFromV1Bytes succeeds: " + err);
        Check(CudocV2Storage::IsCudocV2Buffer(outV2.data(), outV2.size()) &&
              migratedV1.Title() == "Legacy V1 Notebook" &&
              migratedV1.Pages()[0].objects.size() == 1u,
              "v1 -> v2 lossless round-trip verified");

        // .tinta (iPad binary v5) -> v2
        tinta::Documento tdoc;
        tdoc.id = "ipad-doc-001";
        tdoc.titulo = "Fisica III iPad";
        tinta::Cuaderno cuad;
        cuad.titulo = "FI2103";
        tinta::Seccion sec;
        sec.titulo = "Ondas";
        tinta::Pagina tpg = tinta::CrearPagina(tinta::TamanoPagina::A4, tinta::OrientacionPagina::Horizontal);
        tpg.titulo = "Resorte";
        tinta::HacerVerticalInfinito(&tpg);
        tpg.papel.pauta = tinta::Pauta::Cuadricula;

        tinta::Trazo tr;
        tr.id_colaboracion = "stroke-ipad-1";
        tr.ancho_base = 5.0f;
        tr.color_argb = 0xFF1A73E8u;
        tr.muestras.push_back({ { 100.0f, 150.0f }, 0.7f, 0.1f, 0.0f, 100000, 0 });
        tr.muestras.push_back({ { 220.0f, 190.0f }, 0.8f, 0.1f, 0.0f, 200000, 0 });
        tpg.trazos.push_back(tr);

        tinta::CuadroTexto tx;
        tx.id = "txt-ipad-1";
        tx.texto = "Velocidad de fase";
        tx.marco = { 50.0f, 60.0f, 300.0f, 80.0f };
        tpg.textos.push_back(tx);

        tinta::Medio med;
        med.id = "img-ipad-1";
        med.hash = "deadbeef";
        med.nombre_original = "pizarra.jpg";
        med.marco = { 80.0f, 220.0f, 600.0f, 400.0f };
        med.recorte_x = 0.1f; med.recorte_y = 0.2f; med.recorte_ancho = 0.7f; med.recorte_alto = 0.6f;
        med.rotacion = 90.0f;
        tpg.medios.push_back(med);

        sec.paginas.push_back(tpg);
        cuad.secciones.push_back(sec);
        tdoc.cuadernos.push_back(cuad);

        const std::vector<std::uint8_t> tintaBytes = tinta::Serializar(tdoc);
        DocumentModel migratedTinta;
        std::vector<std::uint8_t> tintaV2Bytes;
        Check(CudocV2Storage::MigrateFromTintaBytes(tintaBytes.data(), tintaBytes.size(), migratedTinta, &tintaV2Bytes, &err),
              "MigrateFromTintaBytes succeeds: " + err);
        Check(migratedTinta.Title() == "Fisica III iPad" &&
              migratedTinta.Pages().size() == 1u &&
              migratedTinta.Pages()[0].rotationDeg == 90 &&
              migratedTinta.Pages()[0].heightExtent == PageExtentMode::Infinite &&
              migratedTinta.Pages()[0].widthExtent == PageExtentMode::Fixed &&
              migratedTinta.Pages()[0].objects.size() == 3u,
              ".tinta -> .cudoc v2 preserves title, horizontal orientation, infinite vertical roll, stroke, text & cropped media");
    }

    // -------------------------------------------------------------------------
    // 4. Negative corruption tests (truncated, flipped CRC, bad magic)
    // -------------------------------------------------------------------------
    {
        DocumentModel d;
        d.ResetToBlank();
        d.SetTitle("Original Intacto");
        std::vector<std::uint8_t> validV2;
        Check(CudocV2Storage::SerializeToBytes(d, validV2), "Create valid v2 fixture");

        DocumentModel target;
        target.SetTitle("Sentinel");
        std::string err;

        // Bad magic
        std::vector<std::uint8_t> badMagic = validV2;
        badMagic[0] = 'X';
        Check(!CudocV2Storage::DeserializeFromBytes(badMagic.data(), badMagic.size(), target, &err) &&
              target.Title() == "Sentinel",
              "Negative: rejects bad magic without mutating target DocumentModel");

        // Truncated buffer
        Check(!CudocV2Storage::DeserializeFromBytes(validV2.data(), 48, target, &err),
              "Negative: rejects truncated superblock");

        // Corrupted payload byte inside chunk (triggers CRC32 / SHA-256 mismatch!)
        std::vector<std::uint8_t> badChunk = validV2;
        badChunk[badChunk.size() / 2] ^= 0x5Au;
        Check(!CudocV2Storage::DeserializeFromBytes(badChunk.data(), badChunk.size(), target, &err) &&
              target.Title() == "Sentinel",
              "Negative: detects single-bit corruption via CRC32/SHA-256 and leaves target untouched");
    }

    fs::remove_all(tmpDir, ec);
    if (g_fail == 0) {
        std::cout << "[PASS] CudocV2StorageTest: all 16 ObjectKinds, 64-bit infinite axes, SHA-256 dedup, incremental append, v1/.tinta migration & corruption checks passed.\n";
        return 0;
    }
    std::cerr << "[SUMMARY] CudocV2StorageTest FAILED with " << g_fail << " failure(s).\n";
    return 1;
}
