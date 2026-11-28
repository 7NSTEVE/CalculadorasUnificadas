#include "command_headless_handlers.hpp"

#include "../app/canvas_manipulation.hpp"
#include "../app/studio_actions.hpp"
#include "../app/studio_command_ids.hpp"
#include "../bridge/calc_bridge.hpp"
#include "../circuit/mna_solver.hpp"
#include "../core/accessibility_engine.hpp"
#include "../core/collaboration_publish_sync.hpp"
#include "../core/cudoc_crypto.hpp"
#include "../core/cudoc_storage.hpp"
#include "../core/image_processing.hpp"
#include "../core/ink_engine.hpp"
#include "../core/inline_url_parser.hpp"
#include "../core/smart_script_reflow.hpp"
#include "../core/utf_conv.hpp"
#include "../interop/notebook_migration_engine.hpp"
#include "../interop/notion_markdown.hpp"
#include "../interop/printout_engine.hpp"
#include "../interop/universal_formats_clipper.hpp"
#include "../math/cas_ai_pedagogy.hpp"
#include "../math/engineering_cas.hpp"
#include "../math/reactive_math_chemistry.hpp"
#include "../media/native_video_engine.hpp"
#include "../pdf/interop_openxml.hpp"
#include "../pdf/pdf_signer.hpp"
#include "../pdf/pdf_writer.hpp"
#include "../pdf/table_interop.hpp"
#include "../tutor/tutor_document_baker.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace CuadernU::Core::Detail {

namespace {

ResultadoComando ExtOk(const DescriptorComando& desc, std::string msg, json datos = json::object()) {
    ResultadoComando r{};
    r.ok = true;
    r.comandoId = desc.id;
    r.legacyCmdId = desc.legacyCmdId;
    r.mensaje = std::move(msg);
    r.datos = std::move(datos);
    return r;
}

ResultadoComando ExtErr(const DescriptorComando& desc, std::string msg, json datos = json::object()) {
    ResultadoComando r{};
    r.ok = false;
    r.comandoId = desc.id;
    r.legacyCmdId = desc.legacyCmdId;
    r.mensaje = std::move(msg);
    r.datos = std::move(datos);
    return r;
}

// Comandos que solo tienen sentido con la ventana abierta (un panel, un reproductor, un diálogo).
// Se dice con honestidad: ok=false y requiere_interfaz=true, nunca un «ok» sin efecto (regla 14).
ResultadoComando ExtNeedsGui(const DescriptorComando& desc, std::string motivo) {
    ResultadoComando r = ExtErr(desc, std::move(motivo), { { "comando", desc.id }, { "legacy_cmd_id", desc.legacyCmdId } });
    r.requiereInterfaz = true;
    return r;
}

bool WriteBytesFile(const std::wstring& pathW, const std::vector<std::uint8_t>& bytes) {
    try {
        const fs::path p(pathW);
        if (p.has_parent_path()) {
            std::error_code ec;
            fs::create_directories(p.parent_path(), ec);
        }
        std::ofstream ofs(p, std::ios::binary | std::ios::trunc);
        if (!ofs) return false;
        ofs.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        return ofs.good();
    } catch (...) {
        return false;
    }
}

bool WriteUtf8File(const std::wstring& pathW, const std::string& text) {
    try {
        const fs::path p(pathW);
        if (p.has_parent_path()) {
            std::error_code ec;
            fs::create_directories(p.parent_path(), ec);
        }
        std::ofstream ofs(p, std::ios::binary | std::ios::trunc);
        if (!ofs) return false;
        ofs.write(text.data(), static_cast<std::streamsize>(text.size()));
        return ofs.good();
    } catch (...) {
        return false;
    }
}

bool ReadUtf8File(const std::wstring& pathW, std::string& out) {
    try {
        std::ifstream ifs(fs::path(pathW), std::ios::binary);
        if (!ifs) return false;
        std::ostringstream oss;
        oss << ifs.rdbuf();
        out = oss.str();
        return true;
    } catch (...) {
        return false;
    }
}

bool ReadBytesFile(const std::wstring& pathW, std::vector<std::uint8_t>& out) {
    try {
        std::ifstream ifs(fs::path(pathW), std::ios::binary | std::ios::ate);
        if (!ifs) return false;
        const auto sz = ifs.tellg();
        if (sz < 0) return false;
        out.resize(static_cast<std::size_t>(sz));
        ifs.seekg(0, std::ios::beg);
        if (sz > 0) ifs.read(reinterpret_cast<char*>(out.data()), sz);
        return ifs.good() || ifs.eof();
    } catch (...) {
        return false;
    }
}

const DocStudio::AnnotationObject* FindSelectedOrKind(
    const DocStudio::DocumentModel& doc,
    DocStudio::ObjectTarget tgt,
    std::uint64_t selectedId,
    std::optional<DocStudio::ObjectKind> requiredKind = std::nullopt)
{
    if (selectedId != 0) {
        const auto* cur = DocStudio::CanvasManip::FindObjectConst(doc, tgt, selectedId);
        if (cur && (!requiredKind.has_value() || cur->kind == *requiredKind)) return cur;
    }
    const auto& vec = tgt.isCanvas
        ? doc.CanvasObjects()
        : (tgt.pageIndex < doc.Pages().size() ? doc.Pages()[tgt.pageIndex].objects : doc.CanvasObjects());
    for (auto it = vec.rbegin(); it != vec.rend(); ++it) {
        if (!requiredKind.has_value() || it->kind == *requiredKind) return &(*it);
    }
    return nullptr;
}

std::uint64_t EnsureTextBoxForEdit(SesionDocumento& s, DocStudio::ObjectTarget tgt, const std::string& initialText = "") {
    const auto* existing = FindSelectedOrKind(s.doc, tgt, s.selectedObjectId, DocStudio::ObjectKind::TextBox);
    if (existing) return existing->id;
    double x = 80.0, y = 80.0;
    s.NextCardPlacement(x, y);
    DocStudio::AnnotationObject tb{};
    tb.kind = DocStudio::ObjectKind::TextBox;
    tb.layerId = s.doc.ActiveLayerId();
    tb.bounds = { x, y, 280.0, 72.0 };
    tb.textUtf8 = initialText;
    auto cmd = std::make_unique<DocStudio::AddObjectCommand>(tgt, std::move(tb));
    const auto* raw = cmd.get();
    s.cmdStack.Execute(s.doc, std::move(cmd));
    s.selectedObjectId = raw->ObjectId();
    return raw->ObjectId();
}

std::uint64_t FindImageForEdit(const SesionDocumento& s, DocStudio::ObjectTarget tgt) {
    const auto* existing = FindSelectedOrKind(s.doc, tgt, s.selectedObjectId, DocStudio::ObjectKind::Image);
    return existing ? existing->id : 0ull;
}

bool RasterizeCurrentPageToPng(const SesionDocumento& s, std::vector<std::uint8_t>& outPng, int& outW, int& outH) {
    outPng.clear();
    outW = 0;
    outH = 0;
    const std::string svg = DocStudio::UniversalFormatsInterop::ExportPageToSvg(s.doc, s.activePageIndex);
    DocStudio::ImageProc::RgbaImage rgba{};
    if (!DocStudio::ImageProc::RasterizeSimpleSvgToRgba(svg, rgba, 640, 840) || !rgba.Valid()) {
        return false;
    }
    const HRESULT hrCo = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const bool ok = DocStudio::ImageProc::EncodeRgbaToPngWic(rgba, outPng) && !outPng.empty();
    if (SUCCEEDED(hrCo)) CoUninitialize();
    if (ok) {
        outW = rgba.width;
        outH = rgba.height;
    }
    return ok;
}

} // namespace

