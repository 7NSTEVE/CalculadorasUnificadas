#include "ai_canvas_agent.hpp"
#include "smart_script_reflow.hpp"
#include "../math/engineering_cas.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <set>

namespace DocStudio::AiCanvas {

namespace {

using json = nlohmann::json;

struct ToolDefSpec {
    const char* name;
    const char* desc;
    const char* requiredProp;
    const char* requiredPropType;
};

static constexpr ToolDefSpec kCanvasTools[] = {
    { "dibujar_trazos",     "Dibuja trazos de tinta vectorial con presion en coordenadas de pagina.", "puntos", "array" },
    { "dibujar_figuras",    "Dibuja figuras limpias (linea, flecha, rectangulo, elipse, conector).", "figura", "string" },
    { "escribir_texto",     "Inserta un cuadro de texto tipografico editable en la pagina.", "texto", "string" },
    { "escribir_a_mano",    "Escribe texto como trazos manuscritos vectoriales editables.", "texto", "string" },
    { "insertar_ecuacion",  "Inserta una ecuacion 2D verificada obligatoriamente por el motor CAS.", "expresion", "string" },
    { "insertar_tabla",     "Inserta una tabla editable con filas y columnas.", "filas", "array" },
    { "crear_base",         "Crea una base de datos estructurada con propiedades y vistas.", "columnas", "array" },
    { "insertar_grafica_2d","Inserta una grafica matematica 2D viva calculada por el motor.", "expresion", "string" },
    { "insertar_grafica_3d","Inserta una superficie o curva 3D matematica en Vitral 3D.", "expresion", "string" },
    { "insertar_escena_3d", "Inserta una escena parametrica de fisica 3D nativa (resorte, compuerta, etc.).", "modelo", "string" },
    { "insertar_modelo_3d", "Inserta un modelo glTF 2.0 / GLB animado en la pagina.", "ruta", "string" },
    { "marcar",             "Subraya, resalta, tacha o encierra texto u objetos existentes con tinta anclada.", "modo", "string" },
    { "generar_imagen",     "Inserta una imagen generada con etiqueta de origen IA.", "prompt", "string" },
    { "mover",              "Mueve un objeto existente a nuevas coordenadas.", "objeto_id", "integer" },
    { "alinear",            "Alinea varios objetos seleccionados.", "alineacion", "string" },
    { "agrupar",            "Agrupa objetos existentes.", "objetos", "array" },
    { "cambiar_estilo",     "Cambia color, grosor u opacidad de objetos existentes.", "objeto_id", "integer" },
    { "crear_tarjetas",     "Crea tarjetas de repaso SM-2 enlazadas a la pagina.", "tarjetas", "array" },
    { "crear_cuestionario", "Crea un cuestionario interactivo de practica.", "preguntas", "array" },
    { "nueva_pagina",       "Agrega una nueva pagina o seccion al cuaderno.", "titulo", "string" }
};

bool CoordinatesWithinPageReasonableBounds(const PageModel& pg, double x, double y) noexcept {
    if (!std::isfinite(x) || !std::isfinite(y)) return false;
    if (pg.widthExtent == PageExtentMode::Infinite || pg.heightExtent == PageExtentMode::Infinite) {
        return std::abs(x) <= 5'000'000.0 && std::abs(y) <= 5'000'000.0;
    }
    const double maxW = (std::max)(pg.EffectiveWidthPt(), 595.0) + 200.0;
    const double maxH = (std::max)(pg.EffectiveHeightPt(), 842.0) + 200.0;
    return x >= -100.0 && x <= maxW && y >= -100.0 && y <= maxH;
}

} // namespace

// ============================================================================
// 1. AiCanvasCreator (3.8-bis)
// ============================================================================

json AiCanvasCreator::BuildProviderToolSchemas(AiToolProviderFormat fmt) {
    json arr = json::array();
    for (const auto& t : kCanvasTools) {
        json reqSchema = { { "type", t.requiredPropType }, { "description", "Parametro principal" } };
        if (std::string(t.requiredPropType) == "array") {
            reqSchema["items"] = json::object();
        }
        const json params = {
            { "type", "object" },
            { "properties", {
                { t.requiredProp, std::move(reqSchema) },
                { "x", { { "type", "number" } } },
                { "y", { { "type", "number" } } },
                { "ancho", { { "type", "number" } } },
                { "alto", { { "type", "number" } } }
            } },
            { "required", json::array({ t.requiredProp }) }
        };
        if (fmt == AiToolProviderFormat::Gemini) {
            arr.push_back({ { "name", t.name }, { "description", t.desc }, { "parameters", params } });
        } else if (fmt == AiToolProviderFormat::Anthropic) {
            arr.push_back({ { "name", t.name }, { "description", t.desc }, { "input_schema", params } });
        } else {
            // OpenAI & Ollama compatible function tool envelope
            arr.push_back({
                { "type", "function" },
                { "function", { { "name", t.name }, { "description", t.desc }, { "parameters", params } } }
            });
        }
    }
    return arr;
}

StageValidationResult AiCanvasCreator::StageToolCall(
    const DocumentModel& doc,
    std::size_t targetPageIndex,
    const std::string& toolNameUtf8,
    const json& args)
{
    StageValidationResult res{};
    if (!args.is_object()) {
        res.errorOrWarningUtf8 = "Argumentos JSON mal formados (se esperaba objeto).";
        return res;
    }
    if (staged_.size() >= kMaxObjectsPerBatch) {
        res.errorOrWarningUtf8 = "Limite de objetos por sugerencia de IA excedido.";
        return res;
    }

    // Validate tool exists in canonical catalog
    bool knownTool = false;
    for (const auto& t : kCanvasTools) {
        if (toolNameUtf8 == t.name) { knownTool = true; break; }
    }
    if (!knownTool) {
        res.errorOrWarningUtf8 = "Herramienta IA desconocida o no permitida: " + toolNameUtf8;
        return res;
    }

    if (targetPageIndex >= doc.Pages().size()) {
        res.errorOrWarningUtf8 = "Indice de pagina fuera de rango.";
        return res;
    }
    const PageModel& pg = doc.Pages()[targetPageIndex];

    const double x = args.value("x", 60.0);
    const double y = args.value("y", 80.0);
    const double rawW = args.contains("ancho") ? args.value("ancho", 260.0) : args.value("w", 260.0);
    const double rawH = args.contains("alto") ? args.value("alto", 72.0) : args.value("h", 72.0);
    if (!std::isfinite(rawW) || !std::isfinite(rawH) || rawW <= 0.0 || rawH <= 0.0) {
        res.errorOrWarningUtf8 = "Dimensiones negativas o no finitas rechazadas.";
        return res;
    }
    const double w = std::clamp(rawW, 16.0, 4000.0);
    const double h = std::clamp(rawH, 16.0, 4000.0);
    if (!CoordinatesWithinPageReasonableBounds(pg, x, y)) {
        res.errorOrWarningUtf8 = "Coordenadas fuera de los limites validos de la pagina.";
        return res;
    }

    StagedAiOperation op{};
    op.toolNameUtf8 = toolNameUtf8;
    op.arguments = args;
    op.provenanceProviderUtf8 = providerUtf8_;
    op.provenanceModelUtf8 = modelUtf8_;

    AnnotationObject obj{};
    obj.bounds = { x, y, w, h };
    obj.tags = { "#ia_generado", "#proveedor:" + providerUtf8_, "#modelo:" + modelUtf8_ };

    if (toolNameUtf8 == "dibujar_trazos" || toolNameUtf8 == "escribir_a_mano" || toolNameUtf8 == "marcar") {
        obj.kind = ObjectKind::InkStroke;
        obj.isHighlighter = (toolNameUtf8 == "marcar" && args.value("modo", "") == "resaltar");
        obj.penStyle = obj.isHighlighter ? InkPenStyle::Highlighter : InkPenStyle::Fountain;
        obj.strokeWidth = obj.isHighlighter ? 14.0 : std::clamp(args.value("grosor", 2.6), 0.5, 48.0);
        if (args.contains("puntos") && args["puntos"].is_array()) {
            const auto& pts = args["puntos"];
            if (pts.size() < 2u || pts.size() > kMaxPointsPerStroke) {
                res.errorOrWarningUtf8 = "Cantidad de puntos invalida en dibujar_trazos.";
                return res;
            }
            for (const auto& p : pts) {
                if (!p.is_array() || p.size() < 2u || !p[0].is_number() || !p[1].is_number()) {
                    res.errorOrWarningUtf8 = "Punto mal formado en dibujar_trazos.";
                    return res;
                }
                const double px = p[0].get<double>();
                const double py = p[1].get<double>();
                if (!CoordinatesWithinPageReasonableBounds(pg, px, py)) {
                    res.errorOrWarningUtf8 = "Punto de trazo fuera de los limites de la pagina.";
                    return res;
                }
                const float pr = (p.size() >= 3 && p[2].is_number()) ? static_cast<float>(std::clamp(p[2].get<double>(), 0.05, 1.0)) : 0.7f;
                obj.inkPoints.push_back({ px, py, pr, 0.0f, 0.0f, static_cast<std::uint64_t>(obj.inkPoints.size() * 8) });
            }
        } else if (toolNameUtf8 == "escribir_a_mano") {
            const std::string txt = args.value("texto", "");
            if (txt.empty()) {
                res.errorOrWarningUtf8 = "escribir_a_mano requiere texto no vacio.";
                return res;
            }
            const double charH = std::clamp(args.value("tamano_pt", 22.0), 10.0, 72.0);
            auto glyphStrokes = SmartScriptReflowEngine::SynthesizeHandwritingStrokesFromText(
                txt, x, y, charH, obj.strokeColor, obj.strokeWidth);
            if (glyphStrokes.empty()) {
                res.errorOrWarningUtf8 = "escribir_a_mano no contenia glifos graficables.";
                return res;
            }
            const std::size_t avail = (staged_.size() < kMaxObjectsPerBatch)
                ? (kMaxObjectsPerBatch - staged_.size()) : 0u;
            const std::size_t countToStage = (std::min)(glyphStrokes.size(), avail);
            if (countToStage == 0u) {
                res.errorOrWarningUtf8 = "Cuota maxima por lote alcanzada.";
                return res;
            }
            for (std::size_t gi = 0; gi < countToStage; ++gi) {
                StagedAiOperation gOp = op;
                AnnotationObject gs = std::move(glyphStrokes[gi]);
                gs.layerId = doc.ActiveLayerId();
                gs.tags = obj.tags;
                if (gi == 0) gs.htrRecognizedTextUtf8 = txt;
                gs.RecomputeBounds();
                gOp.previewObject = std::move(gs);
                gOp.hasPreviewObject = true;
                staged_.push_back(std::move(gOp));
            }
            res.accepted = true;
            return res;
        } else if (toolNameUtf8 == "marcar") {
            obj.anchorObjectId = args.value("objeto_id", std::uint64_t{ 0 });
            obj.inkPoints = { { x, y, 0.8f, 0, 0, 0 }, { x + w, y, 0.8f, 0, 0, 16 } };
        } else {
            res.errorOrWarningUtf8 = "dibujar_trazos requiere arreglo 'puntos'.";
            return res;
        }
        obj.RecomputeBounds();
        op.previewObject = std::move(obj);
        op.hasPreviewObject = true;
    } else if (toolNameUtf8 == "dibujar_figuras") {
        obj.kind = ObjectKind::Shape;
        const std::string fig = args.value("figura", "");
        if (fig == "linea") obj.shapeKind = ShapeKind::Line;
        else if (fig == "flecha") obj.shapeKind = ShapeKind::Arrow;
        else if (fig == "elipse" || fig == "circulo") obj.shapeKind = ShapeKind::Ellipse;
        else if (fig == "conector") obj.shapeKind = ShapeKind::Connector;
        else if (fig == "rectangulo" || fig == "cuadro") obj.shapeKind = ShapeKind::Rectangle;
        else {
            res.errorOrWarningUtf8 = "Tipo de figura invalido: " + fig;
            return res;
        }
        obj.shapeStart = { x, y };
        obj.shapeEnd = { x + w, y + h };
        obj.textUtf8 = args.value("etiqueta", "");
        op.previewObject = std::move(obj);
        op.hasPreviewObject = true;
    } else if (toolNameUtf8 == "escribir_texto") {
        const std::string txt = args.value("texto", "");
        if (txt.empty()) {
            res.errorOrWarningUtf8 = "escribir_texto requiere campo 'texto'.";
            return res;
        }
        obj.kind = ObjectKind::TextBox;
        obj.textUtf8 = txt;
        op.previewObject = std::move(obj);
        op.hasPreviewObject = true;
    } else if (toolNameUtf8 == "insertar_ecuacion" || toolNameUtf8 == "insertar_formula") {
        const std::string expr = args.value("expresion", "");
        if (expr.empty()) {
            res.errorOrWarningUtf8 = "insertar_ecuacion requiere campo 'expresion'.";
            return res;
        }
        // NON-NEGOTIABLE RULE 3: AI NEVER decides math alone — verify via EngineeringCas!
        Cas::SymbolEnv env;
        const auto casRes = Cas::EvaluateExpression(expr, env);
        if (!casRes.ok) {
            res.casBlocked = true;
            res.errorOrWarningUtf8 = "CAS rechazo la ecuacion de IA (" + expr + "): " + casRes.errorUtf8;
            return res;
        }
        const std::string claimKey = args.contains("resultado_ia") ? "resultado_ia"
            : (args.contains("resultado_reclamado") ? "resultado_reclamado" : "");
        if (!claimKey.empty() && args[claimKey].is_number()) {
            const double aiClaim = args[claimKey].get<double>();
            const double casVal = casRes.result.value.real();
            const double tol = (std::max)(1e-3, std::abs(casVal) * 0.01);
            if (std::abs(aiClaim - casVal) > tol) {
                res.casBlocked = true;
                res.errorOrWarningUtf8 = "Discrepancia matematica bloqueada por CAS: IA propuso " +
                    std::to_string(aiClaim) + " pero el CAS calculo " + casRes.formattedResultUtf8 + ".";
                return res;
            }
        }
        obj.kind = ObjectKind::MathBlock;
        obj.formulaExprUtf8 = expr;
        obj.evaluatedResultUtf8 = casRes.formattedResultUtf8;
        op.casVerified = true;
        op.casDiagnosticUtf8 = "Verificado por CAS: " + casRes.formattedResultUtf8;
        op.previewObject = std::move(obj);
        op.hasPreviewObject = true;
    } else if (toolNameUtf8 == "insertar_tabla") {
        if (!args.contains("filas") || !args["filas"].is_array() || args["filas"].empty()) {
            res.errorOrWarningUtf8 = "insertar_tabla requiere arreglo no vacio 'filas'.";
            return res;
        }
        obj.kind = ObjectKind::TableBlock;
        obj.tableJsonUtf8 = args.dump();
        op.previewObject = std::move(obj);
        op.hasPreviewObject = true;
    } else if (toolNameUtf8 == "insertar_grafica_2d" || toolNameUtf8 == "insertar_grafica_3d") {
        const std::string expr = args.value("expresion", "");
        if (expr.empty()) {
            res.errorOrWarningUtf8 = "Grafica requiere campo 'expresion'.";
            return res;
        }
        // Verify mathematical expression with deterministic EngineeringCas at a safe sample point
        Cas::SymbolEnv plotEnv;
        Cas::QuantityValue probeVal{};
        probeVal.value = { 1.0, 0.0 };
        plotEnv["x"] = probeVal;
        plotEnv["y"] = probeVal;
        plotEnv["t"] = probeVal;
        const auto casProbe = Cas::EvaluateExpression(expr, plotEnv);
        if (!casProbe.ok) {
            res.casBlocked = true;
            res.errorOrWarningUtf8 = "CAS rechazo la expresion de grafica (" + expr + "): " + casProbe.errorUtf8;
            return res;
        }
        obj.kind = ObjectKind::PlotBlock;
        obj.plotConfigUtf8 = json{ { "kind", toolNameUtf8 }, { "expr", expr }, { "args", args }, { "cas_sample", casProbe.formattedResultUtf8 } }.dump();
        op.casVerified = true;
        op.casDiagnosticUtf8 = "Expresion de grafica verificada por CAS en (1,1): " + casProbe.formattedResultUtf8;
        op.previewObject = std::move(obj);
        op.hasPreviewObject = true;
    } else if (toolNameUtf8 == "insertar_escena_3d" || toolNameUtf8 == "insertar_modelo_3d") {
        const std::string mod = args.value("modelo", args.value("ruta", ""));
        if (mod.empty()) {
            res.errorOrWarningUtf8 = "Objeto 3D requiere 'modelo' o 'ruta'.";
            return res;
        }
        obj.kind = ObjectKind::PlotBlock;
        obj.plotConfigUtf8 = json{ { "kind", "vitral_3d" }, { "modelo", mod }, { "parametros", args.value("parametros", json::object()) } }.dump();
        obj.captionUtf8 = "Escena 3D nativa: " + mod;
        op.previewObject = std::move(obj);
        op.hasPreviewObject = true;
    } else if (toolNameUtf8 == "generar_imagen") {
        res.errorOrWarningUtf8 = "generar_imagen requiere un proveedor externo de generacion de imagenes configurado.";
        return res;
    } else if (toolNameUtf8 == "crear_tarjetas" || toolNameUtf8 == "crear_cuestionario" || toolNameUtf8 == "crear_base") {
        const std::string listKey = (toolNameUtf8 == "crear_base") ? "columnas"
            : ((toolNameUtf8 == "crear_cuestionario") ? "preguntas" : "tarjetas");
        if (!args.contains(listKey) || !args[listKey].is_array() || args[listKey].empty()) {
            res.errorOrWarningUtf8 = toolNameUtf8 + " requiere arreglo no vacio '" + listKey + "'.";
            return res;
        }
        obj.kind = ObjectKind::TableBlock;
        obj.tableJsonUtf8 = json{ { "schema", toolNameUtf8 }, { "items", args[listKey] } }.dump();
        obj.captionUtf8 = args.value("titulo", toolNameUtf8);
        op.previewObject = std::move(obj);
        op.hasPreviewObject = true;
    } else if (toolNameUtf8 == "mover" || toolNameUtf8 == "alinear" || toolNameUtf8 == "agrupar" || toolNameUtf8 == "cambiar_estilo") {
        if (!args.contains("objeto_id") && !args.contains("objetos")) {
            res.errorOrWarningUtf8 = toolNameUtf8 + " requiere 'objeto_id' o 'objetos' para operar sobre elementos existentes.";
            return res;
        }
        op.hasPreviewObject = false;
    } else if (toolNameUtf8 == "nueva_pagina") {
        op.hasPreviewObject = false;
    } else {
        res.errorOrWarningUtf8 = "Herramienta no soportada: " + toolNameUtf8;
        return res;
    }

    staged_.push_back(std::move(op));
    res.accepted = true;
    return res;
}

bool AiCanvasCreator::AcceptAllAtomic(
    DocumentModel& doc,
    CommandStack& cmdStack,
    ObjectTarget target,
    std::string* outErr)
{
    if (staged_.empty()) {
        if (outErr) *outErr = "No hay sugerencias pendientes en la capa Sugerencia.";
        return false;
    }

    auto collectTargetIds = [](const json& args) -> std::vector<std::uint64_t> {
        std::vector<std::uint64_t> ids;
        if (args.contains("objeto_id") && args["objeto_id"].is_number_unsigned()) {
            ids.push_back(args["objeto_id"].get<std::uint64_t>());
        } else if (args.contains("objeto_id") && args["objeto_id"].is_number_integer()) {
            const auto v = args["objeto_id"].get<std::int64_t>();
            if (v > 0) ids.push_back(static_cast<std::uint64_t>(v));
        }
        if (args.contains("objetos") && args["objetos"].is_array()) {
            for (const auto& item : args["objetos"]) {
                if (item.is_number_unsigned()) ids.push_back(item.get<std::uint64_t>());
                else if (item.is_number_integer() && item.get<std::int64_t>() > 0) {
                    ids.push_back(static_cast<std::uint64_t>(item.get<std::int64_t>()));
                }
            }
        }
        return ids;
    };

    auto translateObject = [](AnnotationObject& o, double dx, double dy) {
        o.bounds.x += dx;
        o.bounds.y += dy;
        o.shapeStart.x += dx;
        o.shapeStart.y += dy;
        o.shapeEnd.x += dx;
        o.shapeEnd.y += dy;
        for (auto& pt : o.inkPoints) {
            pt.x += dx;
            pt.y += dy;
        }
        if (o.kind == ObjectKind::InkStroke) o.RecomputeBounds();
    };

    auto parseHexColor = [](const std::string& hex, DocColor& outCol) -> bool {
        if (hex.size() != 7 && hex.size() != 9) return false;
        if (hex.front() != '#') return false;
        char* endPtr = nullptr;
        const unsigned long val = std::strtoul(hex.c_str() + 1, &endPtr, 16);
        if (!endPtr || *endPtr != '\0') return false;
        if (hex.size() == 7) {
            outCol = DocColor::RGBA(
                static_cast<std::uint8_t>((val >> 16) & 0xFFu),
                static_cast<std::uint8_t>((val >> 8) & 0xFFu),
                static_cast<std::uint8_t>(val & 0xFFu),
                255u);
        } else {
            outCol = DocColor::RGBA(
                static_cast<std::uint8_t>((val >> 24) & 0xFFu),
                static_cast<std::uint8_t>((val >> 16) & 0xFFu),
                static_cast<std::uint8_t>((val >> 8) & 0xFFu),
                static_cast<std::uint8_t>(val & 0xFFu));
        }
        return true;
    };

    auto findTargetObjects = [&](const std::vector<std::uint64_t>& ids) -> std::vector<AnnotationObject> {
        std::vector<AnnotationObject> found;
        const std::vector<AnnotationObject>* pool = nullptr;
        if (target.isCanvas) {
            pool = &doc.CanvasObjects();
        } else if (target.pageIndex < doc.Pages().size()) {
            pool = &doc.Pages()[target.pageIndex].objects;
        }
        if (!pool) return found;
        for (std::uint64_t id : ids) {
            for (const auto& o : *pool) {
                if (o.id == id) {
                    found.push_back(o);
                    break;
                }
            }
        }
        return found;
    };

    lastCommittedObjectIds_.clear();
    cmdStack.BeginTransaction("Sugerencia IA (" + std::to_string(staged_.size()) + " acciones)");
    for (auto& op : staged_) {
        if (op.hasPreviewObject) {
            AnnotationObject ins = op.previewObject;
            ins.id = doc.AllocateObjectId();
            ins.zOrder = doc.AllocateZOrder();
            const std::uint64_t assignedId = ins.id;
            if (cmdStack.Execute(doc, std::make_unique<AddObjectCommand>(target, std::move(ins)))) {
                lastCommittedObjectIds_.push_back(assignedId);
            }
            continue;
        }

        if (op.toolNameUtf8 == "nueva_pagina") {
            PageModel np{};
            np.pageId = doc.AllocatePageId();
            np.widthPt = 595.276;
            np.heightPt = 841.890;
            if (!doc.Pages().empty()) {
                np.widthPt = doc.Pages().back().widthPt;
                np.heightPt = doc.Pages().back().heightPt;
                np.background = doc.Pages().back().background;
            }
            cmdStack.Execute(doc, std::make_unique<InsertPageCommand>(doc.Pages().size(), std::move(np)));
            continue;
        }

        const auto ids = collectTargetIds(op.arguments);
        auto beforeObjs = findTargetObjects(ids);
        if (beforeObjs.empty()) continue;
        auto afterObjs = beforeObjs;

        if (op.toolNameUtf8 == "mover") {
            const bool hasDelta = op.arguments.contains("dx") || op.arguments.contains("dy");
            for (auto& o : afterObjs) {
                const double dx = hasDelta ? op.arguments.value("dx", 0.0) : (op.arguments.value("x", o.bounds.x) - o.bounds.x);
                const double dy = hasDelta ? op.arguments.value("dy", 0.0) : (op.arguments.value("y", o.bounds.y) - o.bounds.y);
                translateObject(o, dx, dy);
            }
            cmdStack.Execute(doc, std::make_unique<BatchModifyObjectsCommand>(target, std::move(beforeObjs), std::move(afterObjs), "IA: mover objetos"));
        } else if (op.toolNameUtf8 == "alinear") {
            const std::string mode = op.arguments.value("alineacion", "izquierda");
            double minX = afterObjs[0].bounds.x, maxX = afterObjs[0].bounds.Right();
            double minY = afterObjs[0].bounds.y, maxY = afterObjs[0].bounds.Bottom();
            for (const auto& o : afterObjs) {
                minX = (std::min)(minX, o.bounds.x);
                maxX = (std::max)(maxX, o.bounds.Right());
                minY = (std::min)(minY, o.bounds.y);
                maxY = (std::max)(maxY, o.bounds.Bottom());
            }
            for (auto& o : afterObjs) {
                double dx = 0.0, dy = 0.0;
                if (mode == "izquierda" || mode == "left") dx = minX - o.bounds.x;
                else if (mode == "derecha" || mode == "right") dx = maxX - o.bounds.Right();
                else if (mode == "arriba" || mode == "top") dy = minY - o.bounds.y;
                else if (mode == "abajo" || mode == "bottom") dy = maxY - o.bounds.Bottom();
                else if (mode == "centro_h" || mode == "center_h") dx = 0.5 * (minX + maxX) - (o.bounds.x + 0.5 * o.bounds.w);
                else if (mode == "centro_v" || mode == "center_v") dy = 0.5 * (minY + maxY) - (o.bounds.y + 0.5 * o.bounds.h);
                translateObject(o, dx, dy);
            }
            cmdStack.Execute(doc, std::make_unique<BatchModifyObjectsCommand>(target, std::move(beforeObjs), std::move(afterObjs), "IA: alinear objetos"));
        } else if (op.toolNameUtf8 == "agrupar") {
            const std::uint64_t gid = doc.AllocateObjectId();
            for (auto& o : afterObjs) o.groupId = gid;
            cmdStack.Execute(doc, std::make_unique<BatchModifyObjectsCommand>(target, std::move(beforeObjs), std::move(afterObjs), "IA: agrupar objetos"));
        } else if (op.toolNameUtf8 == "cambiar_estilo") {
            for (auto& o : afterObjs) {
                if (op.arguments.contains("color") && op.arguments["color"].is_string()) {
                    DocColor c{};
                    if (parseHexColor(op.arguments["color"].get<std::string>(), c)) o.strokeColor = c;
                }
                if (op.arguments.contains("grosor") && op.arguments["grosor"].is_number()) {
                    o.strokeWidth = std::clamp(op.arguments["grosor"].get<double>(), 0.5, 48.0);
                }
                if (op.arguments.contains("opacidad") && op.arguments["opacidad"].is_number()) {
                    o.opacity = std::clamp(op.arguments["opacidad"].get<double>(), 0.05, 1.0);
                }
            }
            cmdStack.Execute(doc, std::make_unique<BatchModifyObjectsCommand>(target, std::move(beforeObjs), std::move(afterObjs), "IA: cambiar estilo"));
        }
    }
    const bool committed = cmdStack.CommitTransaction(doc);
    if (committed) staged_.clear();
    else lastCommittedObjectIds_.clear();
    return committed;
}

// ============================================================================
// 2. AutonomousNotebookAgent (3.8-ter)
// ============================================================================

AutonomousNotebookAgent::AutonomousNotebookAgent(CuadernU::Core::PuenteParidadAgente& bridge)
    : bridge_(bridge) {}

void AutonomousNotebookAgent::Configure(
    std::string agentNameUtf8,
    AgentAutonomyLevel level,
    AgentBudget budget,
    std::uint32_t allowedScopeMask)
{
    agentNameUtf8_ = agentNameUtf8.empty() ? "Gemini" : std::move(agentNameUtf8);
    level_ = level;
    budget_ = budget;
    allowedScopes_ = allowedScopeMask;
    presence_.agentNameUtf8 = agentNameUtf8_;
}

bool AutonomousNotebookAgent::IsCommandAllowedByAgentScope(const std::string& cmdId, std::string& outReason) const {
    // Hard safety wall: agent can NEVER open another notebook, export/share, delete user content,
    // or alter account/security without explicit scope + user confirmation!
    static const std::set<std::string> kForbiddenWithoutExplicitConsent = {
        "archivo.abrir", "archivo.nuevo", "documento.eliminar", "pagina.eliminar",
        "objeto.eliminar", "exportar.pdf", "exportar.docx", "exportar.markdown",
        "seguridad.cifrar", "seguridad.bloquear", "colaboracion.publicar"
    };
    if (kForbiddenWithoutExplicitConsent.count(cmdId) > 0) {
        outReason = "Bloqueado por alcance del agente: '" + cmdId + "' requiere permiso explicito del usuario.";
        return false;
    }
    return true;
}

void AutonomousNotebookAgent::NotifyUserStrokeInZone(const DocRect& userStrokeBounds) {
    if (!presence_.visible) return;
    if (userStrokeBounds.Contains(presence_.x, presence_.y, 48.0)) {
        yieldedToUser_ = true;
        // Step aside cleanly so user writing is never obstructed or lost
        presence_.x = userStrokeBounds.Right() + 80.0;
    }
}

AgentRunReport AutonomousNotebookAgent::RunTask(
    const std::string& goalPromptUtf8,
    const AgentPlannerCallback& planner)
{
    AgentRunReport rep{};
    if (!planner) return rep;

    stopRequested_.store(false, std::memory_order_release);
    yieldedToUser_ = false;
    presence_.visible = true;
    presence_.agentNameUtf8 = agentNameUtf8_;

    const auto actor = CuadernU::Core::IdentidadAgente::AgenteConAmbitos(
        agentNameUtf8_, CuadernU::Core::CanalEjecucion::AgenteIntegrado, allowedScopes_, false);
    const auto tStart = std::chrono::steady_clock::now();

    for (std::size_t step = 0; step < budget_.maxSteps; ++step) {
        if (stopRequested_.load(std::memory_order_acquire)) {
            const auto tStop = std::chrono::steady_clock::now();
            rep.stoppedByUser = true;
            rep.stopLatencyMs = std::chrono::duration<double, std::milli>(tStop - tStart).count();
            break;
        }
        const auto elapsedMs = static_cast<std::uint64_t>(
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tStart).count());
        if (elapsedMs >= budget_.maxDurationMs) {
            rep.hitBudgetLimit = true;
            break;
        }

        // 1. OBSERVE: read structured session state via Phase 1 registry bridge
        const json obs = bridge_.DespacharJson({ { "operacion", "estado.describir" } }, actor);
        json obsWithGoal = obs;
        obsWithGoal["objetivo"] = goalPromptUtf8;
        obsWithGoal["cedio_paso_a_usuario"] = yieldedToUser_;

        // 2. THINK: ask model/planner for next step
        const AgentPlannedStep plan = planner(obsWithGoal, step, rep.auditTrail);

        // Move collaborator presence cursor visibly before acting
        presence_.x = plan.cursorTarget.x;
        presence_.y = plan.cursorTarget.y;
        if (plan.commandOrKeyIdUtf8.rfind("herramienta.", 0) == 0) {
            presence_.activeToolUtf8 = plan.commandOrKeyIdUtf8;
        }

        if (stopRequested_.load(std::memory_order_acquire)) {
            const auto tStop = std::chrono::steady_clock::now();
            rep.stoppedByUser = true;
            rep.stopLatencyMs = std::chrono::duration<double, std::milli>(tStop - tStart).count();
            break;
        }

        AgentAuditEntry audit{};
        audit.stepNumber = step + 1u;
        audit.thoughtUtf8 = plan.thoughtUtf8;
        audit.actionSummaryUtf8 = plan.operationUtf8 + ":" + plan.commandOrKeyIdUtf8;

        // 3. SCOPE GATE
        std::string scopeReason;
        if (plan.operationUtf8 == "comando.ejecutar" && !IsCommandAllowedByAgentScope(plan.commandOrKeyIdUtf8, scopeReason)) {
            audit.ok = false;
            audit.blockedByScope = true;
            audit.diagnosticUtf8 = scopeReason;
            ++rep.scopeRejections;
            rep.auditTrail.push_back(std::move(audit));
            continue;
        }

        // Snapshot existing object IDs before executing so RevertAllAgentActions() reverts ONLY agent-added objects!
        auto& ses = bridge_.Sesion();
        const bool isCanvas = (ses.doc.Mode() == DocumentMode::InfiniteCanvas);
        const std::size_t pgIdx = ses.activePageIndex;
        std::set<std::uint64_t> beforeIds;
        if (isCanvas) {
            for (const auto& o : ses.doc.CanvasObjects()) beforeIds.insert(o.id);
        } else if (pgIdx < ses.doc.Pages().size()) {
            for (const auto& o : ses.doc.Pages()[pgIdx].objects) beforeIds.insert(o.id);
        }

        // 4. ACT: execute via Phase 1 unified PuenteParidadAgente
        json req = { { "operacion", plan.operationUtf8 } };
        if (plan.operationUtf8 == "comando.ejecutar") {
            req["id"] = plan.commandOrKeyIdUtf8;
            req["params"] = plan.params;
        } else if (plan.operationUtf8 == "ajuste.escribir") {
            req["clave"] = plan.commandOrKeyIdUtf8;
            req["valor"] = plan.params.contains("valor") ? plan.params["valor"] : plan.params;
        } else if (plan.operationUtf8 == "interfaz.activar") {
            req["ruta"] = plan.commandOrKeyIdUtf8;
            req["params"] = plan.params;
        }

        const json result = bridge_.DespacharJson(req, actor);
        audit.ok = result.value("ok", false);
        audit.blockedByScope = result.value("permiso_denegado", false) || result.value("requiere_confirmacion", false);
        audit.diagnosticUtf8 = result.value("mensaje", result.value("error", ""));
        if (audit.blockedByScope) ++rep.scopeRejections;

        // Track newly created objects for surgical agent-only revert!
        if (audit.ok) {
            const ObjectTarget tgt{ isCanvas, pgIdx };
            if (isCanvas) {
                for (const auto& o : ses.doc.CanvasObjects()) {
                    if (beforeIds.count(o.id) == 0) {
                        agentCreatedObjectIds_.push_back(o.id);
                        agentCreatedTargets_.push_back({ tgt, o.id });
                    }
                }
            } else if (pgIdx < ses.doc.Pages().size()) {
                for (const auto& o : ses.doc.Pages()[pgIdx].objects) {
                    if (beforeIds.count(o.id) == 0) {
                        agentCreatedObjectIds_.push_back(o.id);
                        agentCreatedTargets_.push_back({ tgt, o.id });
                    }
                }
            }
        }

        ++rep.stepsExecuted;
        rep.auditTrail.push_back(std::move(audit));

        // 5. CHECK AUTONOMY LEVEL PAUSES / FINALITY
        if (plan.isFinal) {
            rep.completed = true;
            break;
        }
        if (level_ == AgentAutonomyLevel::StepByStep || (level_ == AgentAutonomyLevel::Tutor && plan.askUserQuestion)) {
            rep.pausedForStepOrTutor = true;
            rep.tutorPromptUtf8 = plan.tutorQuestionUtf8;
            break;
        }
    }

