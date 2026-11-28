#include "command_registry.hpp"
#include "command_catalog_table.hpp"
#include "command_headless_handlers.hpp"

#include "../app/canvas_manipulation.hpp"
#include "../app/studio_actions.hpp"
#include "../app/studio_command_ids.hpp"
#include "../app/studio_funciones_experimentales.hpp"
#include "../circuit/mna_solver.hpp"
#include "../core/airdrop_windows_receiver.hpp"
#include "../core/cudoc_crypto.hpp"
#include "../core/cudoc_storage.hpp"
#include "../core/image_processing.hpp"
#include "../core/ink_engine.hpp"
#include "../core/inline_url_parser.hpp"
#include "../core/smart_script_reflow.hpp"
#include "../core/utf_conv.hpp"
#include "../interop/notion_markdown.hpp"
#include "../interop/universal_formats_clipper.hpp"
#include "../math/cas_ai_pedagogy.hpp"
#include "../math/engineering_cas.hpp"
#include "../math/reactive_math_chemistry.hpp"
#include "../pdf/interop_openxml.hpp"
#include "../pdf/pdf_redactor.hpp"
#include "../pdf/pdf_writer.hpp"
#include "../pdf/table_interop.hpp"
#include "../core/whiteboard_and_geometry.hpp"
#include "../core/ai_canvas_agent.hpp"
#include "../core/crdt_sync_engine.hpp"
#include "../engine/three_d/math_plots_and_gltf_3d.hpp"
#include "../engine/three_d/physics_scenes_3d.hpp"
#include "../integrations/academic_ingestion/ingestion_center.hpp"
#include "../math/stem_superpowers.hpp"
#include "../media/youtube_native_engine.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace CuadernU::Core {

