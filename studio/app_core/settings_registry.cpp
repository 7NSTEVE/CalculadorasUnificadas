#include "settings_registry.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace CuadernU::Core {

namespace {

std::uint64_t NowEpochSec() {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch()).count());
}

std::string PaperPatternToKey(DocStudio::PaperPattern p) {
    switch (p) {
    case DocStudio::PaperPattern::Plain:      return "liso";
    case DocStudio::PaperPattern::Ruled:      return "rayado";
    case DocStudio::PaperPattern::Grid:       return "cuadricula";
    case DocStudio::PaperPattern::Dots:       return "puntos";
    case DocStudio::PaperPattern::Millimeter: return "milimetrado";
    case DocStudio::PaperPattern::Isometric:  return "isometrico";
    case DocStudio::PaperPattern::LogLog:     return "loglog";
    case DocStudio::PaperPattern::Polar:      return "polar";
    case DocStudio::PaperPattern::SmithChart: return "smith";
    case DocStudio::PaperPattern::Cornell:    return "cornell";
    case DocStudio::PaperPattern::MusicStaff: return "pentagrama";
    }
    return "liso";
}

bool ParsePaperPatternKey(const std::string& s, DocStudio::PaperPattern& out) {
    if (s == "liso" || s == "plain") { out = DocStudio::PaperPattern::Plain; return true; }
    if (s == "rayado" || s == "ruled") { out = DocStudio::PaperPattern::Ruled; return true; }
    if (s == "cuadricula" || s == "grid") { out = DocStudio::PaperPattern::Grid; return true; }
    if (s == "puntos" || s == "dots") { out = DocStudio::PaperPattern::Dots; return true; }
    if (s == "milimetrado" || s == "millimeter") { out = DocStudio::PaperPattern::Millimeter; return true; }
    if (s == "isometrico" || s == "isometric") { out = DocStudio::PaperPattern::Isometric; return true; }
    if (s == "loglog") { out = DocStudio::PaperPattern::LogLog; return true; }
    if (s == "polar") { out = DocStudio::PaperPattern::Polar; return true; }
    if (s == "smith" || s == "smith_chart") { out = DocStudio::PaperPattern::SmithChart; return true; }
    if (s == "cornell") { out = DocStudio::PaperPattern::Cornell; return true; }
    if (s == "pentagrama" || s == "music" || s == "music_staff") { out = DocStudio::PaperPattern::MusicStaff; return true; }
    return false;
}

std::string PenStyleToKey(DocStudio::InkPenStyle st) {
    switch (st) {
    case DocStudio::InkPenStyle::Ballpoint:   return "boligrafo";
    case DocStudio::InkPenStyle::Fountain:    return "pluma";
    case DocStudio::InkPenStyle::Brush:       return "pincel";
    case DocStudio::InkPenStyle::Pencil:      return "lapiz";
    case DocStudio::InkPenStyle::Highlighter: return "resaltador";
    }
    return "pluma";
}

bool ParsePenStyleKey(const std::string& s, DocStudio::InkPenStyle& out) {
    if (s == "boligrafo" || s == "ballpoint") { out = DocStudio::InkPenStyle::Ballpoint; return true; }
    if (s == "pluma" || s == "fountain") { out = DocStudio::InkPenStyle::Fountain; return true; }
    if (s == "pincel" || s == "brush") { out = DocStudio::InkPenStyle::Brush; return true; }
    if (s == "lapiz" || s == "pencil") { out = DocStudio::InkPenStyle::Pencil; return true; }
    if (s == "resaltador" || s == "highlighter") { out = DocStudio::InkPenStyle::Highlighter; return true; }
    return false;
}

bool IsValidHexColor(const std::string& s) {
    std::string h = s;
    if (!h.empty() && h[0] == '#') h.erase(h.begin());
    if (h.size() != 6u && h.size() != 8u) return false;
    for (unsigned char c : h) {
        if (!std::isxdigit(c)) return false;
    }
    return true;
}

} // namespace

std::string TipoAjusteToString(TipoAjuste t) {
    switch (t) {
    case TipoAjuste::Booleano: return "boolean";
    case TipoAjuste::Entero:   return "integer";
    case TipoAjuste::Decimal:  return "number";
    case TipoAjuste::Texto:    return "string";
    case TipoAjuste::Opcion:   return "enum";
    case TipoAjuste::ColorHex: return "color_hex";
    }
    return "string";
}

std::string AlcanceAjusteToString(AlcanceAjuste a) {
    switch (a) {
    case AlcanceAjuste::Aplicacion:  return "aplicacion";
    case AlcanceAjuste::Cuaderno:    return "cuaderno";
    case AlcanceAjuste::Pagina:      return "pagina";
    case AlcanceAjuste::Herramienta: return "herramienta";
    }
    return "aplicacion";
}

void RegistroAjustes::Registrar(DescriptorAjuste desc) {
    if (desc.clave.empty()) return;
    auto it = indicePorClave_.find(desc.clave);
    if (it != indicePorClave_.end()) {
        ajustes_[it->second] = std::move(desc);
        return;
    }
    indicePorClave_[desc.clave] = ajustes_.size();
    ajustes_.push_back(std::move(desc));
}

const DescriptorAjuste* RegistroAjustes::Buscar(const std::string& clave) const {
    auto it = indicePorClave_.find(clave);
    return (it == indicePorClave_.end()) ? nullptr : &ajustes_[it->second];
}

bool RegistroAjustes::ValidarValor(const DescriptorAjuste& d, const nlohmann::json& v, std::string& outErr) const {
    switch (d.tipo) {
    case TipoAjuste::Booleano:
        if (!v.is_boolean()) { outErr = "Se esperaba valor booleano para '" + d.clave + "'."; return false; }
        return true;
    case TipoAjuste::Entero: {
        if (!v.is_number_integer()) { outErr = "Se esperaba valor entero para '" + d.clave + "'."; return false; }
        const double x = static_cast<double>(v.get<std::int64_t>());
        if (d.minimo.has_value() && x < *d.minimo) { outErr = "Valor por debajo del minimo para '" + d.clave + "'."; return false; }
        if (d.maximo.has_value() && x > *d.maximo) { outErr = "Valor por encima del maximo para '" + d.clave + "'."; return false; }
        return true;
    }
    case TipoAjuste::Decimal: {
        if (!v.is_number()) { outErr = "Se esperaba valor numerico para '" + d.clave + "'."; return false; }
        const double x = v.get<double>();
        if (!std::isfinite(x)) { outErr = "Valor numerico no finito."; return false; }
        if (d.minimo.has_value() && x < *d.minimo) { outErr = "Valor por debajo del minimo para '" + d.clave + "'."; return false; }
        if (d.maximo.has_value() && x > *d.maximo) { outErr = "Valor por encima del maximo para '" + d.clave + "'."; return false; }
        return true;
    }
    case TipoAjuste::Texto:
        if (!v.is_string()) { outErr = "Se esperaba texto para '" + d.clave + "'."; return false; }
        return true;
    case TipoAjuste::Opcion: {
        if (!v.is_string()) { outErr = "Se esperaba opcion de texto para '" + d.clave + "'."; return false; }
        const std::string sv = v.get<std::string>();
        if (!d.opcionesPermitidas.empty() &&
            std::find(d.opcionesPermitidas.begin(), d.opcionesPermitidas.end(), sv) == d.opcionesPermitidas.end()) {
            outErr = "Opcion invalida '" + sv + "' para '" + d.clave + "'.";
            return false;
        }
        return true;
    }
    case TipoAjuste::ColorHex:
        if (!v.is_string() || !IsValidHexColor(v.get<std::string>())) {
            outErr = "Se esperaba color hexadecimal (#RRGGBB o #RRGGBBAA) para '" + d.clave + "'.";
            return false;
        }
        return true;
    }
    return false;
}