    if (!rep.completed && !rep.stoppedByUser && !rep.pausedForStepOrTutor && rep.stepsExecuted >= budget_.maxSteps) {
        rep.hitBudgetLimit = true;
    }
    presence_.visible = false;
    return rep;
}

std::size_t AutonomousNotebookAgent::RevertAllAgentActions() {
    auto& ses = bridge_.Sesion();
    std::size_t removed = 0;
    // Remove ONLY objects created by the agent, preserving concurrent user strokes!
    for (auto it = agentCreatedTargets_.rbegin(); it != agentCreatedTargets_.rend(); ++it) {
        const ObjectTarget tgt = it->first;
        const std::uint64_t objId = it->second;
        bool ok = false;
        if (tgt.isCanvas) ok = ses.doc.RemoveCanvasObject(objId);
        else if (tgt.pageIndex < ses.doc.Pages().size()) ok = ses.doc.RemovePageObject(tgt.pageIndex, objId);
        if (ok) ++removed;
    }
    agentCreatedObjectIds_.clear();
    agentCreatedTargets_.clear();
    if (removed > 0) {
        ses.doc.SetDirty(true);
        ses.doc.BumpRevision();
    }
    return removed;
}

bool ParseVaultLlmStepJson(
    const std::string& rawReplyUtf8,
    AgentPlannedStep& outStep,
    std::string* outErr)
{
    outStep = {};
    std::string body = rawReplyUtf8;
    // Strip optional ```json ... ``` fences safely
    const auto fenceStart = body.find("```");
    if (fenceStart != std::string::npos) {
        const auto nl = body.find('\n', fenceStart + 3u);
        const auto fenceEnd = body.rfind("```");
        if (nl != std::string::npos && fenceEnd != std::string::npos && fenceEnd > nl) {
            body = body.substr(nl + 1u, fenceEnd - (nl + 1u));
        }
    }
    const auto firstBrace = body.find('{');
    const auto lastBrace = body.rfind('}');
    if (firstBrace == std::string::npos || lastBrace == std::string::npos || lastBrace <= firstBrace) {
        if (outErr) *outErr = "Respuesta de IA sin objeto JSON valido.";
        return false;
    }
    json parsed = json::parse(body.substr(firstBrace, lastBrace - firstBrace + 1u), nullptr, false);
    if (!parsed.is_object()) {
        if (outErr) *outErr = "JSON mal formado devuelto por el proveedor de IA.";
        return false;
    }
    outStep.thoughtUtf8 = parsed.value("pensamiento", parsed.value("thought", std::string{}));
    outStep.operationUtf8 = parsed.value("operacion", parsed.value("operation", std::string{ "comando.ejecutar" }));
    outStep.commandOrKeyIdUtf8 = parsed.value("comando", parsed.value("command", parsed.value("id", std::string{})));
    if (parsed.contains("argumentos") && parsed["argumentos"].is_object()) {
        outStep.params = parsed["argumentos"];
    } else if (parsed.contains("params") && parsed["params"].is_object()) {
        outStep.params = parsed["params"];
    } else {
        outStep.params = json::object();
    }
    outStep.isFinal = parsed.value("terminar", parsed.value("final", false));
    outStep.askUserQuestion = parsed.value("preguntar_usuario", false);
    outStep.tutorQuestionUtf8 = parsed.value("pregunta_tutor", std::string{});
    if (parsed.contains("cursor") && parsed["cursor"].is_object()) {
        outStep.cursorTarget.x = parsed["cursor"].value("x", 120.0);
        outStep.cursorTarget.y = parsed["cursor"].value("y", 120.0);
    }
    if (outStep.commandOrKeyIdUtf8.empty() && !outStep.isFinal && !outStep.askUserQuestion) {
        if (outErr) *outErr = "Paso de IA sin 'comando' ni indicador de finalizacion.";
        return false;
    }
    return true;
}