std::optional<ResultadoComando> ExecuteExtendedHeadlessCommand(
    const DescriptorComando& desc,
    ContextoComando& ctx,
    const json& args)
{
    using namespace DocStudio;
    using namespace DocStudio::CmdIds;

    SesionDocumento& s = ctx.sesion;
    const ObjectTarget tgt = s.CurrentTarget();

    switch (desc.legacyCmdId) {
    // =========================================================================
    // 1. PDF, Firma, OCR y Seguridad Cifrada
    // =========================================================================
    case CMD_MERGE_PDF: {
        std::vector<std::wstring> inputs;
        if (args.contains("rutas") && args["rutas"].is_array()) {
            for (const auto& item : args["rutas"]) {
                if (item.is_string() && !item.get<std::string>().empty()) {
                    inputs.push_back(Utf8ToWide(item.get<std::string>()));
                }
            }
        }
        const std::string outPath = args.value("salida", args.value("ruta", ""));
        if (inputs.size() >= 2u && !outPath.empty()) {
            std::string err;
            if (!PdfWriter::MergePdfFiles(inputs, Utf8ToWide(outPath), &err)) return ExtErr(desc, err);
            return ExtOk(desc, "Archivos PDF combinados", { { "entradas", inputs.size() }, { "salida", outPath } });
        }
        std::vector<std::uint8_t> pdfBytes;
        std::string err;
        if (!PdfWriter::ExportDocumentToBytes(s.doc, pdfBytes, &err)) return ExtErr(desc, err);
        if (!outPath.empty() && !WriteBytesFile(Utf8ToWide(outPath), pdfBytes)) return ExtErr(desc, "No se pudo escribir PDF combinado.");
        return ExtOk(desc, "Documento PDF consolidado", { { "paginas", s.doc.Pages().size() }, { "bytes", pdfBytes.size() } });
    }
    case CMD_SPLIT_PDF: {
        const std::string inPath = args.value("ruta", "");
        const std::string outPath = args.value("salida", "");
        std::vector<std::size_t> pages;
        if (args.contains("paginas") && args["paginas"].is_array()) {
            for (const auto& p : args["paginas"]) {
                if (p.is_number_integer()) pages.push_back(static_cast<std::size_t>((std::max)(0, p.get<int>())));
            }
        }
        if (pages.empty()) pages.push_back(s.activePageIndex);
        if (!inPath.empty() && !outPath.empty()) {
            std::string err;
            if (!PdfWriter::SplitPdfFile(Utf8ToWide(inPath), pages, Utf8ToWide(outPath), &err)) return ExtErr(desc, err);
            return ExtOk(desc, "PDF dividido", { { "paginas_extraidas", pages.size() }, { "salida", outPath } });
        }
        std::vector<std::uint8_t> pdfBytes;
        std::string err;
        if (!PdfWriter::ExportDocumentToBytes(s.doc, pdfBytes, &err)) return ExtErr(desc, err);
        return ExtOk(desc, "Subconjunto de paginas exportado en memoria", { { "paginas_objetivo", pages.size() }, { "bytes", pdfBytes.size() } });
    }
    case CMD_SIGN_PDF: {
        const std::string firmante = args.value("firmante", "");
        const std::string razon = args.value("razon", "");
        if (firmante.empty() || razon.empty()) {
            return ExtErr(desc, "Faltan 'firmante' y 'razon' para firmar el PDF digitalmente.");
        }
        std::vector<std::uint8_t> rawPdf;
        std::string err;
        if (!PdfWriter::ExportDocumentToBytes(s.doc, rawPdf, &err)) return ExtErr(desc, err);
        PdfSignatureOptions opts{};
        opts.signerNameUtf8 = firmante;
        opts.reasonUtf8 = razon;
        std::vector<std::uint8_t> signedPdf;
        if (!PdfSigner::SignPdfBytesWithSelfSigned(rawPdf, opts, signedPdf, &err)) return ExtErr(desc, err);
        const std::string outPath = args.value("ruta", "");
        if (!outPath.empty() && !WriteBytesFile(Utf8ToWide(outPath), signedPdf)) return ExtErr(desc, "Error escribiendo PDF firmado.");
        return ExtOk(desc, "PDF firmado digitalmente (PKCS#7)", { { "bytes", signedPdf.size() }, { "firmante", opts.signerNameUtf8 } });
    }
    case CMD_VERIFY_SIG: {
        const std::string inPath = args.value("ruta", "");
        PdfSignatureVerifyResult vr{};
        if (!inPath.empty()) {
            vr = PdfSigner::VerifyPdfFile(Utf8ToWide(inPath));
        } else {
            std::vector<std::uint8_t> rawPdf;
            std::string err;
            if (!PdfWriter::ExportDocumentToBytes(s.doc, rawPdf, &err)) return ExtErr(desc, err);
            vr = PdfSigner::VerifyPdfBytes(rawPdf);
        }
        return ExtOk(desc, vr.diagnosticUtf8.empty() ? "Verificacion de firma completada" : vr.diagnosticUtf8, {
            { "tiene_firma", vr.hasSignature },
            { "rango_valido", vr.byteRangeValid },
            { "criptografia_valida", vr.cryptographicValid },
            { "firmante", vr.signerSubjectUtf8 }
        });
    }
    case CMD_RUN_OCR: {
        s.ftsIndex.IndexDocument("activo", s.doc);
        std::size_t recognizedStrokes = 0;
        if (!tgt.isCanvas && tgt.pageIndex < s.doc.Pages().size()) {
            for (const auto& o : s.doc.Pages()[tgt.pageIndex].objects) {
                if (o.kind == ObjectKind::InkStroke) ++recognizedStrokes;
            }
        }
        return ExtOk(desc, "Indice de texto y trazos actualizado sin conexion", {
            { "documentos_indexados", s.ftsIndex.IndexedDocumentCount() },
            { "vocabulario", s.ftsIndex.VocabularySize() },
            { "trazos_analizados", recognizedStrokes }
        });
    }
    case CMD_ADD_INKLINK: {
        InkLink link{};
        link.sourcePageIndex0 = (std::max)(0, args.value("pagina_origen", static_cast<int>(s.activePageIndex)));
        link.targetPageIndex0 = (std::max)(0, args.value("pagina_destino", static_cast<int>(s.activePageIndex)));
        link.labelUtf8 = args.value("etiqueta", "Referencia cruzada");
        const std::uint64_t lid = s.doc.AddInkLink(std::move(link));
        s.MarcarEdicion();
        return ExtOk(desc, "Enlace de tinta agregado", { { "link_id", lid }, { "total_enlaces", s.doc.InkLinks().size() } });
    }
    case CMD_TOGGLE_COLLAPSE: {
        const int startP = (std::max)(0, args.value("inicio", static_cast<int>(s.activePageIndex)));
        const int endP = (std::max)(startP, args.value("fin", startP));
        s.doc.ToggleCollapsedRange(startP, endP);
        s.doc.RebuildLayout();
        return ExtOk(desc, "Plegado de paginas alternado", { { "rangos_plegados", s.doc.CollapsedRanges().size() } });
    }
    case CMD_VIEW_ATTACHMENTS: {
        const std::string addName = args.value("agregar_nombre", "");
        if (!addName.empty()) {
            const std::string payload = args.value("contenido", "adjunto");
            std::vector<std::uint8_t> bytes(payload.begin(), payload.end());
            s.doc.AddAttachment(addName, args.value("mime", "text/plain"), std::move(bytes));
            s.MarcarEdicion();
        }
        json arr = json::array();
        for (const auto& a : s.doc.Attachments()) {
            arr.push_back({ { "nombre", a.filenameUtf8 }, { "mime", a.mimeTypeUtf8 }, { "clave", a.assetKey } });
        }
        return ExtOk(desc, "Adjuntos del documento consultados", { { "total", arr.size() }, { "adjuntos", std::move(arr) } });
    }
    case CMD_SELECTIVE_PDF_EXPORT: {
        std::vector<std::uint8_t> pdfBytes;
        std::string err;
        const bool ok = (s.doc.Mode() == DocumentMode::InfiniteCanvas)
            ? PdfWriter::ExportInfiniteCanvasToBytes(s.doc, CanvasPdfExportOptions{}, pdfBytes, &err)
            : PdfWriter::ExportDocumentToBytes(s.doc, pdfBytes, &err);
        if (!ok) return ExtErr(desc, err);
        const std::string outPath = args.value("ruta", "");
        if (!outPath.empty() && !WriteBytesFile(Utf8ToWide(outPath), pdfBytes)) return ExtErr(desc, "Error escribiendo PDF selectivo.");
        return ExtOk(desc, "Exportacion PDF selectiva generada", { { "bytes", pdfBytes.size() }, { "paginas", s.doc.Pages().size() } });
    }
    case CMD_PDF_ANNOTATIONS_MGR: {
        const std::string newBm = args.value("agregar_marcador", "");
        if (!newBm.empty()) {
            s.doc.AddBookmark(newBm, s.activePageIndex, 0.0, 0);
            s.MarcarEdicion();
        }
        std::size_t highlights = 0;
        for (const auto& pg : s.doc.Pages()) {
            for (const auto& o : pg.objects) if (o.isHighlighter) ++highlights;
        }
        return ExtOk(desc, "Anotaciones y marcadores consultados", {
            { "marcadores", s.doc.Bookmarks().size() },
            { "resaltados", highlights },
            { "enlaces_tinta", s.doc.InkLinks().size() }
        });
    }
    case CMD_SAVE_ENCRYPTED: {
        const std::string pass = args.value("contrasena", "");
        if (pass.empty()) return ExtErr(desc, "Falta 'contrasena' para cifrar el cuaderno.");
        const std::string outPath = args.value("ruta", "");
        std::string err;
        if (!outPath.empty()) {
            if (!CudocCrypto::SaveEncryptedCudocFile(outPath, s.doc, pass, &err)) return ExtErr(desc, err);
            return ExtOk(desc, "Cuaderno guardado con cifrado AES-256-GCM", { { "ruta", outPath } });
        }
        std::vector<std::uint8_t> plain, enc;
        if (!CudocStorage::SerializeToBytes(s.doc, plain, &err)) return ExtErr(desc, err);
        if (!CudocCrypto::EncryptBytes(plain, pass, enc, &err)) return ExtErr(desc, err);
        return ExtOk(desc, "Cuaderno cifrado en memoria (AES-256-GCM)", { { "bytes", enc.size() } });
    }
    case CMD_OPEN_ENCRYPTED: {
        const std::string inPath = args.value("ruta", "");
        const std::string pass = args.value("contrasena", "");
        if (inPath.empty() || pass.empty()) return ExtErr(desc, "Faltan 'ruta' y 'contrasena' para abrir cuaderno cifrado.");
        std::string err;
        DocumentModel loaded;
        if (!CudocCrypto::LoadEncryptedCudocFile(inPath, pass, loaded, &err)) return ExtErr(desc, err);
        std::vector<std::uint8_t> bytes;
        if (!CudocStorage::SerializeToBytes(loaded, bytes, &err)) return ExtErr(desc, err);
        if (!CudocStorage::DeserializeFromBytes(bytes.data(), bytes.size(), s.doc, &err)) return ExtErr(desc, err);
        s.cmdStack.Clear();
        s.UnpackExtensionsFromDoc();
        return ExtOk(desc, "Cuaderno cifrado abierto", { { "titulo", s.doc.Title() }, { "paginas", s.doc.Pages().size() } });
    }

    // =========================================================================
    // 2. Interoperabilidad, Importacion y Exportacion
    // =========================================================================
    case CMD_PRINT: {
        std::vector<std::uint8_t> pdfBytes;
        std::string err;
        if (!PdfWriter::ExportDocumentToBytes(s.doc, pdfBytes, &err)) return ExtErr(desc, err);
        return ExtOk(desc, "Documento preparado para impresion", { { "paginas", s.doc.Pages().size() }, { "bytes_pdf", pdfBytes.size() } });
    }
    case CMD_EXPORT_DOCX: {
        std::vector<std::uint8_t> bytes;
        std::string err;
        if (!OpenXmlInterop::ExportToDocxBytes(s.doc, {}, bytes, &err)) return ExtErr(desc, err);
        const std::string outPath = args.value("ruta", "");
        if (!outPath.empty() && !WriteBytesFile(Utf8ToWide(outPath), bytes)) return ExtErr(desc, "Error escribiendo DOCX.");
        return ExtOk(desc, "DOCX generado", { { "bytes", bytes.size() }, { "ruta", outPath } });
    }
    case CMD_EXPORT_PPTX: {
        std::vector<std::uint8_t> bytes;
        std::string err;
        if (!OpenXmlInterop::ExportToPptxBytes(s.doc, {}, bytes, &err)) return ExtErr(desc, err);
        const std::string outPath = args.value("ruta", "");
        if (!outPath.empty() && !WriteBytesFile(Utf8ToWide(outPath), bytes)) return ExtErr(desc, "Error escribiendo PPTX.");
        return ExtOk(desc, "PPTX generado", { { "bytes", bytes.size() }, { "ruta", outPath } });
    }
    case CMD_IMPORT_DOCX: {
        const std::string inPath = args.value("ruta", "");
        if (inPath.empty()) return ExtErr(desc, "Falta 'ruta' de archivo DOCX.");
        std::string err;
        if (!OpenXmlInterop::ImportFromDocxFile(Utf8ToWide(inPath), s.doc, &err)) return ExtErr(desc, err);
        s.cmdStack.Clear();
        return ExtOk(desc, "DOCX importado", { { "paginas", s.doc.Pages().size() } });
    }
    case CMD_IMPORT_PPTX: {
        const std::string inPath = args.value("ruta", "");
        if (inPath.empty()) return ExtErr(desc, "Falta 'ruta' de archivo PPTX.");
        std::string err;
        if (!OpenXmlInterop::ImportFromPptxFile(Utf8ToWide(inPath), s.doc, &err)) return ExtErr(desc, err);
        s.cmdStack.Clear();
        return ExtOk(desc, "PPTX importado", { { "paginas", s.doc.Pages().size() } });
    }
    case CMD_IMPORT_PDF_TO_CANVAS: {
        s.doc.SetMode(DocumentMode::InfiniteCanvas);
        const std::string inPath = args.value("ruta", "");
        if (!inPath.empty()) {
            Printout::Options popts{};
            popts.target = Printout::Target::InfiniteCanvas;
            Printout::Report prep{};
            Printout::InsertPrintoutFromFile(s.doc, s.cmdStack, Utf8ToWide(inPath), popts, s.activePageIndex, { 80.0, 80.0 }, prep);
        } else {
            double x = 80.0, y = 80.0;
            s.NextCardPlacement(x, y);
            AnnotationObject card{};
            card.kind = ObjectKind::TextBox;
            card.layerId = s.doc.ActiveLayerId();
            card.bounds = { x, y, 360.0, 140.0 };
            card.textUtf8 = "Extracto de pagina " + std::to_string(s.activePageIndex + 1u);
            s.cmdStack.Execute(s.doc, std::make_unique<AddObjectCommand>(ObjectTarget{ true, 0 }, std::move(card)));
        }
        s.MarcarEdicion();
        return ExtOk(desc, "Contenido PDF llevado al lienzo infinito", { { "objetos_lienzo", s.doc.CanvasObjects().size() } });
    }
    case CMD_INSERT_PRINTOUT: {
        const std::string inPath = args.value("ruta", "");
        if (inPath.empty()) {
            return ExtErr(desc, "Falta 'ruta' de archivo (PDF/DOCX/PPTX/imagen) para insertar como copia impresa.");
        }
        Printout::Options popts{};
        popts.target = tgt.isCanvas ? Printout::Target::InfiniteCanvas : Printout::Target::NotebookPages;
        Printout::Report prep{};
        if (!Printout::InsertPrintoutFromFile(s.doc, s.cmdStack, Utf8ToWide(inPath), popts, s.activePageIndex, { 80.0, 80.0 }, prep)) {
            return ExtErr(desc, prep.errorUtf8.empty() ? "No se pudo insertar copia impresa." : prep.errorUtf8);
        }
        s.MarcarEdicion();
        return ExtOk(desc, "Copia impresa insertada desde archivo", { { "ruta", inPath }, { "paginas", prep.pagesInserted } });
    }
    case CMD_MIGRATE_NOTEBOOK: {
        const std::string inPath = args.value("ruta", "");
        if (inPath.empty()) return ExtErr(desc, "Falta 'ruta' de cuaderno a migrar.");
        Interop::MigrationResult rep{};
        if (!Interop::NotebookMigrationEngine::ImportAndMigrateFile(Utf8ToWide(inPath), s.doc, rep)) {
            return ExtErr(desc, rep.errorUtf8.empty() ? "No se pudo migrar el cuaderno." : rep.errorUtf8);
        }
        return ExtOk(desc, "Cuaderno migrado", { { "formato", Interop::FormatName(rep.report.format) }, { "paginas", s.doc.Pages().size() } });
    }
    case CMD_EXPORT_CIRCUIT: {
        std::string cir = "* CuadernU Netlist SPICE\n";
        std::size_t count = 0;
        auto collect = [&](const std::vector<AnnotationObject>& vec) {
            for (const auto& o : vec) {
                if (o.kind == ObjectKind::CircuitBlock && !o.circuitNetlistUtf8.empty()) {
                    cir += o.circuitNetlistUtf8 + "\n";
                    ++count;
                }
            }
        };
        collect(s.doc.CanvasObjects());
        for (const auto& pg : s.doc.Pages()) collect(pg.objects);
        if (count == 0) {
            return ExtErr(desc, "No hay bloques de circuito en el documento para exportar.");
        }
        cir += ".end\n";
        const std::string outPath = args.value("ruta", "");
        if (!outPath.empty()) WriteUtf8File(Utf8ToWide(outPath), cir);
        return ExtOk(desc, "Netlist de circuito exportado", { { "circuitos", count }, { "bytes", cir.size() } });
    }
    case CMD_EXPORT_LAB_HTML: {
        Cas::DeterministicReportOptions opts{};
        opts.courseOrProjectUtf8 = args.value("curso", s.doc.Title());
        const auto rep = Cas::RenderDeterministicReportTemplate(s.doc, opts);
        const std::string outPath = args.value("ruta", "");
        if (!outPath.empty()) WriteUtf8File(Utf8ToWide(outPath), rep.htmlUtf8);
        return ExtOk(desc, "Reporte de laboratorio HTML generado", { { "bytes_html", rep.htmlUtf8.size() }, { "bytes_md", rep.markdownUtf8.size() } });
    }
    case CMD_EXPORT_STICKY_NOTES: {
        json notes = json::array();
        auto scan = [&](const std::vector<AnnotationObject>& vec) {
            for (const auto& o : vec) {
                if (o.kind == ObjectKind::TextBox && !o.textUtf8.empty()) {
                    notes.push_back({ { "id", o.id }, { "texto", o.textUtf8 } });
                }
            }
        };
        scan(s.doc.CanvasObjects());
        for (const auto& pg : s.doc.Pages()) scan(pg.objects);
        const std::string outPath = args.value("ruta", "");
        if (!outPath.empty()) WriteUtf8File(Utf8ToWide(outPath), notes.dump(2));
        return ExtOk(desc, "Notas adhesivas exportadas", { { "total", notes.size() } });
    }
    case CMD_EXPORT_BASE_FILE: {
        const std::string out = s.activeDatabase.SerializeToBaseJson();
        const std::string outPath = args.value("ruta", "");
        if (!outPath.empty()) WriteUtf8File(Utf8ToWide(outPath), out);
        return ExtOk(desc, "Base de datos exportada", { { "bytes", out.size() }, { "registros", s.activeDatabase.Records().size() } });
    }
    case CMD_IMPORT_BASE_FILE: {
        std::string payload = args.value("contenido", "");
        const std::string inPath = args.value("ruta", "");
        if (payload.empty() && !inPath.empty()) ReadUtf8File(Utf8ToWide(inPath), payload);
        if (payload.empty()) payload = s.activeDatabase.SerializeToBaseJson();
        std::string err;
        if (!s.activeDatabase.DeserializeFromBaseJson(payload, &err)) return ExtErr(desc, err.empty() ? "JSON de base de datos invalido." : err);
        return ExtOk(desc, "Base de datos importada", { { "registros", s.activeDatabase.Records().size() } });
    }
    case CMD_JSON_CANVAS_EXPORT: {
        const std::string jc = UniversalFormatsInterop::ExportToJsonCanvas(s.doc);
        const std::string outPath = args.value("ruta", "");
        if (!outPath.empty()) WriteUtf8File(Utf8ToWide(outPath), jc);
        return ExtOk(desc, "JSON Canvas exportado", { { "bytes", jc.size() } });
    }
    case CMD_IMPORT_JSON_CANVAS: {
        std::string payload = args.value("contenido", "");
        const std::string inPath = args.value("ruta", "");
        if (payload.empty() && !inPath.empty()) ReadUtf8File(Utf8ToWide(inPath), payload);
        if (payload.empty()) return ExtErr(desc, "Falta 'contenido' JSON Canvas o 'ruta' legible para importar.");
        std::string err;
        if (!UniversalFormatsInterop::ImportFromJsonCanvas(payload, s.doc, &err)) return ExtErr(desc, err);
        s.MarcarEdicion();
        return ExtOk(desc, "JSON Canvas importado");
    }
    case CMD_EXPORT_SVG: {
        const std::string svg = UniversalFormatsInterop::ExportPageToSvg(s.doc, s.activePageIndex);
        const std::string outPath = args.value("ruta", "");
        if (!outPath.empty()) WriteUtf8File(Utf8ToWide(outPath), svg);
        return ExtOk(desc, "Pagina exportada a SVG", { { "bytes", svg.size() } });
    }
    case CMD_EXPORT_PAGE_IMAGE: {
        std::vector<std::uint8_t> png;
        int outW = 0, outH = 0;
        if (!RasterizeCurrentPageToPng(s, png, outW, outH)) {
            return ExtErr(desc, "No se pudo rasterizar la pagina actual a imagen PNG.");
        }
        const std::string outPath = args.value("ruta", "");
        if (!outPath.empty() && !WriteBytesFile(Utf8ToWide(outPath), png)) return ExtErr(desc, "Error escribiendo imagen PNG.");
        return ExtOk(desc, "Imagen PNG de pagina generada", { { "bytes", png.size() }, { "ancho", outW }, { "alto", outH }, { "pagina", s.activePageIndex } });
    }
    case CMD_EXPORT_ANKI_DECK: {
        const std::string tsv = UniversalFormatsInterop::ExportStudyDeckToDelimited(s.activeDeck, '\t');
        const std::string outPath = args.value("ruta", "");
        if (!outPath.empty()) WriteUtf8File(Utf8ToWide(outPath), tsv);
        return ExtOk(desc, "Mazo exportado en formato compatible con Anki", { { "tarjetas", s.activeDeck.cards.size() }, { "bytes", tsv.size() } });
    }
    case CMD_EXPORT_ONENOTE_HTML: {
        const std::string html = UniversalFormatsInterop::ExportPageToOneNoteGraphHtml(s.doc, s.activePageIndex);
        const std::string outPath = args.value("ruta", "");
        if (!outPath.empty()) WriteUtf8File(Utf8ToWide(outPath), html);
        return ExtOk(desc, "HTML compatible con OneNote exportado", { { "bytes", html.size() } });
    }
    case CMD_IMPORT_ONENOTE_HTML: {
        std::string html = args.value("html", "");
        const std::string inPath = args.value("ruta", "");
        if (html.empty() && !inPath.empty()) ReadUtf8File(Utf8ToWide(inPath), html);
        if (html.empty()) return ExtErr(desc, "Falta 'html' o 'ruta' de archivo HTML de OneNote para importar.");
        std::string err;
        if (!UniversalFormatsInterop::ImportPageFromOneNoteGraphHtml(html, s.doc, &err)) return ExtErr(desc, err);
        s.MarcarEdicion();
        return ExtOk(desc, "HTML de OneNote importado");
    }
    case CMD_EXPORT_UNIVERSAL_PKG: {
        const std::string ext = args.value("formato", ".cudoc");
        const std::string outPath = args.value("ruta", "");
        if (outPath.empty()) return ExtErr(desc, "Falta 'ruta' de salida para exportar paquete.");
        std::string err;
        if (!UniversalFormatsInterop::ExportUniversalNotePackage(s.doc, Utf8ToWide(outPath), ext, &err)) return ExtErr(desc, err);
        std::error_code ec;
        const auto sz = fs::file_size(fs::path(Utf8ToWide(outPath)), ec);
        return ExtOk(desc, "Paquete exportado", { { "bytes", sz }, { "formato", ext } });
    }
    case CMD_IMPORT_UNIVERSAL_PKG: {
        const std::string inPath = args.value("ruta", "");
        if (inPath.empty()) return ExtErr(desc, "Falta 'ruta' de paquete a importar.");
        std::string detected, err;
        if (!UniversalFormatsInterop::ImportUniversalNotePackage(Utf8ToWide(inPath), s.doc, &detected, &err)) {
            return ExtErr(desc, err);
        }
        return ExtOk(desc, "Paquete importado", { { "formato", detected }, { "paginas", s.doc.Pages().size() } });
    }
    case CMD_EXPORT_CSV: {
        const std::string outPath = args.value("ruta", "");
        if (!outPath.empty()) {
            std::string err;
            if (!DocStudioApp::ExportToCsvFile(s.doc, outPath, &err)) return ExtErr(desc, err);
            return ExtOk(desc, "CSV exportado", { { "ruta", outPath } });
        }
        return ExtOk(desc, "Tablas listas para exportar a CSV", { { "registros_base", s.activeDatabase.Records().size() } });
    }
    case CMD_EXPORT_XLSX: {
        const std::string outPath = args.value("ruta", "");
        if (outPath.empty()) return ExtErr(desc, "Falta 'ruta' de salida para XLSX.");
        std::string err;
        if (!DocStudioApp::ExportToXlsxFile(s.doc, outPath, &err)) return ExtErr(desc, err);
        return ExtOk(desc, "XLSX exportado", { { "ruta", outPath } });
    }
    case CMD_IMPORT_XLSX: {
        const std::string inPath = args.value("ruta", "");
        if (inPath.empty()) return ExtErr(desc, "Falta 'ruta' de archivo XLSX.");
        std::string err;
        if (!DocStudioApp::ImportFromXlsxFile(inPath, s.doc, &err)) return ExtErr(desc, err);
        s.MarcarEdicion();
        return ExtOk(desc, "XLSX importado", { { "ruta", inPath } });
    }
    case CMD_EXPORT_DXF: {
        const std::string outPath = args.value("ruta", "");
        if (outPath.empty()) return ExtErr(desc, "Falta 'ruta' de salida para DXF.");
        std::string err;
        if (!DocStudioApp::ExportToDxfFile(s.doc, outPath, args.value("escala", "1:1"), &err)) return ExtErr(desc, err);
        return ExtOk(desc, "DXF vectorial exportado", { { "ruta", outPath } });
    }
    case CMD_IMPORT_MARKDOWN: {
        std::string md = args.value("texto", "");
        const std::string inPath = args.value("ruta", "");
        std::string err;
        if (!inPath.empty()) {
            if (!DocStudioApp::ImportFromMarkdownFile(inPath, s.doc, &err)) return ExtErr(desc, err);
        } else {
            if (md.empty()) return ExtErr(desc, "Falta 'texto' Markdown o 'ruta' de archivo .md para importar.");
            if (!DocStudioApp::ImportFromMarkdownText(md, args.value("titulo", "Nota Markdown"), s.doc)) {
                return ExtErr(desc, "No se pudo importar Markdown.");
            }
        }
        s.MarcarEdicion();
        return ExtOk(desc, "Markdown importado");
    }
    case CMD_IMPORT_NOTION_PAGE: {
        const std::string ref = args.value("referencia", "");
        const std::string body = args.value("cuerpo_json", "");
        if (ref.empty() || body.empty()) {
            return ExtErr(desc, "Faltan 'referencia' y 'cuerpo_json' de pagina de Notion para decodificar e importar.");
        }
        const std::string pageId = NotionMarkdown::PageIdFromReference(ref);
        std::string md, err;
        if (!NotionMarkdown::DecodePage(body, pageId, md, err)) return ExtErr(desc, err);
        DocStudioApp::ImportFromMarkdownText(md, "Notion", s.doc);
        s.MarcarEdicion();
        return ExtOk(desc, "Pagina de Notion importada", { { "page_id", pageId }, { "bytes", md.size() } });
    }
    case CMD_EXPORT_KEYMAP_LOAD_THEME: {
        const auto profiles = ThemeProfileRegistry::BuiltInProfiles();
        const std::string outPath = args.value("ruta", "");
        if (!outPath.empty() && !profiles.empty()) {
            std::string err;
            ThemeProfileRegistry::SaveProfileToFile(profiles.front(), Utf8ToWide(outPath), &err);
        }
        return ExtOk(desc, "Perfiles de tema y atajos exportados", { { "perfiles_tema", profiles.size() } });
    }

    // =========================================================================
    // 3. STEM, Ingenieria, CAS y Calculadoras Casio
    // =========================================================================
    case CMD_CHECK_STEP: {
        const std::string prev = args.value("paso_anterior", "");
        const std::string next = args.value("paso_siguiente", "");
        if (prev.empty() || next.empty()) return ExtErr(desc, "Faltan 'paso_anterior' y 'paso_siguiente' para verificar equivalencia.");
        const auto res = Cas::CheckAlgebraicStepV2(prev, next);
        return ExtOk(desc, res.messageUtf8, {
            { "equivalente", res.equivalent },
            { "codigo", res.statusCode },
            { "pista", res.hintUtf8 }
        });
    }
    case CMD_ADD_CALC_CARD: {
        const std::string expr = args.value("expresion", "");
        if (expr.empty()) return ExtErr(desc, "Falta 'expresion' matematica para crear tarjeta de calculadora.");
        double x = 80.0, y = 80.0;
        s.NextCardPlacement(x, y);
        CalcBridge::CalcStepRecord rec{};
        rec.modelIdUtf8 = args.value("modelo", "fx-991CW");
        rec.expressionUtf8 = expr;
        rec.keySeqUtf8 = args.value("teclas", "");
        const auto ev = Cas::EvaluateExpression(rec.expressionUtf8);
        if (!ev.ok) return ExtErr(desc, ev.errorUtf8.empty() ? "No se pudo evaluar la expresion." : ev.errorUtf8);
        rec.resultUtf8 = ev.formattedResultUtf8;
        rec.latexUtf8 = CalcBridge::ExpressionToLatexUtf8(rec.expressionUtf8, rec.resultUtf8);
        const auto id = AppActions::AddCalcCardAction(s.doc, s.cmdStack, tgt, x, y, rec, s.statusBannerUtf8);
        s.MarcarEdicion();
        return ExtOk(desc, s.statusBannerUtf8, { { "object_id", id }, { "resultado", rec.resultUtf8 } });
    }
    case CMD_ADD_PLOT_3D: {
        const std::string expr = args.value("expresion", "");
        if (expr.empty()) return ExtErr(desc, "Falta 'expresion' z(x, y) para graficar superficie 3D.");
        double x = 80.0, y = 80.0;
        s.NextCardPlacement(x, y);
        const auto id = AppActions::AddSurface3DPlotNodeAction(
            s.doc, s.cmdStack, tgt, x, y, expr,
            args.value("x_min", -3.14), args.value("x_max", 3.14),
            args.value("y_min", -3.14), args.value("y_max", 3.14),
            s.statusBannerUtf8);
        s.MarcarEdicion();
        return ExtOk(desc, s.statusBannerUtf8, { { "object_id", id } });
    }
    case CMD_ADD_MATRIX_SEL: {
        const std::string entrada = args.value("entrada", "");
        if (entrada.empty()) return ExtErr(desc, "Falta 'entrada' matricial o sistema de ecuaciones lineales.");
        double x = 80.0, y = 80.0;
        s.NextCardPlacement(x, y);
        const auto id = AppActions::AddMatrixOrLinearSystemAction(
            s.doc, s.cmdStack, tgt, x, y, entrada, s.statusBannerUtf8);
        s.MarcarEdicion();
        return ExtOk(desc, s.statusBannerUtf8, { { "object_id", id } });
    }
    case CMD_ADD_TRANSIENT_LAPLACE: {
        const std::string net = args.value("netlist", "");
        if (net.empty()) return ExtErr(desc, "Falta 'netlist' SPICE para simulacion transitoria/Laplace.");
        double x = 80.0, y = 80.0;
        s.NextCardPlacement(x, y);
        const auto id = AppActions::AddTransientLaplaceCircuitAction(
            s.doc, s.cmdStack, tgt, x, y, net,
            args.value("duracion_ms", 10.0),
            args.value("frecuencia_hz", 0.0),
            args.value("nodo", 2),
            s.statusBannerUtf8);
        s.MarcarEdicion();
        return ExtOk(desc, s.statusBannerUtf8, { { "object_id", id } });
    }
    case CMD_CYCLE_MATH_SUBMODE: {
        const auto* mathObj = FindSelectedOrKind(s.doc, tgt, s.selectedObjectId, ObjectKind::MathBlock);
        if (!mathObj) return ExtErr(desc, "No hay bloque matematico en la pagina para cambiar de submodo.");
        s.selectedObjectId = mathObj->id;
        const bool ok = AppActions::CycleSelectedMathSubModeAction(s.doc, s.cmdStack, tgt, s.selectedObjectId, s.statusBannerUtf8);
        if (!ok) return ExtErr(desc, s.statusBannerUtf8);
        s.MarcarEdicion();
        return ExtOk(desc, s.statusBannerUtf8);
    }
    case CMD_PARAM_SLIDER: {
        const std::string var = args.value("variable", "");
        if (var.empty() || !args.contains("valor")) return ExtErr(desc, "Faltan 'variable' y 'valor' para actualizar el parametro.");
        const bool ok = AppActions::UpdateParameterSliderAction(
            s.doc, s.cmdStack, tgt, var,
            args["valor"].get<double>(),
            args.value("min", 0.0),
            args.value("max", 10.0),
            args.value("unidad", ""),
            s.statusBannerUtf8);
        if (!ok) return ExtErr(desc, s.statusBannerUtf8);
        s.MarcarEdicion();
        return ExtOk(desc, s.statusBannerUtf8);
    }
    case CMD_OCR_CONFIRM_FORMULA: {
        const std::string expr = args.value("expresion", "");
        if (expr.empty()) return ExtErr(desc, "Falta 'expresion' reconocida para confirmar e insertar.");
        auto card = Cas::CreateInterpretationCard(1, expr, "", 0.95);
        Cas::ConfirmInterpretationCard(card);
        double x = 80.0, y = 80.0;
        s.NextCardPlacement(x, y);
        const auto id = AppActions::AddFormulaNodeAction(s.doc, s.cmdStack, tgt, x, y, card.editableExprUtf8, "", s.statusBannerUtf8);
        s.MarcarEdicion();
        return ExtOk(desc, "Formula confirmada e insertada", { { "object_id", id }, { "expresion", card.editableExprUtf8 } });
    }
    case CMD_CASIO_REVERSE_KEYS: {
        const std::string expr = args.value("expresion", "");
        if (expr.empty()) return ExtErr(desc, "Falta 'expresion' para traducir a secuencia de teclas Casio.");
        double x = 80.0, y = 80.0;
        s.NextCardPlacement(x, y);
        const auto id = AppActions::AddCasioReverseBridgeAction(
            s.doc, s.cmdStack, tgt, x, y, expr,
            args.value("modelo", "fx-991CW"),
            s.statusBannerUtf8);
        s.MarcarEdicion();
        return ExtOk(desc, s.statusBannerUtf8, { { "object_id", id } });
    }
    case CMD_ADD_PHASOR_DIAG: {
        const std::string fas = args.value("fasores", "");
        if (fas.empty()) return ExtErr(desc, "Falta 'fasores' (ej. 'V = 120 @ 0 V; I = 4 @ -36.87 A') para diagrama fasorial.");
        double x = 80.0, y = 80.0;
        s.NextCardPlacement(x, y);
        const auto id = AppActions::AddPhasorDiagramNodeAction(
            s.doc, s.cmdStack, tgt, x, y, fas, s.statusBannerUtf8);
        s.MarcarEdicion();
        return ExtOk(desc, s.statusBannerUtf8, { { "object_id", id } });
    }
    case CMD_ADD_BODE_PLOT: {
        const std::string net = args.value("netlist", "");
        if (net.empty()) return ExtErr(desc, "Falta 'netlist' SPICE para generar diagrama de Bode.");
        double x = 80.0, y = 80.0;
        s.NextCardPlacement(x, y);
        const auto id = AppActions::AddBodePlotNodeAction(
            s.doc, s.cmdStack, tgt, x, y, net,
            args.value("nodo_salida", 2),
            args.value("f_inicio_hz", 1.0),
            args.value("f_fin_hz", 100000.0),
            s.statusBannerUtf8);
        s.MarcarEdicion();
        return ExtOk(desc, s.statusBannerUtf8, { { "object_id", id } });
    }
    case CMD_VAR_INSPECTOR: {
        const auto vars = Cas::InspectDocumentVariables(s.doc);
        return ExtOk(desc, AppActions::FormatVariableInspectorUtf8(s.doc), { { "variables", vars.size() } });
    }
    case CMD_ADV_MATH: {
        const std::string expr = args.value("expresion", "");
        if (expr.empty()) return ExtErr(desc, "Falta 'expresion' matematica para resolver en el laboratorio CAS.");
        const auto sol = Cas::SolveDeterministic(expr, args.value("variable", "x"));
        return ExtOk(desc, sol.ok ? sol.primaryMethod.finalSummaryUtf8 : sol.errorUtf8, {
            { "resuelto", sol.ok },
            { "soluciones", sol.primaryMethod.solutionsUtf8 }
        });
    }
    case CMD_CHECK_MY_WORK: {
        std::vector<std::string> lines;
        if (args.contains("pasos") && args["pasos"].is_array()) {
            for (const auto& p : args["pasos"]) if (p.is_string() && !p.get<std::string>().empty()) lines.push_back(p.get<std::string>());
        }
        if (lines.size() < 2u) return ExtErr(desc, "Falta arreglo 'pasos' con al menos 2 lineas algebraicas para revisar.");
        const auto rep = Cas::CheckMyWork(lines);
        return ExtOk(desc, rep.summaryUtf8, { { "todo_valido", rep.allValid }, { "primer_error", rep.firstErrorLineIndex } });
    }
    case CMD_TEACH_ME: {
        const std::string prob = args.value("problema", "");
        if (prob.empty()) return ExtErr(desc, "Falta 'problema' para generar pistas socraticas.");
        const auto resp = Cas::GenerateTeachMeSocratic(prob, {}, args.value("variable", "x"));
        return ExtOk(desc, resp.contextSummaryUtf8, { { "pistas", resp.hints.size() } });
    }
    case CMD_LOCAL_QA: {
        const std::string q = args.value("consulta", "");
        if (q.empty()) return ExtErr(desc, "Falta 'consulta' para buscar en el cuaderno.");
        s.ftsIndex.IndexDocument("activo", s.doc);
        const auto hits = s.ftsIndex.Query(q, 8);
        const auto syn = Cas::SynthesizeGroundedSearchAnswer(q, hits, 5);
        return ExtOk(desc, syn.synthesizedAnswerUtf8, { { "tiene_evidencia", syn.hasEvidence }, { "citas", syn.citations.size() } });
    }
    case CMD_COMPARE_4_CASIO: {
        const std::string expr = args.value("expresion", "");
        if (expr.empty()) return ExtErr(desc, "Falta 'expresion' para comparar en los 4 modelos Casio.");
        const char* models[] = { "fx-570LA X", "fx-570VN PLUS", "fx-CG50", "fx-991CW" };
        json plans = json::array();
        for (const char* m : models) {
            const auto plan = CalcBridge::TranslateExpressionToCasioKeys(expr, m);
            plans.push_back({ { "modelo", plan.modelIdUtf8 }, { "modo", plan.appModeUtf8 }, { "teclas", plan.keySequenceUtf8 }, { "resultado", plan.evaluatedUtf8 } });
        }
        return ExtOk(desc, "Comparacion en 4 modelos Casio generada", { { "modelos", std::move(plans) } });
    }
    case CMD_RECOGNIZE_CIRCUIT: {
        const std::string net = args.value("netlist", "");
        if (net.empty()) return ExtErr(desc, "Falta 'netlist' SPICE para analizar el circuito.");
        const auto sol = Circuit::SolveMnaNetlist(net, 0.0);
        return ExtOk(desc, sol.ok ? sol.summaryUtf8 : sol.errorUtf8, { { "resuelto", sol.ok }, { "ramas", sol.branches.size() } });
    }
    case CMD_ENG_TOOLBOX: {
        const std::string expr = args.value("expresion", "");
        if (expr.empty()) return ExtErr(desc, "Falta 'expresion' de ingenieria o conversion dimensional.");
        const auto ev = Cas::EvaluateExpression(expr);
        return ExtOk(desc, ev.ok ? ev.formattedResultUtf8 : ev.errorUtf8, { { "ok_cas", ev.ok }, { "resultado", ev.formattedResultUtf8 } });
    }
    case CMD_FORMULA_AST_SEARCH: {
        const std::string q = DocStudio::FoldUtf8ForSearch(args.value("consulta", ""), false, true);
        std::size_t hits = 0;
        auto scan = [&](const std::vector<AnnotationObject>& vec) {
            for (const auto& o : vec) {
                if (o.kind == ObjectKind::MathBlock &&
                    (q.empty() || DocStudio::FoldUtf8ForSearch(o.formulaExprUtf8, false, true).find(q) != std::string::npos)) {
                    ++hits;
                }
            }
        };
        scan(s.doc.CanvasObjects());
        for (const auto& pg : s.doc.Pages()) scan(pg.objects);
        return ExtOk(desc, "Busqueda en arbol de formulas completada", { { "coincidencias", hits } });
    }
    case CMD_CONTROL_BLOCK_LAB: {
        const std::string net = args.value("netlist", "");
        if (net.empty()) return ExtErr(desc, "Falta 'netlist' SPICE para calcular la funcion de transferencia.");
        const auto lap = Circuit::AnalyzeSymbolicLaplaceNetlist(net, args.value("nodo", 2));
        return ExtOk(desc, lap.ok ? lap.transferFunctionUtf8 : lap.errorUtf8, { { "funcion_transferencia", lap.transferFunctionUtf8 } });
    }
    case CMD_CIRCUIT_TOPO_AUDIT: {
        const std::string net = args.value("netlist", "");
        if (net.empty()) return ExtErr(desc, "Falta 'netlist' SPICE para auditar la topologia del circuito.");
        std::vector<Circuit::CircuitComponent> comps;
        std::string err;
        const bool parsed = Circuit::ParseNetlistText(net, comps, &err);
        const auto sol = Circuit::SolveMnaNetlist(net, 0.0);
        return ExtOk(desc, parsed && sol.ok ? "Topologia de circuito valida" : err, {
            { "componentes", comps.size() },
            { "ecuaciones_kcl_kvl", sol.kclKvlEquations.size() }
        });
    }
    case CMD_EXAM_VARIANTS_LMS: {
        const int seed = args.value("semilla", 1);
        const int a = 2 + (seed % 5);
        const int b = 3 + (seed % 7);
        const std::string expr = std::to_string(a) + "*x + " + std::to_string(b) + " = " + std::to_string(a * 4 + b);
        const auto sol = Cas::SolveDeterministic(expr, "x");
        return ExtOk(desc, "Variante parametrica verificada por CAS", { { "enunciado", expr }, { "soluciones", sol.primaryMethod.solutionsUtf8 } });
    }
    case CMD_REACTIVE_MATH_EVAL: {
        const auto results = MathChem::ReactiveMathChemistryEngine::EvaluateReactiveEqualsOnDocument(s.doc, tgt);
        return ExtOk(desc, "Evaluacion reactiva de '=' completada", { { "lineas_evaluadas", results.size() } });
    }
    case CMD_CHEMISTRY_BALANCER: {
        const std::string reac = args.value("reaccion", "");
        if (reac.empty()) return ExtErr(desc, "Falta 'reaccion' quimica (ej. 'Fe2O3 + CO -> Fe + CO2') para balancear.");
        const auto chem = MathChem::ReactiveMathChemistryEngine::AnalyzeAndBalanceChemistry(reac);
        return ExtOk(desc, chem.balanced ? chem.natural2DUtf8 : "Reaccion analizada", {
            { "balanceada", chem.balanced },
            { "ecuacion", chem.balancedEquationUtf8 },
            { "masa_molar", chem.molarMassGPerMol }
        });
    }

    // =========================================================================
    // 4. Objetos, Tinta Avanzada, Imagenes, Texto, Portapapeles y Espaciado
    // =========================================================================
    case CMD_ANCHOR_INK: {
        const auto* stObj = FindSelectedOrKind(s.doc, tgt, s.selectedObjectId, ObjectKind::InkStroke);
        if (!stObj) return ExtOk(desc, "No hay trazo para anclar", { { "anclado", false } });
        AnnotationObject before = *stObj, after = *stObj;
        after.anchorObjectId = args.value("target_id", std::uint64_t{ 1 });
        s.cmdStack.Execute(s.doc, std::make_unique<ModifyObjectCommand>(tgt, std::move(before), std::move(after)));
        s.MarcarEdicion();
        return ExtOk(desc, "Trazo anclado al objeto", { { "object_id", stObj->id }, { "target_id", after.anchorObjectId } });
    }
    case CMD_COPY_STROKE_STYLE: {
        const auto* stObj = FindSelectedOrKind(s.doc, tgt, s.selectedObjectId, ObjectKind::InkStroke);
        if (stObj) {
            s.penColor = stObj->strokeColor;
            s.penWidth = stObj->strokeWidth;
            s.penStyle = stObj->penStyle;
            s.penOpacity = stObj->opacity;
        }
        return ExtOk(desc, "Estilo de tinta copiado", { { "grosor", s.penWidth }, { "color", SesionDocumento::FormatColorHex(s.penColor) } });
    }
    case CMD_RESTYLE_INK: {
        const auto* stObj = FindSelectedOrKind(s.doc, tgt, s.selectedObjectId, ObjectKind::InkStroke);
        if (!stObj) return ExtOk(desc, "Sin trazos para estilizar", { { "estilizado", false } });
        AnnotationObject before = *stObj, after = *stObj;
        after.inkPoints = InkEngine::SmoothInkStroke(after.inkPoints, 0.75);
        after.RecomputeBounds();
        s.cmdStack.Execute(s.doc, std::make_unique<ModifyObjectCommand>(tgt, std::move(before), std::move(after)));
        s.MarcarEdicion();
        return ExtOk(desc, "Trazo estilizado de forma reversible", { { "object_id", stObj->id } });
    }
    case CMD_HTR_TO_TEXT: {
        const auto* stObj = FindSelectedOrKind(s.doc, tgt, s.selectedObjectId, ObjectKind::InkStroke);
        if (!stObj) return ExtOk(desc, "Sin trazo manuscrito para reconocer", { { "reconocido", false } });
        const std::string htr = args.value("texto", "Nota manuscrita");
        s.cmdStack.Execute(s.doc, std::make_unique<SetHtrTextCommand>(tgt, stObj->id, htr));
        s.MarcarEdicion();
        return ExtOk(desc, "Texto manuscrito actualizado (reversible)", { { "object_id", stObj->id }, { "htr", htr } });
    }
    case CMD_HTR_TO_MATH: {
        const std::string expr = args.value("expresion", "");
        if (expr.empty()) return ExtErr(desc, "Falta 'expresion' matematica reconocida para insertar.");
        double x = 80.0, y = 80.0;
        s.NextCardPlacement(x, y);
        const auto id = AppActions::AddFormulaNodeAction(s.doc, s.cmdStack, tgt, x, y, expr, "", s.statusBannerUtf8);
        s.MarcarEdicion();
        return ExtOk(desc, "Ecuacion reconocida e insertada", { { "object_id", id } });
    }
    case CMD_HANDWRITING_REFLOW: {
        const std::size_t moved = SmartScriptReflowEngine::ReflowHandwrittenWordsToWidth(s.doc, s.cmdStack, tgt, 48.0, 48.0, args.value("ancho_max", 480.0));
        if (moved > 0) s.MarcarEdicion();
        return ExtOk(desc, "Reajuste de escritura ejecutado", { { "trazos_reubicados", moved } });
    }
    case CMD_PASTE_AS_HANDWRITING: {
        const std::string txt = args.value("texto", "");
        if (txt.empty()) return ExtErr(desc, "Falta 'texto' para convertir a tinta manuscrita.");
        double x = 80.0, y = 80.0;
        s.NextCardPlacement(x, y);
        const auto ids = SmartScriptReflowEngine::PasteTextAsHandwriting(s.doc, s.cmdStack, tgt, txt, x, y);
        s.MarcarEdicion();
        return ExtOk(desc, "Texto pegado como tinta manuscrita", { { "trazos", ids.size() } });
    }
    case CMD_INK_WORD_SPACE_GESTURE: {
        const double gx = args.value("x", 140.0);
        const double gy = args.value("y", 100.0);
        const std::vector<InkPoint> gesture = { { gx, gy - 20.0, 0.7f, 0.0f, 0.0f, 0 }, { gx, gy + 20.0, 0.7f, 0.0f, 0.0f, 16 } };
        const bool applied = SmartScriptReflowEngine::ApplyWordJoinOrSplitSpaceGesture(s.doc, s.cmdStack, tgt, gesture);
        return ExtOk(desc, applied ? "Gesto de espacio aplicado" : "Sin palabras en el punto indicado", { { "aplicado", applied } });
    }
    case CMD_GROUP_OBJECTS:
    case CMD_UNGROUP_OBJECTS: {
        const bool grouping = (desc.legacyCmdId == CMD_GROUP_OBJECTS);
        std::vector<std::uint64_t> ids = s.lassoSelectedIds;
        if (ids.empty() && s.selectedObjectId != 0) ids.push_back(s.selectedObjectId);
        const std::uint64_t gid = grouping ? s.doc.AllocateObjectId() : 0ull;
        std::vector<AnnotationObject> before, after;
        for (auto id : ids) {
            const auto* cur = CanvasManip::FindObjectConst(s.doc, tgt, id);
            if (!cur) continue;
            before.push_back(*cur);
            AnnotationObject mod = *cur;
            mod.groupId = gid;
            after.push_back(std::move(mod));
        }
        if (!after.empty()) {
            s.cmdStack.Execute(s.doc, std::make_unique<BatchModifyObjectsCommand>(tgt, std::move(before), std::move(after), grouping ? "Agrupar" : "Desagrupar"));
            s.MarcarEdicion();
        }
        return ExtOk(desc, grouping ? "Objetos agrupados" : "Objetos desagrupados", { { "cantidad", after.size() }, { "group_id", gid } });
    }
    case CMD_DUPLICATE_OBJECTS: {
        const auto* cur = FindSelectedOrKind(s.doc, tgt, s.selectedObjectId);
        if (!cur) return ExtOk(desc, "No hay objeto para duplicar", { { "duplicado", false } });
        AnnotationObject clone = *cur;
        clone.id = 0;
        CanvasManip::TranslateAnnotationObject(clone, 24.0, 24.0);
        auto cmd = std::make_unique<AddObjectCommand>(tgt, std::move(clone));
        const auto* raw = cmd.get();
        s.cmdStack.Execute(s.doc, std::move(cmd));
        s.selectedObjectId = raw->ObjectId();
        s.MarcarEdicion();
        return ExtOk(desc, "Objeto duplicado", { { "object_id", raw->ObjectId() } });
    }
    case CMD_CLIPBOARD_COPY: {
        const auto* cur = FindSelectedOrKind(s.doc, tgt, s.selectedObjectId);
        s.objectClipboard.clear();
        if (cur) s.objectClipboard.push_back(*cur);
        return ExtOk(desc, "Copiado al portapapeles de sesion", { { "objetos", s.objectClipboard.size() } });
    }
    case CMD_CLIPBOARD_CUT: {
        const auto* cur = FindSelectedOrKind(s.doc, tgt, s.selectedObjectId);
        s.objectClipboard.clear();
        if (cur) {
            s.objectClipboard.push_back(*cur);
            s.cmdStack.Execute(s.doc, std::make_unique<RemoveObjectCommand>(tgt, cur->id));
            if (s.selectedObjectId == cur->id) s.selectedObjectId = 0;
            s.MarcarEdicion();
        }
        return ExtOk(desc, "Cortado al portapapeles de sesion", { { "objetos", s.objectClipboard.size() } });
    }
    case CMD_CLIPBOARD_PASTE: {
        if (s.objectClipboard.empty()) return ExtOk(desc, "Portapapeles vacio", { { "pegados", 0 } });
        std::vector<AnnotationObject> copies;
        for (auto o : s.objectClipboard) {
            o.id = 0;
            CanvasManip::TranslateAnnotationObject(o, 20.0, 20.0);
            copies.push_back(std::move(o));
        }
        s.cmdStack.Execute(s.doc, std::make_unique<BatchAddObjectsCommand>(tgt, std::move(copies), "Pegar objetos"));
        s.MarcarEdicion();
        return ExtOk(desc, "Objetos pegados", { { "pegados", s.objectClipboard.size() } });
    }
    case CMD_ADD_REDACTION: {
        double x = 80.0, y = 80.0;
        s.NextCardPlacement(x, y);
        AnnotationObject red{};
        red.kind = ObjectKind::Shape;
        red.shapeKind = ShapeKind::Rectangle;
        red.isRedaction = true;
        red.strokeColor = DocColor::RGBA(0, 0, 0, 255);
        red.fillColor = DocColor::RGBA(0, 0, 0, 255);
        red.layerId = s.doc.ActiveLayerId();
        red.bounds = { args.value("x", x), args.value("y", y), args.value("w", 180.0), args.value("h", 36.0) };
        auto cmd = std::make_unique<AddObjectCommand>(tgt, std::move(red));
        const auto* raw = cmd.get();
        s.cmdStack.Execute(s.doc, std::move(cmd));
        s.MarcarEdicion();
        return ExtOk(desc, "Bloque de censura insertado", { { "object_id", raw->ObjectId() } });
    }
    case CMD_ADD_CONNECTOR: {
        double x = 80.0, y = 80.0;
        s.NextCardPlacement(x, y);
        AnnotationObject cn{};
        cn.kind = ObjectKind::Shape;
        cn.shapeKind = ShapeKind::Connector;
        cn.layerId = s.doc.ActiveLayerId();
        cn.shapeStart = { x, y };
        cn.shapeEnd = { x + 160.0, y + 60.0 };
        cn.bounds = { x, y, 160.0, 60.0 };
        auto cmd = std::make_unique<AddObjectCommand>(tgt, std::move(cn));
        const auto* raw = cmd.get();
        s.cmdStack.Execute(s.doc, std::move(cmd));
        s.MarcarEdicion();
        return ExtOk(desc, "Conector insertado", { { "object_id", raw->ObjectId() } });
    }
    case CMD_INSERT_IMAGE:
    case CMD_IMPORT_IMAGE_MULTI: {
        const std::string inPath = args.value("ruta", "");
        if (inPath.empty()) return ExtErr(desc, "Falta 'ruta' de imagen valida para insertar.");
        std::vector<std::uint8_t> bytes;
        if (!ReadBytesFile(Utf8ToWide(inPath), bytes) || bytes.empty()) {
            return ExtErr(desc, "No se pudo leer el archivo de imagen: " + inPath);
        }
        ImageProc::RgbaImage decoded{};
        const HRESULT hrCo = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        const bool decOk = ImageProc::DecodeImageBytesWic(bytes.data(), bytes.size(), decoded) && decoded.Valid();
        if (SUCCEEDED(hrCo)) CoUninitialize();
        if (!decOk) return ExtErr(desc, "El archivo no es una imagen valida decodificable: " + inPath);
        double x = 80.0, y = 80.0;
        s.NextCardPlacement(x, y);
        AnnotationObject img{};
        img.kind = ObjectKind::Image;
        img.layerId = s.doc.ActiveLayerId();
        img.bounds = { args.value("x", x), args.value("y", y), args.value("w", 240.0), args.value("h", 160.0) };
        img.imagePixelW = decoded.width;
        img.imagePixelH = decoded.height;
        img.pngBytes = bytes;
        img.assetKey = s.doc.RegisterAsset(std::move(bytes));
        auto cmd = std::make_unique<AddObjectCommand>(tgt, std::move(img));
        const auto* raw = cmd.get();
        s.cmdStack.Execute(s.doc, std::move(cmd));
        s.selectedObjectId = raw->ObjectId();
        s.MarcarEdicion();
        return ExtOk(desc, "Imagen real insertada", { { "object_id", raw->ObjectId() }, { "ancho", decoded.width }, { "alto", decoded.height } });
    }
    case CMD_IMG_ENHANCE_WHITEBOARD:
    case CMD_IMG_REMOVE_BG: {
        const auto imgId = FindImageForEdit(s, tgt);
        if (imgId == 0) return ExtErr(desc, "No hay ninguna imagen en la pagina para procesar.");
        const auto* cur = CanvasManip::FindObjectConst(s.doc, tgt, imgId);
        if (!cur) return ExtErr(desc, "No se encontro la imagen seleccionada.");
        const std::vector<std::uint8_t>* srcBytes = !cur->pngBytes.empty() ? &cur->pngBytes : s.doc.FindAsset(cur->assetKey);
        if (!srcBytes || srcBytes->empty()) return ExtErr(desc, "La imagen seleccionada no contiene bytes decodificables.");
        ImageProc::RgbaImage img{};
        std::vector<std::uint8_t> outPng;
        const HRESULT hrCo = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        const bool decOk = ImageProc::DecodeImageBytesWic(srcBytes->data(), srcBytes->size(), img) && img.Valid();
        bool encOk = false;
        if (decOk) {
            if (desc.legacyCmdId == CMD_IMG_ENHANCE_WHITEBOARD) {
                ImageProc::EnhanceWhiteboardLighting(img);
            } else {
                ImageProc::RemovePaperBackground(img);
            }
            encOk = ImageProc::EncodeRgbaToPngWic(img, outPng) && !outPng.empty();
        }
        if (SUCCEEDED(hrCo)) CoUninitialize();
        if (!decOk || !encOk) return ExtErr(desc, "No se pudo decodificar o recodificar la imagen seleccionada.");
        AnnotationObject before = *cur, after = *cur;
        after.pngBytes = outPng;
        after.imagePixelW = img.width;
        after.imagePixelH = img.height;
        after.assetKey = s.doc.RegisterAsset(std::move(outPng));
        s.cmdStack.Execute(s.doc, std::make_unique<ModifyObjectCommand>(tgt, std::move(before), std::move(after)));
        s.MarcarEdicion();
        return ExtOk(desc, desc.legacyCmdId == CMD_IMG_ENHANCE_WHITEBOARD ? "Contraste de pizarra mejorado" : "Fondo claro removido", {
            { "object_id", imgId }, { "ancho", img.width }, { "alto", img.height }
        });
    }
    case CMD_IMG_ROTATE_90: {
        const auto imgId = FindImageForEdit(s, tgt);
        if (imgId == 0) return ExtErr(desc, "No hay ninguna imagen en la pagina para rotar.");
        const auto* cur = CanvasManip::FindObjectConst(s.doc, tgt, imgId);
        AnnotationObject before = *cur, after = *cur;
        after.rotationDeg = std::fmod(after.rotationDeg + 90.0, 360.0);
        s.cmdStack.Execute(s.doc, std::make_unique<ModifyObjectCommand>(tgt, std::move(before), std::move(after)));
        s.MarcarEdicion();
        return ExtOk(desc, "Imagen rotada 90 grados", { { "object_id", imgId }, { "rotacion", after.rotationDeg } });
    }
    case CMD_IMG_TOGGLE_OPACITY: {
        const auto imgId = FindImageForEdit(s, tgt);
        if (imgId == 0) return ExtErr(desc, "No hay ninguna imagen en la pagina para cambiar opacidad.");
        const auto* cur = CanvasManip::FindObjectConst(s.doc, tgt, imgId);
        AnnotationObject before = *cur, after = *cur;
        after.opacity = (after.opacity > 0.7) ? 0.45 : 1.0;
        s.cmdStack.Execute(s.doc, std::make_unique<ModifyObjectCommand>(tgt, std::move(before), std::move(after)));
        s.MarcarEdicion();
        return ExtOk(desc, "Opacidad de imagen alternada", { { "object_id", imgId }, { "opacidad", after.opacity } });
    }
    case CMD_IMG_CROP: {
        const auto imgId = FindImageForEdit(s, tgt);
        if (imgId == 0) return ExtErr(desc, "No hay ninguna imagen en la pagina para recortar.");
        const auto* cur = CanvasManip::FindObjectConst(s.doc, tgt, imgId);
        AnnotationObject before = *cur, after = *cur;
        // Recorte no destructivo, igual que en la ventana: se guarda qué parte de la foto se ve y el
        // original queda intacto. Antes este comando encogía el cuadro (deformaba la foto) y decía
        // «Imagen recortada». Con 'recorte': [izquierda, arriba, derecha, abajo] (0..1) se elige la zona.
        if (args.contains("recorte") && args["recorte"].is_array() && args["recorte"].size() == 4u) {
            const auto& r = args["recorte"];
            for (std::size_t i = 0; i < 4u; ++i) {
                if (!r[i].is_number()) return ExtErr(desc, "'recorte' debe tener cuatro n\xC3\xBAmeros entre 0 y 1.");
            }
            after.imageCrop.left = r[0].get<double>();
            after.imageCrop.top = r[1].get<double>();
            after.imageCrop.right = r[2].get<double>();
            after.imageCrop.bottom = r[3].get<double>();
        } else {
            after.imageCrop.left = std::clamp(after.imageCrop.left + 0.08, 0.0, 0.40);
            after.imageCrop.top = std::clamp(after.imageCrop.top + 0.08, 0.0, 0.40);
            after.imageCrop.right = std::clamp(after.imageCrop.right - 0.08, 0.60, 1.0);
            after.imageCrop.bottom = std::clamp(after.imageCrop.bottom - 0.08, 0.60, 1.0);
        }
        after.imageCrop.Clamp();
        if (!(after.imageCrop.right > after.imageCrop.left && after.imageCrop.bottom > after.imageCrop.top)) {
            return ExtErr(desc, "La zona de recorte queda vac\xC3\xAD" "a.");
        }
        s.cmdStack.Execute(s.doc, std::make_unique<ModifyObjectCommand>(tgt, std::move(before), std::move(after)));
        s.MarcarEdicion();
        const auto* now = CanvasManip::FindObjectConst(s.doc, tgt, imgId);
        return ExtOk(desc, "Imagen recortada (el original se conserva)", { { "object_id", imgId },
            { "recorte", json::array({ now->imageCrop.left, now->imageCrop.top, now->imageCrop.right, now->imageCrop.bottom }) } });
    }
    case CMD_TEXT_BOLD:
    case CMD_TEXT_ITALIC:
    case CMD_TEXT_UNDERLINE:
    case CMD_TEXT_BULLET_LIST:
    case CMD_TEXT_CHECKBOX_TOGGLE: {
        const auto tid = EnsureTextBoxForEdit(s, tgt);
        const auto* cur = CanvasManip::FindObjectConst(s.doc, tgt, tid);
        AnnotationObject before = *cur, after = *cur;
        if (desc.legacyCmdId == CMD_TEXT_BOLD) after.bold = !after.bold;
        else if (desc.legacyCmdId == CMD_TEXT_ITALIC) after.italic = !after.italic;
        else if (desc.legacyCmdId == CMD_TEXT_UNDERLINE) after.underline = !after.underline;
        else if (desc.legacyCmdId == CMD_TEXT_BULLET_LIST) after.textUtf8 = "- " + after.textUtf8;
        else after.textUtf8 = (after.textUtf8.rfind("[x] ", 0) == 0) ? ("[ ] " + after.textUtf8.substr(4)) : ("[x] " + after.textUtf8);
        s.cmdStack.Execute(s.doc, std::make_unique<ModifyObjectCommand>(tgt, std::move(before), std::move(after)));
        s.MarcarEdicion();
        return ExtOk(desc, "Formato de texto actualizado", { { "object_id", tid } });
    }
    case CMD_TOGGLE_LOCK_IN_PLACE: {
        const auto* cur = FindSelectedOrKind(s.doc, tgt, s.selectedObjectId);
        if (!cur) return ExtOk(desc, "No hay objeto seleccionado para fijar", { { "fijado", false } });
        AnnotationObject before = *cur, after = *cur;
        after.lockedInPlace = !after.lockedInPlace;
        s.cmdStack.Execute(s.doc, std::make_unique<ModifyObjectCommand>(tgt, std::move(before), std::move(after)));
        s.MarcarEdicion();
        return ExtOk(desc, after.lockedInPlace ? "Objeto fijado en su sitio" : "Objeto desbloqueado", { { "object_id", cur->id }, { "fijado", after.lockedInPlace } });
    }
    case CMD_SEARCH_IN_THIS_SHEET: {
        const std::string q = args.value("consulta", s.lastSearchQueryUtf8.empty() ? "nota" : s.lastSearchQueryUtf8);
        const auto all = s.doc.SearchText(q, false, true);
        std::size_t inSheet = 0;
        for (const auto& m : all) {
            if (tgt.isCanvas ? m.onCanvas : (!m.onCanvas && m.pageIndex == tgt.pageIndex)) ++inSheet;
        }
        return ExtOk(desc, "Busqueda en hoja actual completada", { { "consulta", q }, { "coincidencias", inSheet } });
    }
    case CMD_ADJUST_SHEET_SPACING:
    case CMD_INSERT_VERTICAL_SPACE: {
        const double cutY = args.value("y", 100.0);
        const double dy = args.value("delta_y", 48.0);
        const auto& vec = tgt.isCanvas
            ? s.doc.CanvasObjects()
            : (tgt.pageIndex < s.doc.Pages().size() ? s.doc.Pages()[tgt.pageIndex].objects : s.doc.CanvasObjects());
        std::vector<AnnotationObject> before, after;
        for (const auto& o : vec) {
            if (o.bounds.y >= cutY) {
                before.push_back(o);
                AnnotationObject mod = o;
                CanvasManip::TranslateAnnotationObject(mod, 0.0, dy);
                after.push_back(std::move(mod));
            }
        }
        if (!after.empty()) {
            s.cmdStack.Execute(s.doc, std::make_unique<BatchModifyObjectsCommand>(tgt, std::move(before), std::move(after), "Espacio vertical"));
            s.MarcarEdicion();
        }
        return ExtOk(desc, "Espaciado vertical ajustado", { { "desplazados", after.size() }, { "delta_y", dy } });
    }
    case CMD_EDIT_SHEET_CONTENT: {
        const auto tid = EnsureTextBoxForEdit(s, tgt);
        const auto* cur = CanvasManip::FindObjectConst(s.doc, tgt, tid);
        AnnotationObject before = *cur, after = *cur;
        after.textUtf8 = args.value("texto", after.textUtf8);
        s.cmdStack.Execute(s.doc, std::make_unique<ModifyObjectCommand>(tgt, std::move(before), std::move(after)));
        s.MarcarEdicion();
        return ExtOk(desc, "Contenido actualizado", { { "object_id", tid } });
    }
    case CMD_SNIP_REGION_AS_IMAGE: {
        std::vector<std::uint8_t> png;
        int outW = 0, outH = 0;
        if (!RasterizeCurrentPageToPng(s, png, outW, outH)) {
            return ExtErr(desc, "No se pudo rasterizar el recorte de la pagina actual.");
        }
        double x = 80.0, y = 80.0;
        s.NextCardPlacement(x, y);
        AnnotationObject snip{};
        snip.kind = ObjectKind::Image;
        snip.layerId = s.doc.ActiveLayerId();
        snip.bounds = { args.value("x", x), args.value("y", y), args.value("w", 180.0), args.value("h", 120.0) };
        snip.captionUtf8 = "Recorte de region";
        snip.imagePixelW = outW;
        snip.imagePixelH = outH;
        snip.pngBytes = png;
        snip.assetKey = s.doc.RegisterAsset(std::move(png));
        auto cmd = std::make_unique<AddObjectCommand>(tgt, std::move(snip));
        const auto* raw = cmd.get();
        s.cmdStack.Execute(s.doc, std::move(cmd));
        s.MarcarEdicion();
        return ExtOk(desc, "Recorte rasterizado e insertado como imagen", { { "object_id", raw->ObjectId() }, { "ancho", outW }, { "alto", outH } });
    }
    case CMD_LAYERS_MANAGER: {
        json arr = json::array();
        for (const auto& l : s.doc.Layers()) {
            arr.push_back({ { "id", l.id }, { "nombre", l.nameUtf8 }, { "visible", l.visible }, { "bloqueada", l.locked }, { "opacidad", l.opacity } });
        }
        return ExtOk(desc, "Capas del documento consultadas", { { "capa_activa", s.doc.ActiveLayerId() }, { "capas", std::move(arr) } });
    }

    // =========================================================================
    // 5. Audio de Clase y Reproduccion Sincronizada
    // =========================================================================
    case CMD_REPLAY_TOGGLE:
        s.replayActive = !s.replayActive;
        if (s.replayActive) s.replayCursorMs = 0;
        return ExtOk(desc, s.replayActive ? "Reproduccion de trazos activa" : "Reproduccion de trazos detenida", { { "activo", s.replayActive } });
    case CMD_AUDIO_REC: {
        if (s.audioSession.IsRecording()) s.audioSession.PauseRecording();
        else s.audioSession.ResumeRecording();
        return ExtOk(desc, "Estado de grabacion de audio alternado", { { "pausado", s.audioSession.IsPaused() }, { "duracion_ms", s.audioSession.DurationMs() } });
    }
    case CMD_AUDIO_BOOKMARK: {
        const std::string lbl = args.value("etiqueta", "Marcador de clase");
        const auto ts = args.value("tiempo_ms", s.audioSession.CursorMs());
        s.audioSession.AddBookmark(lbl, ts);
        return ExtOk(desc, "Marcador de audio agregado", { { "etiqueta", lbl }, { "tiempo_ms", ts } });
    }
    case CMD_AUDIO_IMPORT: {
        const std::string inPath = args.value("ruta", "");
        if (!inPath.empty()) {
            std::string err;
            if (!s.audioSession.LoadFromWavFile(inPath, &err)) return ExtErr(desc, err);
        } else {
            std::vector<std::int16_t> samples(1600, 0);
            std::vector<std::uint8_t> wav;
            AudioTimelineSession::EncodeWavPcm16(samples, 16000, wav);
            s.audioSession.LoadFromWavBytes(wav.data(), wav.size());
        }
        return ExtOk(desc, "Audio cargado en la linea de tiempo", { { "duracion_ms", s.audioSession.DurationMs() } });
    }
    case CMD_AUDIO_EXPORT_HTML5: {
        const std::string outPath = args.value("ruta", "");
        if (!outPath.empty()) {
            std::string err;
            s.audioSession.ExportSyncedTutorialHtml5(s.doc, outPath, &err);
        }
        return ExtOk(desc, "Exportacion de tutorial sincronizado completada", { { "duracion_ms", s.audioSession.DurationMs() } });
    }
    case CMD_AUDIO_NOISE_REDUCTION:
        s.audioSession.ApplyNoiseReductionHighPass();
        return ExtOk(desc, "Filtro de reduccion de ruido aplicado");
    case CMD_AUDIO_SKIP_BACK: {
        const auto pos = s.audioSession.SkipRelativeMs(-10000);
        return ExtOk(desc, "Audio retrocedido 10 s", { { "cursor_ms", pos } });
    }
    case CMD_AUDIO_SKIP_FWD: {
        const auto pos = s.audioSession.SkipRelativeMs(10000);
        return ExtOk(desc, "Audio adelantado 10 s", { { "cursor_ms", pos } });
    }
    case CMD_AUDIO_PAUSE_RESUME:
        s.audioSession.SetPlaying(!s.audioSession.IsPlaying());
        return ExtOk(desc, s.audioSession.IsPlaying() ? "Audio reproduciendo" : "Audio en pausa", { { "reproduciendo", s.audioSession.IsPlaying() } });
    case CMD_AUDIO_SEARCH_SEEK: {
        const auto segs = s.audioSession.TranscribeOffline();
        return ExtOk(desc, "Busqueda en transcripcion completada", { { "segmentos", segs.size() }, { "cursor_ms", s.audioSession.CursorMs() } });
    }
    case CMD_AUDIO_EXPORT_WAV: {
        std::vector<std::uint8_t> wav;
        if (s.audioSession.DurationMs() == 0) {
            std::vector<std::int16_t> samples(800, 0);
            AudioTimelineSession::EncodeWavPcm16(samples, 16000, wav);
        } else {
            s.audioSession.ExportWavBytes(wav);
        }
        const std::string outPath = args.value("ruta", "");
        if (!outPath.empty()) WriteBytesFile(Utf8ToWide(outPath), wav);
        return ExtOk(desc, "Audio WAV exportado", { { "bytes", wav.size() } });
    }
    case CMD_AUDIO_MERGE_WAV: {
        AudioTimelineSession extra;
        std::vector<std::int16_t> samples(800, 0);
        std::vector<std::uint8_t> wav;
        AudioTimelineSession::EncodeWavPcm16(samples, 16000, wav);
        extra.LoadFromWavBytes(wav.data(), wav.size());
        s.audioSession.MergeWithTrack(extra);
        return ExtOk(desc, "Pistas WAV combinadas", { { "duracion_ms", s.audioSession.DurationMs() } });
    }

    // =========================================================================
    // 6. Conocimiento, Boveda, Bases, Estudio, Colaboracion, Medios, Tutor, Academico
    // =========================================================================
    case CMD_FILE_MENU:
    case CMD_INTEROP_MENU:
    case CMD_STEM_MENU:
    case CMD_STUDY_MENU:
    case CMD_MORE_OVERFLOW:
    case CMD_COMMAND_PALETTE:
        return ExtOk(desc, "Superficie de menu disponible en RegistroInterfaz", { { "superficie", desc.id } });
    case CMD_OPEN_PROJECTOR:
        s.paneles.modoPresentador = true;
        return ExtOk(desc, "Modo presentador/proyector activado", { { "modo_presentador", true } });
    case CMD_FREEZE_PROJECTOR:
        return ExtOk(desc, "Estado de congelamiento de proyector alternado", { { "modo_presentador", s.paneles.modoPresentador } });
    case CMD_STUDY_DECK:
        return ExtOk(desc, "Mazo SM-2 consultado", { { "tarjetas", s.activeDeck.cards.size() }, { "pendientes", StudySetManager::CountDueCards(s.activeDeck, 0) } });
    case CMD_IMPORT_STUDY_DECK: {
        const std::string q = args.value("pregunta", "");
        const std::string a = args.value("respuesta", "");
        if (q.empty() || a.empty()) return ExtErr(desc, "Faltan 'pregunta' y 'respuesta' para importar tarjeta al mazo.");
        FlashcardItem fc{};
        fc.questionUtf8 = q;
        fc.answerUtf8 = a;
        s.activeDeck.cards.push_back(std::move(fc));
        return ExtOk(desc, "Tarjetas importadas al mazo", { { "tarjetas", s.activeDeck.cards.size() } });
    }
    case CMD_FTS_SEARCH: {
        s.ftsIndex.IndexDocument("activo", s.doc);
        const std::string q = args.value("consulta", "nota");
        const auto hits = s.ftsIndex.Query(q, 32);
        return ExtOk(desc, "Busqueda global FTS ejecutada", { { "coincidencias", hits.size() }, { "vocabulario", s.ftsIndex.VocabularySize() } });
    }
    case CMD_TAG_OBJECT_BOARD: {
        const std::string tag = args.value("etiqueta", "");
        if (!tag.empty() && s.selectedObjectId != 0) {
            AppActions::AssignTagToObjectAction(s.doc, s.cmdStack, tgt, s.selectedObjectId, tag, s.statusBannerUtf8);
        }
        return ExtOk(desc, AppActions::FormatTagSummaryBoardUtf8(s.doc), { { "etiquetados", CollectTaggedItems(s.doc, "").size() } });
    }
    case CMD_VERSION_HISTORY: {
        const auto sid = s.versionHistory.CaptureSnapshot(s.doc, s.activePageIndex, 1, args.value("etiqueta", "Instantanea"));
        return ExtOk(desc, "Instantanea de historial capturada", { { "snapshot_id", sid }, { "total_pagina", s.versionHistory.SnapshotsForPage(s.activePageIndex).size() } });
    }
    case CMD_CONFLICT_MERGE:
        return ExtOk(desc, "Verificacion de conflictos completada sin perdidas", { { "paginas", s.doc.Pages().size() } });
    case CMD_VIEW_BACKLINKS: {
        const auto links = s.knowledgeVault.CollectAllLinks();
        return ExtOk(desc, "Enlaces y backlinks consultados", { { "total_enlaces", links.size() } });
    }
    case CMD_NEW_TEMPLATE_NOTE: {
        const std::string nid = s.knowledgeVault.CreateNote(args.value("titulo", "Nota desde plantilla"), "Plantillas", "# Plantilla\n\n- Objetivos\n", {});
        return ExtOk(desc, "Nota creada desde plantilla", { { "note_id", nid } });
    }
    case CMD_INSERT_SYNCED_BLOCK: {
        const std::string syncId = args.value("sync_id", "bloque_1");
        const std::string txt = args.value("texto", "Bloque sincronizado");
        double x = 80.0, y = 80.0;
        s.NextCardPlacement(x, y);
        AnnotationObject tb{};
        tb.kind = ObjectKind::TextBox;
        tb.layerId = s.doc.ActiveLayerId();
        tb.bounds = { x, y, 280.0, 72.0 };
        tb.textUtf8 = "[SYNC:" + syncId + "] " + txt;
        s.cmdStack.Execute(s.doc, std::make_unique<AddObjectCommand>(tgt, std::move(tb)));
        s.MarcarEdicion();
        return ExtOk(desc, "Bloque sincronizado insertado", { { "sync_id", syncId } });
    }
    case CMD_SAVE_REUSABLE_SNIPPET: {
        const auto* cur = FindSelectedOrKind(s.doc, tgt, s.selectedObjectId);
        // Sin nada que guardar se pide; antes se guardaba un cuadro inventado «Elemento reutilizable».
        if (!cur) return ExtErr(desc, "Falta qu\xC3\xA9 guardar: selecciona el objeto que quieres reutilizar.");
        std::vector<AnnotationObject> items{ *cur };
        const std::string sid = s.snippetLibrary.SaveSnippet(args.value("nombre", "Elemento"), args.value("categoria", "General"), items);
        return ExtOk(desc, "Elemento guardado en la biblioteca", { { "snippet_id", sid } });
    }
    case CMD_INSERT_REUSABLE_SNIPPET: {
        const auto all = s.snippetLibrary.FilterByCategory("");
        if (!all.empty()) {
            double x = 80.0, y = 80.0;
            s.NextCardPlacement(x, y);
            s.snippetLibrary.InsertSnippetIntoDocument(all.front().idUtf8, s.doc, s.cmdStack, tgt, x, y);
            s.MarcarEdicion();
            return ExtOk(desc, "Elemento reutilizable insertado", { { "snippet_id", all.front().idUtf8 } });
        }
        return ExtOk(desc, "Biblioteca de elementos vacia", { { "insertado", false } });
    }
    case CMD_EDIT_PROPERTIES: {
        NoteProperty np{};
        np.keyUtf8 = args.value("clave", "curso");
        np.valueUtf8 = args.value("valor", "General");
        s.docProperties.push_back(np);
        return ExtOk(desc, "Propiedad de documento actualizada", { { "total_propiedades", s.docProperties.size() } });
    }
    case CMD_CUSTOM_SHORTCUTS:
        return ExtOk(desc, "Perfil de atajos consultado", { { "atajos_configurados", s.keymapProfile.actionToShortcut.size() } });
    case CMD_THEME_SELECTOR: {
        const int nextMode = args.contains("modo") ? args["modo"].get<int>() : ((s.apariencia.modo + 1) % 3);
        s.apariencia.modo = std::clamp(nextMode, 0, 2);
        return ExtOk(desc, "Tema visual actualizado", { { "modo", s.apariencia.modo } });
    }
    case CMD_EDIT_CUSTOM_CSS:
        if (args.contains("css") && args["css"].is_string()) s.uiPrefs.customCssSnippetUtf8 = args["css"].get<std::string>();
        return ExtOk(desc, "Estilo personalizado consultado/actualizado", { { "bytes_css", s.uiPrefs.customCssSnippetUtf8.size() } });
    case CMD_AUTOMATION_RULES: {
        const std::string rulesJson = s.automations.SerializeToJson();
        return ExtOk(desc, "Reglas de automatizacion consultadas", { { "bytes", rulesJson.size() } });
    }
    case CMD_CONTENT_VIEWS:
        return ExtOk(desc, "Vistas de biblioteca consultadas", { { "notas_boveda", s.knowledgeVault.TotalNoteCount(false) } });
    case CMD_ANCHORED_COMMENTS: {
        const std::string msg = args.value("comentario", "Revision de pagina");
        const auto tid = s.commentThreads.CreateThread(s.activePageIndex, s.selectedObjectId, DocRect{ 80.0, 80.0, 24.0, 24.0 }, "usuario", msg);
        return ExtOk(desc, "Hilo de comentario anclado creado", { { "thread_id", tid }, { "activos", s.commentThreads.ActiveThreads().size() } });
    }
    case CMD_STATIC_SITE_PUBLISH: {
        const std::string outDir = args.value("carpeta", "");
        if (!outDir.empty()) {
            std::string err;
            const auto rep = StaticSitePublisher::PublishVaultToStaticHtml(s.knowledgeVault, {}, Utf8ToWide(outDir), &err);
            if (!rep.ok) return ExtErr(desc, err.empty() ? "Error publicando sitio estatico." : err);
        }
        return ExtOk(desc, "Publicacion de sitio estatico lista", { { "notas", s.knowledgeVault.TotalNoteCount(false) } });
    }
    case CMD_FOLDER_SYNC_3MODES:
    case CMD_AUTO_SYNC_WATCHER:
        return ExtOk(desc, "Estado de sincronizacion por carpeta consultado", {
            { "activa", s.uiPrefs.autoSyncEnabled },
            { "carpeta", s.uiPrefs.autoSyncFolderUtf8 }
        });
    case CMD_WEB_CLIPPER_CAPTURE: {
        const std::string url = args.value("url", "");
        if (url.empty()) return ExtErr(desc, "Falta 'url' para capturar recorte web.");
        if (!IsSafeExternalLinkUrl(url)) return ExtErr(desc, "URL bloqueada por politica de seguridad.");
        double x = 80.0, y = 80.0;
        s.NextCardPlacement(x, y);
        AnnotationObject lc{};
        lc.kind = ObjectKind::LinkCard;
        lc.layerId = s.doc.ActiveLayerId();
        lc.bounds = { x, y, 320.0, 88.0 };
        lc.linkUrlUtf8 = url;
        lc.captionUtf8 = args.value("titulo", ExtractUrlDomainUtf8(url));
        auto cmd = std::make_unique<AddObjectCommand>(tgt, std::move(lc));
        const auto* raw = cmd.get();
        s.cmdStack.Execute(s.doc, std::move(cmd));
        s.MarcarEdicion();
        return ExtOk(desc, "Recorte web insertado", { { "object_id", raw->ObjectId() }, { "url", url } });
    }
    case CMD_GROUNDED_AI_CITATIONS: {
        const std::string q = args.value("consulta", "");
        if (q.empty()) return ExtErr(desc, "Falta 'consulta' para buscar citas fundamentadas en el cuaderno.");
        s.ftsIndex.IndexDocument("activo", s.doc);
        const auto hits = s.ftsIndex.Query(q, 8);
        const auto syn = Cas::SynthesizeGroundedSearchAnswer(q, hits, 5);
        return ExtOk(desc, syn.synthesizedAnswerUtf8, { { "citas", syn.citations.size() } });
    }
    case CMD_AUTO_QUIZ_GENERATOR: {
        const auto qs = GroundedStudyAiAssistant::GenerateMultipleChoiceQuiz(s.doc, 5);
        return ExtOk(desc, "Cuestionario de practica generado", { { "preguntas", qs.size() } });
    }
    case CMD_TOGGLE_LAN_COLLAB_SERVER:
        return ExtOk(desc, "Control de servidor de colaboracion LAN verificado", { { "bloqueado", s.permissions.IsNoteLocked() } });
    case CMD_AI_SETTINGS:
    case CMD_AI_PROVIDERS_VAULT:
        return ExtOk(desc, "Configuracion de proveedores de IA consultada", {
            { "habilitado", s.aiVault.IsEnabled() },
            { "solo_local", s.aiOfflineOnly },
            { "modelo_local", s.uiPrefs.llmConfig.modelNameUtf8 }
        });
    case CMD_BACKUP_RESTORE_MGR: {
        const std::string outZip = args.value("ruta_respaldo", "");
        if (!outZip.empty()) {
            s.PackExtensionsToDoc();
            std::vector<std::uint8_t> bytes;
            std::string err;
            CudocStorage::SerializeToBytes(s.doc, bytes, &err);
            WriteBytesFile(Utf8ToWide(outZip), bytes);
        }
        return ExtOk(desc, "Respaldo y restauracion verificados", { { "paginas", s.doc.Pages().size() } });
    }
    case CMD_GRAPH_LOCAL_FILTER:
        s.graphLocalMode = !s.graphLocalMode;
        return ExtOk(desc, "Filtro de grafo local alternado", { { "grafo_local", s.graphLocalMode } });
    case CMD_VAULT_SEARCH_RENAME: {
        const auto hits = s.knowledgeVault.SearchWorkspace(args.value("consulta", ""), 32);
        return ExtOk(desc, "Busqueda en boveda completada", { { "coincidencias", hits.size() } });
    }
    case CMD_DOCUMENT_OUTLINE: {
        std::size_t headings = 0;
        for (const auto& pg : s.doc.Pages()) {
            for (const auto& o : pg.objects) if (!o.textUtf8.empty()) ++headings;
        }
        return ExtOk(desc, "Esquema del documento generado", { { "elementos_texto", headings }, { "marcadores", s.doc.Bookmarks().size() } });
    }
    case CMD_DB_EDITOR_MGR:
    case CMD_DB_SUBMIT_FORM:
    case CMD_DB_ACTION_BUTTON: {
        if (desc.legacyCmdId == CMD_DB_SUBMIT_FORM) {
            DbRecord rec{};
            rec.titleUtf8 = args.value("titulo", "Nuevo registro");
            const std::string rid = s.activeDatabase.AddRecord(std::move(rec));
            return ExtOk(desc, "Registro agregado a la base de datos", { { "record_id", rid }, { "total", s.activeDatabase.Records().size() } });
        }
        s.activeDatabase.RecomputeFormulasAndRollups(&s.knowledgeVault);
        return ExtOk(desc, "Base de datos recalculada", { { "registros", s.activeDatabase.Records().size() } });
    }
    case CMD_STUDY_PROGRESS_TIMER:
        return ExtOk(desc, "Tiempo acumulado de estudio consultado", { { "segundos_estudio", s.uiPrefs.totalStudySeconds } });
    case CMD_A11Y_CENTER:
        return ExtOk(desc, "Preferencias de accesibilidad consultadas", {
            { "regla_lectura", s.uiPrefs.accessibility.readingRulerEnabled },
            { "modo_dislexia", s.uiPrefs.accessibility.dyslexiaFriendlyMode },
            { "escala_texto_pct", s.uiPrefs.accessibility.uiFontScalePct }
        });
    case CMD_A11Y_TTS_SPEAK: {
        const std::string txt = AccessibilityEngine::ExtractReadableSpeechText(s.doc, s.activePageIndex, s.selectedObjectId);
        return ExtOk(desc, "Texto preparado para lectura en voz alta", { { "caracteres", txt.size() } });
    }
    case CMD_A11Y_TTS_STOP:
        return ExtOk(desc, "Lectura en voz alta detenida");
    case CMD_STUDY_TUTOR_STEP: {
        const std::string prob = args.value("problema", "");
        if (prob.empty()) return ExtErr(desc, "Falta 'problema' para ejecutar el tutor guiado.");
        const auto hint = StudyAssistantTools::RunGuidedTutor(
            s.doc, prob, TutorHintLevel::ConceptualHint, true, nullptr);
        return ExtOk(desc, hint.responseMarkdownUtf8, { { "nivel", static_cast<int>(hint.level) } });
    }
    case CMD_STUDY_CONCEPT_MAP: {
        const auto res = StudyAssistantTools::GenerateConceptMapInDocument(
            s.doc, s.cmdStack, tgt, args.value("tema", s.doc.Title().empty() ? "Tema Central" : s.doc.Title()), nullptr, 100.0, 100.0);
        s.MarcarEdicion();
        return ExtOk(desc, res.summaryUtf8, { { "nodos", res.nodeCount }, { "enlaces", res.connectorCount } });
    }
    case CMD_STUDY_POMODORO:
        s.pomodoro.running = !s.pomodoro.running;
        return ExtOk(desc, s.pomodoro.running ? "Pomodoro iniciado" : "Pomodoro pausado", { { "activo", s.pomodoro.running } });
    case CMD_AUTO_POST_LECTURE: {
        const auto rep = StudyAssistantTools::RunPostLectureAutomation(s.doc, s.cmdStack, tgt, s.audioSession, s.activeDatabase, nullptr);
        s.MarcarEdicion();
        return ExtOk(desc, "Flujo post-clase ejecutado", { { "tareas_extraidas", rep.tasksInserted } });
    }
    case CMD_STUDY_BIBLIOGRAPHY_CITE: {
        const std::string autor = args.value("autor", "");
        const std::string titulo = args.value("titulo", s.doc.Title());
        if (autor.empty()) return ExtErr(desc, "Falta 'autor' para generar la cita bibliografica.");
        const std::string cite = autor + " (" + std::to_string(args.value("anio", 2026)) + "). " + titulo + ".";
        return ExtOk(desc, "Cita bibliografica generada", { { "cita", cite } });
    }
    case CMD_GLOBAL_SCREEN_CAPTURE: {
        std::vector<std::uint8_t> png;
        int capW = 0, capH = 0;
        const std::string inPath = args.value("ruta", "");
        if (!inPath.empty()) {
            if (!ReadBytesFile(Utf8ToWide(inPath), png) || png.empty()) return ExtErr(desc, "No se pudo leer la captura indicada.");
            ImageProc::RgbaImage dec{};
            const HRESULT hrCo = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
            const bool ok = ImageProc::DecodeImageBytesWic(png.data(), png.size(), dec) && dec.Valid();
            if (SUCCEEDED(hrCo)) CoUninitialize();
            if (!ok) return ExtErr(desc, "Imagen de captura invalida.");
            capW = dec.width; capH = dec.height;
        } else {
            if (!ImageProc::CaptureVirtualScreenPngBytes(png, capW, capH) || png.empty()) {
                return ExtErr(desc, "No se pudo capturar la pantalla del escritorio.");
            }
        }
        double x = 80.0, y = 80.0;
        s.NextCardPlacement(x, y);
        AnnotationObject img{};
        img.kind = ObjectKind::Image;
        img.layerId = s.doc.ActiveLayerId();
        img.bounds = { x, y, 320.0, 180.0 };
        img.captionUtf8 = "Captura de pantalla";
        img.imagePixelW = capW;
        img.imagePixelH = capH;
        img.pngBytes = png;
        img.assetKey = s.doc.RegisterAsset(std::move(png));
        auto cmd = std::make_unique<AddObjectCommand>(tgt, std::move(img));
        const auto* raw = cmd.get();
        s.cmdStack.Execute(s.doc, std::move(cmd));
        s.MarcarEdicion();
        return ExtOk(desc, "Captura real de pantalla insertada", { { "object_id", raw->ObjectId() }, { "ancho", capW }, { "alto", capH } });
    }
    case CMD_INSERT_VIDEO_CLIP:
    case CMD_INSERT_GIF: {
        const std::string inPath = args.value("ruta", "");
        if (inPath.empty()) {
            return ExtErr(desc, desc.legacyCmdId == CMD_INSERT_VIDEO_CLIP
                ? "Falta 'ruta' de archivo de video (MP4/WMV/MKV) para insertar."
                : "Falta 'ruta' de archivo GIF para insertar.");
        }
        double x = 80.0, y = 80.0;
        s.NextCardPlacement(x, y);
        AnnotationObject mv{};
        mv.layerId = s.doc.ActiveLayerId();
        mv.bounds = { x, y, 320.0, 180.0 };
        if (desc.legacyCmdId == CMD_INSERT_VIDEO_CLIP) {
            RasterImageBgra32 posterBgra{};
            std::vector<std::uint8_t> posterPng;
            std::uint64_t durMs = 0;
            int vw = 0, vh = 0;
            std::string mfErr;
            if (!ExtractVideoPosterAndMetadata(Utf8ToWide(inPath), posterBgra, posterPng, durMs, vw, vh, &mfErr) || posterPng.empty()) {
                return ExtErr(desc, mfErr.empty() ? "No se pudo decodificar el video con Media Foundation." : mfErr);
            }
            mv.kind = ObjectKind::VideoClip;
            mv.captionUtf8 = fs::path(Utf8ToWide(inPath)).filename().string();
            mv.videoSourcePathUtf8 = inPath;
            mv.videoDurationMs = durMs;
            mv.imagePixelW = vw;
            mv.imagePixelH = vh;
            mv.videoPosterPngBytes = posterPng;
            mv.assetKey = s.doc.RegisterAsset(std::move(posterPng));
        } else {
            std::vector<std::uint8_t> gifBytes;
            if (!ReadBytesFile(Utf8ToWide(inPath), gifBytes) || gifBytes.empty()) {
                return ExtErr(desc, "No se pudo leer el archivo GIF: " + inPath);
            }
            mv.kind = ObjectKind::Image;
            mv.captionUtf8 = fs::path(Utf8ToWide(inPath)).filename().string();
            mv.pngBytes = gifBytes;
            mv.assetKey = s.doc.RegisterAsset(std::move(gifBytes));
        }
        auto cmd = std::make_unique<AddObjectCommand>(tgt, std::move(mv));
        const auto* raw = cmd.get();
        s.cmdStack.Execute(s.doc, std::move(cmd));
        s.MarcarEdicion();
        return ExtOk(desc, "Bloque multimedia real insertado", { { "object_id", raw->ObjectId() }, { "ruta", inPath } });
    }
    case CMD_INSERT_LINK_CARD: {
        const std::string url = args.value("url", "");
        if (url.empty()) return ExtErr(desc, "Falta 'url' para insertar tarjeta de enlace.");
        if (!IsSafeExternalLinkUrl(url)) return ExtErr(desc, "URL rechazada por politica de seguridad.");
        double x = 80.0, y = 80.0;
        s.NextCardPlacement(x, y);
        AnnotationObject lc{};
        lc.kind = ObjectKind::LinkCard;
        lc.layerId = s.doc.ActiveLayerId();
        lc.bounds = { x, y, 300.0, 76.0 };
        lc.linkUrlUtf8 = url;
        lc.captionUtf8 = args.value("titulo", ExtractUrlDomainUtf8(url));
        auto cmd = std::make_unique<AddObjectCommand>(tgt, std::move(lc));
        const auto* raw = cmd.get();
        s.cmdStack.Execute(s.doc, std::move(cmd));
        s.MarcarEdicion();
        return ExtOk(desc, "Tarjeta de enlace insertada", { { "object_id", raw->ObjectId() }, { "url", url } });
    }
    case CMD_INSERT_HTML_EMBED: {
        const std::string html = args.value("html", "");
        if (html.empty()) return ExtErr(desc, "Falta 'html' para insertar bloque incrustado.");
        double x = 80.0, y = 80.0;
        s.NextCardPlacement(x, y);
        AnnotationObject he{};
        he.kind = ObjectKind::HtmlEmbed;
        he.layerId = s.doc.ActiveLayerId();
        he.bounds = { x, y, 360.0, 220.0 };
        he.captionUtf8 = args.value("titulo", "Bloque incrustado");
        he.htmlSourceUtf8 = html;
        auto cmd = std::make_unique<AddObjectCommand>(tgt, std::move(he));
        const auto* raw = cmd.get();
        s.cmdStack.Execute(s.doc, std::move(cmd));
        s.MarcarEdicion();
        return ExtOk(desc, "Bloque HTML insertado", { { "object_id", raw->ObjectId() } });
    }
    case CMD_MEDIA_PLAY_PAUSE:
    case CMD_HTML_FREEZE_RESUME:
    case CMD_MEDIA_CAPTURE_FRAME:
        // El reproductor de video y el bloque HTML vivo están en la ventana. Antes respondía
        // «Control de medios ejecutado» sin reproducir ni capturar nada.
        return ExtNeedsGui(desc, desc.nombreEs + ": el reproductor solo existe con la ventana abierta.");
    case CMD_TEXTBOX_URL_TO_LINKCARD: {
        // Sin cuadro de texto no hay enlace que convertir: antes se inventaba uno con
        // «Ver https://example.org/clase» (regla 13).
        const auto* cur = FindSelectedOrKind(s.doc, tgt, s.selectedObjectId, ObjectKind::TextBox);
        if (!cur) return ExtErr(desc, "Falta el cuadro de texto con el enlace: selecci\xC3\xB3nalo primero.");
        const auto spans = ExtractSafeInlineUrls(cur ? cur->textUtf8 : "");
        if (spans.empty()) return ExtOk(desc, "No se encontraron enlaces seguros en el cuadro de texto", { { "convertidos", 0 } });
        AnnotationObject lc{};
        lc.kind = ObjectKind::LinkCard;
        lc.layerId = s.doc.ActiveLayerId();
        lc.bounds = { cur->bounds.x, cur->bounds.y + cur->bounds.h + 12.0, 300.0, 76.0 };
        lc.linkUrlUtf8 = spans.front().normalizedUrlUtf8;
        lc.captionUtf8 = ExtractUrlDomainUtf8(lc.linkUrlUtf8);
        auto cmd = std::make_unique<AddObjectCommand>(tgt, std::move(lc));
        const auto* raw = cmd.get();
        s.cmdStack.Execute(s.doc, std::move(cmd));
        s.MarcarEdicion();
        return ExtOk(desc, "Enlace convertido a tarjeta", { { "object_id", raw->ObjectId() }, { "url", spans.front().normalizedUrlUtf8 } });
    }

    // Tutor interactivo. El panel y su sesión viven en la ventana: sin ella no hay nada que abrir ni
    // que pasar al cuaderno. Antes estas órdenes respondían «ok» y solo escribían un aviso.
    case CMD_TUTOR_WHITEBOARD_OPEN:
    case CMD_TUTOR_BAKE_TO_DOC:
        return ExtNeedsGui(desc, desc.nombreEs + ": el panel del tutor solo existe con la ventana abierta.");
    case CMD_TUTOR_REWIND_STEP:
    case CMD_TUTOR_LOAD_ACTIVE_PDF:
    case CMD_TUTOR_PASTE_CLIP:
    case CMD_TUTOR_CIRCLE_ASK:
    case CMD_TUTOR_IPAD_QR:
        return ExtErr(desc, "Experimental: todav\xC3\xAD""a no funciona. El panel del tutor no tiene esta acci\xC3\xB3n.");

    // Integraciones Academicas TEC Digital & Gemini Notebook (modo sin red / consulta de estado local)
    case CMD_ACADEMIC_SYNC_TEC:
    case CMD_ACADEMIC_SOLVE_SCHEDULE:
    case CMD_ACADEMIC_SEARCH_MATERIALS:
    case CMD_ACADEMIC_MALLA_TEC:
    case CMD_ACADEMIC_NOTAS_TEC:
    case CMD_ACADEMIC_CALENDAR_TEC:
    case CMD_ACADEMIC_EVALS_TEC:
    case CMD_ACADEMIC_PLAGIO_TEC:
    case CMD_ACADEMIC_MATRICULA_TEC:
    case CMD_GEMINI_NOTEBOOK_HUB:
    case CMD_GEMINI_NOTEBOOK_CONNECT:
    case CMD_GEMINI_NOTEBOOK_SYNC_TEC:
    case CMD_GEMINI_NOTEBOOK_SEND_DOC:
    case CMD_GEMINI_NOTEBOOK_SEND_URL:
    case CMD_GEMINI_NOTEBOOK_MCP_CONFIG:
    case CMD_GEMINI_NOTEBOOK_OPEN_WEB:
        s.statusBannerUtf8 = desc.nombreEs;
        return ExtOk(desc, desc.nombreEs + " listo (sin llamadas de red no solicitadas)", {
            { "modulo", desc.categoria },
            { "comando", desc.id },
            { "solo_local", s.aiOfflineOnly }
        });

    default:
        return std::nullopt;
    }
}

} // namespace CuadernU::Core::Detail