ResultadoAjuste RegistroAjustes::Leer(
    const SesionDocumento& sesion,
    const std::string& clave,
    const IdentidadAgente& actor) const
{
    ResultadoAjuste r{};
    r.clave = clave;
    const auto ev = sesion.gestorPermisos.Evaluar(actor, AmbitoPermiso::Leer, false, "leer ajuste " + clave);
    if (!ev.permitido) {
        r.permisoDenegado = ev.permisoDenegado;
        r.mensaje = ev.razon;
        return r;
    }
    const auto* d = Buscar(clave);
    if (!d || !d->leer) {
        r.mensaje = "Ajuste desconocido: " + clave;
        return r;
    }
    r.ok = true;
    r.valorActual = d->leer(sesion);
    r.mensaje = "OK";
    return r;
}

ResultadoAjuste RegistroAjustes::Escribir(
    SesionDocumento& sesion,
    const std::string& clave,
    const nlohmann::json& valor,
    const IdentidadAgente& actor)
{
    ResultadoAjuste r{};
    r.clave = clave;
    const auto* d = Buscar(clave);
    if (!d || !d->escribir || !d->leer) {
        r.mensaje = "Ajuste desconocido: " + clave;
        return r;
    }

    const auto ev = sesion.gestorPermisos.Evaluar(
        actor, d->ambitoPermiso, d->requiereConfirmacion, "modificar ajuste '" + clave + "'");
    if (!ev.permitido) {
        r.permisoDenegado = ev.permisoDenegado;
        r.requiereConfirmacion = ev.requiereConfirmacion;
        r.mensaje = ev.razon;
        sesion.bitacora.Registrar(actor, "permiso_denegado", clave, false, ev.razon, { { "valor_intentado", valor } });
        return r;
    }

    std::string valErr;
    if (!ValidarValor(*d, valor, valErr)) {
        r.mensaje = valErr;
        sesion.bitacora.Registrar(actor, "ajuste", clave, false, valErr, { { "valor_intentado", valor } });
        return r;
    }

    // Respaldo automatico antes del primer cambio hecho por un agente no-humano
    if (actor.canal != CanalEjecucion::UsuarioGui && !respaldoAutomaticoPreAgenteCreado_) {
        CrearPuntoRestauracion(sesion, "Ajustes del usuario antes de cambios de agente", actor);
        respaldoAutomaticoPreAgenteCreado_ = true;
    }

    r.valorAnterior = d->leer(sesion);
    std::string writeErr;
    if (!d->escribir(sesion, valor, writeErr)) {
        r.mensaje = writeErr.empty() ? "No se pudo aplicar el ajuste." : writeErr;
        sesion.bitacora.Registrar(actor, "ajuste", clave, false, r.mensaje, { { "valor_intentado", valor } });
        return r;
    }

    r.ok = true;
    r.valorActual = d->leer(sesion);
    r.mensaje = "Ajuste actualizado";
    sesion.bitacora.Registrar(actor, "ajuste", clave, true, r.mensaje, {
        { "anterior", r.valorAnterior },
        { "actual", r.valorActual }
    });
    sesion.EmitirEvento("ajuste.cambiado", {
        { "clave", clave },
        { "anterior", r.valorAnterior },
        { "actual", r.valorActual },
        { "actor", actor.actorId }
    });
    if (sesion.onStateChanged) sesion.onStateChanged("ajuste." + clave);
    return r;
}

nlohmann::json RegistroAjustes::CapturarInstantanea(const SesionDocumento& sesion) const {
    nlohmann::json snap = nlohmann::json::object();
    for (const auto& d : ajustes_) {
        if (d.leer) {
            snap[d.clave] = d.leer(sesion);
        }
    }
    return snap;
}

std::string RegistroAjustes::CrearPuntoRestauracion(
    const SesionDocumento& sesion,
    const std::string& etiqueta,
    const IdentidadAgente& actor)
{
    PuntoRestauracionAjustes pt{};
    pt.id = "snap_aj_" + std::to_string(nextPuntoSeq_++);
    pt.etiqueta = etiqueta.empty() ? "Respaldo de ajustes" : etiqueta;
    pt.actorId = actor.actorId;
    pt.timestampEpochSec = NowEpochSec();
    pt.instantanea = CapturarInstantanea(sesion);
    puntos_.push_back(std::move(pt));
    if (puntos_.size() > 32u) {
        puntos_.erase(puntos_.begin());
    }
    return puntos_.back().id;
}

ResultadoAjuste RegistroAjustes::RestaurarPunto(
    SesionDocumento& sesion,
    const std::string& puntoId,
    const IdentidadAgente& actor)
{
    ResultadoAjuste r{};
    r.clave = "ajustes.restaurar";
    const auto ev = sesion.gestorPermisos.Evaluar(
        actor, AmbitoPermiso::CambiarAjustes, false, "restaurar ajustes previos");
    if (!ev.permitido) {
        r.permisoDenegado = ev.permisoDenegado;
        r.mensaje = ev.razon;
        return r;
    }

    const PuntoRestauracionAjustes* found = nullptr;
    for (const auto& p : puntos_) {
        if (p.id == puntoId) { found = &p; break; }
    }
    if (!found) {
        r.mensaje = "Punto de restauracion no encontrado: " + puntoId;
        return r;
    }

    std::size_t restored = 0;
    for (const auto& d : ajustes_) {
        if (!d.escribir || !found->instantanea.contains(d.clave)) continue;
        std::string err;
        if (d.escribir(sesion, found->instantanea[d.clave], err)) {
            ++restored;
        }
    }

    r.ok = true;
    r.valorActual = nlohmann::json{ { "punto_id", found->id }, { "ajustes_restaurados", restored } };
    r.mensaje = "Ajustes restaurados (" + std::to_string(restored) + " claves)";
    sesion.bitacora.Registrar(actor, "ajuste", "ajustes.restaurar", true, r.mensaje, r.valorActual);
    sesion.EmitirEvento("ajuste.restaurado", r.valorActual);
    if (sesion.onStateChanged) sesion.onStateChanged("ajuste.restaurado");
    return r;
}