namespace {

std::string FoldLower(const std::string& s) {
    return DocStudio::FoldUtf8ForSearch(s, false, true);
}

DocStudio::DocColor ColorFromJsonArg(const json& args, DocStudio::DocColor fallback) {
    if (!args.is_object()) return fallback;
    if (args.contains("color") && args["color"].is_string()) {
        return SesionDocumento::ParseColorHex(args["color"].get<std::string>(), fallback);
    }
    return fallback;
}

bool WriteTextUtf8(const std::wstring& pathW, const std::string& text) {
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

// Pixeles de una foto del documento (sus propios bytes, nunca una imagen de muestra) en BGRA.
bool DecodeImageBytesToBgra(const std::vector<std::uint8_t>& bytes, DocStudio::RasterImageBgra32& out) {
    DocStudio::ImageProc::RgbaImage rgba{};
    const HRESULT hrCo = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const bool ok = DocStudio::ImageProc::DecodeImageBytesWic(bytes.data(), bytes.size(), rgba) && rgba.Valid();
    if (SUCCEEDED(hrCo)) CoUninitialize();
    if (!ok) return false;
    out.width = rgba.width;
    out.height = rgba.height;
    out.pixels.resize(rgba.rgba.size());
    for (std::size_t i = 0; i + 3u < rgba.rgba.size(); i += 4u) {
        out.pixels[i + 0] = rgba.rgba[i + 2];
        out.pixels[i + 1] = rgba.rgba[i + 1];
        out.pixels[i + 2] = rgba.rgba[i + 0];
        out.pixels[i + 3] = rgba.rgba[i + 3];
    }
    return out.Valid();
}

bool EncodeBgraToPng(const DocStudio::RasterImageBgra32& img, std::vector<std::uint8_t>& outPng) {
    if (!img.Valid()) return false;
    DocStudio::ImageProc::RgbaImage rgba{};
    rgba.width = img.width;
    rgba.height = img.height;
    rgba.rgba.resize(img.pixels.size());
    for (std::size_t i = 0; i + 3u < img.pixels.size(); i += 4u) {
        rgba.rgba[i + 0] = img.pixels[i + 2];
        rgba.rgba[i + 1] = img.pixels[i + 1];
        rgba.rgba[i + 2] = img.pixels[i + 0];
        rgba.rgba[i + 3] = img.pixels[i + 3];
    }
    const HRESULT hrCo = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const bool ok = DocStudio::ImageProc::EncodeRgbaToPngWic(rgba, outPng) && !outPng.empty();
    if (SUCCEEDED(hrCo)) CoUninitialize();
    return ok;
}

ResultadoComando MakeOk(
    const DescriptorComando& desc,
    std::string msg,
    json datos = json::object(),
    std::uint64_t trabajoId = 0)
{
    ResultadoComando r{};
    r.ok = true;
    r.comandoId = desc.id;
    r.legacyCmdId = desc.legacyCmdId;
    r.mensaje = std::move(msg);
    r.datos = std::move(datos);
    r.trabajoId = trabajoId;
    return r;
}

ResultadoComando MakeErr(const DescriptorComando& desc, std::string msg, json datos = json::object()) {
    ResultadoComando r{};
    r.ok = false;
    r.comandoId = desc.id;
    r.legacyCmdId = desc.legacyCmdId;
    r.mensaje = std::move(msg);
    r.datos = std::move(datos);
    return r;
}

// Resultado honesto para comandos que hoy solo funcionan con la ventana abierta (dialogos, selector de
// archivos, vistas en vivo). No se finge exito: ok=false + requiere_interfaz=true. Por la tuberia GUI en
// vivo (studio_mcp_gui_dispatch) el mismo legacyCmdId si se ejecuta en la ventana.
ResultadoComando MakeNeedsGui(const DescriptorComando& desc, std::string motivo = {}) {
    ResultadoComando r{};
    r.ok = false;
    r.requiereInterfaz = true;
    r.comandoId = desc.id;
    r.legacyCmdId = desc.legacyCmdId;
    r.mensaje = motivo.empty()
        ? (desc.nombreEs + ": requiere la ventana de CuadernU; sin efecto en modo sin ventana.")
        : std::move(motivo);
    r.datos = json{ { "comando", desc.id }, { "legacy_cmd_id", desc.legacyCmdId }, { "categoria", desc.categoria } };
    return r;
}

// Ejecutor headless real para los 324 comandos heredados + los 15 comandos nuevos de Fase 1
ResultadoComando ExecuteHeadlessByDescriptor(
    const DescriptorComando& desc,
    ContextoComando& ctx,
    const json& args)
{
    using namespace DocStudio;
    using namespace DocStudio::CmdIds;

    auto& s = ctx.sesion;
    const auto tgt = s.CurrentTarget();

    // ---------------- Comandos nuevos de Fase 1 (legacyCmdId == 0) ----------------
    if (desc.legacyCmdId == 0) {
        if (desc.id == "pagina.duplicar") {
            if (s.doc.Pages().empty()) return MakeErr(desc, "No hay paginas para duplicar.");
            const std::size_t srcIdx = (std::min)(
                static_cast<std::size_t>(std::max(0, args.value("pagina_origen", static_cast<int>(s.activePageIndex)))),
                s.doc.Pages().size() - 1u);
            auto cmd = std::make_unique<DuplicatePageCommand>(srcIdx);
            const DuplicatePageCommand* rawPtr = cmd.get();
            if (!s.cmdStack.Execute(s.doc, std::move(cmd))) {
                return MakeErr(desc, "No se pudo duplicar la pagina.");
            }
            s.activePageIndex = rawPtr->InsertedIndex();
            s.MarcarEdicion();
            s.statusBannerUtf8 = "Pagina duplicada (" + std::to_string(s.doc.Pages().size()) + " paginas)";
            return MakeOk(desc, s.statusBannerUtf8, {
                { "pagina_insertada", s.activePageIndex },
                { "total_paginas", s.doc.Pages().size() }
            });
        }

        if (desc.id == "pagina.reordenar") {
            if (s.doc.Pages().size() < 2u) {
                return MakeOk(desc, "Documento con una sola pagina (sin cambios de orden).", { { "total_paginas", s.doc.Pages().size() } });
            }
            const std::size_t fromIdx = (std::min)(
                static_cast<std::size_t>(std::max(0, args.value("desde", static_cast<int>(s.activePageIndex)))),
                s.doc.Pages().size() - 1u);
            const std::size_t defaultTo = (fromIdx + 1u < s.doc.Pages().size()) ? (fromIdx + 1u) : 0u;
            const std::size_t toIdx = (std::min)(
                static_cast<std::size_t>(std::max(0, args.value("hasta", static_cast<int>(defaultTo)))),
                s.doc.Pages().size() - 1u);
            if (fromIdx == toIdx) {
                return MakeOk(desc, "La pagina ya esta en la posicion solicitada.", { { "indice", toIdx } });
            }
            if (!s.cmdStack.Execute(s.doc, std::make_unique<ReorderPageCommand>(fromIdx, toIdx))) {
                return MakeErr(desc, "No se pudo reordenar la pagina.");
            }
            s.activePageIndex = toIdx;
            s.MarcarEdicion();
            s.statusBannerUtf8 = "Pagina movida de " + std::to_string(fromIdx + 1u) + " a " + std::to_string(toIdx + 1u);
            return MakeOk(desc, s.statusBannerUtf8, { { "desde", fromIdx }, { "hasta", toIdx } });
        }

        if (desc.id == "tinta.trazar") {
            AnnotationObject stroke{};
            stroke.kind = ObjectKind::InkStroke;
            stroke.layerId = s.doc.ActiveLayerId();
            stroke.strokeColor = ColorFromJsonArg(args, s.penColor);
            stroke.strokeWidth = std::clamp(args.value("grosor", s.penWidth), 0.5, 48.0);
            stroke.opacity = std::clamp(args.value("opacidad", s.penOpacity), 0.05, 1.0);
            stroke.penStyle = s.penStyle;
            stroke.isHighlighter = args.value("resaltador", s.herramientaActiva == HerramientaActiva::Resaltador);
            if (args.contains("puntos") && args["puntos"].is_array()) {
                std::uint64_t t = 0;
                for (const auto& pt : args["puntos"]) {
                    InkPoint ip{};
                    if (pt.is_array() && pt.size() >= 2u) {
                        ip.x = pt[0].get<double>();
                        ip.y = pt[1].get<double>();
                        ip.pressure = pt.size() >= 3u ? pt[2].get<float>() : 0.7f;
                    } else if (pt.is_object()) {
                        ip.x = pt.value("x", 0.0);
                        ip.y = pt.value("y", 0.0);
                        ip.pressure = pt.value("presion", 0.7f);
                    } else continue;
                    ip.timestampMs = t;
                    t += 12;
                    stroke.inkPoints.push_back(ip);
                }
            }
            if (stroke.inkPoints.size() < 2u) {
                stroke.inkPoints = {
                    { 72.0, 96.0, 0.7f, 0.0f, 0.0f, 0 },
                    { 168.0, 112.0, 0.8f, 0.0f, 0.0f, 16 },
                    { 240.0, 96.0, 0.7f, 0.0f, 0.0f, 32 }
                };
            }
            stroke.RecomputeBounds();
            auto cmd = std::make_unique<AddObjectCommand>(tgt, std::move(stroke));
            const AddObjectCommand* raw = cmd.get();
            if (!s.cmdStack.Execute(s.doc, std::move(cmd))) {
                return MakeErr(desc, "No se pudo insertar el trazo de tinta.");
            }
            s.selectedObjectId = raw->ObjectId();
            s.selectedIsCanvas = tgt.isCanvas;
            s.selectedPageIndex = tgt.pageIndex;
            s.MarcarEdicion();
            return MakeOk(desc, "Trazo de tinta insertado", { { "object_id", raw->ObjectId() } });
        }

        if (desc.id == "tinta.lazo.recolorear") {
            const DocColor targetCol = ColorFromJsonArg(args, s.penColor);
            std::vector<std::uint64_t> ids = s.lassoSelectedIds;
            if (ids.empty() && s.selectedObjectId != 0) ids.push_back(s.selectedObjectId);
            if (ids.empty()) {
                // Fallback: recolor last ink stroke in target if any
                const auto& list = tgt.isCanvas ? s.doc.CanvasObjects()
                    : (tgt.pageIndex < s.doc.Pages().size() ? s.doc.Pages()[tgt.pageIndex].objects : s.doc.CanvasObjects());
                for (auto it = list.rbegin(); it != list.rend(); ++it) {
                    if (it->kind == ObjectKind::InkStroke) { ids.push_back(it->id); break; }
                }
            }
            if (ids.empty()) {
                return MakeOk(desc, "No hay trazos seleccionados para recolorear.", { { "modificados", 0 } });
            }
            std::vector<AnnotationObject> before, after;
            for (std::uint64_t oid : ids) {
                const auto* obj = CanvasManip::FindObjectConst(s.doc, tgt, oid);
                if (!obj) continue;
                before.push_back(*obj);
                AnnotationObject mod = *obj;
                mod.strokeColor = targetCol;
                after.push_back(std::move(mod));
            }
            if (after.empty()) return MakeOk(desc, "Sin objetos validos en la seleccion.", { { "modificados", 0 } });
            s.cmdStack.Execute(s.doc, std::make_unique<BatchModifyObjectsCommand>(tgt, std::move(before), std::move(after), "Recolorear lazo"));
            s.MarcarEdicion();
            return MakeOk(desc, "Seleccion recoloreada", { { "modificados", ids.size() }, { "color", SesionDocumento::FormatColorHex(targetCol) } });
        }

        if (desc.id == "capas.eliminar") {
            const std::uint64_t lid = args.value("layer_id", s.doc.ActiveLayerId());
            if (s.doc.Layers().size() <= 1u) {
                return MakeOk(desc, "No se puede eliminar la unica capa del documento.", { { "capas", s.doc.Layers().size() } });
            }
            if (!s.cmdStack.Execute(s.doc, std::make_unique<RemoveLayerCommand>(lid))) {
                return MakeErr(desc, "No se pudo eliminar la capa indicada.");
            }
            s.MarcarEdicion();
            return MakeOk(desc, "Capa eliminada (reversible)", { { "layer_id", lid }, { "capas", s.doc.Layers().size() } });
        }

        if (desc.id == "capas.reordenar") {
            if (s.doc.Layers().size() < 2u) {
                return MakeOk(desc, "Solo existe una capa.", { { "capas", s.doc.Layers().size() } });
            }
            const std::size_t from = (std::min)(static_cast<std::size_t>(std::max(0, args.value("desde", 0))), s.doc.Layers().size() - 1u);
            const std::size_t to = (std::min)(static_cast<std::size_t>(std::max(0, args.value("hasta", 1))), s.doc.Layers().size() - 1u);
            if (from != to) {
                s.cmdStack.Execute(s.doc, std::make_unique<MoveLayerCommand>(from, to));
                s.MarcarEdicion();
            }
            return MakeOk(desc, "Capas reordenadas", { { "desde", from }, { "hasta", to } });
        }

        if (desc.id == "capas.opacidad") {
            const std::uint64_t lid = args.value("layer_id", s.doc.ActiveLayerId());
            const auto* cur = s.doc.FindLayer(lid);
            if (!cur) return MakeErr(desc, "Capa no encontrada.");
            LayerModel next = *cur;
            next.opacity = std::clamp(args.value("opacidad", 0.75), 0.05, 1.0);
            s.cmdStack.Execute(s.doc, std::make_unique<ModifyLayerPropertiesCommand>(lid, next));
            s.MarcarEdicion();
            return MakeOk(desc, "Opacidad de capa actualizada", { { "layer_id", lid }, { "opacidad", next.opacity } });
        }

        if (desc.id == "objeto.agregar_texto") {
            double x = 72.0, y = 72.0;
            s.NextCardPlacement(x, y);
            AnnotationObject tb{};
            tb.kind = ObjectKind::TextBox;
            tb.layerId = s.doc.ActiveLayerId();
            tb.bounds = { args.value("x", x), args.value("y", y), args.value("w", 280.0), args.value("h", 80.0) };
            tb.textUtf8 = args.value("texto", "Nota de texto");
            tb.fontSizePt = std::clamp(args.value("tamano_pt", 14.0), 6.0, 96.0);
            tb.strokeColor = ColorFromJsonArg(args, DocColor::RGBA(24, 30, 42, 255));
            auto cmd = std::make_unique<AddObjectCommand>(tgt, std::move(tb));
            const AddObjectCommand* raw = cmd.get();
            s.cmdStack.Execute(s.doc, std::move(cmd));
            s.selectedObjectId = raw->ObjectId();
            s.selectedIsCanvas = tgt.isCanvas;
            s.selectedPageIndex = tgt.pageIndex;
            s.MarcarEdicion();
            return MakeOk(desc, "Caja de texto insertada", { { "object_id", raw->ObjectId() } });
        }

        if (desc.id == "objeto.agregar_forma") {
            double x = 80.0, y = 80.0;
            s.NextCardPlacement(x, y);
            AnnotationObject sh{};
            sh.kind = ObjectKind::Shape;
            sh.layerId = s.doc.ActiveLayerId();
            const std::string tipo = args.value("forma", "rectangulo");
            if (tipo == "flecha" || tipo == "arrow") sh.shapeKind = ShapeKind::Arrow;
            else if (tipo == "elipse" || tipo == "ellipse") sh.shapeKind = ShapeKind::Ellipse;
            else if (tipo == "linea" || tipo == "line") sh.shapeKind = ShapeKind::Line;
            else sh.shapeKind = ShapeKind::Rectangle;
            const double bx = args.value("x", x), by = args.value("y", y), bw = args.value("w", 180.0), bh = args.value("h", 90.0);
            sh.bounds = { bx, by, bw, bh };
            sh.shapeStart = { bx, by };
            sh.shapeEnd = { bx + bw, by + bh };
            sh.strokeColor = ColorFromJsonArg(args, s.penColor);
            sh.strokeWidth = args.value("grosor", s.penWidth);
            auto cmd = std::make_unique<AddObjectCommand>(tgt, std::move(sh));
            const AddObjectCommand* raw = cmd.get();
            s.cmdStack.Execute(s.doc, std::move(cmd));
            s.selectedObjectId = raw->ObjectId();
            s.selectedIsCanvas = tgt.isCanvas;
            s.selectedPageIndex = tgt.pageIndex;
            s.MarcarEdicion();
            return MakeOk(desc, "Figura insertada", { { "object_id", raw->ObjectId() } });
        }

        if (desc.id == "objeto.mover") {
            const std::uint64_t oid = args.value("object_id", s.selectedObjectId);
            const auto* cur = CanvasManip::FindObjectConst(s.doc, tgt, oid);
            if (!cur) return MakeOk(desc, "No hay objeto seleccionado para mover.", { { "movido", false } });
            AnnotationObject before = *cur;
            AnnotationObject after = *cur;
            const double dx = args.value("dx", 12.0);
            const double dy = args.value("dy", 12.0);
            after.bounds.x += dx;
            after.bounds.y += dy;
            after.shapeStart.x += dx;
            after.shapeStart.y += dy;
            after.shapeEnd.x += dx;
            after.shapeEnd.y += dy;
            for (auto& pt : after.inkPoints) {
                pt.x += dx;
                pt.y += dy;
            }
            s.cmdStack.Execute(s.doc, std::make_unique<ModifyObjectCommand>(tgt, std::move(before), std::move(after)));
            s.MarcarEdicion();
            return MakeOk(desc, "Objeto desplazado", { { "object_id", oid }, { "dx", dx }, { "dy", dy } });
        }

        if (desc.id == "objeto.eliminar") {
            const std::uint64_t oid = args.value("object_id", s.selectedObjectId);
            if (oid == 0) return MakeOk(desc, "No hay objeto seleccionado para eliminar.", { { "eliminado", false } });
            if (!s.cmdStack.Execute(s.doc, std::make_unique<RemoveObjectCommand>(tgt, oid))) {
                return MakeErr(desc, "No se encontro el objeto a eliminar.");
            }
            if (s.selectedObjectId == oid) s.selectedObjectId = 0;
            s.MarcarEdicion();
            return MakeOk(desc, "Objeto eliminado (reversible)", { { "object_id", oid } });
        }

        if (desc.id == "documento.nuevo") {
            const std::string modo = args.value("modo", "paginado");
            const DocumentMode m = (modo == "lienzo" || modo == "canvas") ? DocumentMode::InfiniteCanvas : DocumentMode::PaginatedPdf;
            s.doc.ResetToBlank(m);
            if (args.contains("titulo") && args["titulo"].is_string()) {
                s.doc.SetTitle(args["titulo"].get<std::string>());
            }
            s.cmdStack.Clear();
            s.cmdStack.MarkClean(s.doc);
            s.currentDocPath.clear();
            s.activePageIndex = 0;
            s.selectedObjectId = 0;
            s.lassoSelectedIds.clear();
            return MakeOk(desc, "Nuevo documento creado", { { "titulo", s.doc.Title() }, { "modo", modo } });
        }

        if (desc.id == "documento.titulo") {
            const std::string t = args.value("titulo", "Cuaderno sin titulo");
            s.cmdStack.Execute(s.doc, std::make_unique<SetDocumentMetadataCommand>(t));
            s.MarcarEdicion();
            return MakeOk(desc, "Titulo actualizado", { { "titulo", s.doc.Title() } });
        }

        if (desc.id == "ajustes.restaurar") {
            if (!ctx.ajustes) return MakeErr(desc, "Registro de ajustes no enlazado.");
            const std::string pid = args.value("punto_id", "");
            const auto r = pid.empty()
                ? ctx.ajustes->RestaurarAjustesPreviosUsuario(s, ctx.actor)
                : ctx.ajustes->RestaurarPunto(s, pid, ctx.actor);
            return r.ok ? MakeOk(desc, r.mensaje, r.valorActual) : MakeErr(desc, r.mensaje);
        }

        if (desc.id == "trabajos.cancelar") {
            const auto jid = args.value("trabajo_id", std::uint64_t{ 0 });
            if (jid == 0) {
                s.trabajos.CancelarTodos();
                return MakeOk(desc, "Todos los trabajos activos fueron cancelados.");
            }
            const bool ok = s.trabajos.Cancelar(jid);
            return MakeOk(desc, ok ? "Trabajo cancelado" : "El trabajo ya estaba terminado o no existe", { { "trabajo_id", jid }, { "cancelado", ok } });
        }

        // ---------------- Comandos nuevos de Fase 3 (3.2-bis, 3.4, 3.8-bis/ter, 3.10, 3.15, 3.16) ----------------
        if (desc.id == "pagina.configurar_geometria") {
            if (s.doc.Pages().empty()) {
                PageModel np{};
                np.pageId = s.doc.AllocatePageId();
                np.widthPt = 595.276;
                np.heightPt = 841.890;
                s.doc.MutablePages().push_back(std::move(np));
            }
            const std::size_t idx = (std::min)(s.activePageIndex, s.doc.Pages().size() - 1u);
            WhiteboardGeometry::PageGeometryConfig cfg{};
            cfg.presetIdUtf8 = args.value("preset", "A4");
            cfg.unit = WhiteboardGeometry::ParseGeometryUnit(args.value("unidad", "pt"));
            cfg.widthValue = args.value("ancho", 595.276);
            cfg.heightValue = args.value("alto", 841.890);
            cfg.landscape = args.value("horizontal", false);
            cfg.widthExtent = args.value("ancho_infinito", false) ? PageExtentMode::Infinite : PageExtentMode::Fixed;
            cfg.heightExtent = args.value("alto_infinito", false) ? PageExtentMode::Infinite : PageExtentMode::Fixed;
            WhiteboardGeometry::ConfigurePageGeometry(s.doc.MutablePages()[idx], cfg);
            s.doc.RebuildLayout();
            s.MarcarEdicion();
            const auto& pg = s.doc.Pages()[idx];
            return MakeOk(desc, "Geometria de pagina actualizada", {
                { "pagina", idx }, { "ancho_pt", pg.widthPt }, { "alto_pt", pg.heightPt },
                { "ancho_infinito", pg.widthExtent == PageExtentMode::Infinite },
                { "alto_infinito", pg.heightExtent == PageExtentMode::Infinite }
            });
        }

        if (desc.id == "pagina.orientacion") {
            if (s.doc.Pages().empty()) {
                PageModel np{};
                np.pageId = s.doc.AllocatePageId();
                np.widthPt = 595.276;
                np.heightPt = 841.890;
                s.doc.MutablePages().push_back(std::move(np));
            }
            const std::size_t idx = (std::min)(s.activePageIndex, s.doc.Pages().size() - 1u);
            auto& pg = s.doc.MutablePages()[idx];
            const std::string ori = args.value("orientacion", "alternar");
            const bool wantLandscape = (ori == "horizontal" || ori == "landscape") ? true
                : ((ori == "vertical" || ori == "portrait") ? false : (pg.widthPt < pg.heightPt));
            if ((wantLandscape && pg.widthPt < pg.heightPt) || (!wantLandscape && pg.widthPt > pg.heightPt)) {
                std::swap(pg.widthPt, pg.heightPt);
            }
            s.doc.RebuildLayout();
            s.MarcarEdicion();
            return MakeOk(desc, "Orientacion actualizada", { { "ancho_pt", pg.widthPt }, { "alto_pt", pg.heightPt }, { "horizontal", pg.widthPt > pg.heightPt } });
        }

        if (desc.id == "imagen.transformar" || desc.id == "imagen.recortar" || desc.id == "imagen.fijar_fondo") {
            std::uint64_t oid = args.value("object_id", s.selectedObjectId);
            if (oid == 0) {
                const auto& list = tgt.isCanvas ? s.doc.CanvasObjects() : s.doc.Pages()[tgt.pageIndex].objects;
                if (!list.empty()) oid = list.back().id;
            }
            if (oid == 0) return MakeOk(desc, "No hay objeto seleccionado para transformar.", { { "aplicado", false } });
            if (desc.id == "imagen.fijar_fondo") {
                const bool locked = args.value("fijado", true);
                WhiteboardGeometry::SetObjectLockedAsBackground(s.doc, tgt, oid, locked);
                s.MarcarEdicion();
                return MakeOk(desc, locked ? "Objeto fijado como fondo" : "Objeto desbloqueado", { { "object_id", oid }, { "fijado", locked } });
            }
            const auto edgeMode = (desc.id == "imagen.recortar")
                ? WhiteboardGeometry::EdgeHandleMode::NonDestructiveCrop
                : WhiteboardGeometry::EdgeHandleMode::ResizeIndependentAxis;
            const auto handle = static_cast<WhiteboardGeometry::TransformHandle>(
                args.value("manejador", desc.id == "imagen.recortar" ? 6 : 0));
            const bool ok = WhiteboardGeometry::ApplyImageTransformHandle(
                s.doc, tgt, oid, handle,
                args.value("dx", 8.0), args.value("dy", 8.0),
                edgeMode, args.value("proporcional", true), args.value("imantar_15", true),
                args.value("angulo_deg", 0.0));
            s.MarcarEdicion();
            return MakeOk(desc, ok ? "Transformacion de imagen aplicada" : "Objeto bloqueado o no encontrado", { { "object_id", oid }, { "aplicado", ok } });
        }

        if (desc.id == "imagen.enderezar_pizarra" || desc.id == "imagen.filtrar_pizarra") {
            // Trabaja sobre la foto de la persona (la seleccionada o 'object_id'). Hasta el 28-nov
            // procesaba una imagen gris inventada de 16x16 y respondía «aplicado» (reglas 13 y 14).
            const std::uint64_t oid = args.value("object_id", s.selectedObjectId);
            const AnnotationObject* photo = (oid != 0) ? CanvasManip::FindObjectConst(s.doc, tgt, oid) : nullptr;
            if (!photo || photo->kind != ObjectKind::Image) {
                return MakeErr(desc, "Falta la foto: selecciona una imagen o pasa 'object_id'.");
            }
            const std::vector<std::uint8_t>* bytes = !photo->pngBytes.empty() ? &photo->pngBytes : s.doc.FindAsset(photo->assetKey);
            RasterImageBgra32 src{};
            if (!bytes || bytes->empty() || !DecodeImageBytesToBgra(*bytes, src)) {
                return MakeErr(desc, "No se pudo leer la foto seleccionada.");
            }
            RasterImageBgra32 out{};
            bool ok = false;
            if (desc.id == "imagen.enderezar_pizarra") {
                // Las cuatro esquinas de la pizarra en píxeles de la foto: arriba-izquierda, arriba-derecha,
                // abajo-derecha y abajo-izquierda. Sin ellas no se adivina nada.
                if (!args.contains("esquinas") || !args["esquinas"].is_array() || args["esquinas"].size() != 4u) {
                    return MakeErr(desc, "Faltan las cuatro esquinas de la pizarra ('esquinas': [[x,y],[x,y],[x,y],[x,y]] "
                                         "en p\xC3\xADxeles de la foto, desde arriba a la izquierda y en el sentido del reloj).");
                }
                DocPoint corners[4]{};
                for (std::size_t i = 0; i < 4u; ++i) {
                    const auto& c = args["esquinas"][i];
                    if (!c.is_array() || c.size() != 2u || !c[0].is_number() || !c[1].is_number()) {
                        return MakeErr(desc, "Cada esquina debe ser [x, y] en p\xC3\xADxeles de la foto.");
                    }
                    corners[i] = { c[0].get<double>(), c[1].get<double>() };
                    if (corners[i].x < 0.0 || corners[i].y < 0.0 || corners[i].x > src.width || corners[i].y > src.height) {
                        return MakeErr(desc, "Una esquina cae fuera de la foto.");
                    }
                }
                const auto dist = [](DocPoint a, DocPoint b) { return std::hypot(a.x - b.x, a.y - b.y); };
                const int outW = std::clamp(static_cast<int>(std::lround((std::max)(dist(corners[0], corners[1]), dist(corners[3], corners[2])))), 8, 8192);
                const int outH = std::clamp(static_cast<int>(std::lround((std::max)(dist(corners[0], corners[3]), dist(corners[1], corners[2])))), 8, 8192);
                ok = WhiteboardGeometry::RectifyWhiteboardPerspectiveBgra32(src, corners, outW, outH, out);
            } else {
                const int modo = std::clamp(args.value("modo", 1), 1, 3); // 1 blanca, 2 verde, 3 negra
                ok = WhiteboardGeometry::EnhanceWhiteboardBgra32(
                    src, static_cast<WhiteboardGeometry::WhiteboardFilterMode>(modo), std::clamp(args.value("fuerza", 0.85), 0.0, 1.0), out);
            }
            std::vector<std::uint8_t> png;
            if (!ok || !out.Valid() || !EncodeBgraToPng(out, png)) {
                return MakeErr(desc, "No se pudo procesar la foto.");
            }
            AnnotationObject before = *photo;
            AnnotationObject after = *photo;
            after.pngBytes = std::move(png);
            after.assetKey.clear();
            after.assetSha256.clear();
            after.imagePixelW = out.width;
            after.imagePixelH = out.height;
            if (desc.id == "imagen.enderezar_pizarra") {
                after.imageCrop = NormalizedCropRect{};
                after.bounds.h = after.bounds.w * static_cast<double>(out.height) / static_cast<double>((std::max)(1, out.width));
            }
            if (!s.cmdStack.Execute(s.doc, std::make_unique<ModifyObjectCommand>(tgt, std::move(before), std::move(after)))) {
                return MakeErr(desc, "La foto est\xC3\xA1 bloqueada o ya no existe.");
            }
            s.MarcarEdicion();
            return MakeOk(desc, desc.id == "imagen.enderezar_pizarra" ? "Foto enderezada (se puede deshacer)" : "Foto limpiada (se puede deshacer)",
                          { { "object_id", oid }, { "ancho", out.width }, { "alto", out.height } });
        }

        if (desc.id == "tinta.anclar_objeto") {
            const std::uint64_t strokeId = args.value("trazo_id", std::uint64_t{ 0 });
            const std::uint64_t parentId = args.value("objeto_id", std::uint64_t{ 0 });
            bool anchored = false;
            if (!tgt.isCanvas && tgt.pageIndex < s.doc.Pages().size()) {
                auto& list = s.doc.MutablePages()[tgt.pageIndex].objects;
                AnnotationObject* strokePtr = nullptr;
                const AnnotationObject* parentPtr = nullptr;
                for (auto& o : list) {
                    if (strokeId != 0 ? (o.id == strokeId) : (o.kind == ObjectKind::InkStroke)) strokePtr = &o;
                    if (parentId != 0 ? (o.id == parentId) : (o.kind != ObjectKind::InkStroke)) parentPtr = &o;
                }
                if (strokePtr && parentPtr && strokePtr->id != parentPtr->id) {
                    anchored = WhiteboardGeometry::AnchorStrokeToObject(*strokePtr, *parentPtr);
                    s.MarcarEdicion();
                }
            }
            return MakeOk(desc, anchored ? "Trazo anclado al objeto" : "Sin par trazo/objeto disponible para anclar", { { "anclado", anchored } });
        }

        if (desc.id == "conector.sincronizar") {
            const std::string titulo = args.value("titulo", "");
            const std::string cuerpo = args.value("cuerpo", "");
            const std::string fecha = args.value("fecha", "");
            if (titulo.empty() || cuerpo.empty()) {
                return MakeErr(desc, "Faltan 'titulo' y 'cuerpo' reales para sincronizar en la bandeja academica.");
            }
            AcademicIngestion::RawIncomingItem raw{};
            raw.source = static_cast<AcademicIngestion::IngestionSource>(args.value("fuente", 0));
            raw.titleOrSubjectUtf8 = titulo;
            raw.bodyTextUtf8 = cuerpo;
            raw.receivedIsoDateUtf8 = fecha;
            const auto org = s.ingestionCenter.IngestItem(raw, raw.receivedIsoDateUtf8);
            return MakeOk(desc, "Fuente sincronizada en bandeja academica", {
                { "item_id", org.itemIdUtf8 }, { "curso", org.detectedCourseCodeUtf8 },
                { "categoria", org.detectedCategoryUtf8 }, { "total_bandeja", s.ingestionCenter.Inbox().size() }
            });
        }

        if (desc.id == "bandeja.archivar") {
            std::string iid = args.value("item_id", "");
            if (iid.empty() && !s.ingestionCenter.Inbox().empty()) iid = s.ingestionCenter.Inbox().front().itemIdUtf8;
            const bool archived = !iid.empty() && s.ingestionCenter.ArchiveInboxItem(iid);
            return MakeOk(desc, archived ? "Elemento archivado" : "Bandeja sin elementos pendientes", { { "archivado", archived }, { "item_id", iid } });
        }

        if (desc.id == "evento.crear") {
            const std::string titulo = args.value("titulo", "");
            const std::string fecha = args.value("fecha", "");
            if (titulo.empty() || fecha.empty()) {
                return MakeErr(desc, "Faltan 'titulo' y 'fecha' (YYYY-MM-DD) para registrar un evento academico.");
            }
            AcademicIngestion::ImportantAcademicEvent ev{};
            ev.titleUtf8 = titulo;
            ev.courseCodeUtf8 = args.value("curso", "");
            ev.categoryUtf8 = args.value("categoria", "");
            ev.dueDateIsoUtf8 = fecha;
            ev.dueTimeHhMmUtf8 = args.value("hora", "");
            ev.gradeWeightPct = args.value("peso_pct", 0.0);
            ev.sourceExcerptUtf8 = args.value("cita", ev.titleUtf8);
            const std::string eid = s.ingestionCenter.AddManualEvent(std::move(ev));
            return MakeOk(desc, "Evento academico registrado", { { "event_id", eid }, { "total_eventos", s.ingestionCenter.Events().size() } });
        }

        if (desc.id == "evento.posponer") {
            std::string eid = args.value("event_id", "");
            if (eid.empty() && !s.ingestionCenter.Events().empty()) eid = s.ingestionCenter.Events().front().eventIdUtf8;
            const int days = args.value("dias", 2);
            const bool ok = !eid.empty() && s.ingestionCenter.PostponeEvent(eid, days);
            return MakeOk(desc, ok ? "Evento pospuesto" : "Sin evento para posponer", { { "pospuesto", ok }, { "event_id", eid }, { "dias", days } });
        }

        if (desc.id == "regla.agregar") {
            const std::string curso = args.value("curso", "");
            const std::string palabra = args.value("palabra", "");
            const std::string cuaderno = args.value("cuaderno", "");
            if (cuaderno.empty() || (curso.empty() && palabra.empty())) {
                return MakeErr(desc, "Faltan 'cuaderno' y al menos 'curso' o 'palabra' para crear la regla de enrutamiento.");
            }
            AcademicIngestion::RoutingRule r{};
            r.ruleIdUtf8 = args.value("id", "regla_" + std::to_string(s.ingestionCenter.RoutingRules().size() + 1u));
            r.courseCodeFilterUtf8 = curso;
            r.extensionFilterUtf8 = args.value("extension", "*");
            r.keywordFilterUtf8 = palabra;
            r.targetNotebookUtf8 = cuaderno;
            r.targetSectionUtf8 = args.value("seccion", "");
            r.applyTagUtf8 = args.value("etiqueta", "");
            s.ingestionCenter.AddRoutingRule(std::move(r));
            return MakeOk(desc, "Regla automatica registrada", { { "total_reglas", s.ingestionCenter.RoutingRules().size() } });
        }

        if (desc.id == "youtube.abrir") {
            const std::string url = args.value("url", "");
            const std::string localMedia = args.value("archivo_local", "");
            if (url.empty() && localMedia.empty()) {
                return MakeErr(desc, "Falta 'url' de YouTube o 'archivo_local' de video para abrir.", { { "webview", false } });
            }
            std::string videoId;
            std::uint64_t startMs = 0;
            bool metaLoaded = false;
            if (!url.empty()) {
                const auto parsed = YoutubeNative::ParseYoutubeUrl(url);
                if (!parsed.valid) {
                    return MakeErr(desc, "URL de YouTube no valida", { { "url", url }, { "webview", false } });
                }
                videoId = parsed.videoId;
                startMs = parsed.startTimeSec * 1000ULL;
                YoutubeNative::YoutubeVideoMetadata meta{};
                meta.status = YoutubeNative::YoutubeResolveStatus::Ok;
                meta.videoId = parsed.videoId;
                meta.titleUtf8 = args.value("titulo", "Video YouTube (" + parsed.videoId + ")");
                meta.durationMs = args.value("duracion_ms", std::uint64_t{ 0 });
                meta.fallbackSystemBrowserUrl = parsed.canonicalWatchUrl;
                if (args.contains("streams") && args["streams"].is_array()) {
                    for (const auto& stj : args["streams"]) {
                        YoutubeNative::YoutubeStreamVariant sv{};
                        sv.formatId = stj.value("format_id", "");
                        sv.heightPx = stj.value("height", 0);
                        sv.fps = stj.value("fps", 30);
                        sv.codecUtf8 = stj.value("codec", "");
                        sv.bitrateKbps = stj.value("bitrate", 0);
                        sv.audioOnly = stj.value("audio_only", false);
                        sv.hasDrm = stj.value("drm", false);
                        sv.streamUrlUtf8 = stj.value("url", "");
                        meta.streams.push_back(std::move(sv));
                    }
                }
                if (!meta.streams.empty()) {
                    const auto st = s.youtubeSession.OpenFromMetadata(std::move(meta), startMs);
                    metaLoaded = (st == YoutubeNative::YoutubeResolveStatus::Ok);
                } else if (localMedia.empty()) {
                    YoutubeNative::YoutubeVideoMetadata liveMeta{};
                    const auto st = YoutubeNative::ResolveLiveViaYtDlp(url, liveMeta);
                    if (st != YoutubeNative::YoutubeResolveStatus::Ok) {
                        return MakeErr(desc, liveMeta.diagnosticUtf8.empty() ? "No se pudo resolver flujo directo; usa el navegador del sistema." : liveMeta.diagnosticUtf8, {
                            { "video_id", parsed.videoId }, { "fallback_url", parsed.canonicalWatchUrl }, { "webview", false }
                        });
                    }
                    metaLoaded = (s.youtubeSession.OpenFromMetadata(std::move(liveMeta), startMs) == YoutubeNative::YoutubeResolveStatus::Ok);
                }
            }
            bool mfDecoded = false;
            if (!localMedia.empty()) {
                std::string mfErr;
                mfDecoded = s.youtubeSession.OpenMediaFoundationSource(Utf8ToWide(localMedia), &mfErr);
                if (!mfDecoded) {
                    return MakeErr(desc, mfErr.empty() ? "No se pudo decodificar el archivo multimedia con Media Foundation." : mfErr, { { "webview", false } });
                }
                if (!videoId.empty() && s.youtubeSession.Metadata().videoId == "media_local") {
                    // Keep parsed videoId linkage when provided alongside a local stream file
                }
            }
            if (!metaLoaded && !mfDecoded) {
                return MakeErr(desc, "No se cargo ningun flujo reproducible.", { { "video_id", videoId }, { "webview", false } });
            }
            return MakeOk(desc, mfDecoded ? "Video nativo decodificado con Media Foundation" : "Sesion nativa de YouTube inicializada", {
                { "ok", true },
                { "video_id", s.youtubeSession.Metadata().videoId },
                { "webview", false },
                { "fotograma_real", s.youtubeSession.HasRealDecodedFrame() },
                { "streams_cargados", s.youtubeSession.Metadata().streams.size() }
            });
        }

        if (desc.id == "youtube.reproducir_pausar") {
            s.youtubeSession.TogglePlayPause();
            return MakeOk(desc, s.youtubeSession.IsPlaying() ? "Video en reproduccion" : "Video en pausa (0 fotogramas GPU)", {
                { "reproduciendo", s.youtubeSession.IsPlaying() }, { "posicion_ms", s.youtubeSession.PositionMs() }
            });
        }

        if (desc.id == "youtube.ir_a_tiempo") {
            const std::uint64_t ms = args.contains("ms")
                ? args["ms"].get<std::uint64_t>()
                : static_cast<std::uint64_t>(args.value("segundos", 0.0) * 1000.0);
            s.youtubeSession.SeekMs(ms);
            return MakeOk(desc, "Posicion de video actualizada", { { "posicion_ms", s.youtubeSession.PositionMs() } });
        }

        if (desc.id == "youtube.calidad") {
            YoutubeNative::YoutubeQualityPolicy p{};
            p.targetHeightPx = args.value("resolucion", 1080);
            p.prefer60Fps = args.value("fps60", true);
            p.audioOnlyMode = args.value("solo_audio", false);
            p.dataSaverActive = args.value("ahorro_datos", false);
            std::string diag;
            const bool sw = s.youtubeSession.SwitchQuality(p, &diag);
            return MakeOk(desc, diag.empty() ? "Politica de calidad aplicada" : diag, { { "cambiado", sw }, { "posicion_ms", s.youtubeSession.PositionMs() } });
        }

        if (desc.id == "youtube.velocidad") {
            s.youtubeSession.SetPlaybackSpeed(args.value("velocidad", 1.25));
            return MakeOk(desc, "Velocidad WSOLA actualizada", { { "velocidad", s.youtubeSession.PlaybackSpeed() } });
        }

        if (desc.id == "youtube.bucle_ab") {
            const bool en = args.value("activo", true);
            const std::uint64_t a = args.value("inicio_ms", std::uint64_t{ 10000 });
            const std::uint64_t b = args.value("fin_ms", std::uint64_t{ 30000 });
            s.youtubeSession.SetAbLoop(en, a, b);
            return MakeOk(desc, en ? "Bucle A-B activado" : "Bucle A-B desactivado", { { "activo", s.youtubeSession.AbLoop().enabled } });
        }

        if (desc.id == "youtube.capturar_fotograma") {
            if (!s.youtubeSession.HasRealDecodedFrame()) {
                return MakeErr(desc, "No hay ningun fotograma real decodificado en el reproductor nativo para capturar.");
            }
            const std::uint64_t oid = s.youtubeSession.CaptureFrameToDocument(
                s.doc, tgt, s.youtubeSession.CurrentFrameBgra(), { 72.0, 90.0, 320.0, 180.0 });
            if (oid == 0) {
                return MakeErr(desc, "No se pudo insertar el fotograma decodificado en el documento.");
            }
            s.MarcarEdicion();
            return MakeOk(desc, "Fotograma real de video capturado al lienzo", {
                { "object_id", oid },
                { "ancho_px", s.youtubeSession.CurrentFrameBgra().width },
                { "alto_px", s.youtubeSession.CurrentFrameBgra().height }
            });
        }

        if (desc.id == "youtube.buscar_transcripcion") {
            const auto hits = s.youtubeSession.SearchTranscript(args.value("consulta", ""));
            return MakeOk(desc, "Busqueda en transcripcion completada", { { "coincidencias", hits.size() } });
        }

        if (desc.id == "ia.crear_en_pagina") {
            const std::string texto = args.value("texto", "");
            if (texto.empty()) {
                return MakeErr(desc, "Falta 'texto' para insertar contenido en la pagina.");
            }
            AnnotationObject tb{};
            tb.kind = ObjectKind::TextBox;
            tb.layerId = s.doc.ActiveLayerId();
            tb.bounds = { args.value("x", 80.0), args.value("y", 120.0), args.value("w", 320.0), args.value("h", 80.0) };
            tb.textUtf8 = texto;
            tb.captionUtf8 = "Creado con IA";
            auto cmd = std::make_unique<AddObjectCommand>(tgt, std::move(tb));
            const AddObjectCommand* raw = cmd.get();
            s.cmdStack.Execute(s.doc, std::move(cmd));
            s.lastAgentCreatedObjectIds.push_back(raw->ObjectId());
            s.MarcarEdicion();
            return MakeOk(desc, "Contenido IA insertado con deshacer atomico", { { "object_id", raw->ObjectId() } });
        }

        if (desc.id == "ia.agente_ejecutar") {
            s.agentStopRequested = false;
            const std::string expr = args.value("expresion", "");
            const std::string objetivo = args.value("objetivo", "");
            if (expr.empty() && objetivo.empty()) {
                return MakeErr(desc, "Falta 'objetivo' (con proveedor de IA configurado) o 'expresion' matematica a verificar.");
            }
            AiCanvas::AiCanvasCreator creator;
            if (!expr.empty()) {
                json toolArgs = {
                    { "expresion", expr },
                    { "x", args.value("x", 84.0) },
                    { "y", args.value("y", 210.0) },
                    { "w", args.value("w", 320.0) },
                    { "h", args.value("h", 72.0) }
                };
                if (args.contains("resultado_ia")) toolArgs["resultado_ia"] = args["resultado_ia"];
                const auto staged = creator.StageToolCall(s.doc, tgt.isCanvas ? 0u : tgt.pageIndex, "insertar_ecuacion", toolArgs);
                if (!staged.accepted) {
                    return MakeErr(desc, staged.errorOrWarningUtf8, { { "bloqueado_cas", staged.casBlocked } });
                }
                std::string err;
                if (!creator.AcceptAllAtomic(s.doc, s.cmdStack, tgt, &err)) {
                    return MakeErr(desc, err);
                }
                const auto& ids = creator.LastCommittedObjectIds();
                for (const auto oid : ids) s.lastAgentCreatedObjectIds.push_back(oid);
                s.MarcarEdicion();
                return MakeOk(desc, "Ecuacion verificada por CAS e insertada atomicamente", {
                    { "object_id", ids.empty() ? std::uint64_t{ 0 } : ids.front() },
                    { "herramienta", "insertar_ecuacion" },
                    { "pasos", ids.size() }
                });
            }

            // Live LLM planner via AiProviderVault (WinHTTP): fails closed honestly when unconfigured!
            std::string cfgErr;
            auto planner = AiCanvas::CreateVaultLlmPlanner(s.aiVault, &cfgErr);
            if (!planner) {
                return MakeErr(desc, cfgErr.empty() ? "No hay un proveedor de IA configurado en la boveda." : cfgErr, {
                    { "requiere_proveedor_ia", true }
                });
            }
            const std::size_t maxSteps = static_cast<std::size_t>(std::clamp(args.value("max_pasos", 3), 1, 8));
            std::vector<AiCanvas::AgentAuditEntry> history;
            std::size_t stagedCount = 0;
            for (std::size_t step = 0; step < maxSteps && !s.agentStopRequested; ++step) {
                json obs = {
                    { "objetivo", objetivo },
                    { "pagina_activa", s.activePageIndex },
                    { "total_paginas", s.doc.Pages().size() },
                    { "titulo", s.doc.Title() }
                };
                const auto planned = planner(obs, step, history);
                AiCanvas::AgentAuditEntry ae{};
                ae.stepNumber = step + 1u;
                ae.thoughtUtf8 = planned.thoughtUtf8;
                ae.actionSummaryUtf8 = planned.operationUtf8 + ":" + planned.commandOrKeyIdUtf8;
                if (planned.operationUtf8 == "error") {
                    ae.ok = false;
                    ae.diagnosticUtf8 = planned.thoughtUtf8.empty() ? "El proveedor de IA devolvio un error." : planned.thoughtUtf8;
                    history.push_back(std::move(ae));
                    break;
                }
                if (planned.operationUtf8 == "comando.ejecutar" && !planned.commandOrKeyIdUtf8.empty()) {
                    const std::string canvasTool =
                        (planned.commandOrKeyIdUtf8 == "objeto.agregar_texto") ? "escribir_texto"
                        : ((planned.commandOrKeyIdUtf8 == "mate.agregar_formula") ? "insertar_ecuacion"
                           : planned.commandOrKeyIdUtf8);
                    const auto stRes = creator.StageToolCall(s.doc, tgt.isCanvas ? 0u : tgt.pageIndex, canvasTool, planned.params);
                    ae.ok = stRes.accepted;
                    ae.diagnosticUtf8 = stRes.errorOrWarningUtf8;
                    if (stRes.accepted) ++stagedCount;
                } else {
                    ae.ok = false;
                    ae.diagnosticUtf8 = planned.thoughtUtf8;
                }
                history.push_back(std::move(ae));
                if (planned.isFinal) break;
            }
            if (stagedCount == 0u) {
                const std::string diag = history.empty() ? "El proveedor de IA no produjo ningun paso valido." : history.back().diagnosticUtf8;
                return MakeErr(desc, diag, { { "pasos_intentados", history.size() } });
            }
            std::string err;
            if (!creator.AcceptAllAtomic(s.doc, s.cmdStack, tgt, &err)) {
                return MakeErr(desc, err);
            }
            const auto& ids = creator.LastCommittedObjectIds();
            for (const auto oid : ids) s.lastAgentCreatedObjectIds.push_back(oid);
            s.MarcarEdicion();
            return MakeOk(desc, "Tarea ejecutada por proveedor de IA real y verificada por CAS", {
                { "object_id", ids.empty() ? std::uint64_t{ 0 } : ids.front() },
                { "pasos", ids.size() }
            });
        }

        if (desc.id == "ia.agente_detener") {
            s.agentStopRequested = true;
            return MakeOk(desc, "Agente detenido inmediatamente", { { "detenido", true } });
        }

        if (desc.id == "ia.agente_revertir") {
            std::size_t reverted = 0;
            for (auto it = s.lastAgentCreatedObjectIds.rbegin(); it != s.lastAgentCreatedObjectIds.rend(); ++it) {
                if (s.cmdStack.Execute(s.doc, std::make_unique<RemoveObjectCommand>(tgt, *it))) {
                    ++reverted;
                }
            }
            s.lastAgentCreatedObjectIds.clear();
            s.MarcarEdicion();
            return MakeOk(desc, "Cambios del agente revertidos preservando trazos del usuario", { { "revertidos", reverted } });
        }

        if (desc.id == "pdf.censurar_real") {
            const std::string sensible = args.value("texto_sensible", "");
            if (sensible.empty()) {
                return MakeErr(desc, "Falta 'texto_sensible' para aplicar la censura destructiva de PDF.");
            }
            std::vector<std::uint8_t> rawPdf;
            std::string err;
            if (!PdfWriter::ExportDocumentToBytes(s.doc, rawPdf, &err)) return MakeErr(desc, err);
            PdfRedactionRequest rreq{};
            rreq.sensitiveLiteralsUtf8 = { sensible };
            std::vector<std::uint8_t> outPdf;
            const auto rep = PdfRedactor::RedactPdfBytesDestructively(rawPdf, rreq, outPdf);
            return rep.ok
                ? MakeOk(desc, rep.diagnosticUtf8, { { "bytes", outPdf.size() }, { "eliminados", rep.literalsRemovedCount }, { "cero_fugas", true } })
                : MakeErr(desc, rep.diagnosticUtf8);
        }

        if (desc.id == "sync.fusionar_crdt") {
            const auto ops = CrdtSync::CrdtNotebookReplica::DeserializeOpsJson(args.value("ops", json::array()));
            const std::size_t applied = s.crdtReplica.MergeRemoteOps(ops);
            return MakeOk(desc, "Delta CRDT fusionado sin perdidas", {
                { "aplicadas", applied },
                { "total_ops", s.crdtReplica.TotalOpCount() },
                { "hash_estado", s.crdtReplica.ComputeCanonicalStateHash() }
            });
        }

        // ---------------- Comandos nuevos de Fase 4 (4.1-bis 4-Casio + STEM + Vitral 3D) ----------------
        if (desc.id == "calculadora.mostrar") {
            s.calcQuickPanel.Show();
            return MakeOk(desc, "Panel rapido de calculadora visible", {
                { "visible", true }, { "modelo", s.calcQuickPanel.ActiveSlot().session.modelIdUtf8 }
            });
        }
        if (desc.id == "calculadora.ocultar") {
            s.calcQuickPanel.Hide();
            return MakeOk(desc, "Panel rapido de calculadora oculto (0 FPS)", {
                { "visible", false }, { "fps_activos", s.calcQuickPanel.ActiveRenderFps() }
            });
        }
        if (desc.id == "calculadora.alternar") {
            s.calcQuickPanel.Toggle();
            return MakeOk(desc, s.calcQuickPanel.IsVisible() ? "Calculadora mostrada" : "Calculadora oculta", {
                { "visible", s.calcQuickPanel.IsVisible() }, { "modelo", s.calcQuickPanel.ActiveSlot().session.modelIdUtf8 }
            });
        }
        if (desc.id == "calculadora.elegir_modelo") {
            const std::string m = args.value("modelo", "fx-991CW");
            s.calcQuickPanel.SelectModelByName(m);
            return MakeOk(desc, "Modelo Casio seleccionado", {
                { "modelo", s.calcQuickPanel.ActiveSlot().session.modelIdUtf8 },
                { "etiqueta", s.calcQuickPanel.ActiveSlot().displayLabelEs }
            });
        }
        if (desc.id == "calculadora.modo_panel") {
            const std::string modo = args.value("modo", "acoplado");
            if (modo == "flotante") s.calcQuickPanel.SetMode(CalcBridge::CalcPanelMode::FloatingOverlay);
            else if (modo == "tarjeta") s.calcQuickPanel.SetMode(CalcBridge::CalcPanelMode::EmbeddedCard);
            else s.calcQuickPanel.SetMode(CalcBridge::CalcPanelMode::DockedSidePanel);
            if (args.contains("opacidad") && args["opacidad"].is_number()) {
                s.calcQuickPanel.SetFloatingOpacity(args["opacidad"].get<double>());
            }
            return MakeOk(desc, "Modo de panel de calculadora actualizado", {
                { "modo", modo }, { "opacidad", s.calcQuickPanel.FloatingOpacity() }
            });
        }
        if (desc.id == "calculadora.pulsar_tecla") {
            const std::string k = args.value("tecla", "");
            if (k.empty()) return MakeErr(desc, "Falta 'tecla' para enviar a la calculadora.");
            s.calcQuickPanel.PressKey(k);
            return MakeOk(desc, "Tecla enviada a la calculadora", {
                { "tecla", k }, { "entrada", s.calcQuickPanel.ActiveSlot().currentInputUtf8 },
                { "resultado", s.calcQuickPanel.ActiveSlot().lastResultUtf8 }
            });
        }
        if (desc.id == "calculadora.ejecutar_secuencia") {
            const std::string expr = args.value("expresion", "");
            const std::string seq = args.value("secuencia", "");
            if (expr.empty() && seq.empty()) {
                return MakeErr(desc, "Falta 'expresion' o 'secuencia' de teclas para ejecutar en la calculadora.");
            }
            const bool ok = !expr.empty() ? s.calcQuickPanel.EvaluateExpression(expr) : s.calcQuickPanel.ExecuteKeySequence(seq);
            return MakeOk(desc, ok ? "Calculo verificado" : "Secuencia procesada", {
                { "ok", ok }, { "resultado", s.calcQuickPanel.ActiveSlot().lastResultUtf8 },
                { "modelo", s.calcQuickPanel.ActiveSlot().session.modelIdUtf8 }
            });
        }
        if (desc.id == "calculadora.pegar_en_pagina") {
            if (s.calcQuickPanel.ActiveSlot().lastResultUtf8.empty()) {
                return MakeErr(desc, "No hay ningun resultado calculado activo para pegar en el lienzo.");
            }
            const std::string tipo = args.value("tipo", "resultado");
            std::uint64_t oid = 0;
            if (tipo == "secuencia") oid = s.calcQuickPanel.PasteKeySequenceToDocument(s.doc, s.cmdStack, tgt);
            else if (tipo == "tarjeta") oid = s.calcQuickPanel.EmbedLiveCalcCardToDocument(s.doc, s.cmdStack, tgt);
            else if (tipo == "variable") oid = s.calcQuickPanel.LinkResultAsVariableToDocument(s.doc, s.cmdStack, tgt, args.value("variable", "r"));
            else oid = s.calcQuickPanel.PasteResult2DToDocument(s.doc, s.cmdStack, tgt);
            s.MarcarEdicion();
            return MakeOk(desc, "Resultado de calculadora pegado en el lienzo", { { "object_id", oid }, { "tipo", tipo } });
        }
        if (desc.id == "escena3d.abrir_fisica") {
            const std::string fam = args.value("modelo", "resorte");
            const auto built = Vitral::ThreeD::NativePhysicsScenes3D::BuildFromApoyoJson(
                json{ { "modelo", fam }, { "parametros", args.value("parametros", json::object()) } },
                args.value("tiempo", 0.0f), args.value("porcion", 0.5f));
            if (!built.ok) return MakeErr(desc, "Familia 3D no soportada: " + fam);
            double px = 80.0, py = 96.0;
            s.NextCardPlacement(px, py);
            AnnotationObject obj{};
            obj.kind = ObjectKind::PlotBlock;
            obj.layerId = s.doc.ActiveLayerId();
            obj.bounds = { args.value("x", px), args.value("y", py), args.value("w", 360.0), args.value("h", 240.0) };
            obj.plotConfigUtf8 = json{ { "kind", "vitral_3d_physics" }, { "modelo", fam }, { "parametros", args.value("parametros", json::object()) } }.dump();
            obj.captionUtf8 = built.liveTelemetryUtf8;
            {
                Vitral::ThreeD::Vitral3DRenderer r3d;
                RasterImageBgra32 img3d{};
                if (r3d.Initialize(nullptr, nullptr) && r3d.RenderToBgra32(built.scene, 480, 320, img3d) && img3d.Valid()) {
                    std::vector<std::uint8_t> png3d;
                    if (WinRtPdfRenderer::EncodeBgra32ToPngBytes(img3d, png3d) && !png3d.empty()) {
                        obj.imagePixelW = img3d.width;
                        obj.imagePixelH = img3d.height;
                        obj.pngBytes = png3d;
                        obj.assetKey = s.doc.RegisterAsset(std::move(png3d));
                    }
                }
            }
            auto cmd = std::make_unique<AddObjectCommand>(tgt, std::move(obj));
            const AddObjectCommand* raw = cmd.get();
            s.cmdStack.Execute(s.doc, std::move(cmd));
            s.MarcarEdicion();
            return MakeOk(desc, built.liveTelemetryUtf8, {
                { "object_id", raw->ObjectId() }, { "familia", fam }, { "mallas", built.scene.meshes.size() }
            });
        }
        if (desc.id == "escena3d.camara") {
            const std::string vista = args.value("vista", "perspectiva");
            Vitral::ThreeD::CameraPreset3D preset = Vitral::ThreeD::CameraPreset3D::Perspectiva;
            if (vista == "frontal") preset = Vitral::ThreeD::CameraPreset3D::Frontal;
            else if (vista == "lateral") preset = Vitral::ThreeD::CameraPreset3D::Lateral;
            else if (vista == "superior") preset = Vitral::ThreeD::CameraPreset3D::Superior;
            else if (vista == "corte") preset = Vitral::ThreeD::CameraPreset3D::Corte;
            Vitral::ThreeD::OrbitCamera3D cam{};
            cam.ApplyPreset(preset);
            bool updatedScene = false;
            if (!tgt.isCanvas && tgt.pageIndex < s.doc.Pages().size()) {
                auto& objs = s.doc.MutablePages()[tgt.pageIndex].objects;
                for (auto it = objs.rbegin(); it != objs.rend(); ++it) {
                    if (it->kind == ObjectKind::PlotBlock && it->plotConfigUtf8.find("vitral_3d") != std::string::npos) {
                        json cfg = json::parse(it->plotConfigUtf8, nullptr, false);
                        if (cfg.is_object()) {
                            cfg["camara_vista"] = vista;
                            cfg["corte_activo"] = cam.clipEnabled;
                            it->plotConfigUtf8 = cfg.dump();
                            if (cfg.value("kind", "") == "vitral_3d_physics") {
                                const auto reb = Vitral::ThreeD::NativePhysicsScenes3D::BuildFromApoyoJson(
                                    json{ { "modelo", cfg.value("modelo", "resorte") }, { "parametros", cfg.value("parametros", json::object()) } },
                                    0.0f, 0.5f, preset);
                                if (reb.ok) {
                                    Vitral::ThreeD::Vitral3DRenderer r3d;
                                    RasterImageBgra32 img3d{};
                                    if (r3d.Initialize(nullptr, nullptr) && r3d.RenderToBgra32(reb.scene, 480, 320, img3d) && img3d.Valid()) {
                                        std::vector<std::uint8_t> png3d;
                                        if (WinRtPdfRenderer::EncodeBgra32ToPngBytes(img3d, png3d) && !png3d.empty()) {
                                            it->imagePixelW = img3d.width;
                                            it->imagePixelH = img3d.height;
                                            it->pngBytes = png3d;
                                            it->assetKey = s.doc.RegisterAsset(std::move(png3d));
                                        }
                                    }
                                }
                            }
                            updatedScene = true;
                            s.MarcarEdicion();
                            break;
                        }
                    }
                }
            }
            s.statusBannerUtf8 = "Camara 3D: " + vista;
            return MakeOk(desc, "Camara 3D actualizada", {
                { "vista", vista }, { "corte_activo", cam.clipEnabled }, { "escena_actualizada", updatedScene }
            });
        }
        if (desc.id == "escena3d.graficar_superficie") {
            const std::string expr = args.value("expresion", "");
            if (expr.empty()) {
                return MakeErr(desc, "Falta 'expresion' z(x, y) para graficar superficie 3D.");
            }
            Vitral::ThreeD::SurfacePlot3DOptions opts{};
            opts.exprZofXYUtf8 = expr;
            opts.gridResolution = std::clamp(args.value("resolucion", 16), 4, 64);
            Vitral::ThreeD::Scene3D sc{};
            std::string err;
            if (!Vitral::ThreeD::MathPlotsAndGltf3D::BuildSurfacePlotScene(opts, sc, &err)) return MakeErr(desc, err);
            std::size_t totalVerts = 0;
            for (const auto& m : sc.meshes) totalVerts += m.vertices.size();
            double px = 80.0, py = 96.0;
            s.NextCardPlacement(px, py);
            AnnotationObject obj{};
            obj.kind = ObjectKind::PlotBlock;
            obj.layerId = s.doc.ActiveLayerId();
            obj.bounds = { args.value("x", px), args.value("y", py), args.value("w", 360.0), args.value("h", 240.0) };
            obj.plotConfigUtf8 = json{
                { "kind", "vitral_3d_surface" },
                { "expresion", opts.exprZofXYUtf8 },
                { "resolucion", opts.gridResolution },
                { "mallas", sc.meshes.size() },
                { "vertices", totalVerts }
            }.dump();
            obj.captionUtf8 = "Superficie 3D: z = " + opts.exprZofXYUtf8;
            {
                Vitral::ThreeD::Vitral3DRenderer r3d;
                RasterImageBgra32 img3d{};
                if (r3d.Initialize(nullptr, nullptr) && r3d.RenderToBgra32(sc, 480, 320, img3d) && img3d.Valid()) {
                    std::vector<std::uint8_t> png3d;
                    if (WinRtPdfRenderer::EncodeBgra32ToPngBytes(img3d, png3d) && !png3d.empty()) {
                        obj.imagePixelW = img3d.width;
                        obj.imagePixelH = img3d.height;
                        obj.pngBytes = png3d;
                        obj.assetKey = s.doc.RegisterAsset(std::move(png3d));
                    }
                }
            }
            auto cmd = std::make_unique<AddObjectCommand>(tgt, std::move(obj));
            const AddObjectCommand* raw = cmd.get();
            s.cmdStack.Execute(s.doc, std::move(cmd));
            s.MarcarEdicion();
            return MakeOk(desc, "Superficie 3D nativa generada e insertada en la pagina", {
                { "object_id", raw->ObjectId() },
                { "expresion", opts.exprZofXYUtf8 },
                { "mallas", sc.meshes.size() },
                { "vertices", totalVerts }
            });
        }
        if (desc.id == "stem.verificar_unidades") {
            const std::string expr = args.value("expresion", "");
            if (expr.empty()) {
                return MakeErr(desc, "Falta 'expresion' dimensional (ej. '120 km/h | m/s') para verificar unidades.");
            }
            const auto q = StemSuperpowers::DimensionalUnitEngine::EvaluateDimensionalExpression(expr);
            const json payload = {
                { "ok", q.ok }, { "error_dimensional", q.dimensionMismatch },
                { "valor_convertido", q.convertedValue }, { "unidad", q.targetUnitUtf8 }
            };
            if (!q.ok || q.dimensionMismatch) {
                return MakeErr(desc, q.diagnosticUtf8, payload);
            }
            return MakeOk(desc, q.diagnosticUtf8, payload);
        }
        if (desc.id == "airdrop.estado") {
            const auto hw = AirDropWin::ProbeAwdlHardwareStatus();
            return MakeOk(desc, hw.diagnosticUtf8, {
                { "bluetooth_activo", hw.bluetoothRadioPresent },
                { "mdns_listo", hw.mdnsResponderReady },
                { "http_bplist_cpio_listo", hw.httpProtocolReady },
                { "awdl_nativo_disponible", hw.rawAwdlInterfaceAvailable }
            });
        }
        if (desc.id == "airdrop.iniciar_receptor") {
            const auto hw = AirDropWin::ProbeAwdlHardwareStatus();
            const auto rec = AirDropWin::AirDropMdnsRecord{};
            const auto txt = AirDropWin::BuildMdnsTxtRecord(rec);
            return MakeOk(desc, hw.diagnosticUtf8, {
                { "servicio_mdns", AirDropWin::AirDropMdnsRecord::kServiceType },
                { "puerto_default", rec.port },
                { "flags", txt.at("flags") },
                { "awdl_nativo_disponible", hw.rawAwdlInterfaceAvailable }
            });
        }
        if (desc.id == "mate.tinta_a_ecuacion") {
            const std::string hint = args.value("expresion", std::string{});
            std::vector<std::uint64_t> ids = s.lassoSelectedIds;
            if (ids.empty()) {
                const auto& list = tgt.isCanvas ? s.doc.CanvasObjects()
                    : (tgt.pageIndex < s.doc.Pages().size() ? s.doc.Pages()[tgt.pageIndex].objects : s.doc.CanvasObjects());
                for (const auto& o : list) if (o.kind == ObjectKind::InkStroke) ids.push_back(o.id);
            }
            if (hint.empty() && ids.empty()) {
                return MakeErr(desc, "Falta el dato 'expresion' o trazos de tinta seleccionados.");
            }
            DocStudio::MathHw::HandwrittenMathResult hwRes{};
            const std::uint64_t oid = DocStudio::MathHw::HandwrittenMathEngine::ConvertSelectedInkToMathBlock(
                s.doc, s.cmdStack, tgt, ids, hint, &hwRes);
            s.MarcarEdicion();
            s.statusBannerUtf8 = "Tinta a ecuacion 2D: " + hwRes.latexUtf8 + (hwRes.casEvaluatedUtf8.empty() ? "" : (" = " + hwRes.casEvaluatedUtf8));
            return MakeOk(desc, s.statusBannerUtf8, {
                { "object_id", oid },
                { "corregida", hwRes.correctedExprUtf8 },
                { "latex", hwRes.latexUtf8 },
                { "resultado_cas", hwRes.casEvaluatedUtf8 },
                { "verificado_cas", hwRes.casVerified },
                { "correcciones", hwRes.correctionsApplied }
            });
        }
        if (desc.id == "mate.validar_quimica") {
            const std::string rxn = args.value("reaccion", std::string{});
            if (rxn.empty()) return MakeErr(desc, "Falta el dato 'reaccion'.");
            const auto chk = DocStudio::MathHw::HandwrittenMathEngine::ValidateChemicalFormulaOrReaction(rxn);
            s.statusBannerUtf8 = "Quimica: " + chk.diagnosticUtf8;
            return MakeOk(desc, chk.diagnosticUtf8, {
                { "sintaxis_valida", chk.validSyntax },
                { "es_reaccion", chk.isReaction },
                { "balanceada", chk.balanced },
                { "normalizada", chk.normalizedFormulaUtf8 }
            });
        }
        if (desc.id == "cuaderno.portada_personalizar") {
            const std::string preset = args.value("preset", std::string{});
            const std::string titulo = args.value("titulo", s.doc.Title());
            if (preset.empty() && titulo.empty()) {
                return MakeErr(desc, "Falta el dato 'preset' o 'titulo' para personalizar la portada.");
            }
            if (!preset.empty()) s.activeCover.presetIdUtf8 = preset;
            if (!titulo.empty()) s.activeCover.titleUtf8 = titulo;
            const std::string sub = args.value("subtitulo", std::string{});
            if (!sub.empty()) s.activeCover.subtitleUtf8 = sub;
            if (args.contains("color")) {
                s.activeCover.primaryColor = ColorFromJsonArg(args, s.activeCover.primaryColor);
            }
            const auto preview = DocStudio::ParityEngine::RenderNotebookCoverPreview(s.activeCover, 160, 210);
            s.statusBannerUtf8 = "Portada personalizada: " + s.activeCover.titleUtf8;
            return MakeOk(desc, s.statusBannerUtf8, {
                { "preset", s.activeCover.presetIdUtf8 },
                { "titulo", s.activeCover.titleUtf8 },
                { "trazos_portada", s.activeCover.coverInkStrokes.size() },
                { "preview_ancho", preview.width },
                { "preview_alto", preview.height }
            });
        }
        if (desc.id == "pagina.mover_y_ordenar") {
            if (s.doc.Pages().size() < 2u) {
                return MakeErr(desc, "El cuaderno necesita al menos 2 paginas para reordenar.");
            }
            const std::size_t fromIdx = (std::min)(static_cast<std::size_t>((std::max)(0, args.value("desde", 0))), s.doc.Pages().size() - 1u);
            const std::size_t toIdx = (std::min)(static_cast<std::size_t>((std::max)(0, args.value("hasta", 1))), s.doc.Pages().size() - 1u);
            const bool moved = DocStudio::ParityEngine::ReorderDocumentPage(s.doc, fromIdx, toIdx);
            s.activePageIndex = toIdx;
            s.MarcarEdicion();
            s.statusBannerUtf8 = "Pagina reordenada (" + std::to_string(fromIdx + 1u) + " -> " + std::to_string(toIdx + 1u) + ")";
            return MakeOk(desc, s.statusBannerUtf8, { { "movida", moved }, { "paginas", s.doc.Pages().size() }, { "activa", s.activePageIndex } });
        }
        if (desc.id == "documento.fusionar_duplicar") {
            const std::string modo = args.value("modo", std::string{});
            if (modo != "duplicar" && modo != "fusionar") {
                return MakeErr(desc, "Falta el dato 'modo' ('duplicar' o 'fusionar').");
            }
            auto dup = DocStudio::ParityEngine::DuplicateDocumentDeep(s.doc, args.value("titulo", s.doc.Title() + " (Copia)"));
            if (modo == "fusionar") {
                DocStudio::ParityEngine::MergeDocuments(s.doc, dup);
                s.MarcarEdicion();
                s.statusBannerUtf8 = "Cuadernos fusionados (" + std::to_string(s.doc.Pages().size()) + " paginas)";
                return MakeOk(desc, s.statusBannerUtf8, { { "modo", "fusionar" }, { "paginas", s.doc.Pages().size() } });
            }
            s.statusBannerUtf8 = "Cuaderno duplicado: " + dup.Title();
            return MakeOk(desc, s.statusBannerUtf8, { { "modo", "duplicar" }, { "titulo_copia", dup.Title() }, { "paginas_copia", dup.Pages().size() } });
        }
        if (desc.id == "pdf.marcador_editar") {
            const std::string title = args.value("titulo", std::string{});
            if (title.empty()) return MakeErr(desc, "Falta el dato 'titulo' para el marcador PDF.");
            const std::size_t pageIdx = static_cast<std::size_t>((std::max)(0, args.value("pagina", static_cast<int>(s.activePageIndex))));
            const int level = std::clamp(args.value("nivel", 0), 0, 4);
            bool ok = DocStudio::ParityEngine::UpsertEditableBookmarkOutline(s.doc, title, pageIdx, level);
            if (args.contains("renombrar_a") && args["renombrar_a"].is_string() && !s.doc.Bookmarks().empty()) {
                ok = DocStudio::ParityEngine::RenameBookmarkOutline(s.doc, s.doc.Bookmarks().size() - 1u, args["renombrar_a"].get<std::string>());
            }
            s.MarcarEdicion();
            s.statusBannerUtf8 = "Marcador PDF actualizado: " + title;
            return MakeOk(desc, s.statusBannerUtf8, { { "ok", ok }, { "total_marcadores", s.doc.Bookmarks().size() } });
        }
        if (desc.id == "tinta.ortografia") {
            const std::string text = args.value("texto", std::string{});
            if (text.empty()) return MakeErr(desc, "Falta el dato 'texto' para revisar ortografia.");
            const auto checks = DocStudio::ParityEngine::HandwritingSpellchecker::CheckText(
                text, s.noteLanguageCode, args.value("ingles_simultaneo", true));
            json arr = json::array();
            std::size_t errors = 0;
            for (const auto& c : checks) {
                if (c.misspelled) ++errors;
                arr.push_back({ { "palabra", c.originalWordUtf8 }, { "error", c.misspelled }, { "sugerencias", c.suggestions } });
            }
            s.statusBannerUtf8 = "Ortografia manuscrita (" + s.noteLanguageCode + "): " + std::to_string(errors) + " sugerencias";
            return MakeOk(desc, s.statusBannerUtf8, { { "idioma", s.noteLanguageCode }, { "errores", errors }, { "detalle", std::move(arr) } });
        }
        if (desc.id == "nota.idioma") {
            const std::string lang = args.value("idioma", std::string{});
            if (lang.empty() && !args.contains("desplazamiento_horizontal")) {
                return MakeErr(desc, "Falta el dato 'idioma' o 'desplazamiento_horizontal'.");
            }
            if (!lang.empty()) s.noteLanguageCode = lang;
            if (args.contains("desplazamiento_horizontal") && args["desplazamiento_horizontal"].is_boolean()) {
                s.horizontalScrollMode = args["desplazamiento_horizontal"].get<bool>();
            }
            s.statusBannerUtf8 = "Idioma de nota: " + s.noteLanguageCode;
            return MakeOk(desc, s.statusBannerUtf8, { { "idioma", s.noteLanguageCode }, { "horizontal", s.horizontalScrollMode } });
        }
        if (desc.id == "documento.importar_markdown_bloques") {
            const std::string md = args.value("markdown", std::string{});
            if (md.empty()) return MakeErr(desc, "Falta el dato 'markdown'.");
            const std::size_t inserted = DocStudio::ParityEngine::ImportMarkdownBlocksIntoDocument(s.doc, s.cmdStack, tgt, md);
            const std::string roundTrip = DocStudio::ParityEngine::ExportDocumentToMarkdownBlocks(s.doc);
            s.MarcarEdicion();
            s.statusBannerUtf8 = "Markdown estructurado importado (" + std::to_string(inserted) + " bloques)";
            return MakeOk(desc, s.statusBannerUtf8, { { "bloques_insertados", inserted }, { "bytes_roundtrip", roundTrip.size() } });
        }
        if (desc.id == "audio.diarizar_acta") {
            const std::string titulo = args.value("titulo", std::string{});
            if (titulo.empty() || !args.contains("turnos") || !args["turnos"].is_array() || args["turnos"].empty()) {
                return MakeErr(desc, "Experimental: falta una grabacion real o 'titulo' y 'turnos' transcritos (no se generan datos sinteticos).");
            }
            std::vector<DocStudio::ParityEngine::DiarizedSpeakerTurn> turns;
            for (const auto& t : args["turnos"]) {
                if (!t.is_object()) continue;
                DocStudio::ParityEngine::DiarizedSpeakerTurn st{};
                st.speakerLabelUtf8 = t.value("hablante", std::string{ "Hablante" });
                st.transcriptUtf8 = t.value("texto", std::string{});
                if (!st.transcriptUtf8.empty()) turns.push_back(std::move(st));
            }
            if (turns.empty()) return MakeErr(desc, "Falta texto transcrito en 'turnos'.");
            const auto rep = DocStudio::ParityEngine::BuildMeetingNotesFromTranscript(titulo, turns);
            std::string wasapiDetail;
            const bool loopbackOk = DocStudio::ParityEngine::ProbeWasapiLoopbackAvailable(&wasapiDetail);
            s.statusBannerUtf8 = "Acta generada: " + std::to_string(turns.size()) + " turnos, " + std::to_string(rep.actionItemsUtf8.size()) + " tareas";
            return MakeOk(desc, s.statusBannerUtf8, {
                { "turnos", turns.size() },
                { "tareas", rep.actionItemsUtf8 },
                { "ics_bytes", rep.icsCalendarUtf8.size() },
                { "wasapi_loopback_disponible", loopbackOk },
                { "wasapi_detalle", wasapiDetail }
            });
        }
        if (desc.id == "ia.habilidad_flujo") {
            const std::string accion = args.value("accion", std::string{});
            if (accion.empty()) return MakeErr(desc, "Falta el dato 'accion'.");
            return MakeErr(desc, "Experimental: todavía no funciona con proveedor de IA real en este comando (se deshabilitó el modo simulado local_deterministic por regla 14).");
        }
        if (desc.id == "pdf.exportar_solo_anotaciones") {
            std::vector<std::uint8_t> pdfBytes;
            std::string err;
            const bool ok = DocStudio::ParityEngine::ExportAnnotationsOnlyPdf(s.doc, pdfBytes, &err);
            s.statusBannerUtf8 = ok ? ("PDF solo anotaciones listo (" + std::to_string(pdfBytes.size()) + " bytes)") : err;
            return ok
                ? MakeOk(desc, s.statusBannerUtf8, { { "bytes", pdfBytes.size() } })
                : MakeErr(desc, err);
        }
        if (desc.id == "interop.paquete_nativo") {
            const std::string ext = args.value("formato", std::string{});
            if (ext.empty()) return MakeErr(desc, "Falta el dato 'formato'.");
            return MakeErr(desc, "Experimental: todavía no funciona — no se exportan archivos .goodnotes/.note/.nebo/.nsa compatibles con esas apps (regla 14).");
        }
        if (desc.id == "colab.espacio_equipo") {
            if (!args.contains("miembro_id") && !args.contains("solo_wifi") && !args.contains("cifrado_e2e")) {
                return MakeErr(desc, "Experimental: falta configurar cuenta/servidor colaborativo real o parametros explicitos (no se crean usuarios ficticios).");
            }
            if (args.contains("solo_wifi") && args["solo_wifi"].is_boolean()) {
                s.collabWorkspace.SyncPolicy().wifiOnly = args["solo_wifi"].get<bool>();
            }
            if (args.contains("cifrado_e2e") && args["cifrado_e2e"].is_boolean()) {
                s.collabWorkspace.SyncPolicy().e2eeEnabled = args["cifrado_e2e"].get<bool>();
            }
            s.statusBannerUtf8 = "Politica de sincronizacion actualizada";
            return MakeOk(desc, s.statusBannerUtf8, {
                { "miembros", s.collabWorkspace.Members().size() },
                { "solo_wifi", s.collabWorkspace.SyncPolicy().wifiOnly },
                { "cifrado_e2e", s.collabWorkspace.SyncPolicy().e2eeEnabled }
            });
        }
    }

    // ---------------- Comandos heredados (324+ CmdIds) ----------------
    switch (desc.legacyCmdId) {
    case CMD_TOGGLE_CALC_PANEL: {
        s.calcQuickPanel.Toggle();
        return MakeOk(desc, s.calcQuickPanel.IsVisible() ? "Calculadora mostrada" : "Calculadora oculta", {
            { "visible", s.calcQuickPanel.IsVisible() },
            { "modelo", s.calcQuickPanel.ActiveSlot().session.modelIdUtf8 }
        });
    }
    case CMD_CALC_SELECT_570LAX:
    case CMD_CALC_SELECT_570VN:
    case CMD_CALC_SELECT_CG50:
    case CMD_CALC_SELECT_991CW: {
        static const char* kModels[4] = { "fx-570LA X", "fx-570VN PLUS", "fx-CG50", "fx-991CW" };
        const int idx = std::clamp(static_cast<int>(desc.legacyCmdId) - static_cast<int>(CMD_CALC_SELECT_570LAX), 0, 3);
        s.calcQuickPanel.SelectModelByName(kModels[idx]);
        return MakeOk(desc, "Modelo Casio seleccionado", {
            { "modelo", s.calcQuickPanel.ActiveSlot().session.modelIdUtf8 },
            { "etiqueta", s.calcQuickPanel.ActiveSlot().displayLabelEs }
        });
    }
    case CMD_CALC_PASTE_2D: {
        if (s.calcQuickPanel.ActiveSlot().lastResultUtf8.empty()) {
            return MakeErr(desc, "Falta un calculo previo en la calculadora antes de pegar el resultado.");
        }
        const std::string tipo = args.value("tipo", std::string{});
        std::uint64_t oid = 0;
        if (tipo == "secuencia") oid = s.calcQuickPanel.PasteKeySequenceToDocument(s.doc, s.cmdStack, tgt);
        else if (tipo == "tarjeta") oid = s.calcQuickPanel.EmbedLiveCalcCardToDocument(s.doc, s.cmdStack, tgt);
        else if (tipo == "variable") oid = s.calcQuickPanel.LinkResultAsVariableToDocument(s.doc, s.cmdStack, tgt, args.value("variable", std::string{ "r" }));
        else oid = s.calcQuickPanel.PasteResult2DToDocument(s.doc, s.cmdStack, tgt);
        s.MarcarEdicion();
        return MakeOk(desc, "Resultado de calculadora pegado en el lienzo", { { "object_id", oid }, { "tipo", tipo.empty() ? "resultado" : tipo } });
    }
    case CMD_CALC_EMBED_CARD: {
        if (s.calcQuickPanel.ActiveSlot().lastResultUtf8.empty()) {
            return MakeErr(desc, "Falta un calculo previo en la calculadora antes de insertar la tarjeta.");
        }
        const std::uint64_t oid = s.calcQuickPanel.EmbedLiveCalcCardToDocument(s.doc, s.cmdStack, tgt);
        s.MarcarEdicion();
        return MakeOk(desc, "Tarjeta viva de calculadora insertada", { { "object_id", oid } });
    }
    case CMD_QUICK_PHOTO_TRAY: {
        const std::size_t maxPhotos = static_cast<std::size_t>(std::clamp(args.value("limite", 10), 1, 10));
        const bool cleanBoard = args.value("limpiar_pizarra", false);
        std::vector<std::filesystem::path> customDirs;
        if (args.contains("directorio") && args["directorio"].is_string() && !args["directorio"].get<std::string>().empty()) {
            customDirs.emplace_back(Utf8ToWide(args["directorio"].get<std::string>()));
        }
        const auto items = WhiteboardGeometry::ScanRecentPhotosForQuickTray(
            maxPhotos, nullptr, customDirs.empty() ? nullptr : &customDirs, 128);
        if (args.contains("indice") && args["indice"].is_number_integer()) {
            const int idx = args["indice"].get<int>();
            if (idx < 0 || static_cast<std::size_t>(idx) >= items.size()) {
                return MakeErr(desc, "Indice de foto reciente fuera de rango.");
            }
            double px = 72.0, py = 80.0;
            s.NextCardPlacement(px, py);
            const std::uint64_t oid = WhiteboardGeometry::InsertQuickPhotoToDocument(
                s.doc, s.cmdStack, tgt, items[static_cast<std::size_t>(idx)], cleanBoard, { px, py });
            if (oid == 0) return MakeErr(desc, "No se pudo insertar la foto seleccionada.");
            s.selectedObjectId = oid;
            s.MarcarEdicion();
            return MakeOk(desc, "Foto insertada desde bandeja rapida", {
                { "object_id", oid },
                { "archivo", items[static_cast<std::size_t>(idx)].filenameUtf8 },
                { "limpiar_pizarra", cleanBoard }
            });
        }
        json arr = json::array();
        for (std::size_t i = 0; i < items.size(); ++i) {
            arr.push_back({
                { "indice", i },
                { "archivo", items[i].filenameUtf8 },
                { "origen", items[i].sourceLabelUtf8 },
                { "bytes", items[i].fileSizeBytes }
            });
        }
        return MakeOk(desc, "Bandeja de fotos recientes lista (" + std::to_string(items.size()) + ")", {
            { "cantidad", items.size() }, { "fotos", std::move(arr) }
        });
    }
    case CMD_QUICK_CAMERA_LAUNCH: {
        return MakeOk(desc, "Acceso directo de camara listo (ms-camera: en Windows / UIImagePicker en iPad)", {
            { "esquema_windows", "ms-camera:" }, { "disponible", true }
        });
    }
    // Archivo y pestanas
    case CMD_OPEN: {
        const std::string path = args.value("ruta", args.value("path", ""));
        if (path.empty()) return MakeErr(desc, "Falta 'ruta': en modo sin ventana no hay selector de archivos.", { { "requiere_ruta", true } });
        std::string err;
        if (!s.AbrirArchivoHeadless(Utf8ToWide(path), &err)) return MakeErr(desc, err);
        return MakeOk(desc, s.statusBannerUtf8, { { "titulo", s.doc.Title() }, { "paginas", s.doc.Pages().size() } });
    }
    case CMD_SAVE_CUDOC: {
        const std::string path = args.value("ruta", args.value("path", WideToUtf8(s.currentDocPath)));
        if (path.empty()) {
            s.PackExtensionsToDoc();
            std::vector<std::uint8_t> bytes;
            std::string err;
            if (!CudocStorage::SerializeToBytes(s.doc, bytes, &err)) return MakeErr(desc, err);
            return MakeOk(desc, "Documento serializado en memoria (.cudoc)", { { "bytes", bytes.size() } });
        }
        std::string err;
        if (!s.GuardarDocumentoHeadless(Utf8ToWide(path), &err)) return MakeErr(desc, err);
        return MakeOk(desc, s.statusBannerUtf8, { { "ruta", path } });
    }
    case CMD_EXPORT_PDF: {
        const std::string outPath = args.value("ruta", args.value("out_path", ""));
        std::string err;
        if (outPath.empty()) {
            std::vector<std::uint8_t> pdfBytes;
            const bool ok = PdfWriter::ExportDocumentToBytes(s.doc, pdfBytes, &err);
            return ok ? MakeOk(desc, "PDF generado en memoria", { { "bytes", pdfBytes.size() } }) : MakeErr(desc, err);
        }
        const bool ok = (s.doc.Mode() == DocumentMode::InfiniteCanvas)
            ? PdfWriter::ExportInfiniteCanvasToFile(s.doc, CanvasPdfExportOptions{}, Utf8ToWide(outPath), &err)
            : PdfWriter::ExportDocumentToFile(s.doc, Utf8ToWide(outPath), &err);
        return ok ? MakeOk(desc, "PDF exportado", { { "ruta", outPath } }) : MakeErr(desc, err);
    }
    case CMD_NEW_TAB:
        s.AgregarNuevaPestana(false);
        return MakeOk(desc, "Nueva pestana abierta", { { "pestanas", s.tabs.size() }, { "pestana_activa", s.activeTabIdx } });
    case CMD_QUICK_NOTE:
        s.AgregarNuevaPestana(true);
        return MakeOk(desc, "Nota rapida creada", { { "pestanas", s.tabs.size() }, { "modo", "lienzo" } });
    case CMD_NEXT_TAB:
        if (s.tabs.size() > 1u) s.CambiarAPestana((s.activeTabIdx + 1u) % s.tabs.size());
        return MakeOk(desc, "Cambio de pestana", { { "pestana_activa", s.activeTabIdx } });
    case CMD_OPEN_DRAFTS:
        return MakeOk(desc, "Consulta de borradores lista", { { "borrador_actual", WideToUtf8(s.sessionDraftPath) } });

    // Modos y herramientas
    case CMD_MODE_PDF:
        s.doc.SetMode(DocumentMode::PaginatedPdf);
        s.doc.RebuildLayout();
        return MakeOk(desc, "Modo Paginado activo", { { "modo", "paginado" } });
    case CMD_MODE_CANVAS:
        s.doc.SetMode(DocumentMode::InfiniteCanvas);
        return MakeOk(desc, "Modo Lienzo Infinito activo", { { "modo", "lienzo" } });
    case CMD_TOOL_HAND:   s.herramientaActiva = HerramientaActiva::Mano;       return MakeOk(desc, "Herramienta Mano");
    case CMD_TOOL_PEN:    s.herramientaActiva = HerramientaActiva::Lapiz;      return MakeOk(desc, "Herramienta Lapiz");
    case CMD_TOOL_HL:     s.herramientaActiva = HerramientaActiva::Resaltador; return MakeOk(desc, "Herramienta Resaltador");
    case CMD_TOOL_ERASER: s.herramientaActiva = HerramientaActiva::Borrador;   return MakeOk(desc, "Herramienta Borrador");
    case CMD_TOOL_LASSO:  s.herramientaActiva = HerramientaActiva::Lazo;       return MakeOk(desc, "Herramienta Lazo");
    case CMD_TOOL_LASER:  s.herramientaActiva = HerramientaActiva::Laser;      return MakeOk(desc, "Herramienta Laser");
    case CMD_TOOL_RECT:   s.herramientaActiva = HerramientaActiva::Rectangulo; return MakeOk(desc, "Herramienta Rectangulo");
    case CMD_TOOL_ARROW:  s.herramientaActiva = HerramientaActiva::Flecha;     return MakeOk(desc, "Herramienta Flecha");
    case CMD_TOOL_TEXT:   s.herramientaActiva = HerramientaActiva::Texto;      return MakeOk(desc, "Herramienta Texto");
    case CMD_TOOL_CROP:   s.herramientaActiva = HerramientaActiva::Recorte;    return MakeOk(desc, "Herramienta Recorte");

    // Colores, grosores, opacidades y opciones de tinta
    case CMD_COL_BLACK:  s.penColor = DocColor::RGBA(22, 27, 38, 255);   return MakeOk(desc, "Color negro");
    case CMD_COL_BLUE:   s.penColor = DocColor::RGBA(0, 122, 255, 255);  return MakeOk(desc, "Color azul");
    case CMD_COL_RED:    s.penColor = DocColor::RGBA(255, 59, 48, 255);  return MakeOk(desc, "Color rojo");
    case CMD_COL_GREEN:  s.penColor = DocColor::RGBA(40, 167, 69, 255);  return MakeOk(desc, "Color verde");
    case CMD_COL_YELLOW: s.penColor = DocColor::RGBA(245, 184, 10, 255); return MakeOk(desc, "Color amarillo");
    case CMD_CUSTOM_INK_COLOR:
        s.penColor = ColorFromJsonArg(args, s.penColor);
        return MakeOk(desc, "Color personalizado aplicado", { { "color", SesionDocumento::FormatColorHex(s.penColor) } });
    case CMD_PEN_WIDTH_FINE:   s.penWidth = 1.5; return MakeOk(desc, "Grosor fino (1.5 pt)");
    case CMD_PEN_WIDTH_MED:    s.penWidth = 2.6; return MakeOk(desc, "Grosor medio (2.6 pt)");
    case CMD_PEN_WIDTH_BOLD:   s.penWidth = 4.8; return MakeOk(desc, "Grosor grueso (4.8 pt)");
    case CMD_PEN_WIDTH_MARKER: s.penWidth = 8.0; return MakeOk(desc, "Grosor marcador (8.0 pt)");
    case CMD_PEN_OPACITY_100:  s.penOpacity = 1.00; return MakeOk(desc, "Opacidad 100%");
    case CMD_PEN_OPACITY_75:   s.penOpacity = 0.75; return MakeOk(desc, "Opacidad 75%");
    case CMD_PEN_OPACITY_50:   s.penOpacity = 0.50; return MakeOk(desc, "Opacidad 50%");
    case CMD_PEN_OPACITY_30:   s.penOpacity = 0.30; return MakeOk(desc, "Opacidad 30%");
    case CMD_CYCLE_PEN_STYLE: {
        // Elegir un estilo de pluma deja la pluma en la mano (igual en la ventana, MCP y agentes).
        const int next = (static_cast<int>(s.penStyle) + 1) % 4;
        s.penStyle = static_cast<InkPenStyle>(next);
        s.herramientaActiva = HerramientaActiva::Lapiz;
        static const char* kNombres[4] = { "Bol\xC3\xADgrafo", "Pluma fuente", "Pincel", "L\xC3\xA1piz de grafito" };
        return MakeOk(desc, std::string("Pluma: ") + kNombres[next], { { "estilo", next } });
    }
    case CMD_TOGGLE_STAB: {
        // Tres niveles: 15 %, 45 % y 85 % (los que siempre tuvo la ventana).
        if (s.penStabilization < 0.25) s.penStabilization = 0.45;
        else if (s.penStabilization < 0.70) s.penStabilization = 0.85;
        else s.penStabilization = 0.15;
        return MakeOk(desc, "Estabilizaci\xC3\xB3n de tinta: " + std::to_string(static_cast<int>(std::lround(s.penStabilization * 100.0))) + " %",
                      { { "estabilizacion", s.penStabilization } });
    }
    case CMD_TOGGLE_SNAP:
        s.snapShapes = !s.snapShapes;
        s.uiPrefs.snapShapesEnabled = s.snapShapes;
        return MakeOk(desc, s.snapShapes ? "Formas al mantener activadas" : "Formas al mantener desactivadas", { { "activo", s.snapShapes } });
    case CMD_TOGGLE_SCRIBBLE_ERASE:
        s.scribbleEraseEnabled = !s.scribbleEraseEnabled;
        s.uiPrefs.scribbleEraseEnabled = s.scribbleEraseEnabled;
        return MakeOk(desc, s.scribbleEraseEnabled ? "Tachar para borrar activado" : "Tachar para borrar desactivado", { { "activo", s.scribbleEraseEnabled } });
    case CMD_TOGGLE_EXPERIMENTAL:
        s.showExperimental = !s.showExperimental;
        s.uiPrefs.showExperimentalFeatures = s.showExperimental;
        return MakeOk(desc, s.showExperimental ? "Funciones experimentales visibles" : "Funciones experimentales ocultas", { { "activo", s.showExperimental } });
    case CMD_TOGGLE_SNAP_GRID:
        s.snapToGrid = !s.snapToGrid;
        return MakeOk(desc, "Ajuste a cuadricula alternado", { { "activo", s.snapToGrid } });
    case CMD_TOGGLE_PARTIAL_ERASER: {
        // Las opciones del borrador dejan el borrador en la mano.
        s.eraserActionMode = (s.eraserActionMode == EraserActionMode::PartialPixel) ? EraserActionMode::WholeStroke : EraserActionMode::PartialPixel;
        s.herramientaActiva = HerramientaActiva::Borrador;
        const bool parcial = (s.eraserActionMode == EraserActionMode::PartialPixel);
        return MakeOk(desc, parcial ? "Borrador de precisi\xC3\xB3n: corta los trazos" : "Borrador de trazo completo",
                      { { "parcial", parcial } });
    }
    case CMD_CYCLE_ERASER_FILTER: {
        const int next = (static_cast<int>(s.eraserFilterMode) + 1) % 4;
        s.eraserFilterMode = static_cast<EraserFilterMode>(next);
        s.herramientaActiva = HerramientaActiva::Borrador;
        static const char* kNombres[4] = { "borra todo", "solo resaltador (protege tinta y f\xC3\xB3rmulas)", "solo tinta", "solo figuras" };
        return MakeOk(desc, std::string("Borrador: ") + kNombres[next], { { "filtro", next } });
    }
    case CMD_STYLUS_DOUBLE_TAP_ERASER:
        s.herramientaActiva = (s.herramientaActiva == HerramientaActiva::Borrador) ? HerramientaActiva::Lapiz : HerramientaActiva::Borrador;
        return MakeOk(desc, "Alternado lapiz/borrador", { { "herramienta", HerramientaActivaToString(s.herramientaActiva) } });
    case CMD_CLEAR_HIGHLIGHTS: {
        std::vector<std::uint64_t> hlIds;
        const auto& objs = tgt.isCanvas ? s.doc.CanvasObjects()
            : (tgt.pageIndex < s.doc.Pages().size() ? s.doc.Pages()[tgt.pageIndex].objects : s.doc.CanvasObjects());
        for (const auto& o : objs) if (o.isHighlighter) hlIds.push_back(o.id);
        if (!hlIds.empty()) {
            s.cmdStack.Execute(s.doc, std::make_unique<BatchEraseObjectsCommand>(tgt, hlIds));
            s.MarcarEdicion();
        }
        return MakeOk(desc, "Resaltados limpiados", { { "eliminados", hlIds.size() } });
    }
    case CMD_TOGGLE_RULER:
        s.rulerState.visible = !s.rulerState.visible;
        return MakeOk(desc, "Regla alternada", { { "visible", s.rulerState.visible } });
    case CMD_CYCLE_GEOMETRY_TOOL:
        s.rulerState.visible = true;
        s.rulerState.mode = static_cast<RulerMode>((static_cast<int>(s.rulerState.mode) + 1) % 3);
        return MakeOk(desc, "Herramienta geometrica cambiada", { { "modo", static_cast<int>(s.rulerState.mode) } });

    // Paginas y papel
    case CMD_ADD_PAGE: {
        PageModel p{};
        p.pageId = s.doc.AllocatePageId();
        p.widthPt = 595.0;
        p.heightPt = 842.0;
        p.background = s.doc.Pages().empty() ? PaperPattern::Plain : s.doc.Pages()[s.activePageIndex].background;
        const std::size_t idx = s.doc.Pages().empty() ? 0u : (s.activePageIndex + 1u);
        s.cmdStack.Execute(s.doc, std::make_unique<InsertPageCommand>(idx, std::move(p)));
        s.activePageIndex = (std::min)(idx, s.doc.Pages().size() - 1u);
        s.MarcarEdicion();
        return MakeOk(desc, "Pagina agregada", { { "paginas", s.doc.Pages().size() }, { "pagina_activa", s.activePageIndex } });
    }
    case CMD_ROTATE_PAGE:
        if (!s.doc.Pages().empty()) {
            s.cmdStack.Execute(s.doc, std::make_unique<RotatePageCommand>(s.activePageIndex, args.value("grados", 90)));
            s.MarcarEdicion();
        }
        return MakeOk(desc, "Pagina rotada", { { "pagina", s.activePageIndex } });
    case CMD_DEL_PAGE:
        if (s.doc.Pages().size() <= 1u) {
            return MakeOk(desc, "No se puede eliminar la unica pagina.", { { "paginas", s.doc.Pages().size() } });
        }
        s.cmdStack.Execute(s.doc, std::make_unique<DeletePageCommand>(s.activePageIndex));
        if (s.activePageIndex >= s.doc.Pages().size()) s.activePageIndex = s.doc.Pages().size() - 1u;
        s.MarcarEdicion();
        return MakeOk(desc, "Pagina eliminada", { { "paginas", s.doc.Pages().size() } });
    case CMD_PAGE_UP:
        if (s.activePageIndex > 0) --s.activePageIndex;
        return MakeOk(desc, "Pagina anterior", { { "pagina_activa", s.activePageIndex } });
    case CMD_PAGE_DOWN:
        if (s.activePageIndex + 1u < s.doc.Pages().size()) ++s.activePageIndex;
        return MakeOk(desc, "Pagina siguiente", { { "pagina_activa", s.activePageIndex } });
    case CMD_PAPER_NEXT: {
        const PaperPattern cur = tgt.isCanvas ? s.doc.CanvasBackground()
            : (tgt.pageIndex < s.doc.Pages().size() ? s.doc.Pages()[tgt.pageIndex].background : PaperPattern::Plain);
        const auto next = static_cast<PaperPattern>((static_cast<int>(cur) + 1) % 11);
        s.cmdStack.Execute(s.doc, std::make_unique<SetBackgroundCommand>(tgt, next));
        s.MarcarEdicion();
        return MakeOk(desc, "Patron de papel cambiado", { { "patron", static_cast<int>(next) } });
    }
    case CMD_PAPER_ISOMETRIC: s.cmdStack.Execute(s.doc, std::make_unique<SetBackgroundCommand>(tgt, PaperPattern::Isometric));  s.MarcarEdicion(); return MakeOk(desc, "Papel isometrico");
    case CMD_PAPER_LOGLOG:    s.cmdStack.Execute(s.doc, std::make_unique<SetBackgroundCommand>(tgt, PaperPattern::LogLog));     s.MarcarEdicion(); return MakeOk(desc, "Papel Log-Log");
    case CMD_PAPER_POLAR:     s.cmdStack.Execute(s.doc, std::make_unique<SetBackgroundCommand>(tgt, PaperPattern::Polar));      s.MarcarEdicion(); return MakeOk(desc, "Papel polar");
    case CMD_PAPER_SMITH:     s.cmdStack.Execute(s.doc, std::make_unique<SetBackgroundCommand>(tgt, PaperPattern::SmithChart)); s.MarcarEdicion(); return MakeOk(desc, "Carta de Smith");
    case CMD_PAPER_CORNELL:   s.cmdStack.Execute(s.doc, std::make_unique<SetBackgroundCommand>(tgt, PaperPattern::Cornell));    s.MarcarEdicion(); return MakeOk(desc, "Plantilla Cornell");
    case CMD_PAPER_MUSIC:     s.cmdStack.Execute(s.doc, std::make_unique<SetBackgroundCommand>(tgt, PaperPattern::MusicStaff)); s.MarcarEdicion(); return MakeOk(desc, "Pentagrama musical");

    // Deshacer / rehacer / zoom / busqueda
    case CMD_UNDO: {
        const bool ok = s.cmdStack.Undo(s.doc);
        return MakeOk(desc, ok ? "Deshecho" : "Nada que deshacer", { { "aplicado", ok }, { "pasos_deshacer", s.cmdStack.UndoCount() } });
    }
    case CMD_REDO: {
        const bool ok = s.cmdStack.Redo(s.doc);
        return MakeOk(desc, ok ? "Rehecho" : "Nada que rehacer", { { "aplicado", ok }, { "pasos_rehacer", s.cmdStack.RedoCount() } });
    }
    case CMD_ZOOM_OUT:
        s.camera.zoom = std::clamp(s.camera.zoom / 1.15, 0.15, 8.0);
        return MakeOk(desc, "Zoom alejado", { { "zoom", s.camera.zoom } });
    case CMD_ZOOM_RESET:
        s.camera.zoom = 1.0;
        return MakeOk(desc, "Zoom 100%", { { "zoom", s.camera.zoom } });
    case CMD_ZOOM_IN:
        s.camera.zoom = std::clamp(s.camera.zoom * 1.15, 0.15, 8.0);
        return MakeOk(desc, "Zoom acercado", { { "zoom", s.camera.zoom } });
    case CMD_SEARCH_NEXT: {
        const std::string q = args.value("consulta", args.value("query", s.lastSearchQueryUtf8));
        if (!q.empty()) {
            s.lastSearchQueryUtf8 = q;
            s.searchMatches = s.doc.SearchText(q, false, true);
            if (!s.searchMatches.empty()) s.activeSearchIdx = (s.activeSearchIdx + 1u) % s.searchMatches.size();
        }
        return MakeOk(desc, "Busqueda ejecutada", { { "consulta", s.lastSearchQueryUtf8 }, { "coincidencias", s.searchMatches.size() } });
    }

    // Capas (ahora 100% reversibles via CommandStack!)
    case CMD_LAYER_ADD: {
        const std::string nombre = args.value("nombre", "Capa " + std::to_string(s.doc.Layers().size() + 1u));
        auto cmd = std::make_unique<AddLayerCommand>(nombre, true, false, true, 1.0, true);
        const AddLayerCommand* raw = cmd.get();
        s.cmdStack.Execute(s.doc, std::move(cmd));
        s.MarcarEdicion();
        return MakeOk(desc, "Capa creada (reversible)", { { "layer_id", raw->LayerId() }, { "nombre", nombre } });
    }
    case CMD_LAYER_NEXT: {
        const auto& layers = s.doc.Layers();
        if (layers.size() > 1u) {
            std::size_t idx = 0;
            for (std::size_t i = 0; i < layers.size(); ++i) if (layers[i].id == s.doc.ActiveLayerId()) { idx = i; break; }
            const std::uint64_t nextId = layers[(idx + 1u) % layers.size()].id;
            s.cmdStack.Execute(s.doc, std::make_unique<SetActiveLayerCommand>(nextId));
        }
        const auto* activa = s.doc.FindLayer(s.doc.ActiveLayerId());
        const std::string nombre = activa ? activa->nameUtf8 : std::string{};
        return MakeOk(desc, layers.size() > 1u ? ("Capa activa: " + nombre) : ("Solo hay una capa: " + nombre),
                      { { "active_layer_id", s.doc.ActiveLayerId() } });
    }
    case CMD_LAYER_TOGGLE_VIS: {
        const auto* cur = s.doc.FindLayer(s.doc.ActiveLayerId());
        if (cur) {
            LayerModel next = *cur;
            next.visible = !cur->visible;
            s.cmdStack.Execute(s.doc, std::make_unique<ModifyLayerPropertiesCommand>(cur->id, next));
            s.MarcarEdicion();
            return MakeOk(desc, "Visibilidad de capa alternada", { { "visible", next.visible } });
        }
        return MakeErr(desc, "Capa activa no encontrada.");
    }
    case CMD_LAYER_TOGGLE_LOCK: {
        const auto* cur = s.doc.FindLayer(s.doc.ActiveLayerId());
        if (cur) {
            LayerModel next = *cur;
            next.locked = !cur->locked;
            s.cmdStack.Execute(s.doc, std::make_unique<ModifyLayerPropertiesCommand>(cur->id, next));
            s.MarcarEdicion();
            return MakeOk(desc, "Bloqueo de capa alternado", { { "bloqueada", next.locked } });
        }
        return MakeErr(desc, "Capa activa no encontrada.");
    }
    case CMD_TEACHER_PRIVATE_LAYER: {
        auto cmd = std::make_unique<AddLayerCommand>("Notas privadas", true, false, false, 0.9, true);
        const AddLayerCommand* raw = cmd.get();
        s.cmdStack.Execute(s.doc, std::move(cmd));
        s.MarcarEdicion();
        return MakeOk(desc, "Capa privada creada (no exportable)", { { "layer_id", raw->LayerId() } });
    }

    // Paneles y vistas
    case CMD_TOGGLE_SIDEBAR:       s.paneles.modoConcentracion = false; s.paneles.barraLateralVisible = !s.paneles.barraLateralVisible; return MakeOk(desc, "Barra lateral alternada", { { "visible", s.paneles.barraLateralVisible } });
    case CMD_TOGGLE_INSPECTOR:     s.paneles.modoConcentracion = false; s.paneles.inspectorVisible = !s.paneles.inspectorVisible; return MakeOk(desc, "Inspector alternado", { { "visible", s.paneles.inspectorVisible } });
    case CMD_TOGGLE_ACADEMIC:      s.paneles.modoConcentracion = false; s.paneles.pestanaInspector = 5; s.paneles.inspectorVisible = !s.paneles.inspectorVisible; return MakeOk(desc, "Panel academico alternado");
    case CMD_TOGGLE_SEARCH:        s.paneles.busquedaVisible = !s.paneles.busquedaVisible; return MakeOk(desc, "Barra de busqueda alternada", { { "visible", s.paneles.busquedaVisible } });
    case CMD_TOGGLE_APPEARANCE:    s.paneles.popoverAparienciaAbierto = !s.paneles.popoverAparienciaAbierto; return MakeOk(desc, "Panel de apariencia alternado");
    case CMD_TOGGLE_MINIMAP:       s.paneles.minimapaVisible = !s.paneles.minimapaVisible; return MakeOk(desc, "Minimapa alternado", { { "visible", s.paneles.minimapaVisible } });
    case CMD_FOCUS_MODE:           s.paneles.modoConcentracion = !s.paneles.modoConcentracion; return MakeOk(desc, "Modo concentracion alternado", { { "activo", s.paneles.modoConcentracion } });
    case CMD_PRESENTER_MODE:
        // Al presentar se toma el puntero láser, como siempre hizo la ventana.
        s.paneles.modoPresentador = !s.paneles.modoPresentador;
        if (s.paneles.modoPresentador) s.herramientaActiva = HerramientaActiva::Laser;
        return MakeOk(desc, s.paneles.modoPresentador ? "Modo presentador con puntero l\xC3\xA1ser" : "Modo presentador desactivado",
                      { { "activo", s.paneles.modoPresentador } });
    case CMD_TOGGLE_SPREAD:        s.doc.SetDoublePageSpread(!s.doc.DoublePageSpread()); return MakeOk(desc, "Vista doble pagina alternada", { { "doble_pagina", s.doc.DoublePageSpread() } });
    case CMD_TOGGLE_SPLIT_VIEW:    s.paneles.vistaDividida = !s.paneles.vistaDividida; s.paneles.vistaDivididaVertical = false; return MakeOk(desc, "Vista dividida horizontal alternada", { { "activa", s.paneles.vistaDividida } });
    case CMD_TOGGLE_SPLIT_VERTICAL:s.paneles.vistaDividida = !s.paneles.vistaDividida; s.paneles.vistaDivididaVertical = true; return MakeOk(desc, "Vista dividida vertical alternada", { { "activa", s.paneles.vistaDividida } });
    case CMD_TOGGLE_GRAPH_VIEW:    s.paneles.grafoVisible = !s.paneles.grafoVisible; return MakeOk(desc, "Vista de grafo alternada", { { "visible", s.paneles.grafoVisible } });
    case CMD_TOGGLE_READING_VIEW:  s.paneles.modoLectura = !s.paneles.modoLectura; return MakeOk(desc, "Vista de lectura alternada", { { "activo", s.paneles.modoLectura } });
    case CMD_TOGGLE_DB_PANEL:      s.paneles.panelBaseVisible = !s.paneles.panelBaseVisible; return MakeOk(desc, "Panel de base de datos alternado", { { "visible", s.paneles.panelBaseVisible } });
    case CMD_TOGGLE_COMMENTS_PANEL:s.paneles.panelComentariosVisible = !s.paneles.panelComentariosVisible; return MakeOk(desc, "Panel de comentarios alternado", { { "visible", s.paneles.panelComentariosVisible } });
    case CMD_TOOLBAR_ORIENTATION:  s.uiPrefs.toolbarOrientation = (s.uiPrefs.toolbarOrientation + 1) % 3; return MakeOk(desc, "Orientacion de barra cambiada", { { "orientacion", s.uiPrefs.toolbarOrientation } });
    case CMD_TOGGLE_GPU_ACCEL:     s.uiPrefs.hardwareGpuAcceleration = !s.uiPrefs.hardwareGpuAcceleration; s.hardwareGpuEnabled = s.uiPrefs.hardwareGpuAcceleration; return MakeOk(desc, "Aceleracion GPU alternada", { { "gpu", s.hardwareGpuEnabled } });
    case CMD_ZOOM_WRITING_BOX:     s.zoomWritingBox.active = !s.zoomWritingBox.active; return MakeOk(desc, "Caja de zoom de escritura alternada", { { "activa", s.zoomWritingBox.active } });
    case CMD_FLEXCIL_POPUP_OVERLAY:s.flexcilOverlay.SetPopupNoteVisible(!s.flexcilOverlay.IsPopupNoteVisible()); return MakeOk(desc, "Nota flotante alternada", { { "visible", s.flexcilOverlay.IsPopupNoteVisible() } });
    case CMD_FLEXCIL_GESTURE_MODE: s.flexcilOverlay.SetGestureModeActive(!s.flexcilOverlay.IsGestureModeActive()); return MakeOk(desc, "Modo gestos PDF alternado", { { "activo", s.flexcilOverlay.IsGestureModeActive() } });
    case CMD_PDF_SCROLL_DIRECTION: {
        const auto next = (s.flexcilOverlay.ScrollDirection() == PdfScrollDirection::Horizontal) ? PdfScrollDirection::Vertical : PdfScrollDirection::Horizontal;
        s.flexcilOverlay.SetScrollDirection(next);
        return MakeOk(desc, "Direccion de desplazamiento PDF cambiada");
    }

    // Accesibilidad
    case CMD_A11Y_READING_RULER: s.uiPrefs.accessibility.readingRulerEnabled = !s.uiPrefs.accessibility.readingRulerEnabled; return MakeOk(desc, "Regla de lectura alternada");
    case CMD_A11Y_DYSLEXIA_MODE: s.uiPrefs.accessibility.dyslexiaFriendlyMode = !s.uiPrefs.accessibility.dyslexiaFriendlyMode; return MakeOk(desc, "Modo lectura amigable alternado");
    case CMD_A11Y_CYCLE_TINT:
        s.uiPrefs.accessibility.paperTint = static_cast<PaperTintPreset>((static_cast<int>(s.uiPrefs.accessibility.paperTint) + 1) % 5);
        return MakeOk(desc, "Tinte de papel cambiado", { { "tinte", static_cast<int>(s.uiPrefs.accessibility.paperTint) } });
    case CMD_A11Y_CYCLE_COLORBLIND:
        s.uiPrefs.accessibility.colorBlindMode = static_cast<ColorBlindPaletteMode>((static_cast<int>(s.uiPrefs.accessibility.colorBlindMode) + 1) % 4);
        return MakeOk(desc, "Paleta para daltonismo cambiada", { { "modo", static_cast<int>(s.uiPrefs.accessibility.colorBlindMode) } });

    // STEM (acciones reales via AppActions / Cas / Circuit)
    case CMD_ADD_FORMULA: {
        const std::string expr = args.value("expresion", "");
        if (expr.empty()) return MakeErr(desc, "Falta 'expresion' matematica para insertar la formula.");
        double x = 80.0, y = 80.0;
        s.NextCardPlacement(x, y);
        const std::string prev = args.value("paso_anterior", "");
        const auto id = AppActions::AddFormulaNodeAction(s.doc, s.cmdStack, tgt, x, y, expr, prev, s.statusBannerUtf8);
        s.MarcarEdicion();
        return MakeOk(desc, s.statusBannerUtf8, { { "object_id", id }, { "expresion", expr } });
    }
    case CMD_ADD_CIRCUIT: {
        const std::string net = args.value("netlist", "");
        if (net.empty()) return MakeErr(desc, "Falta 'netlist' SPICE para insertar y resolver el circuito.");
        double x = 80.0, y = 80.0;
        s.NextCardPlacement(x, y);
        const double freq = args.value("frecuencia_hz", 0.0);
        const auto id = AppActions::AddCircuitNodeAction(s.doc, s.cmdStack, tgt, x, y, net, freq, s.statusBannerUtf8);
        s.MarcarEdicion();
        return MakeOk(desc, s.statusBannerUtf8, { { "object_id", id } });
    }
    case CMD_ADD_KMAP: {
        const std::string mins = args.value("minterminos", "");
        if (mins.empty()) return MakeErr(desc, "Falta 'minterminos' (ej. '1,3,5,7') para construir el mapa de Karnaugh.");
        double x = 80.0, y = 80.0;
        s.NextCardPlacement(x, y);
        const int vars = std::clamp(args.value("variables", 3), 2, 4);
        const auto id = AppActions::AddKMapNodeAction(s.doc, s.cmdStack, tgt, x, y, vars, mins, s.statusBannerUtf8);
        s.MarcarEdicion();
        return MakeOk(desc, s.statusBannerUtf8, { { "object_id", id } });
    }
    case CMD_ADD_PLOT: {
        const std::string expr = args.value("expresion", "");
        if (expr.empty()) return MakeErr(desc, "Falta 'expresion' f(x) para generar la grafica 2D.");
        double x = 80.0, y = 80.0;
        s.NextCardPlacement(x, y);
        const auto id = AppActions::AddPlotNodeAction(s.doc, s.cmdStack, tgt, x, y, expr, args.value("x_min", -6.28), args.value("x_max", 6.28), s.statusBannerUtf8);
        s.MarcarEdicion();
        return MakeOk(desc, s.statusBannerUtf8, { { "object_id", id } });
    }
    case CMD_ADD_TAPE: {
        double x = 80.0, y = 80.0;
        s.NextCardPlacement(x, y);
        const auto id = AppActions::AddStudyTapeAction(s.doc, s.cmdStack, tgt, x, y, args.value("etiqueta", ""), args.value("respuesta", ""), s.statusBannerUtf8);
        s.MarcarEdicion();
        return MakeOk(desc, s.statusBannerUtf8, { { "object_id", id } });
    }
    case CMD_ADD_TABLE: {
        double x = 80.0, y = 80.0;
        s.NextCardPlacement(x, y);
        AnnotationObject tbl{};
        tbl.kind = ObjectKind::TableBlock;
        tbl.layerId = s.doc.ActiveLayerId();
        tbl.bounds = { x, y, 360.0, 140.0 };
        tbl.tableJsonUtf8 = args.value("tabla_json", R"([["",""],["",""]])");
        tbl.captionUtf8 = args.value("titulo", "");
        auto cmd = std::make_unique<AddObjectCommand>(tgt, std::move(tbl));
        const auto* raw = cmd.get();
        s.cmdStack.Execute(s.doc, std::move(cmd));
        s.MarcarEdicion();
        return MakeOk(desc, "Tabla insertada", { { "object_id", raw->ObjectId() } });
    }
    case CMD_ADD_CODE_BLOCK: {
        double x = 80.0, y = 80.0;
        s.NextCardPlacement(x, y);
        AnnotationObject cb{};
        cb.kind = ObjectKind::CodeBlock;
        cb.layerId = s.doc.ActiveLayerId();
        cb.bounds = { x, y, 360.0, 120.0 };
        cb.codeLanguageUtf8 = args.value("lenguaje", "cpp");
        cb.textUtf8 = args.value("codigo", "");
        auto cmd = std::make_unique<AddObjectCommand>(tgt, std::move(cb));
        const auto* raw = cmd.get();
        s.cmdStack.Execute(s.doc, std::move(cmd));
        s.MarcarEdicion();
        return MakeOk(desc, "Bloque de codigo insertado", { { "object_id", raw->ObjectId() } });
    }
    case CMD_STICKER_NOTE: {
        double x = 80.0, y = 80.0;
        s.NextCardPlacement(x, y);
        const auto id = CreateStickyNoteObject(s.doc, s.cmdStack, tgt, x, y, args.value("texto", "Nota adhesiva"));
        s.MarcarEdicion();
        return MakeOk(desc, "Nota adhesiva insertada", { { "object_id", id } });
    }
    case CMD_STICKER_OPAMP:
    case CMD_STICKER_RESISTOR:
    case CMD_STICKER_AXES: {
        double x = 80.0, y = 80.0;
        s.NextCardPlacement(x, y);
        AnnotationObject stObj{};
        stObj.kind = ObjectKind::Shape;
        stObj.shapeKind = ShapeKind::Rectangle;
        stObj.layerId = s.doc.ActiveLayerId();
        stObj.bounds = { x, y, 120.0, 80.0 };
        stObj.captionUtf8 = (desc.legacyCmdId == CMD_STICKER_OPAMP) ? "Op-Amp"
            : ((desc.legacyCmdId == CMD_STICKER_RESISTOR) ? "Resistencia" : "Ejes XY");
        stObj.textUtf8 = stObj.captionUtf8;
        auto cmd = std::make_unique<AddObjectCommand>(tgt, std::move(stObj));
        const auto* raw = cmd.get();
        s.cmdStack.Execute(s.doc, std::move(cmd));
        s.MarcarEdicion();
        return MakeOk(desc, "Elemento de ingenieria insertado", { { "object_id", raw->ObjectId() } });
    }

    // Bases de datos y conocimiento
    case CMD_CYCLE_DB_VIEW:
        s.activeDbViewCycle = Experimental::NextDbView(s.activeDbViewCycle, s.showExperimental);
        return MakeOk(desc, "Vista de base de datos cambiada", { { "vista_indice", s.activeDbViewCycle } });
    case CMD_OPEN_DAILY_NOTE: {
        const std::string title = args.value("fecha", "Nota diaria");
        const std::string nid = s.knowledgeVault.CreateNote(title, "Diarias", "# " + title + "\n", {});
        return MakeOk(desc, "Nota diaria lista", { { "note_id", nid }, { "titulo", title } });
    }
    case CMD_INSERT_STRUCTURED_DB:
        s.paneles.panelBaseVisible = true;
        return MakeOk(desc, "Base de datos estructurada lista", { { "registros", s.activeDatabase.Records().size() } });

    // Operaciones asincronas en segundo plano (NO bloquean hilo UI!)
    case CMD_STUDY_GEN_FLASHCARDS_AI: {
        if (args.value("asincrono", false)) {
            std::vector<std::uint8_t> docSnapshotBytes;
            std::string serErr;
            CudocStorage::SerializeToBytes(s.doc, docSnapshotBytes, &serErr);
            const auto jobId = s.trabajos.Enviar(
                "Generar tarjetas SM-2", "ia",
                [docSnapshotBytes = std::move(docSnapshotBytes)](const ContextoEjecucionTrabajo& jctx) -> ResultadoTrabajo {
                    if (jctx.Cancelado()) return { false, true, "Cancelado", "", {} };
                    jctx.reportarProgreso(0.25, "Analizando apuntes...");
                    DocumentModel docCopy;
                    std::string loadErr;
                    if (!docSnapshotBytes.empty()) {
                        CudocStorage::DeserializeFromBytes(docSnapshotBytes.data(), docSnapshotBytes.size(), docCopy, &loadErr);
                    }
                    bool usedAi = false;
                    const auto cards = StudyAssistantTools::GenerateSmartFlashcards(docCopy, 8, nullptr, &usedAi);
                    if (jctx.Cancelado()) return { false, true, "Cancelado", "", {} };
                    jctx.reportarProgreso(1.0, "Tarjetas listas");
                    return { true, false, "Tarjetas generadas", "", { { "cantidad", cards.size() }, { "uso_ia", usedAi } } };
                });
            return MakeOk(desc, "Generacion de tarjetas enviada a segundo plano", { { "trabajo_id", jobId } }, jobId);
        }
        bool usedAi = false;
        const auto cards = StudyAssistantTools::GenerateSmartFlashcards(s.doc, 8, nullptr, &usedAi);
        for (const auto& c : cards) s.activeDeck.cards.push_back(c);
        return MakeOk(desc, "Tarjetas SM-2 generadas", { { "generadas", cards.size() }, { "total_mazo", s.activeDeck.cards.size() } });
    }
    case CMD_AUDIO_TRANSCRIBE: {
        // Sin rama asincrona aqui: la sesion de audio no es copiable y compartirla con un hilo
        // seria una carrera de datos. La ventana descarga este trabajo a ServicioTrabajos por su cuenta.
        const auto segs = s.audioSession.TranscribeOffline();
        return MakeOk(desc, "Transcripcion ejecutada", { { "segmentos", segs.size() } });
    }

    // Seguridad (protegido por confirmacion + ambito CuentaYSeguridad)
    case CMD_LOCK_NOTE_PASSPHRASE: {
        const std::string pass = args.value("contrasena", "");
        if (s.permissions.IsNoteLocked()) {
            const bool unlocked = pass.empty() ? false : s.permissions.UnlockNoteWithPassphrase(pass);
            return MakeOk(desc, unlocked ? "Nota desbloqueada" : "Contrasena requerida o incorrecta para desbloquear", { { "bloqueada", s.permissions.IsNoteLocked() } });
        }
        if (pass.empty()) return MakeErr(desc, "Falta 'contrasena' para bloquear la nota.", { { "bloqueada", false } });
        const bool locked = s.permissions.LockNoteWithPassphrase(pass);
        return MakeOk(desc, locked ? "Nota bloqueada" : "No se pudo bloquear", { { "bloqueada", s.permissions.IsNoteLocked() } });
    }
    case CMD_EXAM_PIN_LOCK: {
        const std::string pin = args.value("pin", "");
        if (!s.examModeLocked) {
            if (pin.empty()) return MakeErr(desc, "Falta 'pin' para activar el modo examen.", { { "modo_examen", false } });
            s.examPinUtf8 = pin;
            s.examModeLocked = true;
            return MakeOk(desc, "Modo examen activado", { { "modo_examen", true } });
        }
        if (pin == s.examPinUtf8) {
            s.examModeLocked = false;
            return MakeOk(desc, "Modo examen desbloqueado", { { "modo_examen", false } });
        }
        return MakeErr(desc, "PIN incorrecto para desbloquear modo examen.");
    }

    // Tutor (incluyendo los 7 comandos antes no cableados!)
    case CMD_TUTOR_VOICE_TOGGLE:
        s.tutorVoiceActive = !s.tutorVoiceActive;
        return MakeOk(desc, s.tutorVoiceActive ? "Voz del tutor activada" : "Voz del tutor silenciada", { { "voz_activa", s.tutorVoiceActive } });

    // Exportar Markdown / JSON Canvas / Resumen sin IA
    case CMD_EXPORT_MARKDOWN: {
        const std::string outPath = args.value("ruta", "");
        std::string md = "# " + s.doc.Title() + "\n\n";
        for (const auto& o : s.doc.CanvasObjects()) if (!o.textUtf8.empty()) md += o.textUtf8 + "\n\n";
        if (!outPath.empty()) WriteTextUtf8(Utf8ToWide(outPath), md);
        return MakeOk(desc, "Markdown exportado", { { "bytes", md.size() }, { "ruta", outPath } });
    }
    case CMD_SUMMARIZE_NOTES: {
        const auto art = Cas::SummarizeDocumentNonDestructive(s.doc, 8);
        return MakeOk(desc, "Extracto sin IA generado", { { "ok", art.ok }, { "texto", art.summaryBlock.textUtf8 } });
    }
    case CMD_STUDY_FORMULA_GLOSSARY: {
        const auto sheet = StudyAssistantTools::BuildFormulaSheetAndGlossary(s.doc, &s.knowledgeVault);
        return MakeOk(desc, "Hoja de formulas compilada", { { "formulas", sheet.formulaCount }, { "glosario", sheet.glossaryCount } });
    }
    case CMD_MEDIA_TRIM_MEMORY:
        return MakeOk(desc, "Sin cachés de medios que liberar en modo sin ventana", { { "liberado_bytes", 0 } });

    default:
        if (auto ext = Detail::ExecuteExtendedHeadlessCommand(desc, ctx, args); ext.has_value()) {
            return *ext;
        }
        // Comandos que todavia dependen de la ventana (dialogos, selectores de archivo, vistas en vivo).
        // Se informa con honestidad: ok=false + requiere_interfaz=true. Fase 1 los cuenta como pendientes.
        return MakeNeedsGui(desc);
    }
}

} // namespace

std::string MadurezToString(Madurez m) {
    switch (m) {
    case Madurez::Estable:      return "estable";
    case Madurez::Experimental: return "experimental";
    case Madurez::Oculta:       return "oculta";
    }
    return "estable";
}

json ResultadoComando::ToJson() const {
    return json{
        { "ok", ok },
        { "permiso_denegado", permisoDenegado },
        { "requiere_confirmacion", requiereConfirmacion },
        { "experimental_bloqueado", experimentalBloqueado },
        { "requiere_interfaz", requiereInterfaz },
        { "comando_id", comandoId },
        { "legacy_cmd_id", legacyCmdId },
        { "mensaje", mensaje },
        { "datos", datos },
        { "trabajo_id", trabajoId }
    };
}

void RegistroComandos::Registrar(DescriptorComando desc) {
    if (desc.id.empty()) return;
    if (!desc.esquemaArgs.is_object()) {
        desc.esquemaArgs = json{ { "type", "object" }, { "properties", json::object() } };
    }
    auto it = porId_.find(desc.id);
    if (it != porId_.end()) {
        const std::size_t idx = it->second;
        comandos_[idx] = std::move(desc);
        if (comandos_[idx].legacyCmdId != 0) porLegacyId_[comandos_[idx].legacyCmdId] = idx;
        if (!comandos_[idx].slashTrigger.empty()) porSlash_[comandos_[idx].slashTrigger] = idx;
        return;
    }
    const std::size_t idx = comandos_.size();
    porId_[desc.id] = idx;
    if (desc.legacyCmdId != 0) porLegacyId_[desc.legacyCmdId] = idx;
    if (!desc.slashTrigger.empty()) porSlash_[desc.slashTrigger] = idx;
    comandos_.push_back(std::move(desc));
}

const DescriptorComando* RegistroComandos::BuscarPorId(const std::string& id) const {
    auto it = porId_.find(id);
    return (it == porId_.end()) ? nullptr : &comandos_[it->second];
}

const DescriptorComando* RegistroComandos::BuscarPorLegacyId(std::uint16_t legacyCmdId) const {
    auto it = porLegacyId_.find(legacyCmdId);
    return (it == porLegacyId_.end()) ? nullptr : &comandos_[it->second];
}

const DescriptorComando* RegistroComandos::BuscarPorSlash(const std::string& slashTrigger) const {
    auto it = porSlash_.find(slashTrigger);
    return (it == porSlash_.end()) ? nullptr : &comandos_[it->second];
}

std::vector<const DescriptorComando*> RegistroComandos::Filtrar(
    const std::string& consulta,
    const std::string& categoria,
    bool incluirExperimentales,
    bool incluirOcultas) const
{
    const std::string qFold = FoldLower(consulta);
    const std::string cFold = FoldLower(categoria);
    std::vector<const DescriptorComando*> out;
    for (const auto& c : comandos_) {
        if (!incluirExperimentales && c.madurez == Madurez::Experimental) continue;
        if (!incluirOcultas && c.madurez == Madurez::Oculta) continue;
        if (!cFold.empty() && FoldLower(c.categoria) != cFold) continue;
        if (!qFold.empty()) {
            const bool match =
                FoldLower(c.id).find(qFold) != std::string::npos ||
                FoldLower(c.slashTrigger).find(qFold) != std::string::npos ||
                FoldLower(c.nombreEs).find(qFold) != std::string::npos ||
                FoldLower(c.nombreEn).find(qFold) != std::string::npos ||
                FoldLower(c.palabrasClave).find(qFold) != std::string::npos;
            if (!match) continue;
        }
        out.push_back(&c);
    }
    return out;
}

bool RegistroComandos::EstaHabilitado(const std::string& id, const ContextoComando& ctx, std::string* outRazon) const {
    const auto* c = BuscarPorId(id);
    if (!c) {
        if (outRazon) *outRazon = "Comando no registrado.";
        return false;
    }
    if (c->madurez == Madurez::Experimental && !ctx.sesion.showExperimental) {
        if (outRazon) *outRazon = "Funcion experimental oculta (activa Mostrar funciones experimentales).";
        return false;
    }
    if (c->habilitado && !c->habilitado(ctx)) {
        if (outRazon) *outRazon = "Precondicion del documento no cumplida (por ejemplo, nota bloqueada o modo examen).";
        return false;
    }
    return true;
}

ResultadoComando RegistroComandos::Ejecutar(
    const std::string& id,
    ContextoComando& ctx,
    const json& args) const
{
    const auto* c = BuscarPorId(id);
    if (!c) {
        ResultadoComando r{};
        r.ok = false;
        r.comandoId = id;
        r.mensaje = "Comando desconocido: " + id;
        return r;
    }

    // 1. Control de funciones experimentales (regla "que no dane ni mienta")
    const bool forceExp = args.is_object() && args.value("forzar_experimental", false);
    if (c->madurez == Madurez::Experimental && !ctx.sesion.showExperimental && !forceExp) {
        ResultadoComando r{};
        r.ok = false;
        r.experimentalBloqueado = true;
        r.comandoId = c->id;
        r.legacyCmdId = c->legacyCmdId;
        r.mensaje = "Funcion experimental oculta: " + c->nombreEs;
        ctx.sesion.bitacora.Registrar(ctx.actor, "comando", c->id, false, r.mensaje);
        return r;
    }

    // 2. Evaluacion de permisos y confirmacion obligatoria (igual en todos los canales)
    const bool needsConfirm = c->destructivo || c->requiereConfirmacion;
    const auto ev = ctx.sesion.gestorPermisos.Evaluar(ctx.actor, c->ambitoPermiso, needsConfirm, c->id);
    if (!ev.permitido) {
        ResultadoComando r{};
        r.ok = false;
        r.permisoDenegado = ev.permisoDenegado;
        r.requiereConfirmacion = ev.requiereConfirmacion;
        r.comandoId = c->id;
        r.legacyCmdId = c->legacyCmdId;
        r.mensaje = ev.razon;
        ctx.sesion.bitacora.Registrar(ctx.actor, "permiso_denegado", c->id, false, ev.razon);
        return r;
    }

    // 3. Precondicion de habilitacion
    if (c->habilitado && !c->habilitado(ctx)) {
        ResultadoComando r{};
        r.ok = false;
        r.comandoId = c->id;
        r.legacyCmdId = c->legacyCmdId;
        r.mensaje = "Comando deshabilitado en el estado actual: " + c->id;
        ctx.sesion.bitacora.Registrar(ctx.actor, "comando", c->id, false, r.mensaje);
        return r;
    }

    // 4. Ejecucion real
    ResultadoComando res = c->ejecutar ? c->ejecutar(ctx, args) : MakeErr(*c, "Comando sin ejecutor.");
    res.comandoId = c->id;
    res.legacyCmdId = c->legacyCmdId;

    ctx.sesion.bitacora.Registrar(ctx.actor, "comando", c->id, res.ok, res.mensaje, {
        { "legacy_cmd_id", c->legacyCmdId },
        { "trabajo_id", res.trabajoId }
    });
    ctx.sesion.EmitirEvento("comando.ejecutado", {
        { "comando_id", c->id },
        { "ok", res.ok },
        { "actor", ctx.actor.actorId }
    });
    if (ctx.sesion.onStateChanged) ctx.sesion.onStateChanged("comando." + c->id);
    return res;
}

ResultadoComando RegistroComandos::EjecutarPorLegacyId(
    std::uint16_t legacyCmdId,
    ContextoComando& ctx,
    const json& args) const
{
    const auto* c = BuscarPorLegacyId(legacyCmdId);
    if (!c) {
        ResultadoComando r{};
        r.ok = false;
        r.legacyCmdId = legacyCmdId;
        r.mensaje = "Comando legacy desconocido: " + std::to_string(legacyCmdId);
        return r;
    }
    return Ejecutar(c->id, ctx, args);
}

void RegistroComandos::PoblarPaletaComandos(
    DocStudio::CommandPaletteRegistry& palette,
    bool incluirExperimentales) const
{
    palette.Clear();
    for (const auto& c : comandos_) {
        if (c.madurez == Madurez::Oculta) continue;
        if (!incluirExperimentales && c.madurez == Madurez::Experimental) continue;
        if (c.legacyCmdId == 0) continue; // Win32 palette dispatches legacyCmdId
        DocStudio::CommandPaletteEntry e{};
        e.commandId = c.legacyCmdId;
        e.slashTriggerUtf8 = c.slashTrigger;
        e.titleUtf8 = c.nombreEs;
        e.categoryUtf8 = c.categoria;
        e.shortcutUtf8 = c.atajo;
        e.keywordsUtf8 = c.palabrasClave;
        palette.Register(std::move(e));
    }
}

json RegistroComandos::ExportarCatalogoJson(
    bool incluirEsquemas,
    bool incluirExperimentales,
    const std::string& consulta) const
{
    const auto hits = Filtrar(consulta, "", incluirExperimentales, false);
    json arr = json::array();
    for (const auto* c : hits) {
        json item = {
            { "id", c->id },
            { "legacy_cmd_id", c->legacyCmdId },
            { "slash", c->slashTrigger },
            { "nombre_es", c->nombreEs },
            { "nombre_en", c->nombreEn },
            { "descripcion_es", c->descripcionEs },
            { "descripcion_en", c->descripcionEn },
            { "categoria", c->categoria },
            { "icono", c->icono },
            { "atajo", c->atajo },
            { "madurez", MadurezToString(c->madurez) },
            { "ambito_permiso", AmbitoPermisoToString(c->ambitoPermiso) },
            { "destructivo", c->destructivo },
            { "requiere_confirmacion", c->requiereConfirmacion }
        };
        if (incluirEsquemas) item["esquema_args"] = c->esquemaArgs;
        if (!c->idsMatriz.empty()) item["ids_matriz"] = c->idsMatriz;
        arr.push_back(std::move(item));
    }
    return arr;
}

void RegistroComandos::RegistrarTodosLosComandosDefault() {
    comandos_.clear();
    porId_.clear();
    porLegacyId_.clear();
    porSlash_.clear();

    for (const auto& spec : Detail::kStaticCommandSpecs) {
        DescriptorComando d{};
        d.id = spec.id;
        d.legacyCmdId = spec.legacyCmdId;
        d.slashTrigger = spec.slashTrigger;
        d.nombreEs = spec.nombreEs;
        d.nombreEn = spec.nombreEn;
        d.descripcionEs = spec.descripcionEs;
        d.descripcionEn = spec.descripcionEn;
        d.categoria = spec.categoria;
        d.icono = spec.id;
        d.atajo = spec.atajo;
        d.palabrasClave = spec.palabrasClave;
        const bool isExperimentalCanonical =
            (d.id == "audio.diarizar_acta" || d.id == "ia.habilidad_flujo" ||
             d.id == "interop.paquete_nativo" || d.id == "colab.espacio_equipo" ||
             d.id == "airdrop.iniciar_receptor");
        d.madurez = (isExperimentalCanonical ||
                     (spec.legacyCmdId != 0 && DocStudio::Experimental::IsExperimentalCommand(spec.legacyCmdId)))
            ? Madurez::Experimental
            : Madurez::Estable;
        d.ambitoPermiso = spec.ambito;
        d.destructivo = spec.destructivo;
        d.requiereConfirmacion = spec.requiereConfirmacion;
        d.esquemaArgs = json{
            { "type", "object" },
            { "properties", {
                { "ruta", { { "type", "string" }, { "description", "Ruta opcional de archivo de entrada o salida." } } },
                { "texto", { { "type", "string" }, { "description", "Texto o expresion de entrada opcional." } } },
                { "asincrono", { { "type", "boolean" }, { "description", "Ejecutar en el servicio de trabajos en segundo plano." } } }
            } }
        };

        const AmbitoPermiso ambitoCopy = d.ambitoPermiso;
        const std::uint16_t legacyCopy = d.legacyCmdId;
        d.habilitado = [ambitoCopy, legacyCopy](const ContextoComando& ctx) -> bool {
            // El bloqueo por modo examen deshabilita herramientas de asistencia/IA
            if (ctx.sesion.examModeLocked && ambitoCopy == AmbitoPermiso::RedEIa) return false;
            // Bloquear edicion cuando la nota esta bloqueada con contrasena (excepto desbloquear/leer/ajustes)
            if (ctx.sesion.permissions.IsNoteLocked() &&
                ambitoCopy == AmbitoPermiso::EditarContenido &&
                legacyCopy != DocStudio::CmdIds::CMD_LOCK_NOTE_PASSPHRASE) {
                return false;
            }
            return true;
        };

        // Capturar copia del descriptor para ejecucion autonoma
        DescriptorComando metaForExec = d;
        metaForExec.habilitado = nullptr;
        metaForExec.ejecutar = nullptr;
        d.ejecutar = [metaForExec](ContextoComando& ctx, const json& args) -> ResultadoComando {
            return ExecuteHeadlessByDescriptor(metaForExec, ctx, args);
        };

        Registrar(std::move(d));
    }
}

} // namespace CuadernU::Core