AgentPlannerCallback CreateVaultLlmPlanner(
    const AiProviderVault& vault,
    std::string* outConfigErr)
{
    if (!vault.IsEnabled() || !vault.HasConfiguredCloudOrLocalProvider()) {
        if (outConfigErr) {
            *outConfigErr = "Configura y habilita una clave de API o un proveedor local (Ollama/LM Studio) en Proveedores IA antes de ejecutar el agente.";
        }
        return nullptr;
    }
    const AiProviderVault vaultCopy = vault;
    return [vaultCopy](
               const nlohmann::json& observationJson,
               std::size_t stepIndex,
               const std::vector<AgentAuditEntry>& history) -> AgentPlannedStep {
        static const std::string kSystemPrompt =
            "Eres el agente integrado de CuadernU. Responde UNICAMENTE con un objeto JSON valido con los campos: "
            "{\"pensamiento\":\"...\",\"operacion\":\"comando.ejecutar\",\"comando\":\"<id_del_registro>\","
            "\"argumentos\":{},\"terminar\":false}. Nunca inventes resultados matematicos sin pasar por CAS; "
            "nunca pidas comandos destructivos de archivo o seguridad.";

        json historyArr = json::array();
        for (const auto& h : history) {
            historyArr.push_back({
                { "paso", h.stepNumber },
                { "accion", h.actionSummaryUtf8 },
                { "ok", h.ok },
                { "diagnostico", h.diagnosticUtf8 }
            });
        }
        const json userPayload = {
            { "paso_actual", stepIndex + 1u },
            { "observacion", observationJson },
            { "historial", historyArr }
        };
        const AiQueryResult qr = vaultCopy.QueryWithFailover(kSystemPrompt, userPayload.dump());
        AgentPlannedStep step{};
        if (!qr.ok) {
            step.thoughtUtf8 = "Proveedor IA no respondio: " + qr.errorUtf8;
            step.operationUtf8 = "error";
            step.commandOrKeyIdUtf8.clear();
            step.isFinal = true;
            return step;
        }
        std::string parseErr;
        if (!ParseVaultLlmStepJson(qr.replyTextUtf8, step, &parseErr)) {
            step.thoughtUtf8 = "Respuesta de IA descartada sin modificar la pagina: " + parseErr;
            step.operationUtf8 = "error";
            step.commandOrKeyIdUtf8.clear();
            step.isFinal = true;
        }
        return step;
    };
}

} // namespace DocStudio::AiCanvas