ResultadoAjuste RegistroAjustes::RestaurarAjustesPreviosUsuario(
    SesionDocumento& sesion,
    const IdentidadAgente& actor)
{
    if (puntos_.empty()) {
        ResultadoAjuste r{};
        r.clave = "ajustes.restaurar";
        r.mensaje = "No hay puntos de restauracion guardados.";
        return r;
    }
    return RestaurarPunto(sesion, puntos_.front().id, actor);
}

nlohmann::json RegistroAjustes::ExportarCatalogoJson(const SesionDocumento* sesionOpcional) const {
    nlohmann::json arr = nlohmann::json::array();
    for (const auto& d : ajustes_) {
        nlohmann::json item = {
            { "clave", d.clave },
            { "nombre_es", d.nombreEs },
            { "nombre_en", d.nombreEn },
            { "descripcion_es", d.descripcionEs },
            { "descripcion_en", d.descripcionEn },
            { "categoria", d.categoria },
            { "tipo", TipoAjusteToString(d.tipo) },
            { "alcance", AlcanceAjusteToString(d.alcance) },
            { "valor_por_defecto", d.valorPorDefecto },
            { "ambito_permiso", AmbitoPermisoToString(d.ambitoPermiso) },
            { "requiere_confirmacion", d.requiereConfirmacion }
        };
        if (d.minimo.has_value()) item["minimo"] = *d.minimo;
        if (d.maximo.has_value()) item["maximo"] = *d.maximo;
        if (!d.opcionesPermitidas.empty()) item["opciones"] = d.opcionesPermitidas;
        if (sesionOpcional && d.leer) item["valor_actual"] = d.leer(*sesionOpcional);
        arr.push_back(std::move(item));
    }
    return arr;
}

