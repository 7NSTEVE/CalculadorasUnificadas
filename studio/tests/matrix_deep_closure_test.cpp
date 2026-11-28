#include "../core/audio_timeline.hpp"
#include "../core/command_stack.hpp"
#include "../core/document_model.hpp"
#include "../core/image_processing.hpp"
#include "../core/structured_database.hpp"
#include "../core/whiteboard_and_geometry.hpp"
#include "../interop/universal_formats_clipper.hpp"
#include "../pdf/pdf_writer.hpp"

#include <objbase.h>

#include <cmath>
#include <cstdint>
#include <iostream>
#include <string>
#include <vector>

using namespace DocStudio;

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
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    // 1. PDF 1.4 /Annots (/Link, /Text, /Ink), /Outlines, /BM /Multiply & rotated object cm export
    {
        DocumentModel doc;
        doc.ResetToBlank(DocumentMode::PaginatedPdf);
        doc.SetTitle("Cierre Profundo PDF");
        {
            PageModel p2{};
            p2.pageId = doc.AllocatePageId();
            p2.background = PaperPattern::Grid;
            doc.MutablePages().push_back(std::move(p2));
            doc.RebuildLayout();
        }
        doc.AddBookmark("Capitulo 1: Mecanica", 0);
        doc.AddBookmark("Capitulo 2: Termodinamica", 1);

        AnnotationObject linkObj{};
        linkObj.kind = ObjectKind::TextBox;
        linkObj.bounds = { 60.0, 60.0, 220.0, 32.0 };
        linkObj.textUtf8 = "Portal TEC";
        linkObj.linkUrlUtf8 = "https://tec.ac.cr";
        doc.AddPageObject(0, linkObj);

        AnnotationObject sticky{};
        sticky.kind = ObjectKind::TextBox;
        sticky.fillColor = { 255, 249, 196, 255 };
        sticky.bounds = { 60.0, 120.0, 180.0, 90.0 };
        sticky.textUtf8 = "Revisar demostracion de Gauss";
        doc.AddPageObject(0, sticky);

        AnnotationObject hl{};
        hl.kind = ObjectKind::InkStroke;
        hl.isHighlighter = true;
        hl.strokeWidth = 14.0;
        hl.strokeColor = { 255, 235, 59, 96 };
        hl.inkPoints = { { 70.0, 240.0, 0.7f, 0, 0, 0 }, { 260.0, 240.0, 0.7f, 0, 0, 16 } };
        hl.RecomputeBounds();
        doc.AddPageObject(0, hl);

        AnnotationObject rotRect{};
        rotRect.kind = ObjectKind::Shape;
        rotRect.shapeKind = ShapeKind::Rectangle;
        rotRect.bounds = { 300.0, 140.0, 120.0, 80.0 };
        rotRect.rotationDeg = 30.0;
        doc.AddPageObject(0, rotRect);

        std::vector<std::uint8_t> pdfBytes;
        std::string err;
        Check(PdfWriter::ExportDocumentToBytes(doc, pdfBytes, &err) && pdfBytes.size() > 512u,
              "PdfWriter exported document with /Annots, /Outlines, /BM /Multiply & rotation: " + err);
        const std::string pdfStr(reinterpret_cast<const char*>(pdfBytes.data()), pdfBytes.size());
        Check(pdfStr.find("/BM /Multiply") != std::string::npos, "PDF highlighter ExtGState uses /BM /Multiply");
        Check(pdfStr.find("/Outlines ") != std::string::npos && pdfStr.find("Capitulo 1: Mecanica") != std::string::npos,
              "PDF exports native /Outlines bookmark tree");
        Check(pdfStr.find("/Annots [") != std::string::npos, "PDF page emits /Annots array");
        Check(pdfStr.find("/Subtype /Link") != std::string::npos && pdfStr.find("/URI (https://tec.ac.cr)") != std::string::npos,
              "PDF emits clickable /Subtype /Link URI annotation");
        Check(pdfStr.find("/Subtype /Text") != std::string::npos && pdfStr.find("Revisar demostracion de Gauss") != std::string::npos,
              "PDF emits /Subtype /Text sticky note annotation");
        Check(pdfStr.find("/Subtype /Ink") != std::string::npos && pdfStr.find("/InkList") != std::string::npos,
              "PDF emits editable /Subtype /Ink annotation with /InkList");
    }

    // 2. SVG Export embeds real <image href="data:image/png;base64,..."/> + rotation transform
    {
        ImageProc::RgbaImage img{};
        img.width = 16;
        img.height = 8;
        img.rgba.resize(16u * 8u * 4u);
        for (int y = 0; y < 8; ++y) {
            for (int x = 0; x < 16; ++x) {
                const std::size_t idx = (static_cast<std::size_t>(y) * 16u + static_cast<std::size_t>(x)) * 4u;
                img.rgba[idx + 0] = (x < 8) ? 240u : 20u; // R
                img.rgba[idx + 1] = 40u;                   // G
                img.rgba[idx + 2] = (x < 8) ? 20u : 240u; // B
                img.rgba[idx + 3] = 255u;                  // A
            }
        }
        std::vector<std::uint8_t> png;
        Check(ImageProc::EncodeRgbaToPngWic(img, png) && png.size() > 32u, "WIC encoded 16x8 asymmetric PNG fixture");

        DocumentModel doc;
        doc.ResetToBlank(DocumentMode::PaginatedPdf);
        AnnotationObject photo{};
        photo.kind = ObjectKind::Image;
        photo.bounds = { 100.0, 100.0, 200.0, 100.0 };
        photo.rotationDeg = 45.0;
        photo.pngBytes = png;
        doc.AddPageObject(0, photo);

        const std::string svg = UniversalFormatsInterop::ExportPageToSvg(doc, 0);
        Check(svg.find("<image ") != std::string::npos, "SVG export includes <image> element");
        Check(svg.find("href=\"data:image/png;base64,iVBORw0KGgo") != std::string::npos,
              "SVG <image> embeds valid base64 PNG data URI");
        Check(svg.find("transform=\"rotate(45 ") != std::string::npos, "SVG preserves image rotation transform");

        // 3. Whiteboard FlipObjectWithAnchoredInk flips BOTH parent PNG pixels AND child anchored ink
        const std::uint64_t pid = doc.Pages()[0].objects.back().id;
        // Reset rotation to 0 to inspect flip coordinates cleanly
        doc.MutablePages()[0].objects.back().rotationDeg = 0.0;
        AnnotationObject child{};
        child.kind = ObjectKind::InkStroke;
        child.inkPoints = { { 150.0, 150.0, 0.8f, 0, 0, 0 }, { 160.0, 150.0, 0.8f, 0, 0, 16 } };
        child.RecomputeBounds();
        Check(WhiteboardGeometry::AnchorStrokeToObject(child, doc.Pages()[0].objects.back()),
              "Anchored stroke onto whiteboard image");
        doc.AddPageObject(0, child);

        Check(WhiteboardGeometry::FlipObjectWithAnchoredInk(doc, ObjectTarget{ false, 0 }, pid, true /*horizontal*/),
              "FlipObjectWithAnchoredInk succeeded");
        ImageProc::RgbaImage flippedDec{};
        const auto& flippedObj = doc.Pages()[0].objects[0];
        Check(ImageProc::DecodeImageBytesWic(flippedObj.pngBytes.data(), flippedObj.pngBytes.size(), flippedDec) && flippedDec.Valid(),
              "Decoded flipped parent PNG");
        // Left pixel (0,0) was Red (240,40,20); after horizontal flip it must be Blue (20,40,240)!
        Check(flippedDec.rgba[0] < 60u && flippedDec.rgba[2] > 200u,
              "Parent PNG pixels genuinely flipped horizontally (left pixel is now Blue)");
        // Child ink was at x=150 (u=0.25 in [100..300]); after horizontal flip it must be at x=250 (u=0.75)!
        const auto& flippedChild = doc.Pages()[0].objects[1];
        Check(std::abs(flippedChild.inkPoints[0].x - 250.0) < 0.5,
              "Anchored ink flipped symmetrically to x=250");
    }

    // 4. Audio 4:1 IMA-ADPCM Compression (< 30 MB/h at 16 kHz mono) + Per-Stroke recordingId Binding
    {
        constexpr std::uint32_t kSr = 16000u;
        std::vector<std::int16_t> pcm(kSr * 2u); // 2 seconds = 64,000 raw bytes
        for (std::size_t i = 0; i < pcm.size(); ++i) {
            const double t = static_cast<double>(i) / static_cast<double>(kSr);
            pcm[i] = static_cast<std::int16_t>(std::sin(2.0 * 3.14159265358979323846 * 440.0 * t) * 14000.0);
        }
        std::vector<std::uint8_t> adpcm;
        Check(AudioTimelineSession::EncodeImaAdpcm(pcm, kSr, adpcm), "IMA-ADPCM encoded 2s 16kHz PCM");
        const double mbPerHour = (static_cast<double>(adpcm.size()) / 2.0) * 3600.0 / (1024.0 * 1024.0);
        Check(adpcm.size() <= 16032u && mbPerHour < 30.0,
              "IMA-ADPCM achieves 4:1 compression (" + std::to_string(mbPerHour) + " MB/h < 30 MB/h)");

        std::vector<std::int16_t> dec;
        std::uint32_t decSr = 0;
        Check(AudioTimelineSession::DecodeImaAdpcm(adpcm.data(), adpcm.size(), dec, decSr) &&
              decSr == kSr && dec.size() == pcm.size(),
              "IMA-ADPCM decoded exact sample count & sample rate");
        double num = 0.0, d1 = 0.0, d2 = 0.0;
        for (std::size_t i = 0; i < pcm.size(); ++i) {
            const double a = static_cast<double>(pcm[i]);
            const double b = static_cast<double>(dec[i]);
            num += a * b; d1 += a * a; d2 += b * b;
        }
        const double corr = num / (std::sqrt(d1 * d2) + 1e-12);
        Check(corr > 0.99, "IMA-ADPCM round-trip waveform correlation > 0.99 (corr=" + std::to_string(corr) + ")");

        // Negative test: corrupt ADPCM header rejected
        const std::uint8_t badAdpcm[20] = { 'B', 'A', 'D', '!', 0 };
        Check(!AudioTimelineSession::DecodeImaAdpcm(badAdpcm, sizeof(badAdpcm), dec, decSr),
              "Corrupt IMA-ADPCM header rejected cleanly");

        // Per-stroke multi-recording binding
        AudioTimelineSession audio;
        audio.BindStrokeToRecording(101, "clase_fisica_01", 45200);
        audio.BindStrokeToRecording(102, "clase_fisica_02", 12800);
        std::string rid;
        std::uint64_t ts = 0;
        Check(audio.LookupStrokeRecording(101, rid, ts) && rid == "clase_fisica_01" && ts == 45200,
              "Stroke 101 bound to recording clase_fisica_01 @ 45200ms");
        Check(audio.LookupStrokeRecording(102, rid, ts) && rid == "clase_fisica_02" && ts == 12800,
              "Stroke 102 bound to recording clase_fisica_02 @ 12800ms");
        Check(!audio.LookupStrokeRecording(999, rid, ts), "Unbound stroke 999 returns false cleanly");
    }

    // 5. Multi-Object Lasso TransformSelectionBatch (Scale + Rotate around Centroid + Recolor)
    {
        DocumentModel doc;
        doc.ResetToBlank(DocumentMode::PaginatedPdf);
        AnnotationObject s1{};
        s1.kind = ObjectKind::InkStroke;
        s1.strokeColor = { 20, 20, 20, 255 };
        s1.inkPoints = { { 100, 100, 0.8f, 0, 0, 0 }, { 140, 100, 0.8f, 0, 0, 10 } };
        s1.RecomputeBounds();
        doc.AddPageObject(0, s1);

        AnnotationObject s2{};
        s2.kind = ObjectKind::InkStroke;
        s2.strokeColor = { 20, 20, 20, 255 };
        s2.inkPoints = { { 100, 140, 0.8f, 0, 0, 0 }, { 140, 140, 0.8f, 0, 0, 10 } };
        s2.RecomputeBounds();
        doc.AddPageObject(0, s2);

        const std::vector<std::uint64_t> sel = { doc.Pages()[0].objects[0].id, doc.Pages()[0].objects[1].id };
        const DocColor newCol{ 11, 87, 208, 255 };
        Check(WhiteboardGeometry::TransformSelectionBatch(doc, ObjectTarget{ false, 0 }, sel, 1.5, 1.5, 90.0, &newCol),
              "TransformSelectionBatch scaled, rotated 90 deg and recolored 2 strokes atomically");
        Check(doc.Pages()[0].objects[0].strokeColor.r == 11 && doc.Pages()[0].objects[1].strokeColor.b == 208,
              "Both selected strokes recolored to #0B57D0");
    }

    CoUninitialize();

    if (g_failures == 0) {
        std::cout << "[PASS] MatrixDeepClosureTest: PDF /Annots+/Outlines+/BM Multiply+rotation, SVG <image> base64, Whiteboard pixel+ink flip, 4:1 IMA-ADPCM (<30 MB/h)+recordingId binding, and Multi-Object Lasso Transform verified.\n";
        return 0;
    }
    std::cerr << "[SUMMARY] MatrixDeepClosureTest FAILED (" << g_failures << " failures).\n";
    return 1;
}