void RegistroAjustes::RegistrarAjustesDefault() {
    ajustes_.clear();
    indicePorClave_.clear();

    // ---------------- Apariencia ----------------
    Registrar({
        "apariencia.tema", "Tema visual", "Visual theme",
        "Perfil de color de la interfaz y el lienzo.", "Color theme profile for UI and canvas.",
        "Apariencia", TipoAjuste::Opcion, AlcanceAjuste::Aplicacion,
        "porcelana-claro", std::nullopt, std::nullopt,
        { "porcelana-claro", "pizarra-oscura", "alto-contraste", "papel-calido" },
        AmbitoPermiso::CambiarAjustes, false,
        [](const SesionDocumento& s) { return nlohmann::json(s.uiPrefs.themeProfileIdUtf8); },
        [](SesionDocumento& s, const nlohmann::json& v, std::string&) {
            const std::string t = v.get<std::string>();
            s.uiPrefs.themeProfileIdUtf8 = t;
            if (t == "pizarra-oscura") { s.apariencia.modo = 1; s.apariencia.aumentarContraste = false; }
            else if (t == "alto-contraste") { s.apariencia.modo = 2; s.apariencia.aumentarContraste = true; s.apariencia.reducirTransparencia = true; }
            else { s.apariencia.modo = 0; s.apariencia.aumentarContraste = false; }
            return true;
        }
    });

    Registrar({
        "apariencia.opacidad_vidrio", "Opacidad del material transl\xC3\xBA""cido", "Glass surface opacity",
        "Nivel de transparencia del material de controles (0.0 a 1.0).", "Control surface glass opacity (0.0 to 1.0).",
        "Apariencia", TipoAjuste::Decimal, AlcanceAjuste::Aplicacion,
        0.36, 0.0, 1.0, {}, AmbitoPermiso::CambiarAjustes, false,
        [](const SesionDocumento& s) { return nlohmann::json(static_cast<double>(s.apariencia.opacidadVidrio)); },
        [](SesionDocumento& s, const nlohmann::json& v, std::string&) {
            s.apariencia.opacidadVidrio = static_cast<float>(std::clamp(v.get<double>(), 0.0, 1.0));
            return true;
        }
    });

    Registrar({
        "apariencia.reducir_transparencia", "Reducir transparencia", "Reduce transparency",
        "Usa superficies opacas de alto contraste.", "Use opaque high-legibility surfaces.",
        "Apariencia", TipoAjuste::Booleano, AlcanceAjuste::Aplicacion,
        false, std::nullopt, std::nullopt, {}, AmbitoPermiso::CambiarAjustes, false,
        [](const SesionDocumento& s) { return nlohmann::json(s.apariencia.reducirTransparencia); },
        [](SesionDocumento& s, const nlohmann::json& v, std::string&) { s.apariencia.reducirTransparencia = v.get<bool>(); return true; }
    });

    Registrar({
        "apariencia.aumentar_contraste", "Aumentar contraste", "Increase contrast",
        "Refuerza bordes y contraste de etiquetas.", "Strengthen borders and label contrast.",
        "Apariencia", TipoAjuste::Booleano, AlcanceAjuste::Aplicacion,
        false, std::nullopt, std::nullopt, {}, AmbitoPermiso::CambiarAjustes, false,
        [](const SesionDocumento& s) { return nlohmann::json(s.apariencia.aumentarContraste); },
        [](SesionDocumento& s, const nlohmann::json& v, std::string&) { s.apariencia.aumentarContraste = v.get<bool>(); return true; }
    });

    Registrar({
        "apariencia.reducir_movimiento", "Reducir movimiento", "Reduce motion",
        "Desactiva animaciones y transiciones prolongadas.", "Disable extended animations and transitions.",
        "Apariencia", TipoAjuste::Booleano, AlcanceAjuste::Aplicacion,
        false, std::nullopt, std::nullopt, {}, AmbitoPermiso::CambiarAjustes, false,
        [](const SesionDocumento& s) { return nlohmann::json(s.apariencia.reducirMovimiento); },
        [](SesionDocumento& s, const nlohmann::json& v, std::string&) { s.apariencia.reducirMovimiento = v.get<bool>(); return true; }
    });

    Registrar({
        "apariencia.css_personalizado", "Hoja de estilo personalizada", "Custom CSS snippet",
        "Estilos personalizados para exportaci\xC3\xB3n y vista de lectura.", "Custom CSS styles for export and reading view.",
        "Apariencia", TipoAjuste::Texto, AlcanceAjuste::Aplicacion,
        "", std::nullopt, std::nullopt, {}, AmbitoPermiso::CambiarAjustes, false,
        [](const SesionDocumento& s) { return nlohmann::json(s.uiPrefs.customCssSnippetUtf8); },
        [](SesionDocumento& s, const nlohmann::json& v, std::string&) { s.uiPrefs.customCssSnippetUtf8 = v.get<std::string>(); return true; }
    });

    // ---------------- Barra y Paneles ----------------
    Registrar({
        "barra.orientacion", "Orientaci\xC3\xB3n de barra", "Toolbar orientation",
        "Posici\xC3\xB3n de la barra principal (superior, izquierda o derecha).", "Primary toolbar dock orientation (top, left, right).",
        "Interfaz", TipoAjuste::Opcion, AlcanceAjuste::Aplicacion,
        "superior", std::nullopt, std::nullopt, { "superior", "izquierda", "derecha" },
        AmbitoPermiso::CambiarAjustes, false,
        [](const SesionDocumento& s) {
            static constexpr const char* kOri[3] = { "superior", "izquierda", "derecha" };
            return nlohmann::json(kOri[std::clamp(s.uiPrefs.toolbarOrientation, 0, 2)]);
        },
        [](SesionDocumento& s, const nlohmann::json& v, std::string&) {
            const std::string o = v.get<std::string>();
            s.uiPrefs.toolbarOrientation = (o == "izquierda") ? 1 : ((o == "derecha") ? 2 : 0);
            return true;
        }
    });

    Registrar({
        "interfaz.barra_lateral", "Barra lateral visible", "Sidebar visible",
        "Muestra u oculta el panel lateral de p\xC3\xA1ginas.", "Show or hide the pages sidebar.",
        "Interfaz", TipoAjuste::Booleano, AlcanceAjuste::Aplicacion,
        true, std::nullopt, std::nullopt, {}, AmbitoPermiso::CambiarAjustes, false,
        [](const SesionDocumento& s) { return nlohmann::json(s.paneles.barraLateralVisible); },
        [](SesionDocumento& s, const nlohmann::json& v, std::string&) { s.paneles.barraLateralVisible = v.get<bool>(); return true; }
    });

    Registrar({
        "interfaz.inspector", "Inspector visible", "Inspector visible",
        "Muestra u oculta el panel inspector derecho.", "Show or hide the right inspector panel.",
        "Interfaz", TipoAjuste::Booleano, AlcanceAjuste::Aplicacion,
        false, std::nullopt, std::nullopt, {}, AmbitoPermiso::CambiarAjustes, false,
        [](const SesionDocumento& s) { return nlohmann::json(s.paneles.inspectorVisible); },
        [](SesionDocumento& s, const nlohmann::json& v, std::string&) { s.paneles.inspectorVisible = v.get<bool>(); return true; }
    });

    Registrar({
        "interfaz.pestana_inspector", "Pesta\xC3\xB1""a activa del inspector", "Active inspector tab",
        "\xC3\x8Dndice de pesta\xC3\xB1""a del inspector (0 a 5).", "Inspector tab index (0 to 5).",
        "Interfaz", TipoAjuste::Entero, AlcanceAjuste::Aplicacion,
        0, 0.0, 5.0, {}, AmbitoPermiso::CambiarAjustes, false,
        [](const SesionDocumento& s) { return nlohmann::json(s.paneles.pestanaInspector); },
        [](SesionDocumento& s, const nlohmann::json& v, std::string&) { s.paneles.pestanaInspector = std::clamp(v.get<int>(), 0, 5); return true; }
    });

    Registrar({
        "interfaz.minimapa", "Minimapa de lienzo", "Canvas minimap",
        "Muestra el minimapa espacial en modo lienzo.", "Show spatial minimap in infinite canvas mode.",
        "Interfaz", TipoAjuste::Booleano, AlcanceAjuste::Aplicacion,
        false, std::nullopt, std::nullopt, {}, AmbitoPermiso::CambiarAjustes, false,
        [](const SesionDocumento& s) { return nlohmann::json(s.paneles.minimapaVisible); },
        [](SesionDocumento& s, const nlohmann::json& v, std::string&) { s.paneles.minimapaVisible = v.get<bool>(); return true; }
    });

    Registrar({
        "interfaz.modo_concentracion", "Modo concentraci\xC3\xB3n", "Focus mode",
        "Oculta paneles secundarios para escribir sin distracciones.", "Hide secondary panels for distraction-free writing.",
        "Interfaz", TipoAjuste::Booleano, AlcanceAjuste::Aplicacion,
        false, std::nullopt, std::nullopt, {}, AmbitoPermiso::CambiarAjustes, false,
        [](const SesionDocumento& s) { return nlohmann::json(s.paneles.modoConcentracion); },
        [](SesionDocumento& s, const nlohmann::json& v, std::string&) { s.paneles.modoConcentracion = v.get<bool>(); return true; }
    });

    Registrar({
        "interfaz.mostrar_experimentales", "Mostrar funciones experimentales", "Show experimental features",
        "Habilita visibilidad de funciones en prueba o simuladas (apagado por defecto).", "Show experimental or preview features (off by default).",
        "Interfaz", TipoAjuste::Booleano, AlcanceAjuste::Aplicacion,
        false, std::nullopt, std::nullopt, {}, AmbitoPermiso::CambiarAjustes, false,
        [](const SesionDocumento& s) { return nlohmann::json(s.showExperimental); },
        [](SesionDocumento& s, const nlohmann::json& v, std::string&) {
            s.showExperimental = v.get<bool>();
            s.uiPrefs.showExperimentalFeatures = s.showExperimental;
            return true;
        }
    });

    // ---------------- Tinta y Plumas ----------------
    Registrar({
        "tinta.herramienta", "Herramienta activa", "Active tool",
        "Herramienta seleccionada en el lienzo.", "Currently selected canvas tool.",
        "Tinta", TipoAjuste::Opcion, AlcanceAjuste::Herramienta,
        "lapiz", std::nullopt, std::nullopt,
        { "mano", "lapiz", "resaltador", "borrador", "lazo", "laser", "rectangulo", "flecha", "texto", "recorte" },
        AmbitoPermiso::CambiarAjustes, false,
        [](const SesionDocumento& s) { return nlohmann::json(HerramientaActivaToString(s.herramientaActiva)); },
        [](SesionDocumento& s, const nlohmann::json& v, std::string&) {
            s.herramientaActiva = ParseHerramientaActiva(v.get<std::string>());
            return true;
        }
    });

    Registrar({
        "tinta.estilo", "Estilo de pluma", "Pen style",
        "Tipo de trazo (boligrafo, pluma, pincel, lapiz, resaltador).", "Stroke tip style (ballpoint, fountain, brush, pencil, highlighter).",
        "Tinta", TipoAjuste::Opcion, AlcanceAjuste::Herramienta,
        "pluma", std::nullopt, std::nullopt,
        { "boligrafo", "pluma", "pincel", "lapiz", "resaltador" },
        AmbitoPermiso::CambiarAjustes, false,
        [](const SesionDocumento& s) { return nlohmann::json(PenStyleToKey(s.penStyle)); },
        [](SesionDocumento& s, const nlohmann::json& v, std::string& err) {
            if (!ParsePenStyleKey(v.get<std::string>(), s.penStyle)) { err = "Estilo de pluma invalido."; return false; }
            return true;
        }
    });

    Registrar({
        "tinta.color", "Color de tinta", "Ink color",
        "Color activo en formato hexadecimal #RRGGBBAA.", "Active ink color in #RRGGBBAA hex format.",
        "Tinta", TipoAjuste::ColorHex, AlcanceAjuste::Herramienta,
        "#1A73E8FF", std::nullopt, std::nullopt, {}, AmbitoPermiso::CambiarAjustes, false,
        [](const SesionDocumento& s) { return nlohmann::json(SesionDocumento::FormatColorHex(s.penColor)); },
        [](SesionDocumento& s, const nlohmann::json& v, std::string&) {
            s.penColor = SesionDocumento::ParseColorHex(v.get<std::string>(), s.penColor);
            return true;
        }
    });

    Registrar({
        "tinta.grosor", "Grosor de trazo", "Stroke width",
        "Grosor activo en puntos (0.5 a 36.0).", "Active stroke width in points (0.5 to 36.0).",
        "Tinta", TipoAjuste::Decimal, AlcanceAjuste::Herramienta,
        2.6, 0.5, 36.0, {}, AmbitoPermiso::CambiarAjustes, false,
        [](const SesionDocumento& s) { return nlohmann::json(s.penWidth); },
        [](SesionDocumento& s, const nlohmann::json& v, std::string&) { s.penWidth = std::clamp(v.get<double>(), 0.5, 36.0); return true; }
    });

    Registrar({
        "tinta.opacidad", "Opacidad de tinta", "Ink opacity",
        "Opacidad del trazo entre 0.1 y 1.0.", "Stroke opacity between 0.1 and 1.0.",
        "Tinta", TipoAjuste::Decimal, AlcanceAjuste::Herramienta,
        1.0, 0.1, 1.0, {}, AmbitoPermiso::CambiarAjustes, false,
        [](const SesionDocumento& s) { return nlohmann::json(s.penOpacity); },
        [](SesionDocumento& s, const nlohmann::json& v, std::string&) { s.penOpacity = std::clamp(v.get<double>(), 0.1, 1.0); return true; }
    });

    Registrar({
        "tinta.estabilizacion", "Estabilizaci\xC3\xB3n de trazo", "Stroke stabilization",
        "Factor de suavizado de pulso (0.0 a 1.0).", "Handwriting stabilization smoothing factor (0.0 to 1.0).",
        "Tinta", TipoAjuste::Decimal, AlcanceAjuste::Herramienta,
        0.65, 0.0, 1.0, {}, AmbitoPermiso::CambiarAjustes, false,
        [](const SesionDocumento& s) { return nlohmann::json(s.penStabilization); },
        [](SesionDocumento& s, const nlohmann::json& v, std::string&) {
            s.penStabilization = std::clamp(v.get<double>(), 0.0, 1.0);
            s.keymapProfile.penStabilization = s.penStabilization;
            return true;
        }
    });

    Registrar({
        "tinta.formas_al_mantener", "Formas al mantener quieto", "Hold to snap shapes",
        "Convierte trazos en figuras al mantener el l\xC3\xA1piz quieto (apagado por defecto).", "Snap strokes into geometric shapes on hold (off by default).",
        "Tinta", TipoAjuste::Booleano, AlcanceAjuste::Herramienta,
        false, std::nullopt, std::nullopt, {}, AmbitoPermiso::CambiarAjustes, false,
        [](const SesionDocumento& s) { return nlohmann::json(s.snapShapes); },
        [](SesionDocumento& s, const nlohmann::json& v, std::string&) {
            s.snapShapes = v.get<bool>();
            s.uiPrefs.snapShapesEnabled = s.snapShapes;
            return true;
        }
    });

    Registrar({
        "tinta.tachar_para_borrar", "Tachar para borrar", "Scribble to erase",
        "Un garabato encima borra trazos de tinta (apagado por defecto).", "Scribble gesture erases ink strokes only (off by default).",
        "Tinta", TipoAjuste::Booleano, AlcanceAjuste::Herramienta,
        false, std::nullopt, std::nullopt, {}, AmbitoPermiso::CambiarAjustes, false,
        [](const SesionDocumento& s) { return nlohmann::json(s.scribbleEraseEnabled); },
        [](SesionDocumento& s, const nlohmann::json& v, std::string&) {
            s.scribbleEraseEnabled = v.get<bool>();
            s.uiPrefs.scribbleEraseEnabled = s.scribbleEraseEnabled;
            return true;
        }
    });

    Registrar({
        "tinta.ajustar_cuadricula", "Ajustar a cuadr\xC3\xAD""cula", "Snap to grid",
        "Ajusta figuras y objetos a la cuadr\xC3\xAD""cula del papel.", "Snap shapes and objects to the paper grid.",
        "Tinta", TipoAjuste::Booleano, AlcanceAjuste::Herramienta,
        false, std::nullopt, std::nullopt, {}, AmbitoPermiso::CambiarAjustes, false,
        [](const SesionDocumento& s) { return nlohmann::json(s.snapToGrid); },
        [](SesionDocumento& s, const nlohmann::json& v, std::string&) { s.snapToGrid = v.get<bool>(); return true; }
    });

    Registrar({
        "tinta.borrador_parcial", "Borrador de precisi\xC3\xB3n", "Precision partial eraser",
        "Divide trazos por segmento en vez de borrar el trazo entero.", "Split ink strokes by pixel segment instead of whole-stroke erase.",
        "Tinta", TipoAjuste::Booleano, AlcanceAjuste::Herramienta,
        false, std::nullopt, std::nullopt, {}, AmbitoPermiso::CambiarAjustes, false,
        [](const SesionDocumento& s) { return nlohmann::json(s.eraserActionMode == DocStudio::EraserActionMode::PartialPixel); },
        [](SesionDocumento& s, const nlohmann::json& v, std::string&) {
            s.eraserActionMode = v.get<bool>() ? DocStudio::EraserActionMode::PartialPixel : DocStudio::EraserActionMode::WholeStroke;
            return true;
        }
    });

    Registrar({
        "tinta.filtro_borrador", "Filtro del borrador", "Eraser filter",
        "Objetos afectados por el borrador (todo, solo_resaltador, solo_tinta, solo_formas).", "Objects targeted by eraser.",
        "Tinta", TipoAjuste::Opcion, AlcanceAjuste::Herramienta,
        "todo", std::nullopt, std::nullopt, { "todo", "solo_resaltador", "solo_tinta", "solo_formas" },
        AmbitoPermiso::CambiarAjustes, false,
        [](const SesionDocumento& s) {
            static constexpr const char* kF[4] = { "todo", "solo_resaltador", "solo_tinta", "solo_formas" };
            return nlohmann::json(kF[static_cast<std::size_t>(s.eraserFilterMode) % 4u]);
        },
        [](SesionDocumento& s, const nlohmann::json& v, std::string&) {
            const std::string f = v.get<std::string>();
            if (f == "solo_resaltador") s.eraserFilterMode = DocStudio::EraserFilterMode::HighlighterOnly;
            else if (f == "solo_tinta") s.eraserFilterMode = DocStudio::EraserFilterMode::InkOnly;
            else if (f == "solo_formas") s.eraserFilterMode = DocStudio::EraserFilterMode::ShapesOnly;
            else s.eraserFilterMode = DocStudio::EraserFilterMode::All;
            return true;
        }
    });

    // Plumas favoritas (0..3) — color y grosor personalizables por persona o agente
    for (std::size_t i = 0; i < 4u; ++i) {
        const std::string prefix = "pluma.favoritas." + std::to_string(i);
        Registrar({
            prefix + ".color", "Color pluma favorita " + std::to_string(i + 1), "Favorite pen " + std::to_string(i + 1) + " color",
            "Color hexadecimal de la pluma favorita " + std::to_string(i + 1) + ".", "Hex color for favorite pen slot " + std::to_string(i + 1) + ".",
            "Plumas favoritas", TipoAjuste::ColorHex, AlcanceAjuste::Herramienta,
            "#1A73E8FF", std::nullopt, std::nullopt, {}, AmbitoPermiso::CambiarAjustes, false,
            [i](const SesionDocumento& s) {
                return nlohmann::json(i < s.plumasFavoritas.size() ? s.plumasFavoritas[i].colorHex : "#1A73E8FF");
            },
            [i](SesionDocumento& s, const nlohmann::json& v, std::string&) {
                if (s.plumasFavoritas.size() <= i) s.plumasFavoritas.resize(i + 1u);
                s.plumasFavoritas[i].colorHex = v.get<std::string>();
                return true;
            }
        });
        Registrar({
            prefix + ".grosor", "Grosor pluma favorita " + std::to_string(i + 1), "Favorite pen " + std::to_string(i + 1) + " width",
            "Grosor en puntos de la pluma favorita " + std::to_string(i + 1) + ".", "Stroke width for favorite pen slot " + std::to_string(i + 1) + ".",
            "Plumas favoritas", TipoAjuste::Decimal, AlcanceAjuste::Herramienta,
            2.6, 0.5, 36.0, {}, AmbitoPermiso::CambiarAjustes, false,
            [i](const SesionDocumento& s) {
                return nlohmann::json(i < s.plumasFavoritas.size() ? s.plumasFavoritas[i].grosor : 2.6);
            },
            [i](SesionDocumento& s, const nlohmann::json& v, std::string&) {
                if (s.plumasFavoritas.size() <= i) s.plumasFavoritas.resize(i + 1u);
                s.plumasFavoritas[i].grosor = std::clamp(v.get<double>(), 0.5, 36.0);
                return true;
            }
        });
    }

    // ---------------- Documento y Pagina ----------------
    Registrar({
        "documento.doble_pagina", "Vista doble p\xC3\xA1gina", "Double-page spread",
        "Muestra dos p\xC3\xA1ginas lado a lado en modo libro.", "Display two pages side-by-side in book spread view.",
        "Documento", TipoAjuste::Booleano, AlcanceAjuste::Cuaderno,
        false, std::nullopt, std::nullopt, {}, AmbitoPermiso::CambiarAjustes, false,
        [](const SesionDocumento& s) { return nlohmann::json(s.doc.DoublePageSpread()); },
        [](SesionDocumento& s, const nlohmann::json& v, std::string&) { s.doc.SetDoublePageSpread(v.get<bool>()); return true; }
    });

    Registrar({
        "pagina.patron_papel", "Plantilla de papel", "Paper template",
        "Patr\xC3\xB3n de fondo de la p\xC3\xA1gina o lienzo actual.", "Background ruling pattern for active page or canvas.",
        "Documento", TipoAjuste::Opcion, AlcanceAjuste::Pagina,
        "liso", std::nullopt, std::nullopt,
        { "liso", "rayado", "cuadricula", "puntos", "milimetrado", "isometrico", "loglog", "polar", "smith", "cornell", "pentagrama" },
        AmbitoPermiso::EditarContenido, false,
        [](const SesionDocumento& s) {
            if (s.doc.Mode() == DocStudio::DocumentMode::InfiniteCanvas) {
                return nlohmann::json(PaperPatternToKey(s.doc.CanvasBackground()));
            }
            const std::size_t pg = s.doc.Pages().empty() ? 0u : (std::min)(s.activePageIndex, s.doc.Pages().size() - 1u);
            return nlohmann::json(s.doc.Pages().empty() ? "liso" : PaperPatternToKey(s.doc.Pages()[pg].background));
        },
        [](SesionDocumento& s, const nlohmann::json& v, std::string& err) {
            DocStudio::PaperPattern pat{};
            if (!ParsePaperPatternKey(v.get<std::string>(), pat)) { err = "Patron de papel invalido."; return false; }
            return s.cmdStack.Execute(s.doc, std::make_unique<DocStudio::SetBackgroundCommand>(s.CurrentTarget(), pat));
        }
    });

    Registrar({
        "pdf.direccion_desplazamiento", "Direcci\xC3\xB3n de desplazamiento PDF", "PDF scroll direction",
        "Desplazamiento vertical u horizontal en documentos paginados.", "Vertical or horizontal scroll direction for paginated PDFs.",
        "Documento", TipoAjuste::Opcion, AlcanceAjuste::Cuaderno,
        "vertical", std::nullopt, std::nullopt, { "vertical", "horizontal" },
        AmbitoPermiso::CambiarAjustes, false,
        [](const SesionDocumento& s) {
            return nlohmann::json(s.flexcilOverlay.ScrollDirection() == DocStudio::PdfScrollDirection::Horizontal ? "horizontal" : "vertical");
        },
        [](SesionDocumento& s, const nlohmann::json& v, std::string&) {
            s.flexcilOverlay.SetScrollDirection(
                v.get<std::string>() == "horizontal" ? DocStudio::PdfScrollDirection::Horizontal : DocStudio::PdfScrollDirection::Vertical);
            return true;
        }
    });

    // ---------------- Accesibilidad ----------------
    Registrar({
        "accesibilidad.regla_lectura", "Regla de lectura enfocada", "Reading ruler",
        "Activa la banda de lectura enfocada sobre el documento.", "Enable focused reading ruler guide band.",
        "Accesibilidad", TipoAjuste::Booleano, AlcanceAjuste::Aplicacion,
        false, std::nullopt, std::nullopt, {}, AmbitoPermiso::CambiarAjustes, false,
        [](const SesionDocumento& s) { return nlohmann::json(s.uiPrefs.accessibility.readingRulerEnabled); },
        [](SesionDocumento& s, const nlohmann::json& v, std::string&) { s.uiPrefs.accessibility.readingRulerEnabled = v.get<bool>(); return true; }
    });

    Registrar({
        "accesibilidad.altura_regla_px", "Altura de regla de lectura", "Reading ruler height",
        "Altura en p\xC3\xADxeles de la ventana de lectura (32 a 240).", "Height in pixels of reading ruler band (32 to 240).",
        "Accesibilidad", TipoAjuste::Entero, AlcanceAjuste::Aplicacion,
        76, 32.0, 240.0, {}, AmbitoPermiso::CambiarAjustes, false,
        [](const SesionDocumento& s) { return nlohmann::json(s.uiPrefs.accessibility.readingRulerHeightPx); },
        [](SesionDocumento& s, const nlohmann::json& v, std::string&) { s.uiPrefs.accessibility.readingRulerHeightPx = std::clamp(v.get<int>(), 32, 240); return true; }
    });

    Registrar({
        "accesibilidad.modo_dislexia", "Modo lectura amigable (dislexia)", "Dyslexia-friendly reading mode",
        "Usa tipograf\xC3\xAD""a y espaciado optimizado para lectura.", "Use dyslexia-friendly typography and spacing.",
        "Accesibilidad", TipoAjuste::Booleano, AlcanceAjuste::Aplicacion,
        false, std::nullopt, std::nullopt, {}, AmbitoPermiso::CambiarAjustes, false,
        [](const SesionDocumento& s) { return nlohmann::json(s.uiPrefs.accessibility.dyslexiaFriendlyMode); },
        [](SesionDocumento& s, const nlohmann::json& v, std::string&) { s.uiPrefs.accessibility.dyslexiaFriendlyMode = v.get<bool>(); return true; }
    });

    Registrar({
        "accesibilidad.tinte_papel", "Tinte de papel anti-fatiga", "Anti-fatigue paper tint",
        "Tono de superficie de papel (porcelana, sepia, menta, lavanda, noche).", "Paper tint preset.",
        "Accesibilidad", TipoAjuste::Opcion, AlcanceAjuste::Aplicacion,
        "porcelana", std::nullopt, std::nullopt, { "porcelana", "sepia", "menta", "lavanda", "noche" },
        AmbitoPermiso::CambiarAjustes, false,
        [](const SesionDocumento& s) {
            static constexpr const char* kT[5] = { "porcelana", "sepia", "menta", "lavanda", "noche" };
            return nlohmann::json(kT[static_cast<std::size_t>(s.uiPrefs.accessibility.paperTint) % 5u]);
        },
        [](SesionDocumento& s, const nlohmann::json& v, std::string&) {
            const std::string t = v.get<std::string>();
            if (t == "sepia") s.uiPrefs.accessibility.paperTint = DocStudio::PaperTintPreset::SepiaCalido;
            else if (t == "menta") s.uiPrefs.accessibility.paperTint = DocStudio::PaperTintPreset::MentaSuave;
            else if (t == "lavanda") s.uiPrefs.accessibility.paperTint = DocStudio::PaperTintPreset::LavandaTenue;
            else if (t == "noche") s.uiPrefs.accessibility.paperTint = DocStudio::PaperTintPreset::NocheSuave;
            else s.uiPrefs.accessibility.paperTint = DocStudio::PaperTintPreset::Porcelana;
            return true;
        }
    });

    Registrar({
        "accesibilidad.daltonismo", "Paleta para daltonismo", "Colorblind safe palette",
        "Remapeo crom\xC3\xA1tico Okabe-Ito (normal, protanopia, deuteranopia, tritanopia).", "Colorblind palette mode.",
        "Accesibilidad", TipoAjuste::Opcion, AlcanceAjuste::Aplicacion,
        "normal", std::nullopt, std::nullopt, { "normal", "protanopia", "deuteranopia", "tritanopia" },
        AmbitoPermiso::CambiarAjustes, false,
        [](const SesionDocumento& s) {
            static constexpr const char* kC[4] = { "normal", "protanopia", "deuteranopia", "tritanopia" };
            return nlohmann::json(kC[static_cast<std::size_t>(s.uiPrefs.accessibility.colorBlindMode) % 4u]);
        },
        [](SesionDocumento& s, const nlohmann::json& v, std::string&) {
            const std::string m = v.get<std::string>();
            if (m == "protanopia") s.uiPrefs.accessibility.colorBlindMode = DocStudio::ColorBlindPaletteMode::Protanopia;
            else if (m == "deuteranopia") s.uiPrefs.accessibility.colorBlindMode = DocStudio::ColorBlindPaletteMode::Deuteranopia;
            else if (m == "tritanopia") s.uiPrefs.accessibility.colorBlindMode = DocStudio::ColorBlindPaletteMode::Tritanopia;
            else s.uiPrefs.accessibility.colorBlindMode = DocStudio::ColorBlindPaletteMode::Normal;
            return true;
        }
    });

    Registrar({
        "accesibilidad.escala_texto_pct", "Escala de texto (%)", "UI text scale (%)",
        "Porcentaje de tama\xC3\xB1o de fuente de la interfaz (100 a 150).", "UI font scale percentage (100 to 150).",
        "Accesibilidad", TipoAjuste::Entero, AlcanceAjuste::Aplicacion,
        100, 100.0, 150.0, {}, AmbitoPermiso::CambiarAjustes, false,
        [](const SesionDocumento& s) { return nlohmann::json(s.uiPrefs.accessibility.uiFontScalePct); },
        [](SesionDocumento& s, const nlohmann::json& v, std::string&) { s.uiPrefs.accessibility.uiFontScalePct = std::clamp(v.get<int>(), 100, 150); return true; }
    });

    Registrar({
        "accesibilidad.tts_velocidad", "Velocidad de lectura en voz alta", "TTS speech rate",
        "Velocidad de s\xC3\xADntesis de voz (-6 a +8).", "Text-to-speech rate (-6 to +8).",
        "Accesibilidad", TipoAjuste::Entero, AlcanceAjuste::Aplicacion,
        0, -6.0, 8.0, {}, AmbitoPermiso::CambiarAjustes, false,
        [](const SesionDocumento& s) { return nlohmann::json(s.uiPrefs.accessibility.ttsRate); },
        [](SesionDocumento& s, const nlohmann::json& v, std::string&) { s.uiPrefs.accessibility.ttsRate = std::clamp(v.get<int>(), -6, 8); return true; }
    });

    Registrar({
        "accesibilidad.tts_volumen", "Volumen de lectura en voz alta", "TTS speech volume",
        "Volumen de voz de 0 a 100.", "Text-to-speech volume (0 to 100).",
        "Accesibilidad", TipoAjuste::Entero, AlcanceAjuste::Aplicacion,
        95, 0.0, 100.0, {}, AmbitoPermiso::CambiarAjustes, false,
        [](const SesionDocumento& s) { return nlohmann::json(s.uiPrefs.accessibility.ttsVolume); },
        [](SesionDocumento& s, const nlohmann::json& v, std::string&) { s.uiPrefs.accessibility.ttsVolume = std::clamp(v.get<int>(), 0, 100); return true; }
    });

    // ---------------- Rendimiento, Privacidad, IA y Sincronizacion ----------------
    Registrar({
        "rendimiento.aceleracion_gpu", "Aceleraci\xC3\xB3n por GPU", "GPU hardware acceleration",
        "Activa render acelerado por GPU (apagado = modo ultra eficiente).", "Enable GPU acceleration (off = ultra-low-power mode).",
        "Rendimiento", TipoAjuste::Booleano, AlcanceAjuste::Aplicacion,
        false, std::nullopt, std::nullopt, {}, AmbitoPermiso::CambiarAjustes, false,
        [](const SesionDocumento& s) { return nlohmann::json(s.uiPrefs.hardwareGpuAcceleration); },
        [](SesionDocumento& s, const nlohmann::json& v, std::string&) {
            s.uiPrefs.hardwareGpuAcceleration = v.get<bool>();
            s.hardwareGpuEnabled = s.uiPrefs.hardwareGpuAcceleration;
            return true;
        }
    });

    Registrar({
        "privacidad.ia.sin_conexion", "Modo IA solo local", "Offline-only AI mode",
        "Impide enviar contenido del cuaderno a servidores externos.", "Prevent sending notebook content to external AI servers.",
        "Privacidad e IA", TipoAjuste::Booleano, AlcanceAjuste::Aplicacion,
        true, std::nullopt, std::nullopt, {}, AmbitoPermiso::CuentaYSeguridad, true,
        [](const SesionDocumento& s) { return nlohmann::json(s.aiOfflineOnly); },
        [](SesionDocumento& s, const nlohmann::json& v, std::string&) { s.aiOfflineOnly = v.get<bool>(); return true; }
    });

    Registrar({
        "ia.modelo_local", "Modelo LLM local", "Local LLM model",
        "Identificador del modelo configurado para consultas locales.", "Configured local LLM model identifier.",
        "Privacidad e IA", TipoAjuste::Texto, AlcanceAjuste::Aplicacion,
        "llama3.2", std::nullopt, std::nullopt, {}, AmbitoPermiso::CambiarAjustes, false,
        [](const SesionDocumento& s) { return nlohmann::json(s.uiPrefs.llmConfig.modelNameUtf8); },
        [](SesionDocumento& s, const nlohmann::json& v, std::string&) { s.uiPrefs.llmConfig.modelNameUtf8 = v.get<std::string>(); return true; }
    });

    Registrar({
        "audio.ruta_whisper_modelo", "Ruta de modelo Whisper", "Whisper model path",
        "Ruta al archivo de modelo para transcripci\xC3\xB3n offline.", "Path to offline Whisper transcription model.",
        "Audio", TipoAjuste::Texto, AlcanceAjuste::Aplicacion,
        "", std::nullopt, std::nullopt, {}, AmbitoPermiso::CambiarAjustes, false,
        [](const SesionDocumento& s) { return nlohmann::json(s.uiPrefs.whisperModelPathUtf8); },
        [](SesionDocumento& s, const nlohmann::json& v, std::string&) { s.uiPrefs.whisperModelPathUtf8 = v.get<std::string>(); return true; }
    });

    Registrar({
        "sincronizacion.auto_activa", "Auto-sincronizaci\xC3\xB3n de carpeta", "Auto folder sync enabled",
        "Activa respaldo autom\xC3\xA1tico en la carpeta configurada.", "Enable automatic folder synchronization.",
        "Sincronizaci\xC3\xB3n", TipoAjuste::Booleano, AlcanceAjuste::Aplicacion,
        false, std::nullopt, std::nullopt, {}, AmbitoPermiso::CambiarAjustes, false,
        [](const SesionDocumento& s) { return nlohmann::json(s.uiPrefs.autoSyncEnabled); },
        [](SesionDocumento& s, const nlohmann::json& v, std::string&) { s.uiPrefs.autoSyncEnabled = v.get<bool>(); return true; }
    });

    Registrar({
        "sincronizacion.carpeta", "Carpeta de sincronizaci\xC3\xB3n", "Sync folder path",
        "Directorio local para copias sincronizadas.", "Local directory path for folder sync.",
        "Sincronizaci\xC3\xB3n", TipoAjuste::Texto, AlcanceAjuste::Aplicacion,
        "", std::nullopt, std::nullopt, {}, AmbitoPermiso::CambiarAjustes, false,
        [](const SesionDocumento& s) { return nlohmann::json(s.uiPrefs.autoSyncFolderUtf8); },
        [](SesionDocumento& s, const nlohmann::json& v, std::string&) { s.uiPrefs.autoSyncFolderUtf8 = v.get<std::string>(); return true; }
    });

    Registrar({
        "sincronizacion.cifrada", "Sincronizaci\xC3\xB3n cifrada", "Encrypted sync",
        "Cifra los cuadernos sincronizados con AES-256-GCM.", "Encrypt synchronized notebooks with AES-256-GCM.",
        "Sincronizaci\xC3\xB3n", TipoAjuste::Booleano, AlcanceAjuste::Aplicacion,
        false, std::nullopt, std::nullopt, {}, AmbitoPermiso::CuentaYSeguridad, true,
        [](const SesionDocumento& s) { return nlohmann::json(s.uiPrefs.autoSyncEncrypted); },
        [](SesionDocumento& s, const nlohmann::json& v, std::string&) { s.uiPrefs.autoSyncEncrypted = v.get<bool>(); return true; }
    });

    // ---------------- Atajos de teclado personalizables ----------------
    const auto defKeymap = DocStudio::KeymapProfile::Default();
    for (const auto& kv : defKeymap.actionToShortcut) {
        const std::string actionKey = kv.first;
        const std::string defShortcut = kv.second;
        Registrar({
            "atajos." + actionKey,
            "Atajo: " + actionKey,
            "Shortcut: " + actionKey,
            "Combinaci\xC3\xB3n de teclado para la acci\xC3\xB3n '" + actionKey + "'.",
            "Keyboard shortcut binding for action '" + actionKey + "'.",
            "Atajos", TipoAjuste::Texto, AlcanceAjuste::Aplicacion,
            defShortcut, std::nullopt, std::nullopt, {}, AmbitoPermiso::CambiarAjustes, false,
            [actionKey, defShortcut](const SesionDocumento& s) {
                auto it = s.keymapProfile.actionToShortcut.find(actionKey);
                return nlohmann::json(it != s.keymapProfile.actionToShortcut.end() ? it->second : defShortcut);
            },
            [actionKey](SesionDocumento& s, const nlohmann::json& v, std::string& err) {
                const std::string sc = v.get<std::string>();
                if (sc.empty()) { err = "El atajo no puede estar vacio."; return false; }
                for (const auto& existing : s.keymapProfile.actionToShortcut) {
                    if (existing.first != actionKey && existing.second == sc) {
                        err = "Colision de atajo '" + sc + "' con '" + existing.first + "'.";
                        return false;
                    }
                }
                s.keymapProfile.actionToShortcut[actionKey] = sc;
                return true;
            }
        });
    }
}

} // namespace CuadernU::Core
